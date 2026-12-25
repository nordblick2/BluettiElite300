#pragma once
#include <Arduino.h>
#include "BluettiTelemetry.h"
#include "BluettiMonitor.h"
#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <vector>
#include <string>

// Read-only, local BLE client for EL300. Call all public methods from one task.
class BluettiElite300 {
public:
    using Telemetry = BluettiElite300Telemetry;
    using MeasurementType = BluettiMeasurementType;
    using ChangeCallback = std::function<void(BluettiElite300&)>;
    enum class Error {
        None, NotStarted, NoDevice, MultipleDevices, Connect, Gatt, Subscribe,
        HandshakeTimeout, HandshakeInvalid, Crypto, WrongModel, Disconnected,
        Write, Timeout, InvalidResponse, ModbusException, InvalidValue, QueueOverflow
    };

    BluettiElite300() = default;
    ~BluettiElite300();
    BluettiElite300(const BluettiElite300&) = delete;
    BluettiElite300& operator=(const BluettiElite300&) = delete;

    // Empty MAC: only auto-select if precisely one EL300 is visible.
    bool begin(const char* mac = nullptr, uint32_t pollMs = 3000);
    // Call often. Returns true ONLY when a complete new snapshot is available.
    // Scan, connection, handshake and GATT transmissions can block.
    bool update();
    // Immediately attempt a poll, ignoring poll interval (but not retry backoff).
    bool pollNow();
    // Read a contiguous block; maximum 60 registers. No FC6/write API.
    bool readRegisters(uint16_t address, uint16_t count, uint16_t* out);
    void end();
    // Diagnostic output: handshake headers/status only; never full payloads or session/private keys.
    void setDebug(bool enabled = true) { debug_ = enabled; }
    // Opt in before begin() to sample unverified V2 register blocks.
    void setRawDiagnostics(bool enabled = true) { rawDiagnostics_ = enabled; }
    bool connected() const;
    bool fresh(uint32_t maxAgeMs = 15000) const;
    Telemetry data() const { return data_; }
    // Register or replace one callback per measurement; nullptr removes it.
    // Called synchronously after a successful poll, with the current snapshot.
    // First available value, exact changes and availability changes notify.
    // Callbacks must not initiate BLE I/O, block, or destroy this instance.
    bool onChange(MeasurementType type, ChangeCallback callback) {
        return monitor_.onChange(type,std::move(callback));
    }
    // Notify once after the first valid snapshot of each session, before onChange.
    // Disconnect notifies after an established session is invalidated, including end().
    // Like onChange, pass nullptr to remove the registration.
    void onConnect(ChangeCallback cb) { monitor_.onConnect(std::move(cb)); }
    void onDisconnect(ChangeCallback cb) { monitor_.onDisconnect(std::move(cb)); }
    void clearLifecycleCallbacks() { monitor_.clearLifecycleCallbacks(); }

    bool removeOnChange(MeasurementType type) { return onChange(type,nullptr); }
    void clearChangeCallbacks() { monitor_.clear(); }

    // Convenience methods use the same registration slots as onChange().
    bool onChangeSoc(ChangeCallback cb) { return onChange(MeasurementType::Soc,std::move(cb)); }
    bool onChangeAcInput(ChangeCallback cb) { return onChange(MeasurementType::AcInput,std::move(cb)); }
    bool onChangeDcInput(ChangeCallback cb) { return onChange(MeasurementType::DcInput,std::move(cb)); }
    bool onChangeAcOutput(ChangeCallback cb) { return onChange(MeasurementType::AcOutput,std::move(cb)); }
    bool onChangeDcOutput(ChangeCallback cb) { return onChange(MeasurementType::DcOutput,std::move(cb)); }
    bool onChangeAcOutputEnabled(ChangeCallback cb) { return onChange(MeasurementType::AcOutputEnabled,std::move(cb)); }
    bool onChangeDcOutputEnabled(ChangeCallback cb) { return onChange(MeasurementType::DcOutputEnabled,std::move(cb)); }
    bool onChangePowerBalance(ChangeCallback cb) { return onChange(MeasurementType::PowerBalance,std::move(cb)); }
    bool onChangePowerFlow(ChangeCallback cb) { return onChange(MeasurementType::PowerFlow,std::move(cb)); }
    bool onChangeTimeToFull(ChangeCallback cb) { return onChange(MeasurementType::TimeToFull,std::move(cb)); }
    bool onChangeTimeToEmpty(ChangeCallback cb) { return onChange(MeasurementType::TimeToEmpty,std::move(cb)); }
    bool onChangeRemainingTime(ChangeCallback cb) { return onChange(MeasurementType::RemainingTime,std::move(cb)); }
    bool onChangeGridConnected(ChangeCallback cb) { return onChange(MeasurementType::GridConnected,std::move(cb)); }
    bool onChangeAcInputVoltage(ChangeCallback cb) { return onChange(MeasurementType::AcInputVoltage,std::move(cb)); }
    bool onChangeAcInputCurrent(ChangeCallback cb) { return onChange(MeasurementType::AcInputCurrent,std::move(cb)); }
    bool onChangeAcOutputVoltage(ChangeCallback cb) { return onChange(MeasurementType::AcOutputVoltage,std::move(cb)); }
    bool onChangeAcOutputCurrent(ChangeCallback cb) { return onChange(MeasurementType::AcOutputCurrent,std::move(cb)); }
    bool onChangeAcOutputFrequency(ChangeCallback cb) { return onChange(MeasurementType::AcOutputFrequency,std::move(cb)); }
    bool onChangeBatteryVoltage(ChangeCallback cb) { return onChange(MeasurementType::BatteryVoltage,std::move(cb)); }
    bool onChangeBatteryCurrent(ChangeCallback cb) { return onChange(MeasurementType::BatteryCurrent,std::move(cb)); }
    bool onChangeBatteryPower(ChangeCallback cb) { return onChange(MeasurementType::BatteryPower,std::move(cb)); }
    bool onChangePackVoltage(ChangeCallback cb) { return onChange(MeasurementType::PackVoltage,std::move(cb)); }
    bool onChangePackCurrent(ChangeCallback cb) { return onChange(MeasurementType::PackCurrent,std::move(cb)); }
    bool onChangePackFlow(ChangeCallback cb) { return onChange(MeasurementType::PackFlow,std::move(cb)); }
    bool onChangePackSoc(ChangeCallback cb) { return onChange(MeasurementType::PackSoc,std::move(cb)); }
    bool onChangePackSoh(ChangeCallback cb) { return onChange(MeasurementType::PackSoh,std::move(cb)); }
    bool onChangePackTemperatureRaw(ChangeCallback cb) { return onChange(MeasurementType::PackTemperatureRaw,std::move(cb)); }
    bool onChangeCellGroups(ChangeCallback cb) { return onChange(MeasurementType::CellGroups,std::move(cb)); }
    bool onChangeCellTemperatureRaw(ChangeCallback cb) { return onChange(MeasurementType::CellTemperatureRaw,std::move(cb)); }
    bool onChangeDcOutputEnergy(ChangeCallback cb) { return onChange(MeasurementType::DcOutputEnergy,std::move(cb)); }
    bool onChangeAcOutputEnergy(ChangeCallback cb) { return onChange(MeasurementType::AcOutputEnergy,std::move(cb)); }
    bool onChangeDcChargeEnergy(ChangeCallback cb) { return onChange(MeasurementType::DcChargeEnergy,std::move(cb)); }
    bool onChangeAcChargeEnergy(ChangeCallback cb) { return onChange(MeasurementType::AcChargeEnergy,std::move(cb)); }

    bool onChangePackTemperature(ChangeCallback cb) { return onChange(MeasurementType::PackTemperature,std::move(cb)); }
    bool onChangeSensorTemperatures(ChangeCallback cb) { return onChange(MeasurementType::SensorTemperatures,std::move(cb)); }

    Error lastError() const { return error_; }
    uint8_t modbusException() const { return exception_; }
    const char* errorText() const;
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
    uint16_t disabledOptional_ = 0;
    uint8_t diagnosticIndex_ = 0;
    bool firstPoll_ = true, retrying_ = false;
    uint32_t interval_ = 3000, lastPoll_ = 0, lastFailure_ = 0;
    Telemetry data_;
    bluetti_detail::MeasurementMonitor<BluettiElite300> monitor_;
    Error error_ = Error::NotStarted;
    uint8_t exception_ = 0;
    void trace(const char* fmt, ...) const;
    void tracePrefix(const char* label, const uint8_t* data, size_t length) const;
    bool rejectKex(const char* why);
    bool establish();
    bool handshake();
    bool handleKex(const Bytes& p);
    bool send(const Bytes& frame);
    bool nextFrame(Bytes& frame, uint32_t timeoutMs);
    bool fail(Error e);
    void drop();
    bool poll();
    bool readRegistersImpl(uint16_t address, uint16_t count, uint16_t* out, bool optional);
    bool readOptional(uint8_t group, uint16_t address, uint16_t count, uint16_t* out);
    Bytes wrap(const Bytes& p, bool secure);
    Bytes unwrap(const Bytes& frame, bool secure);
    bool makeKeyReply(const uint8_t* peer128);
};
