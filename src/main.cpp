#include <Arduino.h>
#include <BluettiElite300.h>
#include <cstdio>

// ECDSA/ECDH and BLE run in the Arduino loop task.
#if defined(SET_LOOP_TASK_STACK_SIZE)
SET_LOOP_TASK_STACK_SIZE(20 * 1024);
#endif

BluettiElite300 bluetti;

// Leer = automatische Suche nach genau einer EL300.
// Bei mehreren Geräten hier die BLE-MAC eintragen.
constexpr const char* BLUETTI_MAC = "";
constexpr uint32_t POLL_INTERVAL_MS = 3000;

void setup() {
    // UART0 is the printf console; use the USB-to-UART connector on H2 DevKitM-1.
    Serial.begin(115200);
    delay(500);
    printf("\nBluetti Elite 300 | BLE telemetry test\n");
    printf("Suche Elite 300 ...\n");
    fflush(stdout);
    bluetti.setDebug(true); // Print handshake diagnostics; set false for normal operation.
    if (!bluetti.begin(BLUETTI_MAC, POLL_INTERVAL_MS)) {
        printf("Startfehler: %s\n", bluetti.errorText());
        fflush(stdout);
    }
}

void loop() {
    if (bluetti.update()) {
        auto d = bluetti.data();
        printf("\n[%lu ms] Elite 300 (%s)\n",
               (unsigned long)d.updatedMs, bluetti.peerAddress().c_str());
        printf("SOC:           %u %%\n", unsigned(d.soc));
        printf("AC Eingang:    %u W\n", unsigned(d.acInputW));
        printf("DC/PV Eingang: %u W\n", unsigned(d.dcInputW));
        printf("AC Ausgang:    %u W (%s)\n", unsigned(d.acOutputW), d.acOn?"AN":"AUS");
        printf("DC Ausgang:    %u W (%s)\n", unsigned(d.dcOutputW), d.dcOn?"AN":"AUS");
        printf("Leistungsbilanz: %+ld W\n", long(d.netPowerW()));
        fflush(stdout);
    }

    static uint32_t lastErrorLog = 0;
    if (!bluetti.fresh() && millis() - lastErrorLog >= 5000) {
        lastErrorLog = millis();
        printf("[BLE] Keine frischen Daten: %s", bluetti.errorText());
        if (bluetti.lastError() == BluettiElite300::Error::ModbusException)
            printf(" (Modbus 0x%02X)", unsigned(bluetti.modbusException()));
        printf("\n");
        fflush(stdout);
    }
    delay(20);
}
