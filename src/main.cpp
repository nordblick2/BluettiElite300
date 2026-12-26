#include <Arduino.h>
#include <BluettiElite300.h>
#include <cstdio>

// ECDSA/ECDH and BLE run in the Arduino loop task.
#if defined(SET_LOOP_TASK_STACK_SIZE)
SET_LOOP_TASK_STACK_SIZE(20 * 1024);
#endif

BluettiElite300 bluetti;

// Empty = auto-discover exactly one EL300.
// Set the BLE MAC address if several are visible.
constexpr const char* BLUETTI_MAC = "";
constexpr uint32_t POLL_INTERVAL_MS = 3000;
// Enable experimental, read-only register diagnostics in the test application.
constexpr bool RAW_DIAGNOSTICS = true;
// Deliberate opt-in: leave false for ordinary monitoring.
constexpr bool ENABLE_CONTROL = false;

static void printReading(const char* label, float value, const char* unit, int decimals=1) {
    if (BluettiElite300::Telemetry::hasReading(value))
        printf("%s: %.*f %s\n", label, decimals, double(value), unit);
    else
        printf("%s: n/a\n", label);
}
static const char* flowText(BluettiElite300::Telemetry::Flow flow) {
    using Flow = BluettiElite300::Telemetry::Flow;
    return flow==Flow::Charging?"charging":flow==Flow::Discharging?"discharging":
           flow==Flow::Idle?"idle":"unknown";
}
static const char* chargeModeText(BluettiElite300::ChargeMode mode) {
    using Mode=BluettiElite300::ChargeMode;
    switch(mode) {
        case Mode::Standard: return "standard";
        case Mode::Silent: return "silent";
        case Mode::Turbo: return "turbo";
        case Mode::Custom: return "custom (read only)";
        default: return "n/a";
    }
}
static void serviceControlConsole() {
    if(!ENABLE_CONTROL || !Serial.available()) return;
    const int key=Serial.read();
    bool ok;
    using Mode=BluettiElite300::ChargeMode;
    switch(key) {
        case 'A': ok=bluetti.setAcOutput(true); break;
        case 'a': ok=bluetti.setAcOutput(false); break;
        case 'D': ok=bluetti.setDcOutput(true); break;
        case 'd': ok=bluetti.setDcOutput(false); break;
        case '0': ok=bluetti.setChargeMode(Mode::Standard); break;
        case '1': ok=bluetti.setChargeMode(Mode::Silent); break;
        case '2': ok=bluetti.setChargeMode(Mode::Turbo); break;
        default: return;
    }
    printf("[CONTROL] %c: %s",key,ok?"confirmed":bluetti.errorText());
    if(!ok && bluetti.lastError()==BluettiElite300::Error::ModbusException)
        printf(" (Modbus 0x%02X)",unsigned(bluetti.modbusException()));
    printf("\n");
    fflush(stdout);
}
static void printMinutes(const char* label, uint16_t value) {
    if (BluettiElite300::Telemetry::hasReading(value))
        printf("%s: %u min (%u h %02u min)\n", label, unsigned(value),
               unsigned(value/60), unsigned(value%60));
    else
        printf("%s: n/a\n", label);
}
static void printEnergy(const char* label, double value) {
    printf("%s (provisional V2 map): %.1f kWh\n",label,value);
}
template<size_t N>
static void printRaw(uint16_t base, const BluettiElite300::Telemetry::RawBlock<N>& block) {
    if (!block.valid) return;
    printf("[RAW] Registers %u-%u:", unsigned(base), unsigned(base+N-1));
    for (size_t i=0;i<N;++i)
        printf(" %u=0x%04X",unsigned(base+i),unsigned(block.words[i]));
    printf("\n");
}


void setup() {
    // UART0 is the printf console; use the USB-to-UART connector on H2 DevKitM-1.
    Serial.begin(115200);
    delay(500);
    printf("\nBluetti Elite 300 | BLE telemetry test\n");
    printf("Searching for Elite 300 ...\n");
    fflush(stdout);
    bluetti.setRawDiagnostics(RAW_DIAGNOSTICS);
    bluetti.setControlEnabled(ENABLE_CONTROL);
    if(ENABLE_CONTROL)
        printf("Control console: A/a AC ON/OFF, D/d DC ON/OFF, 0 standard, 1 silent, 2 turbo\n");
    bluetti.setDebug(true); // Print handshake diagnostics; set false for normal operation.
    if (!bluetti.begin(BLUETTI_MAC, POLL_INTERVAL_MS)) {
        printf("Startup error: %s\n", bluetti.errorText());
        fflush(stdout);
    }
}

void loop() {
    if (bluetti.update()) {
        auto d = bluetti.data();
        printf("\n[%lu ms] Elite 300 (%s)\n",
               (unsigned long)d.updatedMs, bluetti.peerAddress().c_str());
        printf("SOC:           %u %%\n", unsigned(d.soc));
        printf("AC input:    %.0f W\n", double(d.acInputW));
        printf("DC/PV input: %.0f W\n", double(d.dcInputW));
        printf("AC output:    %.0f W (%s)\n", double(d.acOutputW), d.acOn?"ON":"OFF");
        printf("DC output:    %.0f W (%s)\n", double(d.dcOutputW), d.dcOn?"ON":"OFF");
        printf("AC charge mode: %s\n",chargeModeText(d.chargeMode));
        printf("Power balance: %+.0f W\n", double(d.netPowerW()));
        using Flow = BluettiElite300::Telemetry::Flow;
        printf("Power flow: %s\n", flowText(d.flow));
        if(d.flow==Flow::Charging) printMinutes("Time to full",d.remainingMinutes());
        else if(d.flow==Flow::Discharging) printMinutes("Time to empty",d.remainingMinutes());
        else printf("Remaining time: n/a (idle or unknown)\n");
        printf("Grid connected: %s\n",d.gridStatusKnown()?(d.gridConnected()?"YES":"NO"):"n/a");
        printReading("AC input voltage",d.acInputVoltageV,"V");
        printReading("AC input current",d.acInputCurrentA,"A");
        printReading("AC output voltage",d.acOutputVoltageV,"V");
        printReading("AC output current",d.acOutputCurrentA,"A");
        printReading("AC output frequency",d.acOutputFrequencyHz,"Hz");
        printReading("Battery voltage",d.batteryVoltageV,"V",2);
        printReading("Battery current (magnitude)",d.batteryCurrentA,"A");
        const float batteryPower=d.batteryPowerW();
        if(d.hasReading(batteryPower))
            printf("Estimated battery power: %+.1f W\n", double(batteryPower));
        else printf("Estimated battery power: n/a\n");
        printReading("Pack voltage",d.packVoltageV,"V",2);
        printReading("Pack current (magnitude)",d.packCurrentA,"A");
        printf("Pack flow: %s\n",flowText(d.packFlow));
        if(d.hasReading(d.packSoc)) printf("Pack SOC: %u %%\n",unsigned(d.packSoc));
        if(d.hasReading(d.packSoh)) printf("Pack SOH (provisional): %u %%\n",unsigned(d.packSoh));
        if(d.cellGroupsKnown())
            printf("Cell groups: %.3f / %.3f / %.3f V\n",
                   double(d.cellGroupVoltagesV[0]),double(d.cellGroupVoltagesV[1]),
                   double(d.cellGroupVoltagesV[2]));
        else printf("Cell groups: n/a\n");
        if(d.hasTemperature(d.packTemperatureC))
            printf("Pack temperature (provisional): %d C\n",int(d.packTemperatureC));
        else printf("Pack temperature: n/a\n");
        for(size_t i=0;i<2;++i) {
            if(d.hasTemperature(d.sensorTemperatureC[i]))
                printf("Temperature sensor %u (provisional): %d C\n",unsigned(i+1),int(d.sensorTemperatureC[i]));
            else printf("Temperature sensor %u: n/a\n",unsigned(i+1));
        }
        if(d.hasReading(d.packTemperatureRaw))
            printf("Pack temperature candidate (raw): %u\n",unsigned(d.packTemperatureRaw));
        if(d.hasReading(d.cellTemperatureBytesRaw))
            printf("Cell temperature candidates (raw): %u / %u\n",
                   unsigned(d.cellTemperatureBytesRaw>>8),unsigned(d.cellTemperatureBytesRaw&0xff));
        if(d.energyValid) {
            printEnergy("Lifetime DC output",d.dcOutputEnergyKWh);
            printEnergy("Lifetime AC output",d.acOutputEnergyKWh);
            printEnergy("Lifetime DC charging",d.dcChargeEnergyKWh);
            printEnergy("Lifetime AC charging",d.acChargeEnergyKWh);
        }
        if(RAW_DIAGNOSTICS) {
            printRaw(100,d.homeRaw);
            printRaw(6000,d.packRaw);
            printRaw(6300,d.subPackRaw);
            printRaw(1213,d.dcInputRaw);
            printRaw(1400,d.dcOutputRaw);
            printRaw(3000,d.faultRaw);
        }
        fflush(stdout);
    }

    serviceControlConsole();
    static uint32_t lastErrorLog = 0;
    if (!bluetti.fresh() && millis() - lastErrorLog >= 5000) {
        lastErrorLog = millis();
        printf("[BLE] No fresh telemetry: %s", bluetti.errorText());
        if (bluetti.lastError() == BluettiElite300::Error::ModbusException)
            printf(" (Modbus 0x%02X)", unsigned(bluetti.modbusException()));
        printf("\n");
        fflush(stdout);
    }
    delay(20);
}
