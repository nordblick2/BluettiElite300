/** @file BluettiElite300.h
 * @brief Public reader API and private transport declarations.
 */
#pragma once
#include <Arduino.h>
#include "BluettiTelemetry.h"
#include "BluettiMonitor.h"
#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <vector>
#include <string>

/**
 * @brief Local BLE client for the Bluetti Elite 300.
 * @details Discovers, authenticates and reads Modbus FC3 telemetry without cloud
 * services. AC/DC and charging mode controls require explicit opt-in. Call all public methods from one application task.
 * @warning Callbacks execute synchronously; do not initiate BLE I/O, block or
 * destroy the reader from a callback.
 */
class BluettiElite300 {
public:
    /**
     * @brief Value-type snapshot of the latest telemetry.
     */
    using Telemetry = BluettiElite300Telemetry;
    /// @brief Typed AC charging mode.
    using ChargeMode = Telemetry::ChargeMode;
    /**
     * @brief Identifiers for measurement-change events.
     */
    using MeasurementType = BluettiMeasurementType;
    /**
     * @brief Callable receiving a reference to the reader.
     */
    using ChangeCallback = std::function<void(BluettiElite300&)>;
    /**
     * @brief Operation and transport error categories.
     */
    enum class Error {
        None, NotStarted, NoDevice, MultipleDevices, Connect, Gatt, Subscribe,
        HandshakeTimeout, HandshakeInvalid, Crypto, WrongModel, Disconnected,
        Write, Timeout, InvalidResponse, ModbusException, InvalidValue, QueueOverflow, ControlDisabled, ControlNotConfirmed
    };

    /**
     * @brief Construct an inactive reader.
     * @note Call begin() before polling.
     */
    BluettiElite300() = default;
    /**
     * @brief Release BLE resources without invoking application lifecycle callbacks.
     */
    ~BluettiElite300();
    /**
     * @brief Copy construction is disabled; the reader owns BLE resources.
     */
    BluettiElite300(const BluettiElite300&) = delete;
    /**
     * @brief Copy assignment is disabled; the reader owns BLE resources.
     */
    BluettiElite300& operator=(const BluettiElite300&) = delete;

    // Empty MAC: only auto-select if precisely one EL300 is visible.
    /**
     * @brief Initialise or restart the reader and run crypto self-tests.
     * @param mac BLE address, or nullptr/empty to discover exactly one EL300.
     * @param pollMs Minimum interval between successful polls in milliseconds (at least 1000).
     * @return True on initialisation success; false on failure or during callback dispatch.
     * @note Connection occurs on update() or pollNow(); existing callbacks are retained.
     */
    bool begin(const char* mac = nullptr, uint32_t pollMs = 3000);
    // Call often. Returns true ONLY when a complete new snapshot is available.
    // Scan, connection, handshake and GATT transmissions can block.
    /**
     * @brief Service the reader, reconnect if required and poll when due.
     * @return True only when a new valid snapshot is published; false when not due, backoff applies or polling fails.
     * @note May block during scan, connection, handshake and BLE I/O.
     */
    bool update();
    // Immediately attempt a poll, ignoring poll interval (but not retry backoff).
    /**
     * @brief Attempt an immediate poll, ignoring the normal poll interval.
     * @return True if a complete new snapshot was published; false otherwise.
     * @note Retry backoff and callback reentrancy protection still apply.
     */
    bool pollNow();
    // Read a contiguous block; maximum 60 registers.
    /**
     * @brief Read contiguous Modbus FC3 holding registers over the established secure session.
     * @param address First 16-bit register address.
     * @param count Number of registers (1–60); range must not overflow.
     * @param out Caller-owned buffer of at least count host-order 16-bit words.
     * @return True when the validated response populates out; false otherwise.
     * @note Transport/response failures invalidate the session. Only the typed control functions expose writes.
     */
    bool readRegisters(uint16_t address, uint16_t count, uint16_t* out);
    /**
     * @brief Explicitly allow or disable typed control commands (disabled by default).
     * @param enabled True to allow AC/DC and charge-mode writes.
     * @note This local opt-in is retained across begin/end. It does not grant device permissions.
     */
    void setControlEnabled(bool enabled) { controlEnabled_=enabled; }
    /** @brief Check whether the application has opted into controls.
     * @return True if typed write commands are allowed.
     */
    bool controlEnabled() const { return controlEnabled_; }
    /**
     * @brief Set the AC output enable state (register 2011).
     * @param enabled Desired state.
     * @return True only when the device confirms the requested state by readback.
     * @note Requires an active usable session and local opt-in; call outside callbacks. The next update() publishes a fresh snapshot.
     */
    bool setAcOutput(bool enabled);
    /**
     * @brief Set the DC output enable state (register 2012).
     * @param enabled Desired state.
     * @return True only when the device confirms the requested state by readback.
     * @note Requires an active usable session and local opt-in; call outside callbacks. The next update() publishes a fresh snapshot.
     */
    bool setDcOutput(bool enabled);
    /**
     * @brief Set AC charging mode (register 2020).
     * @param mode Standard, Silent or Turbo; Custom and Unknown are rejected.
     * @return True only when the requested mode is confirmed by readback.
     * @note Requires an active usable session and local opt-in; call outside callbacks. The next update() publishes a fresh snapshot.
     */
    bool setChargeMode(ChargeMode mode);
    /**
     * @brief Stop polling and release the BLE client and receive queue.
     * @note A previously usable session emits onDisconnect(); data becomes invalid. Registrations survive restart. Calls during callbacks are ignored.
     */
    void end();
    // Diagnostic output: handshake headers/status only; never full payloads or session/private keys.
    /**
     * @brief Enable or disable transport diagnostics.
     * @param enabled True to print discovery, framing and handshake status; false to suppress it.
     * @note Secret keys and full handshake payloads are never logged.
     */
    void setDebug(bool enabled = true) { debug_ = enabled; }
    // Opt in before begin() to sample unverified V2 register blocks.
    /**
     * @brief Enable or disable additional experimental register polling.
     * @param enabled True to sample DC input/output and fault blocks in rotation.
     * @note Prefer configuring before begin(); core battery blocks are always read.
     */
    void setRawDiagnostics(bool enabled = true) { rawDiagnostics_ = enabled; }
    /**
     * @brief Check the current encrypted BLE connection.
     * @return True if key exchange is ready and the BLE client is connected.
     * @note Use fresh() to check whether telemetry is also valid.
     */
    bool connected() const;
    /**
     * @brief Check connection, snapshot validity and age.
     * @param maxAgeMs Maximum acceptable age in milliseconds.
     * @return True if the snapshot is valid, connected and no older than maxAgeMs.
     */
    bool fresh(uint32_t maxAgeMs = 15000) const;
    /**
     * @brief Get a copy of the latest published telemetry.
     * @return Snapshot by value; check Telemetry::valid or fresh() before use.
     */
    Telemetry data() const { return data_; }
    // Register or replace one callback per measurement; nullptr removes it.
    // Called synchronously after a successful poll, with the current snapshot.
    // First available value, exact changes and availability changes notify.
    // Callbacks must not initiate BLE I/O, block, or destroy this instance.
    /**
     * @brief Register or replace one measurement-change callback.
     * @param type Measurement identifier.
     * @param callback Callable accepting BluettiElite300&, or nullptr to unregister.
     * @return True if type is valid; false otherwise.
     * @note Initial available value, exact changes and availability changes notify synchronously after a successful poll. Baselines reset on replacement and reconnect.
     */
    bool onChange(MeasurementType type, ChangeCallback callback) {
        return monitor_.onChange(type,std::move(callback));
    }
    // Notify once after the first valid snapshot of each session, before onChange.
    // Disconnect notifies after an established session is invalidated, including end().
    // Like onChange, pass nullptr to remove the registration.
    /**
     * @brief Register a usable-session start callback.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @note Fires once after the first valid snapshot, before measurement callbacks. Registration does not replay an active session.
     */
    void onConnect(ChangeCallback cb) { monitor_.onConnect(std::move(cb)); }
    /**
     * @brief Register a usable-session loss callback.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @note Also fires on explicit end(); data is invalid and lastError() records the cause. Never emitted for failed initial attempts or destruction.
     */
    void onDisconnect(ChangeCallback cb) { monitor_.onDisconnect(std::move(cb)); }
    /**
     * @brief Remove both lifecycle callbacks without changing connection state.
     */
    void clearLifecycleCallbacks() { monitor_.clearLifecycleCallbacks(); }

    /**
     * @brief Remove a measurement callback.
     * @param type Measurement identifier.
     * @return True if type is valid; false otherwise.
     */
    bool removeOnChange(MeasurementType type) { return onChange(type,nullptr); }
    /**
     * @brief Remove all measurement callbacks; lifecycle registrations are retained.
     */
    void clearChangeCallbacks() { monitor_.clear(); }

    // Convenience methods use the same registration slots as onChange().
    /**
     * @brief Monitor system state of charge (%).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeSoc(ChangeCallback cb) { return onChange(MeasurementType::Soc,std::move(cb)); }
    /**
     * @brief Monitor AC input power (W).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcInput(ChangeCallback cb) { return onChange(MeasurementType::AcInput,std::move(cb)); }
    /**
     * @brief Monitor DC/PV input power (W).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeDcInput(ChangeCallback cb) { return onChange(MeasurementType::DcInput,std::move(cb)); }
    /**
     * @brief Monitor AC output power (W).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcOutput(ChangeCallback cb) { return onChange(MeasurementType::AcOutput,std::move(cb)); }
    /**
     * @brief Monitor DC output power (W).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeDcOutput(ChangeCallback cb) { return onChange(MeasurementType::DcOutput,std::move(cb)); }
    /**
     * @brief Monitor AC output enable state.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcOutputEnabled(ChangeCallback cb) { return onChange(MeasurementType::AcOutputEnabled,std::move(cb)); }
    /**
     * @brief Monitor DC output enable state.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeDcOutputEnabled(ChangeCallback cb) { return onChange(MeasurementType::DcOutputEnabled,std::move(cb)); }
    /**
     * @brief Monitor input minus output power (W).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePowerBalance(ChangeCallback cb) { return onChange(MeasurementType::PowerBalance,std::move(cb)); }
    /**
     * @brief Monitor system charging/discharging/idle state.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePowerFlow(ChangeCallback cb) { return onChange(MeasurementType::PowerFlow,std::move(cb)); }
    /**
     * @brief Monitor reported charging time (minutes).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeTimeToFull(ChangeCallback cb) { return onChange(MeasurementType::TimeToFull,std::move(cb)); }
    /**
     * @brief Monitor reported discharging time (minutes).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeTimeToEmpty(ChangeCallback cb) { return onChange(MeasurementType::TimeToEmpty,std::move(cb)); }
    /**
     * @brief Monitor direction-dependent remaining time (minutes).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeRemainingTime(ChangeCallback cb) { return onChange(MeasurementType::RemainingTime,std::move(cb)); }
    /**
     * @brief Monitor grid presence.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeGridConnected(ChangeCallback cb) { return onChange(MeasurementType::GridConnected,std::move(cb)); }
    /**
     * @brief Monitor AC input voltage (V).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcInputVoltage(ChangeCallback cb) { return onChange(MeasurementType::AcInputVoltage,std::move(cb)); }
    /**
     * @brief Monitor AC input current (A).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcInputCurrent(ChangeCallback cb) { return onChange(MeasurementType::AcInputCurrent,std::move(cb)); }
    /**
     * @brief Monitor AC output voltage (V).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcOutputVoltage(ChangeCallback cb) { return onChange(MeasurementType::AcOutputVoltage,std::move(cb)); }
    /**
     * @brief Monitor AC output current (A).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcOutputCurrent(ChangeCallback cb) { return onChange(MeasurementType::AcOutputCurrent,std::move(cb)); }
    /**
     * @brief Monitor AC output frequency (Hz).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcOutputFrequency(ChangeCallback cb) { return onChange(MeasurementType::AcOutputFrequency,std::move(cb)); }
    /**
     * @brief Monitor system battery voltage (V).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeBatteryVoltage(ChangeCallback cb) { return onChange(MeasurementType::BatteryVoltage,std::move(cb)); }
    /**
     * @brief Monitor system battery current magnitude (A).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeBatteryCurrent(ChangeCallback cb) { return onChange(MeasurementType::BatteryCurrent,std::move(cb)); }
    /**
     * @brief Monitor estimated signed battery power (W).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeBatteryPower(ChangeCallback cb) { return onChange(MeasurementType::BatteryPower,std::move(cb)); }
    /**
     * @brief Monitor pack voltage (V).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePackVoltage(ChangeCallback cb) { return onChange(MeasurementType::PackVoltage,std::move(cb)); }
    /**
     * @brief Monitor pack current magnitude (A).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePackCurrent(ChangeCallback cb) { return onChange(MeasurementType::PackCurrent,std::move(cb)); }
    /**
     * @brief Monitor pack charging/discharging/idle state.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePackFlow(ChangeCallback cb) { return onChange(MeasurementType::PackFlow,std::move(cb)); }
    /**
     * @brief Monitor pack state of charge (%).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePackSoc(ChangeCallback cb) { return onChange(MeasurementType::PackSoc,std::move(cb)); }
    /**
     * @brief Monitor provisional pack state of health (%).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePackSoh(ChangeCallback cb) { return onChange(MeasurementType::PackSoh,std::move(cb)); }
    /**
     * @brief Monitor unscaled pack temperature word (register 6007).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePackTemperatureRaw(ChangeCallback cb) { return onChange(MeasurementType::PackTemperatureRaw,std::move(cb)); }
    /**
     * @brief Monitor any of the three cell-group voltages (V).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeCellGroups(ChangeCallback cb) { return onChange(MeasurementType::CellGroups,std::move(cb)); }
    /**
     * @brief Monitor unscaled packed temperature bytes (register 6305).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeCellTemperatureRaw(ChangeCallback cb) { return onChange(MeasurementType::CellTemperatureRaw,std::move(cb)); }
    /**
     * @brief Monitor provisional lifetime DC output energy (kWh).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeDcOutputEnergy(ChangeCallback cb) { return onChange(MeasurementType::DcOutputEnergy,std::move(cb)); }
    /**
     * @brief Monitor provisional lifetime AC output energy (kWh).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcOutputEnergy(ChangeCallback cb) { return onChange(MeasurementType::AcOutputEnergy,std::move(cb)); }
    /**
     * @brief Monitor provisional lifetime DC/PV charging energy (kWh).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeDcChargeEnergy(ChangeCallback cb) { return onChange(MeasurementType::DcChargeEnergy,std::move(cb)); }
    /**
     * @brief Monitor provisional lifetime AC charging energy (kWh).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeAcChargeEnergy(ChangeCallback cb) { return onChange(MeasurementType::AcChargeEnergy,std::move(cb)); }

    /**
     * @brief Monitor provisional pack temperature (signed degrees Celsius).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangePackTemperature(ChangeCallback cb) { return onChange(MeasurementType::PackTemperature,std::move(cb)); }
    /**
     * @brief Monitor either provisional temperature sensor (signed degrees Celsius).
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     * @note Same notification semantics as onChange().
     */
    bool onChangeSensorTemperatures(ChangeCallback cb) { return onChange(MeasurementType::SensorTemperatures,std::move(cb)); }

    /** @brief Monitor the reported AC charging mode.
     * @param cb Callable accepting BluettiElite300&, or nullptr to remove.
     * @return True if registration succeeds.
     */
    bool onChangeChargeMode(ChangeCallback cb) { return onChange(MeasurementType::ChargeMode,std::move(cb)); }

    /**
     * @brief Get the last operation or transport error.
     * @return Current error category; None indicates success.
     */
    Error lastError() const { return error_; }
    /**
     * @brief Get the last recorded Modbus exception.
     * @return Modbus exception code, or zero if none is recorded.
     */
    uint8_t modbusException() const { return exception_; }
    /**
     * @brief Get a static English description of lastError().
     * @return Pointer to a nul-terminated static string.
     */
    const char* errorText() const;
    /**
     * @brief Get the selected peer's BLE address.
     * @return Address string, or empty before selection/after end().
     */
    std::string peerAddress() const { return peer_; }

private:
    using Bytes = std::vector<uint8_t>;
    struct Notification { uint16_t length; uint8_t bytes[512]; };
    QueueHandle_t queue_ = nullptr;
    NimBLEClient* client_ = nullptr;
    NimBLERemoteCharacteristic* writer_ = nullptr;
    std::string mac_, peer_;
    Bytes rx_, cachedReply_, cachedPeer_;
    uint8_t iv_[16]{}, handshakeKey_[16]{}, sessionKey_[32]{}, nonce_[4]{};
    bool started_ = false, challenged_ = false, ready_ = false;
    bool debug_ = false;
    bool rawDiagnostics_ = false;
    bool controlEnabled_ = false;
    uint16_t disabledOptional_ = 0;
    uint8_t diagnosticIndex_ = 0;
    bool firstPoll_ = true, retrying_ = false;
    uint32_t interval_ = 3000, lastPoll_ = 0, lastFailure_ = 0;
    Telemetry data_;
    bluetti_detail::MeasurementMonitor<BluettiElite300> monitor_;
    Error error_ = Error::NotStarted;
    uint8_t exception_ = 0;
    /**
     * @brief Print a formatted diagnostic when debug is enabled.
     * @param fmt Printf-style format string followed by its arguments.
     */
    void trace(const char* fmt, ...) const;
    /**
     * @brief Log frame size and at most four wire bytes.
     * @param label Diagnostic label.
     * @param data Wire frame bytes.
     * @param length Frame size in bytes.
     */
    void tracePrefix(const char* label, const uint8_t* data, size_t length) const;
    /**
     * @brief Log and reject an invalid key-exchange frame.
     * @param why Human-readable reason.
     * @return Always false; session is invalidated.
     */
    bool rejectKex(const char* why);
    /**
     * @brief Discover the peer, open GATT, authenticate and validate its model.
     * @return True when the secure EL300 connection succeeds.
     */
    bool establish();
    /**
     * @brief Run the V2 challenge and signed key exchange until ready or timeout.
     * @return True if the secure key was established.
     */
    bool handshake();
    /**
     * @brief Validate and process a decoded key-exchange message.
     * @param p Plaintext KEX frame including checksum.
     * @return True on successful processing.
     */
    bool handleKex(const Bytes& p);
    /**
     * @brief Transmit a complete wire frame over GATT.
     * @param frame Wire-encoded bytes.
     * @return True if all chunks were written.
     */
    bool send(const Bytes& frame);
    /**
     * @brief Reassemble the next complete frame from queued notifications.
     * @param frame Output wire frame.
     * @param timeoutMs Maximum wait in milliseconds.
     * @return True once a complete frame is available.
     */
    bool nextFrame(Bytes& frame, uint32_t timeoutMs);
    /**
     * @brief Record an error, invalidate the session and start retry backoff.
     * @param e Failure category.
     * @return Always false.
     */
    bool fail(Error e);
    /**
     * @brief Release the BLE client, clear secrets and invalidate telemetry.
     * @note A previously usable session emits its disconnect event.
     */
    void drop();
    /**
     * @brief Read and validate core and optional blocks, then publish the new snapshot.
     * @return True if the required readings were validated.
     */
    bool poll();
    /**
     * @brief Transmit one allowlisted FC06 command, validate echo and read back.
     * @param address Control register address.
     * @param value Requested register value.
     * @return True if a readback confirms the requested register value.
     * @note Never retransmits the write; schedules a fresh snapshot after an attempted write.
     */
    bool writeControl(uint16_t address, uint16_t value);
    /**
     * @brief Execute a validated Modbus read, optionally tolerating CRC-checked exceptions.
     * @param address First register address.
     * @param count Number of registers.
     * @param out Destination buffer for count words.
     * @param optional True to keep the session on a valid Modbus exception.
     * @return True if out was populated.
     */
    bool readRegistersImpl(uint16_t address, uint16_t count, uint16_t* out, bool optional);
    /**
     * @brief Read an independent optional block and suppress repeated failures.
     * @param group Bit index identifying the block.
     * @param address First register address.
     * @param count Number of registers.
     * @param out Destination buffer for count words.
     * @return True on successful read; false if unavailable or disabled.
     */
    bool readOptional(uint8_t group, uint16_t address, uint16_t count, uint16_t* out);
    /**
     * @brief Encrypt and frame a plaintext payload using the selected phase.
     * @param p Plaintext payload.
     * @param secure True for AES-256 session, false for KEX.
     * @return Encoded frame, or an empty vector on failure.
     */
    Bytes wrap(const Bytes& p, bool secure);
    /**
     * @brief Validate framing and decrypt a received payload.
     * @param frame Encrypted wire frame.
     * @param secure True for the established session, false for KEX.
     * @return Plaintext bytes, or an empty vector on failure.
     */
    Bytes unwrap(const Bytes& frame, bool secure);
    /**
     * @brief Verify the peer public key signature and create the ECDH key reply.
     * @param peer128 Pointer to the 128-byte public key/signature payload.
     * @return True if verification and transmission succeed.
     */
    bool makeKeyReply(const uint8_t* peer128);
};
