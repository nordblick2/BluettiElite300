# Bluetti Elite 300 — ESP32 BLE telemetry (VS Code / PlatformIO)

A small, local Arduino C++ project. The reusable `Bluetti Elite 300` class
discovers the power station, establishes an encrypted BLE session and reads
telemetry using Modbus FC3. The test application prints each new snapshot
using `printf()`. No cloud, Wi-Fi or MQTT is required. Monitoring remains
read-only by default; typed AC/DC output and charging-mode control is opt-in.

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

## Use as a library in another PlatformIO project

Add this repository to the existing ESP32 Arduino environment in your
project's `platformio.ini`:

```ini
lib_deps =
    https://github.com/nordblick2/BluettiElite300.git#main
```

Include the library from your own application:

```cpp
#include <BluettiElite300.h>

BluettiElite300 bluetti;
```

The root `library.json` tells PlatformIO to compile only
`lib/BluettiElite300/src` and automatically install NimBLE-Arduino 2.5.1.
The repository's serial test application (`src/main.cpp`) is not part of
the library build, so it does not conflict with your own `setup()` or
`loop()`. Keep a compatible ESP32 Arduino platform in the consuming
project (see the H2 environment above for the ESP32-H2 Super Mini).

If PlatformIO already cached an older checkout, remove just its existing
BluettiElite300 package from the relevant environment's
`.pio/libdeps/<environment>/` directory and build again. Git must have
access to the repository if authentication is required.

For a local Arduino library installation, use the inner
`lib/BluettiElite300` directory, which already contains
`library.properties` and the Arduino-standard `src` layout.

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
AC output frequency: 50.0 Hz
Battery voltage: 9.95 V
Battery current (magnitude): 13.0 A
Estimated battery power: -129.4 W
Pack voltage: 9.95 V
Pack current (magnitude): 13.0 A
Pack flow: discharging
Pack SOC: 86 %
Pack SOH (provisional): 100 %
Cell groups: 3.317 / 3.317 / 3.316 V
Pack temperature (provisional): 21 C
Temperature sensor 1 (provisional): 21 C
Temperature sensor 2 (provisional): 20 C
Pack temperature candidate (raw): 61
Cell temperature candidates (raw): 61 / 60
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
    // Optional: opt in to additional DC input/output and fault raw-register polling.
    bluetti.setRawDiagnostics(true);
    bluetti.begin("", 3000);
}

void loop() {
    if (bluetti.update()) {
        auto d = bluetti.data();
        printf("SOC: %u %%\n", unsigned(d.soc));
        if (d.hasReading(d.acOutputVoltageV)) {
            printf("AC output: %.1f V\n", d.acOutputVoltageV);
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
- Electrical readings are exposed directly in V, A, W and Hz as `float`;
  energy counters are `double` in kWh. No manual scaling is needed.
  Unavailable floating-point readings are NaN; optional integer words use
  `Telemetry::NoReading` (0xFFFF). Use `hasReading()` before using optional
  readings; zero is a valid value. The flow enum has an explicit `Unknown` state.
- Extended energy values are provisional; only use them when `energyValid`
  is true. Diagnostic blocks have independent `valid` flags.
- `readRegisters(address, count, buffer)` reads up to 60 contiguous holding
  registers over an established encrypted session.
- `end()` releases the link so the mobile app can connect.

Call all methods from a single Arduino task. Scanning, connecting, handshaking
and polling are blocking. The poll interval starts after a completed poll.

### Optional BLE control (experimental on EL300)

The default is read-only. Explicitly enable controls and wait for a usable
session (successful `update()` or `pollNow()`) before calling a setter.
Run these commands only in the application task, outside measurement and
lifecycle callbacks. Select the intended device by MAC if more than one
is available.

```cpp
// Explicit opt-in; no write is sent by this call.
bluetti.setControlEnabled(true);

// Run only in response to an explicit application/user action,
// after the first successful telemetry poll.
bool ok = bluetti.setAcOutput(true);
// Other available commands:
// bluetti.setDcOutput(false);
// bluetti.setChargeMode(BluettiElite300::ChargeMode::Silent);

if (!ok) {
    printf("Control failed: %s\n", bluetti.errorText());
}
```

| Setter | Modbus register | Allowed values |
|---|---:|---|
| `setAcOutput(bool)` | 2011 | 0 = off, 1 = on |
| `setDcOutput(bool)` | 2012 | 0 = off, 1 = on |
| `setChargeMode(ChargeMode)` | 2020 | 0 = Standard, 1 = Silent, 2 = Turbo |

Each setter sends at most one encrypted FC06 write, validates the CRC and
exact register/value echo (or a Modbus exception), waits 500 ms for the
device to commit the change, then performs up to four readbacks. Success
means a readback matched the requested value, not just an echo. There is
no generic public write method and no automatic write replay on reconnect.
A false return can mean a command was applied but could not be verified;
check the device/next published snapshot before deciding whether to retry.
A failed command does not mean the requested state is safely unchanged.

The old snapshot becomes invalid once a write is attempted; the next
`update()` polls immediately and publishes a complete new snapshot.
The usual `onChangeAcOutputEnabled()`, `onChangeDcOutputEnabled()` and
`onChangeChargeMode()` callbacks report confirmed telemetry changes during
that poll, not during the command. `chargeMode` is read from optional
register 2020; unknown values are unavailable. `Custom` (4) is treated as
a provisional read-only value, and cannot be selected by the setter.
Silent mode affects AC charging of the power station, not the fan directly.

`setControlEnabled(false)` disables further writes. The local opt-in persists
across `begin()`/`end()`; it does not change device permissions. Guest-mode
write permission and the commit timing must be checked on the actual unit.
Never switch outputs serving critical equipment during a test.

**Interactive test:** set `ENABLE_CONTROL = true` in `src/main.cpp`,
upload, wait for the first telemetry snapshot, then send a single character
in the serial monitor. By default this console is disabled and no control
commands are sent.

| Key | Action |
|---|---|
| `A` / `a` | AC on / off |
| `D` / `d` | DC on / off |
| `0` / `1` / `2` | Standard / Silent / Turbo charging |

The monitor prints `[CONTROL] ... confirmed` or the error and any Modbus
exception code. Use disconnected or non-critical loads for initial tests.

### Measurement change callbacks

Register a callback with `onChange(MeasurementType, callback)` or use the
corresponding convenience method, for example `onChangeAcOutput(callback)`.
A callback has signature `void(BluettiElite300&)` and receives a reference to the reader
instance, so it can access the entire current snapshot through `data()`.
Function pointers, lambdas (including captured state) and compatible
`std::function` objects are supported.

```cpp
void onAcOutputChanged(BluettiElite300& device) {
    const auto d = device.data();
    printf("AC output: %.0f W (SOC %u %%)\n",
           double(d.acOutputW), unsigned(d.soc));
}

// Register before or after begin().
bluetti.onChangeAcOutput(onAcOutputChanged);

// Equivalent generic form (replaces the AC-output registration above).
bluetti.onChange(MeasurementType::AcOutput, onAcOutputChanged);

bluetti.onChange(BluettiElite300::MeasurementType::Soc,
    [](BluettiElite300& device) {
        printf("SOC changed: %u %%\n", unsigned(device.data().soc));
    });

// Remove one registration, or all registrations.
bluetti.removeOnChange(MeasurementType::AcOutput);
bluetti.clearChangeCallbacks();
```

The example in
[`lib/BluettiElite300/examples/Monitoring/Monitoring.ino`](lib/BluettiElite300/examples/Monitoring/Monitoring.ino)
shows a complete sketch. Continue calling `update()` or `pollNow()`; callbacks
do not initiate additional BLE traffic and do not require another task.

**Notification semantics**

- Each measurement has one callback slot. A generic registration and its
  convenience method use the same slot; registering again replaces it
  and resets its baseline. Passing `nullptr` removes it.
- The first available value after registration or reconnect notifies once,
  including zero and false. Later notifications occur only for a changed
  value or a change between available and unavailable in a successful
  snapshot. The first unavailable value is ignored. No calls are made for
  failed polls or changes in timestamp alone.
- Notifications compare the available engineering-unit values without a deadband.
  `CellGroups` compares all three voltages at the original 1 mV resolution; `RemainingTime`
  includes charging/discharging direction as well as minutes.
- All callbacks run synchronously, in measurement-enum order, on the
  calling task, after the complete successful snapshot is published and
  the poll status is updated. Use `data()`, `fresh()` and other read-only
  accessors. Keep callbacks short; avoid blocking or destroying the reader.
  Recursive polling, BLE register access and begin/end calls during
  callback dispatch are ignored/rejected.
- A callback may unregister or replace itself. Changes to other
  registrations take effect immediately; a later slot may notify during
  the same poll. Registration survives `end()`/`begin()` and reconnects
  unless explicitly removed; the measurement baselines are reset.
- Raw diagnostic blocks that are sampled in rotation do not have change
  callbacks. The decoded and individually named raw temperature fields do.
  Temperature callbacks report changes to the signed Celsius estimate
  (including availability); the original raw callback types remain available.

| Group | `MeasurementType` (suffix of `onChange...`) | `data()` field / accessor | C++ value type | Unit |
|---|---|---|---|---|
| Core | `Soc` | `soc` | `uint16_t` | % |
|  | `AcInput` | `acInputW` | `float` | W |
|  | `DcInput` | `dcInputW` | `float` | W |
|  | `AcOutput` | `acOutputW` | `float` | W |
|  | `DcOutput` | `dcOutputW` | `float` | W |
|  | `AcOutputEnabled` | `acOn` | `bool` | — |
|  | `DcOutputEnabled` | `dcOn` | `bool` | — |
|  | `PowerBalance` | `netPowerW()` | `float` | W (signed) |
| State and time | `PowerFlow` | `flow` | `Telemetry::Flow` | — |
|  | `TimeToFull` | `timeToFullMin` | `uint16_t` | min |
|  | `TimeToEmpty` | `timeToEmptyMin` | `uint16_t` | min |
|  | `RemainingTime` | `remainingMinutes()` | `uint16_t` | min |
|  | `GridConnected` | `gridConnected()` | `bool` | — |
|  | `ChargeMode` | `chargeMode` | `Telemetry::ChargeMode` | — |
| AC measurements | `AcInputVoltage` | `acInputVoltageV` | `float` | V |
|  | `AcInputCurrent` | `acInputCurrentA` | `float` | A |
|  | `AcOutputVoltage` | `acOutputVoltageV` | `float` | V |
|  | `AcOutputCurrent` | `acOutputCurrentA` | `float` | A |
|  | `AcOutputFrequency` | `acOutputFrequencyHz` | `float` | Hz |
| Battery and pack | `BatteryVoltage` | `batteryVoltageV` | `float` | V |
|  | `BatteryCurrent` | `batteryCurrentA` | `float` | A (magnitude) |
|  | `BatteryPower` | `batteryPowerW()` | `float` | W (signed estimate) |
|  | `PackVoltage` | `packVoltageV` | `float` | V |
|  | `PackCurrent` | `packCurrentA` | `float` | A (magnitude) |
|  | `PackFlow` | `packFlow` | `Telemetry::Flow` | — |
|  | `PackSoc` | `packSoc` | `uint16_t` | % |
|  | `PackSoh` | `packSoh` | `uint16_t` | % (provisional) |
| Cell groups and temperature | `CellGroups` | `cellGroupVoltagesV` | `float[3]` | V |
|  | `PackTemperature` | `packTemperatureC` | `int16_t` | °C (provisional) |
|  | `SensorTemperatures` | `sensorTemperatureC` | `int16_t[2]` | °C (provisional) |
|  | `PackTemperatureRaw` | `packTemperatureRaw` | `uint16_t` | raw word |
|  | `CellTemperatureRaw` | `cellTemperatureBytesRaw` | `uint16_t` | two packed raw bytes |
| Energy (provisional map) | `DcOutputEnergy` | `dcOutputEnergyKWh` | `double` | kWh |
|  | `AcOutputEnergy` | `acOutputEnergyKWh` | `double` | kWh |
|  | `DcChargeEnergy` | `dcChargeEnergyKWh` | `double` | kWh |
|  | `AcChargeEnergy` | `acChargeEnergyKWh` | `double` | kWh |

Types and units refer to the public snapshot values, not the callback
signature. `batteryPowerW()` returns signed watts or NaN. A dash means no
physical unit. Floating-point electrical readings are automatically scaled
from their integer registers; energy uses double precision to preserve the
full 32-bit counter's 0.1 kWh resolution.

**Migration from the integer-scaled API (v0.2.0):** field names now use
engineering-unit suffixes (`V`, `A`, `W`, `Hz`, `KWh`). For example,
replace the old AC input voltage field and division by ten with
`d.acInputVoltageV`. Use `d.batteryPowerW()` instead of the former
milliwatt output-parameter helper, and `d.cellGroupVoltagesV[i]` instead of
the millivolt array. Remove manual scaling from existing code and check
optional readings using `hasReading()` (not a comparison with `NoReading`
for floating-point values). MeasurementType names and callback signatures
are unchanged. Power fields and `netPowerW()` now return float; use
`printf("%.0f W", double(d.acOutputW))` rather than an integer format.

`AcOutput` refers to power in watts; `AcOutputEnabled` refers to the
on/off state. Current callbacks monitor the magnitude; subscribe to
the appropriate flow event for direction changes.

### Connection lifecycle callbacks

Lifecycle callbacks use the same reference signature as measurement callbacks:

```cpp
bluetti.onConnect([](BluettiElite300& device) {
    printf("Session ready: SOC %u %%\n", unsigned(device.data().soc));
});

bluetti.onDisconnect([](BluettiElite300& device) {
    printf("Session closed: %s\n", device.errorText());
});
```

- `onConnect()` fires once per usable session, after BLE discovery,
  encrypted handshake, model validation and the first complete telemetry
  snapshot. It runs **before** the initial measurement-change callbacks.
  It also fires after a successful reconnect.
- `onDisconnect()` fires once when a previously usable session is
  invalidated, including an explicit `end()` or restart through `begin()`.
  The snapshot is invalid and `connected()` / `fresh()` are false inside
  the callback. Inspect `lastError()` or `errorText()` for the cause;
  explicit shutdown uses `Error::NotStarted`.
- Disconnect detection is synchronous when the application calls
  `update()`, `pollNow()`, or a register read detects a transport failure;
  it is not an asynchronous BLE or device power-off notification.
  Failed attempts before a first valid snapshot do not emit either event.
- Register one callback per event before `begin()` or at any later time.
  Registration after a session is established does not replay the event.
  Passing `nullptr` removes the callback; `clearLifecycleCallbacks()`
  removes both. Registrations survive restart/reconnect.
  Destruction does not invoke application lifecycle callbacks.
- The same reentrancy restrictions as measurement callbacks apply.
  These events describe the reader's usable connection, not actual power-up
  or power-off of the Elite 300.

### Required and optional reads

The original three required telemetry reads are unchanged. Extra blocks are
independent: a CRC-checked Modbus exception disables only that optional block
until the next `begin()`. A timeout, malformed reply or disconnect still
invalidates the session and triggers the existing reconnect path (4-second
backoff); a failing optional block is not probed again until `begin()`.
An unavailable optional field does not substitute zero or old data for a new
reading. Other optional and core reads remain enabled.

| Register(s) | Field | Public C++ value type | Register scale / evidence |
|---|---|---|---|
| 102 | State of charge | `uint16_t` | % |
| 140, 142, 144, 146 | DC out, AC out, DC/PV in, AC in | `float` each | W |
| 2011, 2012 | AC/DC output enable | `bool` each | Boolean; opt-in FC06 control |
| 2020 | AC charging mode | `Telemetry::ChargeMode` | 0 Standard, 1 Silent, 2 Turbo; 4 Custom (read only, unverified) |
| 110–115 | Model identity | `uint16_t[6]` (raw; not a telemetry field) | EL300, checked at connection |
| 103 | Power-flow direction | `Telemetry::Flow` | 0 idle, 1 charging, 2 discharging; EL300 community tests |
| 104, 105 | Time to full / empty | `uint16_t` each | Minutes; direction-specific assignments from the V2 map, verify both on your unit |
| 161 | AC status | `uint16_t` (bitmask) | Bit 0 AC output active; bit 1 grid input present; EL300 community tests |
| 1314, 1315 | AC input voltage, current | `float` each | 0.1 V, 0.1 A |
| 1431, 1432 | AC output voltage, current | `float` each | 0.1 V, 0.1 A |
| 1500 | AC output frequency | `float` | 0.1 Hz; verified at 49.9 Hz on EL300 |
| 100, 101 | Battery voltage and current magnitude | `float` each | 0.01 V, 0.1 A; correlated with EL300 load and grid-charging captures |
| 6003, 6005 | Pack voltage and SOC | `float`, `uint16_t` | 0.01 V, %; correlated with system readings |
| 6004 | Pack current magnitude | `float` | 0.1 A; matched home register 101 in load and charging tests, with minor sequential-read drift |
| 6009 | Pack flow | `Telemetry::Flow` | 0 idle, 1 charging, 2 discharging; matched home register 103 |
| 6006 | Pack SOH | `uint16_t` | Probable %, not independently verified |
| 6302–6304 | Three cell-group voltages | `float[3]` | mV; sum agrees with pack voltage under load and charge |
| 6007, 6305 | Pack temperature and two sensor bytes | `int16_t`, `int16_t[2]` (decoded); `uint16_t` each (raw) | Provisional Celsius: raw minus 40; raw values retained |
| 150–157 | Lifetime energy counters | `double` each | Low word first, 0.1 kWh; provisional V2 map |

Power and AC voltage/current assignments agree with the community
reference and the owner's grid-charge/AC-load captures. The 104/105 time
registers mirrored each other in both observed directions; the flow enum
selects the label. Sequential Modbus reads are not atomic, so readings can
briefly disagree when connecting or disconnecting mains.

### Battery and cell-group readings

The owner's EL300 reported 9.95 V / 8.0 A in the home summary under a
roughly 47 W AC load and 10.04 V / 74.5 A while charging at 882 W
AC input, with about 60 W of AC output. Register 101 is a positive
current magnitude in both captures. Register 103 supplies direction.
The `batteryPowerW()` helper estimates signed battery power in watts from
these readings (positive charging, negative discharging), returning NaN
for idle or unknown direction. It is not a directly reported power register.

Three cell-group voltages are read from 6302–6304 only when 6300 reports
three groups and all three words are plausible millivolt values. They
totaled 9.951 V under load (3317 mV each), and 10.037 V while charging
(3346 / 3345 / 3346 mV). This is group-level telemetry, not individual
physical parallel cell telemetry. Pack SOC matched the 95% display.
Pack SOH is still provisional; a reading of 100 alone does not establish
the field's meaning independently.

The second hardware test confirmed that 6004 reports positive current
magnitude in both directions, and 6009 tracks the flow enum. At 96% SOC
while charging, the pack measured 10.14–10.16 V and 73.2–73.7 A in the
home summary, with an estimated 744–748 W battery power. Pack current
matched within 0.2 A, consistent with sequential reads. The three groups
were 3380–3387 mV, with cell-group spread at most 2 mV. Both decoded
pack and home current remain separate fields; no signed current is assumed.

The home, pack and sub-pack blocks are now requested on every poll,
with the same optional-block error handling. Raw home/pack/sub-pack
words are available in the snapshot even if raw diagnostics are disabled.

### Provisional temperature decoding

The community V2 protocol uses Celsius plus 40 for temperatures on related
Bluetti models (see the [BLE register discussion](https://github.com/Ellmondo/bluetti-bt-connect-lib/issues/2)
and [EP2000 comparison](https://github.com/bluetti-community/bluetti-registers/issues/42)).
On this EL300, after several hours since charging, a room thermometer read
20.7 °C; 6007 was 63 and 6305 was 0x3F3E (63/62). This yields an estimated
23 °C pack value and 23/22 °C for the two sensors, consistent with the
room temperature and residual heat. Raw Fahrenheit would imply about
17.2/16.7 °C, below the room temperature.

The snapshot exposes signed `packTemperatureC` and `sensorTemperatureC[2]`.
`hasTemperature()` checks the `NoTemperature` sentinel; the raw fields
are preserved. The two sensor outputs require 6301 == 2, and the values
are only estimates pending independent EL300 calibration. The sensors'
physical locations and the exact aggregate statistic of 6007 are unknown.
`onChangePackTemperature()` and `onChangeSensorTemperatures()` provide
monitoring callbacks for the decoded estimates.

### Remaining experimental diagnostics

DC/PV input voltage/current, individual DC output measurements and fault-code
mapping remain unverified.
Registers 152 and 156 are **not** treated as temperature.

The test application enables `RAW_DIAGNOSTICS` by default, printing
the core raw blocks plus one extra block per poll in rotation.
The class itself leaves these extra diagnostic reads disabled unless
`setRawDiagnostics(true)` is called.

| Raw block | Purpose |
|---|---|
| 100–109 | Home battery summary, time/status, and unknown words |
| 6000–6012 | Pack summary, raw temperature and unknown limits/status words |
| 6300–6315 | Cell-group voltages and two temperature sensor bytes |
| 1213–1214 | Candidate DC/PV input voltage/current |
| 1400–1419 | Experimental DC output block; V2 leads 1406 (12 V power) and 1407 (12 V current), unverified on EL300 |
| 3000–3009 | Candidate fault-history area; all zero in the captures so far |

Zero words do not establish that a sensor exists or that no faults are present.
A block that is rejected is skipped; a timeout may trigger one reconnect.
Raw blocks are valid only in the snapshot in which they were sampled.

For DC output investigation, collect at least two dumps of 1400–1419 in
each state: DC disabled, DC enabled without a load, and DC enabled with a
known 12 V load. Keep the AC output and USB loads off where practical.
The extra block rotates once every three successful polls. Record the
load type and any independently measured voltage/current, if available.
Do not treat the combined DC output power as 12 V socket power.

## Open Points

The following decoding and validation tasks remain open. A register response
alone is not proof of its meaning, units or availability on every firmware.

- [x] **Temperature encoding lead (6007, 6305):** related V2 devices use
  raw minus 40 °C. EL300 idle capture 63/62 at 20.7 °C room temperature
  supports the interpretation; provisional decoding is implemented.
- [ ] **EL300 temperature calibration:** compare the reported Celsius values
  against an independent pack temperature reference, if available, and
  establish sensor locations/aggregate type. Hardware-test the new output.
- [x] **Pack current and direction (6004, 6009):** 6004 reports a positive
  magnitude in 0.1 A, matching register 101 during discharge and charge
  within 0.2 A. 6009 matched 103: 0 idle, 1 charging, 2 discharging.
- [ ] **Pack state of health (6006):** independently verify the probable
  percentage field; the observed value of 100 is not conclusive.
- [ ] **DC/PV input voltage/current (1213–1214):** compare against the display
  or a known DC/solar input while charging; idle words alone are insufficient.
- [ ] **12 V DC output telemetry (1400–1419):** compare disabled, unloaded
  and loaded captures. Community V2 register candidates 1406/1407 may
  represent 12 V power/current, but no dedicated voltage field is confirmed
  and EL300 may not expose per-output measurements.
- [ ] **BLE controls (v0.3.0):** hardware-test FC06 AC/DC output and
  charging-mode writes with a non-critical or disconnected load. Verify
  guest-mode permissions, readback settling time and callback behavior.
- [ ] **Low-load power flow:** under 27–34 W DC output with no input,
  registers 103 and 6009 initially both reported idle (0); after the
  34 W load had been observed, both changed to discharging (2). The
  device's threshold or delay is unknown. The library preserves reported
  flow; signed battery power and remaining time stay unavailable while idle.
- [ ] **Lifetime energy counters (150–157):** compare the increments against
  measured charging/output energy; verify all four counter assignments,
  scaling and word order. The AC charging counter rose from 2.4 to
  2.5 kWh after the grid-charge test, supporting but not proving its mapping.
- [ ] **Remaining time (104–105):** both registers mirrored each other in
  the observed charge and discharge captures. Check additional operating
  states to determine whether they ever differ.
- [ ] **Fault/status decoding (109, 3000–3009):** identify the actual error
  and warning mapping from documentation or naturally occurring diagnostic
  reports. All observed fault-history words were zero; this does not prove
  that the device has no faults.
- [ ] **Additional pack/sub-pack words:** identify the remaining unknown
  fields in 6000–6012 and 6300–6315, including possible BMS limits and
  sensor/status metadata. 6011 changed from 628 to 1256 on transition
  to charging (possible BMS current limit); 6010 and 6012 remained
  at 106 and 9420. Their meaning and scaling are unconfirmed.
- [x] **Firmware validation (discharge):** the updated decoded battery and
  cell-group output ran on the ESP32-H2 Super Mini under a 59 W load.
  Reported pack voltage was 10.00 V; the cell groups totaled 10.007 V
  and differed by at most 1 mV in the supplied captures.
- [x] **Firmware validation (charging):** the decoded battery/cell-group
  output ran successfully at 879–881 W AC input, with 61 W AC output
  and 96% SOC. The cell-group sum matched the pack voltage.
- [x] **Engineering-unit API (v0.2.0) hardware validation:** ESP32-H2 Super
  Mini log under 27–34 W DC load confirmed decimal voltage/current,
  pack flow, remaining time and signed battery power. At 34 W DC output
  with discharging reported, 9.96 V × 4.9 A yielded -48.8 W estimated battery
  power. The three cell-group voltages totaled 9.962 V (3.320/3.321/3.321 V).
- [ ] **Firmware validation (unloaded idle):** repeat with no load to confirm
  idle output, current and direction independently of the low-load behavior.

- [x] **Monitoring hardware test:** the project owner confirmed that the
  reference-based callbacks work on the ESP32-H2 Super Mini.
- [ ] **Monitoring edge cases:** hardware-verify notifications after reconnect
  and optional-value availability changes (covered by host tests).
- [x] **Lifecycle callbacks (power cycle):** the project owner confirmed
  onConnect/onDisconnect on the H2 when switching the Elite 300 off and on.
- [x] **Lifecycle callbacks (explicit shutdown/restart):** the project owner
  confirmed a successful end()/begin() cycle on the H2, with the restart
  requested in a callback and executed outside callback dispatch.

No writes are required for monitoring or decoding tests; fault injection and battery disassembly are not required. Individual
parallel-cell voltages are not assumed to be available: three series cell-group
voltages are already decoded.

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

## Troubleshooting

### `Crypto/signature verification failed` with `mbedTLS rc=-16`

If debug logging shows a valid V2 challenge and peer-frame checksum, followed
by `KEX signature split 32/32: mbedTLS rc=-16`, the error is
`MBEDTLS_ERR_MPI_ALLOC_FAILED` (-0x0010). mbedTLS failed to allocate memory
during the elliptic-curve signature verification; this is not evidence of
a wrong key or an invalid signature.

An ESP32-S3 with PSRAM can still run out of internal RAM. Depending on the
SDK allocation configuration, mbedTLS may allocate its working memory from
internal RAM. Check both free memory and the largest contiguous block before
`begin()` and `update()` or `pollNow()`, especially after other libraries
have been initialised:

```cpp
#include <esp_heap_caps.h>
#include <cstdio>

void logMemory() {
    constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    printf("Internal free: %u bytes\n",
           unsigned(heap_caps_get_free_size(caps)));
    printf("Internal largest: %u bytes\n",
           unsigned(heap_caps_get_largest_free_block(caps)));
    printf("PSRAM free: %u bytes\n",
           unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}
```

**Verified integration fix:** on a Waveshare ESP32-S3-Touch-LCD-4.3
(800 × 480 RGB565, 8 MB PSRAM, Arduino-ESP32 3.1.1 with the project's
pinned display-driver patches, LVGL 8.4.0, EEZ and NimBLE-Arduino 2.5.1),
LVGL's heap already used PSRAM, but its two 20-line draw buffers occupied
64,000 bytes of internal RAM. With avoid-tearing mode disabled, moving just
those draw buffers to PSRAM in `lvgl_v8_port.h` resolved the handshake error:

```cpp
#define LVGL_PORT_BUFFER_MALLOC_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define LVGL_PORT_BUFFER_SIZE_HEIGHT (20)
#define LVGL_PORT_BUFFER_NUM         (2)
```

No changes to the crypto verification, Arduino core or display drivers
were required. This is a project-specific example: not every display or
DMA buffer can use PSRAM. Check your driver requirements before moving
buffers, and verify display stability and reconnects after changing the
allocation. If PSRAM is unsuitable for a particular draw buffer, reducing
the buffer size or count may free internal RAM at a performance cost.
Do not bypass signature verification or blindly increase task stack sizes
to address an allocation failure.

Further reading: [ESP-IDF heap memory debugging](https://docs.espressif.com/projects/esp-idf/en/release-v5.1/esp32h2/api-reference/system/heap_debug.html)
and [ESP32-S3 mbedTLS memory allocation configuration](https://docs.espressif.com/projects/esp-idf/en/v5.3/esp32s3/api-reference/kconfig.html#config-mbedtls-mem-alloc-mode).

## API documentation (Doxygen)

All library methods have English Doxygen-compatible documentation, including
parameters, return values, units, availability and callback semantics. This
covers both the public reader API and its internal transport, telemetry,
monitoring and protocol helpers.

Install Doxygen, then generate the HTML reference from the repository root:

```sh
doxygen Doxyfile
```

Open `.pio/doxygen/index.html` in a browser. The generated output is kept
outside version control by the existing `.pio/` ignore rule.

## Project structure

- `library.json`: PlatformIO package manifest for use as a dependency.
- `platformio.ini`: H2, ESP32, S3 and pinned NimBLE dependency.
- `src/main.cpp`: serial test application.
- `lib/BluettiElite300/src/BluettiElite300.{h,cpp}`: BLE/crypto class.
- `lib/BluettiElite300/src/BluettiTelemetry.h`: snapshot and pure register decoding.
- `lib/BluettiElite300/src/BluettiProtocol.h`: CRC, frame and response validation.
- `lib/BluettiElite300/src/BluettiMonitor.h`: measurement events and callback dispatch.
- `lib/BluettiElite300/examples/Monitoring/Monitoring.ino`: monitoring sketch.
- `tests/`: host-side protocol, telemetry, monitoring and AES-CBC tests.

## Tests and limitations

The encrypted handshake, base readings, extended AC/flow readings and raw
battery/cell-group blocks were hardware-validated by the project owner on an
ESP32-H2 Super Mini. The decoded battery and cell-group output was also
hardware-validated under a 59 W AC load (10.00 V, 9.5–9.8 A, cell groups
3335–3336 mV) and during mains charging (10.14–10.16 V, 73.2–73.7 A).
Reference-based monitoring callbacks works
on the ESP32-H2 Super Mini on 2026-12-25. The new pack current/flow output,
the idle case and monitoring edge cases still need detailed device tests.
The host monitoring test covers initial values,
changes, optional availability, baseline reset, replacement/removal,
mutable callback state, recursive dispatch protection and session lifecycle
ordering/deduplication. The project owner also confirmed lifecycle callbacks
on the ESP32-H2 Super Mini when switching the Elite 300 off and on. Explicit
end()/begin() lifecycle behavior was also confirmed by the project owner.
Measurement replay behavior after reconnect remains a separate hardware check.
The host telemetry test replays the owner's load and
grid-charging register captures. PlatformIO and an Arduino
toolchain were not available in the development environment, so this revision
has not been compiled for the ESP32 here. Hardware-independent tests:

```sh
g++ -std=c++11 -Wall -Wextra -Werror tests/protocol_test.cpp -o protocol_test
./protocol_test
g++ -std=c++11 -Wall -Wextra -Werror tests/telemetry_test.cpp -o telemetry_test
./telemetry_test
g++ -std=c++11 -Wall -Wextra -Werror tests/monitor_test.cpp -o monitor_test
./monitor_test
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
