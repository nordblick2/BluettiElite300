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

static void printTenths(const char* label, uint16_t value, const char* unit) {
    if (BluettiElite300::Telemetry::hasReading(value))
        printf("%s: %u.%u %s\n", label, unsigned(value/10), unsigned(value%10), unit);
    else
        printf("%s: n/a\n", label);
}
static void printHundredths(const char* label, uint16_t value, const char* unit) {
    if (BluettiElite300::Telemetry::hasReading(value))
        printf("%s: %u.%02u %s\n", label, unsigned(value/100), unsigned(value%100), unit);
    else
        printf("%s: n/a\n", label);
}
static const char* flowText(BluettiElite300::Telemetry::Flow flow) {
    using Flow = BluettiElite300::Telemetry::Flow;
    return flow==Flow::Charging?"charging":flow==Flow::Discharging?"discharging":
           flow==Flow::Idle?"idle":"unknown";
}
static void printMinutes(const char* label, uint16_t value) {
    if (BluettiElite300::Telemetry::hasReading(value))
        printf("%s: %u min (%u h %02u min)\n", label, unsigned(value),
               unsigned(value/60), unsigned(value%60));
    else
        printf("%s: n/a\n", label);
}
static void printEnergy(const char* label, uint32_t value) {
    printf("%s (provisional V2 map): %lu.%lu kWh\n",label,
           (unsigned long)(value/10),(unsigned long)(value%10));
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
        printf("AC input:    %u W\n", unsigned(d.acInputW));
        printf("DC/PV input: %u W\n", unsigned(d.dcInputW));
        printf("AC output:    %u W (%s)\n", unsigned(d.acOutputW), d.acOn?"ON":"OFF");
        printf("DC output:    %u W (%s)\n", unsigned(d.dcOutputW), d.dcOn?"ON":"OFF");
        printf("Power balance: %+ld W\n", long(d.netPowerW()));
        using Flow = BluettiElite300::Telemetry::Flow;
        printf("Power flow: %s\n", flowText(d.flow));
        if(d.flow==Flow::Charging) printMinutes("Time to full",d.remainingMinutes());
        else if(d.flow==Flow::Discharging) printMinutes("Time to empty",d.remainingMinutes());
        else printf("Remaining time: n/a (idle or unknown)\n");
        printf("Grid connected: %s\n",d.gridStatusKnown()?(d.gridConnected()?"YES":"NO"):"n/a");
        printTenths("AC input voltage",d.acInputDecivolts,"V");
        printTenths("AC input current",d.acInputDeciamps,"A");
        printTenths("AC output voltage",d.acOutputDecivolts,"V");
        printTenths("AC output current",d.acOutputDeciamps,"A");
        printTenths("AC output frequency",d.acOutputDecihertz,"Hz");
        printHundredths("Battery voltage",d.batteryVoltageCentivolts,"V");
        printTenths("Battery current (magnitude)",d.batteryCurrentDeciamps,"A");
        int32_t batteryPowerMw;
        if(d.batteryPowerMilliW(batteryPowerMw))
            printf("Estimated battery power: %+.1f W\n", batteryPowerMw/1000.0);
        else printf("Estimated battery power: n/a\n");
        printHundredths("Pack voltage",d.packVoltageCentivolts,"V");
        printTenths("Pack current (magnitude)",d.packCurrentDeciamps,"A");
        printf("Pack flow: %s\n",flowText(d.packFlow));
        if(d.hasReading(d.packSoc)) printf("Pack SOC: %u %%\n",unsigned(d.packSoc));
        if(d.hasReading(d.packSoh)) printf("Pack SOH (provisional): %u %%\n",unsigned(d.packSoh));
        if(d.cellGroupsKnown())
            printf("Cell groups: %u / %u / %u mV\n",
                   unsigned(d.cellGroupMillivolts[0]),unsigned(d.cellGroupMillivolts[1]),
                   unsigned(d.cellGroupMillivolts[2]));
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
            printEnergy("Lifetime DC output",d.dcOutputEnergyTenthsKWh);
            printEnergy("Lifetime AC output",d.acOutputEnergyTenthsKWh);
            printEnergy("Lifetime DC charging",d.dcChargeEnergyTenthsKWh);
            printEnergy("Lifetime AC charging",d.acChargeEnergyTenthsKWh);
        }
        if(RAW_DIAGNOSTICS) {
            printRaw(100,d.homeRaw);
            printRaw(6000,d.packRaw);
            printRaw(6300,d.subPackRaw);
            printRaw(1213,d.dcInputRaw);
            printRaw(3000,d.faultRaw);
        }
        fflush(stdout);
    }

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
