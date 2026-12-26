/** @file BluettiMonitor.h
 * @brief Measurement identifiers, comparison keys and callback dispatch.
 */
#pragma once
#include "BluettiTelemetry.h"
#include <functional>
#include <memory>
#include <utility>
#include <cstring>

/// @brief Measurement identifiers for onChange(); see the convenience methods for units.
enum class BluettiMeasurementType : uint8_t {
    Soc, AcInput, DcInput, AcOutput, DcOutput, AcOutputEnabled, DcOutputEnabled,
    PowerBalance, PowerFlow, TimeToFull, TimeToEmpty, RemainingTime, GridConnected,
    AcInputVoltage, AcInputCurrent, AcOutputVoltage, AcOutputCurrent, AcOutputFrequency,
    BatteryVoltage, BatteryCurrent, BatteryPower, PackVoltage, PackCurrent, PackFlow,
    PackSoc, PackSoh, PackTemperatureRaw, CellGroups, CellTemperatureRaw,
    DcOutputEnergy, AcOutputEnergy, DcChargeEnergy, AcChargeEnergy,
    PackTemperature, SensorTemperatures, ChargeMode,
    Count
};
/**
 * @brief Convenience alias for BluettiMeasurementType.
 */
using MeasurementType = BluettiMeasurementType;

namespace bluetti_detail {
/// @brief Lossless comparison key and its availability flag.
struct MonitoredValue {
    bool known;
    int64_t value;
};
/**
 * @brief Convert an optional word into a comparison key.
 * @param word Unsigned measurement or NoReading.
 * @return Availability flag and exact value.
 */
inline MonitoredValue optionalWord(uint16_t word) {
    return {BluettiElite300Telemetry::hasReading(word), word};
}
/**
 * @brief Compare finite engineering-unit readings without truncating fractions.
 * @param value Float or double value; NaN represents unavailable.
 * @return Availability and exact bit key (positive and negative zero are equivalent).
 */
template<class Real>
inline MonitoredValue optionalReal(Real value) {
    if (!BluettiElite300Telemetry::hasReading(value)) return {false,0};
    if (value==0) return {true,0};
    int64_t key=0;
    static_assert(sizeof(value)<=sizeof(key),"Unsupported floating-point size");
    std::memcpy(&key,&value,sizeof(value));
    return {true,key};
}
/**
 * @brief Build the exact comparison key for a particular telemetry field.
 * @param d Published snapshot.
 * @param type Measurement identifier.
 * @return A known value or an unavailable key; multi-field measurements are packed losslessly.
 */
inline MonitoredValue measurementValue(const BluettiElite300Telemetry& d, MeasurementType type) {
    using M = MeasurementType;
    using Flow = BluettiElite300Telemetry::Flow;
    if (!d.valid) return {false,0};
    switch(type) {
    case M::Soc: return {true,d.soc};
    case M::AcInput: return optionalReal(d.acInputW);
    case M::DcInput: return optionalReal(d.dcInputW);
    case M::AcOutput: return optionalReal(d.acOutputW);
    case M::DcOutput: return optionalReal(d.dcOutputW);
    case M::AcOutputEnabled: return {true,d.acOn};
    case M::DcOutputEnabled: return {true,d.dcOn};
    case M::PowerBalance: return optionalReal(d.netPowerW());
    case M::PowerFlow: return {d.flow!=Flow::Unknown,static_cast<int64_t>(d.flow)};
    case M::TimeToFull: return optionalWord(d.timeToFullMin);
    case M::TimeToEmpty: return optionalWord(d.timeToEmptyMin);
    case M::RemainingTime: {
        const auto minutes=d.remainingMinutes();
        // The same number has a different meaning when charge direction flips.
        return {BluettiElite300Telemetry::hasReading(minutes),
            (static_cast<int64_t>(d.flow)<<16)|minutes};
    }
    case M::GridConnected: return {d.gridStatusKnown(),d.gridConnected()};
    case M::AcInputVoltage: return optionalReal(d.acInputVoltageV);
    case M::AcInputCurrent: return optionalReal(d.acInputCurrentA);
    case M::AcOutputVoltage: return optionalReal(d.acOutputVoltageV);
    case M::AcOutputCurrent: return optionalReal(d.acOutputCurrentA);
    case M::AcOutputFrequency: return optionalReal(d.acOutputFrequencyHz);
    case M::BatteryVoltage: return optionalReal(d.batteryVoltageV);
    case M::BatteryCurrent: return optionalReal(d.batteryCurrentA);
    case M::BatteryPower: return optionalReal(d.batteryPowerW());
    case M::PackVoltage: return optionalReal(d.packVoltageV);
    case M::PackCurrent: return optionalReal(d.packCurrentA);
    case M::PackFlow: return {d.packFlow!=Flow::Unknown,static_cast<int64_t>(d.packFlow)};
    case M::PackSoc: return optionalWord(d.packSoc);
    case M::PackSoh: return optionalWord(d.packSoh);
    case M::PackTemperatureRaw: return optionalWord(d.packTemperatureRaw);
    case M::CellGroups:
        // Recover the three original millivolt ticks from engineering units.
        // Every supported 1 mV register step is distinct in float.
        if (!d.cellGroupsKnown()) return {false,0};
        return {true, (int64_t(std::lround(d.cellGroupVoltagesV[0]*1000.0f))<<32) |
            (int64_t(std::lround(d.cellGroupVoltagesV[1]*1000.0f))<<16) |
            std::lround(d.cellGroupVoltagesV[2]*1000.0f)};
    case M::CellTemperatureRaw: return optionalWord(d.cellTemperatureBytesRaw);
    case M::DcOutputEnergy: return d.energyValid ? optionalReal(d.dcOutputEnergyKWh) : MonitoredValue{false,0};
    case M::AcOutputEnergy: return d.energyValid ? optionalReal(d.acOutputEnergyKWh) : MonitoredValue{false,0};
    case M::DcChargeEnergy: return d.energyValid ? optionalReal(d.dcChargeEnergyKWh) : MonitoredValue{false,0};
    case M::AcChargeEnergy: return d.energyValid ? optionalReal(d.acChargeEnergyKWh) : MonitoredValue{false,0};
    case M::PackTemperature:
        return {BluettiElite300Telemetry::hasTemperature(d.packTemperatureC),d.packTemperatureC};
    case M::SensorTemperatures: {
        const bool a=BluettiElite300Telemetry::hasTemperature(d.sensorTemperatureC[0]);
        const bool b=BluettiElite300Telemetry::hasTemperature(d.sensorTemperatureC[1]);
        // Signed values (including the unavailable sentinel) are packed losslessly.
        return {a || b, (int64_t(uint16_t(d.sensorTemperatureC[0]))<<16) |
            uint16_t(d.sensorTemperatureC[1])};
    }
    case M::ChargeMode: return {d.chargeMode!=BluettiElite300Telemetry::ChargeMode::Unknown,static_cast<int64_t>(d.chargeMode)};
    case M::Count: break;
    }
    return {false,0};
}

/**
 * @brief Hardware-independent, per-measurement and lifecycle callback dispatcher.
 * @tparam Owner Reader type supplied to callbacks by reference.
 * @details Independent baselines are reset on registration and disconnect.
 */
template<class Owner>
class MeasurementMonitor {
public:
    /**
     * @brief Callable receiving the monitored owner by reference.
     */
    using Callback = std::function<void(Owner&)>;

    /**
     * @brief Register or replace one measurement callback and reset its baseline.
     * @param type Measurement identifier.
     * @param cb Callable, or nullptr to remove.
     * @return True for a valid measurement identifier.
     */
    bool onChange(MeasurementType type, Callback cb) {
        const size_t i=static_cast<size_t>(type);
        if(i>=Count) return false;
        Slot& slot=slots_[i];
        slot.callback=cb ? std::make_shared<Callback>(std::move(cb)) : nullptr;
        slot.seen=false;
        slot.known=false;
        slot.value=0;
        return true;
    }
    // Lifecycle callbacks report usable-session transitions, not raw GATT events.
    /**
     * @brief Register or replace the session-start callback.
     * @param cb Callable, or nullptr to remove.
     */
    void onConnect(Callback cb) {
        connect_=cb ? std::make_shared<Callback>(std::move(cb)) : nullptr;
    }
    /**
     * @brief Register or replace the session-loss callback.
     * @param cb Callable, or nullptr to remove.
     */
    void onDisconnect(Callback cb) {
        disconnect_=cb ? std::make_shared<Callback>(std::move(cb)) : nullptr;
    }
    /**
     * @brief Remove both lifecycle callbacks without resetting the session.
     */
    void clearLifecycleCallbacks() { connect_.reset(); disconnect_.reset(); }
    /**
     * @brief Check whether a usable-session start has been recorded.
     * @return True after the first successful notification, until session loss.
     */
    bool sessionActive() const { return sessionActive_; }
    /**
     * @brief Reset baselines and emit one disconnect event for an active session.
     * @param owner Owner reference passed to the callback.
     * @note Ignored during dispatch or when no usable session was active (baselines are still reset if not dispatching).
     */
    void notifyDisconnected(Owner& owner) {
        if(dispatching_) return;
        resetBaselines();
        if(!sessionActive_) return;
        sessionActive_=false;
        Guard guard(dispatching_);
        auto cb=disconnect_;
        if(cb) (*cb)(owner);
    }
    /**
     * @brief Remove all measurement registrations and their baselines.
     */
    void clear() {
        for(auto& slot:slots_) slot=Slot{};
    }
    /**
     * @brief Reset all measurement baselines, retaining callbacks and lifecycle state.
     */
    void resetBaselines() {
        for(auto& slot:slots_) { slot.seen=false; slot.known=false; slot.value=0; }
    }
    /**
     * @brief Check whether a callback is executing.
     * @return True during synchronous measurement or lifecycle dispatch.
     */
    bool dispatching() const { return dispatching_; }
    /**
     * @brief Publish callback events for a valid snapshot, connecting first if necessary.
     * @param owner Owner reference supplied to callbacks.
     * @param sample Current successfully published snapshot.
     * @note Ignores invalid snapshots and recursive dispatch; callbacks run in enum order.
     */
    void notify(Owner& owner,const BluettiElite300Telemetry& sample) {
        if(dispatching_ || !sample.valid) return;
        // Update baselines before calling user code (including self-removal).
        // Guard is also exception-safe on host builds that enable exceptions.
        Guard guard(dispatching_);
        if(!sessionActive_) {
            sessionActive_=true;
            auto cb=connect_;
            if(cb) (*cb)(owner);
        }
        for(size_t i=0;i<Count;++i) {
            Slot& slot=slots_[i];
            if(!slot.callback) continue;
            const auto v=measurementValue(sample,static_cast<MeasurementType>(i));
            if(!slot.seen && !v.known) continue; // Wait for the first available value.
            if(slot.seen && slot.known==v.known && (!v.known || slot.value==v.value)) continue;
            slot.seen=true;
            slot.known=v.known;
            slot.value=v.value;
            // Keep the active callable alive if it replaces/removes itself.
            // Copy the shared handle, not the callable: mutable lambda state
            // persists across notifications and self-removal remains safe.
            auto cb=slot.callback;
            (*cb)(owner);
        }
    }
private:
    struct Guard {
        bool& flag;
        /**
         * @brief Mark the dispatcher as active for the lifetime of the guard.
         * @param f Reference to the dispatch flag.
         */
        explicit Guard(bool& f):flag(f){flag=true;}
        /**
         * @brief Clear the dispatch flag when leaving callback dispatch.
         */
        ~Guard(){flag=false;}
    };
    static constexpr size_t Count=static_cast<size_t>(MeasurementType::Count);
    struct Slot {
        std::shared_ptr<Callback> callback;
        bool seen=false;
        bool known=false;
        int64_t value=0;
    };
    Slot slots_[Count];
    std::shared_ptr<Callback> connect_, disconnect_;
    bool sessionActive_=false;
    bool dispatching_=false;
};
}
