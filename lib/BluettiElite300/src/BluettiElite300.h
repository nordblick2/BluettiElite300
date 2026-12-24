#pragma once
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <vector>
#include <string>

// Read-only, local BLE client for EL300. Call all public methods from one task.
class BluettiElite300 {
public:
    struct Telemetry {
        uint16_t soc = 0;
        uint16_t dcInputW = 0;  // solar OR another DC source
        uint16_t acInputW = 0;
        uint16_t dcOutputW = 0;
        uint16_t acOutputW = 0;
        bool acOn = false;
        bool dcOn = false;
        uint32_t updatedMs = 0;
        bool valid = false;
        int32_t netPowerW() const {
            return int32_t(dcInputW) + acInputW - dcOutputW - acOutputW;
        }
    };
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
    // Diagnostic output: handshake headers/status and public peer captures; never session/private keys.
    void setDebug(bool enabled = true) { debug_ = enabled; }
    bool connected() const;
    bool fresh(uint32_t maxAgeMs = 15000) const;
    Telemetry data() const { return data_; }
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
    bool firstPoll_ = true, retrying_ = false;
    uint32_t interval_ = 3000, lastPoll_ = 0, lastFailure_ = 0;
    Telemetry data_;
    Error error_ = Error::NotStarted;
    uint8_t exception_ = 0;
    void trace(const char* fmt, ...) const;
    void tracePrefix(const char* label, const uint8_t* data, size_t length) const;
    void tracePublicCapture(const Bytes& wire) const;
    bool rejectKex(const char* why);
    bool establish();
    bool handshake();
    bool handleKex(const Bytes& p, bool encrypted);
    bool send(const Bytes& frame);
    bool nextFrame(Bytes& frame, uint32_t timeoutMs);
    bool fail(Error e);
    void drop();
    bool poll();
    Bytes wrap(const Bytes& p, bool secure);
    Bytes unwrap(const Bytes& frame, bool secure);
    bool makeKeyReply(const uint8_t* peer128);
};
