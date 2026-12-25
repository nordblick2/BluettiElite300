#include <Arduino.h>
#include <BluettiElite300.h>
#include <cstdio>

BluettiElite300 bluetti;

void acOutputChanged(BluettiElite300& device) {
    // All values are from the same current, successfully published snapshot.
    const auto d=device.data();
    printf("AC output changed: %u W (SOC %u %%)\n",
           unsigned(d.acOutputW),unsigned(d.soc));
}

void setup() {
    Serial.begin(115200);
    bluetti.onConnect([](BluettiElite300& device) {
        printf("Session ready: SOC %u %%\n",unsigned(device.data().soc));
    });
    bluetti.onDisconnect([](BluettiElite300& device) {
        printf("Session closed: %s\n",device.errorText());
    });
    bluetti.onChangeAcOutput(acOutputChanged);
    bluetti.onChange(MeasurementType::Soc,[](BluettiElite300& device) {
        printf("SOC changed: %u %%\n",unsigned(device.data().soc));
    });
    bluetti.onChangeAcOutputEnabled([](BluettiElite300& device) {
        printf("AC output state: %s\n",device.data().acOn?"ON":"OFF");
    });
    bluetti.onChangeBatteryVoltage([](BluettiElite300& device) {
        const auto d=device.data();
        if(d.hasReading(d.batteryVoltageCentivolts))
            printf("Battery voltage changed: %.2f V\n",d.batteryVoltageCentivolts/100.0);
        else
            printf("Battery voltage unavailable\n");
    });
    bluetti.begin("",3000);
}

void loop() {
    bluetti.update(); // Callbacks run during a successful update().
    delay(20);
}
