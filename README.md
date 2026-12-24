# Bluetti Elite 300 — ESP32 BLE telemetry (VS Code / PlatformIO)

A small, local Arduino C++ project. The reusable `BluettiElite300` class
discovers the power station, establishes an encrypted BLE session and reads
telemetry using Modbus FC3. The test application prints each new snapshot
using `printf()`. No cloud, Wi-Fi, MQTT or Modbus write commands are required.

## Getting started

1. Clone this repository and open its project directory in VS Code.
2. Install the **PlatformIO IDE** extension. The first build downloads the ESP32
   SDK and NimBLE-Arduino.
3. Connect the ESP32 over USB, turn on the Elite 300 and enable Bluetooth.
   Disconnect the Bluetti mobile app from the power station first.
4. In PlatformIO, select **Build**, **Upload**, then **Monitor**.
   The serial monitor runs at **115200 baud**.
5. The default `esp32h2` environment uses the `esp32-h2-devkitm-1` board
   definition, also tested on the **ESP32-H2 Super Mini** (4 MB flash assumed).
   No board-specific GPIOs are used. Keep the serial connection that already
   works on your Super Mini. For the H2 DevKitM-1 and S3 DevKitC-1,
   use the USB-to-UART connector for UART0/stdout.

| Environment | Board | Arduino platform |
|---|---|---|
| esp32h2 (default) | esp32-h2-devkitm-1 | pioarduino 55.03.35 / Arduino 3.3.5 |
| esp32dev | esp32dev | espressif32 6.12.0 / Arduino 2.0.17 |
| esp32s3 | esp32-s3-devkitc-1 | espressif32 6.12.0 / Arduino 2.0.17 |

NimBLE-Arduino is pinned to 2.5.1 (minimum 2.4.0). The cryptographic code
handles the differences between mbedTLS 2.x and 3.x. The test application sets
the Arduino loop-task stack to 20 KiB for BLE/ECC where the core supports it.

From the PlatformIO terminal:

```sh
pio run -e esp32h2 -t clean
pio run -e esp32h2 -t upload
pio device monitor -e esp32h2
```

Leave `BLUETTI_MAC` in `src/main.cpp` empty to discover a single Elite 300
automatically. If several units are visible, supply the BLE MAC address
(e.g. AA:BB:CC:DD:EE:FF), not the serial number. The scan also resolves the
BLE address type.

## Example output (illustrative, not measured)

```text
[10245 ms] Elite 300 (aa:bb:cc:dd:ee:ff)
SOC:           86 %
AC input:    0 W
DC/PV input: 0 W
AC output:    95 W (ON)
DC output:    20 W (ON)
Power balance: -115 W
Power flow: discharging
Time to empty: 1120 min (18 h 40 min)
Grid connected: NO
AC input voltage: 0.0 V
AC input current: 0.0 A
AC output voltage: 230.8 V
AC output current: 0.4 A
AC output frequency (V2): 50.0 Hz
```

DC/PV input includes other DC sources. Power balance is input minus output,
not measured battery power; conversion losses are not included. Time estimates
come from device registers, not a capacity calculation. Idle or unknown
direction is displayed as unavailable rather than an artificial zero runtime.

## API

```cpp
#include <BluettiElite300.h>

BluettiElite300 bluetti;

void setup() {
    Serial.begin(115200);
    bluetti.setDebug(true);
    // Optional: opt in to experimental raw-register polling.
    bluetti.setRawDiagnostics(true);
    bluetti.begin("", 3000);
}

void loop() {
    if (bluetti.update()) {
        auto d = bluetti.data();
        printf("SOC: %u %%\n", unsigned(d.soc));
        if (d.hasReading(d.acOutputDecivolts)) {
            printf("AC output: %.1f V\n", d.acOutputDecivolts / 10.0);
        }
        if (d.hasReading(d.remainingMinutes())) {
            printf("Remaining: %u min\n", unsigned(d.remainingMinutes()));
        }
        if (d.gridStatusKnown()) {
            printf("Grid: %s\n", d.gridConnected() ? "connected" : "not connected");
        }
    }
    delay(20);
}
```

- `data()` returns a snapshot by value. `fresh()` checks its validity, age,
  and connection status. `update()` returns true only for a new core snapshot.
- Extended scalar readings use `Telemetry::NoReading` (0xFFFF), not zero, when
  unavailable. Use `hasReading()` before converting them. A zero value can be
  a valid reading. The flow enum has an explicit `Unknown` state.
- Extended energy values are provisional; only use them when `energyValid`
  is true. Diagnostic blocks have independent `valid` flags.
- `readRegisters(address, count, buffer)` reads up to 60 contiguous holding
  registers over an established encrypted session.
- `end()` releases the link so the mobile app can connect.

Call all methods from a single Arduino task. Scanning, connecting, handshaking
and polling are blocking. The poll interval starts after a completed poll.

### Required and optional reads

The original three required telemetry reads are unchanged. Extra blocks are
independent: a CRC-checked Modbus exception disables only that optional block
until the next `begin()`. A timeout, malformed reply or disconnect still
invalidates the session and triggers the existing reconnect path (4-second
backoff); a failing optional block is not probed again until `begin()`.
An unavailable optional field does not substitute zero or old data for a new
reading. Other optional and core reads remain enabled.

| Register(s) | Field | Units / evidence |
|---|---|---|
| 102 | State of charge | % |
| 140, 142, 144, 146 | DC out, AC out, DC/PV in, AC in | W |
| 2011, 2012 | AC/DC output enable | Boolean (read only) |
| 110–115 | Model identity | EL300, checked at connection |
| 103 | Power-flow direction | 0 idle, 1 charging, 2 discharging; EL300 community tests |
| 104, 105 | Time to full / empty | Minutes; direction-specific assignments from the V2 map, verify both on your unit |
| 161 | AC status | Bit 0 AC output active; bit 1 grid input present; EL300 community tests |
| 1314, 1315 | AC input voltage, current | 0.1 V, 0.1 A |
| 1431, 1432 | AC output voltage, current | 0.1 V, 0.1 A |
| 1500 | AC output frequency | 0.1 Hz; V2 mapping, pending local validation |
| 150–157 | Lifetime energy counters | Low word first, 0.1 kWh; provisional V2 map |

The power and voltage/current assignments are described in the linked
Elite 300 community documentation. The extended fields have not yet been
validated on this project's physical unit.

### Experimental battery, solar and fault diagnostics

The device's battery pack voltage/current, temperature units, individual cell
voltages and fault-code mapping are not reliably established for the EL300.
Registers 152 and 156 are **not** treated as temperature.

The test application enables `RAW_DIAGNOSTICS` by default; the reusable class
leaves it disabled unless the application calls `setRawDiagnostics(true)`.
One candidate block is sampled per successful poll in rotation and printed as
address = hexadecimal word, with no guessed meaning or scale:

| Raw block | Purpose / hypothesis (unverified) |
|---|---|
| 100–109 | V2 home summary, including possible total battery readings and CAN fault word |
| 6000–6012 | V2 pack summary; candidate pack voltage/current, health and temperature |
| 1213–1214 | Candidate DC/PV input voltage/current |
| 3000–3009 | Candidate fault-history area; may contain zeros or unrelated data |
| 6300–6315 | Candidate sub-pack area; cell layout not established |

For pack discovery, the V2 map suggests 6003 (voltage), 6004 (current),
6006 (SOH byte), and 6007 (temperature word, unit unclear). These are kept
raw because availability and decoding are unverified on this model.
Zero words do not establish that a sensor exists or that no faults are present.
A block that is rejected is skipped; a timeout may trigger one reconnect.
Raw blocks are valid only in the snapshot in which they were sampled.

To help identify additional registers, capture at least six consecutive
snapshots at idle, under a known AC load, and during mains charging. If
available, capture another set with solar/DC charging. Compare the readings
with the Elite 300 display and app. Keep the BLE app disconnected during logging.
No writes, fault injection, or battery disassembly are required.

## BLE handshake diagnostics

`setDebug(true)` logs discovery, MTU, GATT features, handshake types, frame
lengths, checksums and error reasons. AES-128/AES-256 and ECDSA self-tests
run at startup. The native CBC path is checked against public vectors with
2/6-byte offsets; production traffic uses aligned AES blocks with CBC chaining.
No session keys, private keys or complete handshake payloads are printed.
Set `setDebug(false)` to turn off these extra transport messages.

### Long notification receive fix

NimBLE 2.3.8 read the total chained-mbuf length from the first memory segment.
This corrupted the 146-byte notification in the H2 test. Independent desktop
AES decryption reproduced the checksum mismatch. The receive bug is fixed
in [NimBLE 2.4.0](https://github.com/h2zero/NimBLE-Arduino/releases/tag/2.4.0);
this project uses 2.5.1 and logs the actual version at startup.

The KEX checksum, ECDSA peer signature, device model, Modbus CRC and frame
lengths must all validate. The original core telemetry was successfully read
on an ESP32-H2 Super Mini using this configuration.

## Project structure

- `platformio.ini`: H2, ESP32, S3 and pinned NimBLE dependency.
- `src/main.cpp`: serial test application.
- `lib/BluettiElite300/src/BluettiElite300.{h,cpp}`: BLE/crypto class.
- `lib/BluettiElite300/src/BluettiTelemetry.h`: snapshot and pure register decoding.
- `lib/BluettiElite300/src/BluettiProtocol.h`: CRC, frame and response validation.
- `tests/`: host-side protocol, telemetry and AES-CBC tests.

## Tests and limitations

The original encrypted handshake and base readings were hardware-validated
by the project owner on an ESP32-H2 Super Mini. The new extended readings
and raw diagnostics still need a device test. PlatformIO and an Arduino
toolchain were not available in the development environment, so this revision
has not been compiled for the ESP32 here. Hardware-independent tests:

```sh
g++ -std=c++11 -Wall -Wextra -Werror tests/protocol_test.cpp -o protocol_test
./protocol_test
g++ -std=c++11 -Wall -Wextra -Werror tests/telemetry_test.cpp -o telemetry_test
./telemetry_test
# Optional: requires OpenSSL development headers.
g++ -std=c++11 -Wall -Wextra -Werror tests/crypto_test.cpp -lcrypto -o crypto_test
./crypto_test
```

This is a community-documented protocol, not an official ESP32 SDK. Firmware
updates may change the register map. The protocol uses publicly documented
shared cryptographic constants, not personal credentials or a replacement for
individual authentication. ESP32-S2 and other chips without BLE are unsupported.

## References

- [Elite 300 BLE and register documentation](https://github.com/iamburny/bluetti-hmi-screen/blob/HEAD/docs/BLUETTI.md)
- [Community V2 register map](https://github.com/nhurman/bluetti_mqtt/blob/HEAD/bluetti_mqtt/core/devices/v2_device.py)
- [Community BLE encryption protocol](https://github.com/Patrick762/bluetti-bt-lib)
- [AES framing notes](https://github.com/j4m3z0r/bluetti-monitor/blob/master/PROTOCOL.md)
- [Official Home Assistant integration](https://github.com/bluetti-official/bluetti-home-assistant)
- [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino)
- [pioarduino ESP32 platform](https://github.com/pioarduino/platform-espressif32)
- [ESP32-H2 DevKitM-1 hardware guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32h2/esp32-h2-devkitm-1/user_guide.html)
