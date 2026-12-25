#pragma once
#include "BluettiTelemetry.h"
#include <functional>
#include <memory>
#include <utility>

// Use BluettiElite300::MeasurementType (or the global MeasurementType alias).
enum class BluettiMeasurementType : uint8_t {
    Soc, AcInput, DcInput, AcOutput, DcOutput, AcOutputEnabled, DcOutputEnabled,
    PowerBalance, PowerFlow, TimeToFull, TimeToEmpty, RemainingTime, GridConnected,
    AcInputVoltage, AcInputCurrent, AcOutputVoltage, AcOutputCurrent, AcOutputFrequency,
    BatteryVoltage, BatteryCurrent, BatteryPower, PackVoltage, PackCurrent, PackFlow,
    PackSoc, PackSoh, PackTemperatureRaw, CellGroups, CellTemperatureRaw,
    DcOutputEnergy, AcOutputEnergy, DcChargeEnergy, AcChargeEnergy,
    PackTemperature, SensorTemperatures,
    Count
};
using MeasurementType = BluettiMeasurementType;

namespace bluetti_detail {
struct MonitoredValue {
    bool known;
    int64_t value;
};
inline MonitoredValue optionalWord(uint16_t word) {
    return {BluettiElite300Telemetry::hasReading(word), word};
}
inline MonitoredValue measurementValue(const BluettiElite300Telemetry& d, MeasurementType type) {
    using M = MeasurementType;
    using Flow = BluettiElite300Telemetry::Flow;
    if (!d.valid) return {false,0};
    switch(type) {
    case M::Soc: return {true,d.soc};
    case M::AcInput: return {true,d.acInputW};
    case M::DcInput: return {true,d.dcInputW};
    case M::AcOutput: return {true,d.acOutputW};
    case M::DcOutput: return {true,d.dcOutputW};
    case M::AcOutputEnabled: return {true,d.acOn};
    case M::DcOutputEnabled: return {true,d.dcOn};
    case M::PowerBalance: return {true,d.netPowerW()};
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
    case M::AcInputVoltage: return optionalWord(d.acInputDecivolts);
    case M::AcInputCurrent: return optionalWord(d.acInputDeciamps);
    case M::AcOutputVoltage: return optionalWord(d.acOutputDecivolts);
    case M::AcOutputCurrent: return optionalWord(d.acOutputDeciamps);
    case M::AcOutputFrequency: return optionalWord(d.acOutputDecihertz);
    case M::BatteryVoltage: return optionalWord(d.batteryVoltageCentivolts);
    case M::BatteryCurrent: return optionalWord(d.batteryCurrentDeciamps);
    case M::BatteryPower: {
        int32_t mw=0;
        const bool known=d.batteryPowerMilliW(mw);
        return {known,mw};
    }
    case M::PackVoltage: return optionalWord(d.packVoltageCentivolts);
    case M::PackCurrent: return optionalWord(d.packCurrentDeciamps);
    case M::PackFlow: return {d.packFlow!=Flow::Unknown,static_cast<int64_t>(d.packFlow)};
    case M::PackSoc: return optionalWord(d.packSoc);
    case M::PackSoh: return optionalWord(d.packSoh);
    case M::PackTemperatureRaw: return optionalWord(d.packTemperatureRaw);
    case M::CellGroups:
        // Pack three unsigned 16-bit words losslessly; any changed group triggers.
        return {d.cellGroupsKnown(), (int64_t(d.cellGroupMillivolts[0])<<32) |
            (int64_t(d.cellGroupMillivolts[1])<<16) | d.cellGroupMillivolts[2]};
    case M::CellTemperatureRaw: return optionalWord(d.cellTemperatureBytesRaw);
    case M::DcOutputEnergy: return {d.energyValid,d.dcOutputEnergyTenthsKWh};
    case M::AcOutputEnergy: return {d.energyValid,d.acOutputEnergyTenthsKWh};
    case M::DcChargeEnergy: return {d.energyValid,d.dcChargeEnergyTenthsKWh};
    case M::AcChargeEnergy: return {d.energyValid,d.acChargeEnergyTenthsKWh};
    case M::PackTemperature:
        return {BluettiElite300Telemetry::hasTemperature(d.packTemperatureC),d.packTemperatureC};
    case M::SensorTemperatures: {
        const bool a=BluettiElite300Telemetry::hasTemperature(d.sensorTemperatureC[0]);
        const bool b=BluettiElite300Telemetry::hasTemperature(d.sensorTemperatureC[1]);
        // Signed values (including the unavailable sentinel) are packed losslessly.
        return {a || b, (int64_t(uint16_t(d.sensorTemperatureC[0]))<<16) |
            uint16_t(d.sensorTemperatureC[1])};
    }
    case M::Count: break;
    }
    return {false,0};
}

// One callback per measurement. Independent baselines make registration and
// replacement after the first poll behave exactly like a new subscription.
template<class Owner>
class MeasurementMonitor {
public:
    using Callback = std::function<void(Owner&)>;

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
    void onConnect(Callback cb) {
        connect_=cb ? std::make_shared<Callback>(std::move(cb)) : nullptr;
    }
    void onDisconnect(Callback cb) {
        disconnect_=cb ? std::make_shared<Callback>(std::move(cb)) : nullptr;
    }
    void clearLifecycleCallbacks() { connect_.reset(); disconnect_.reset(); }
    bool sessionActive() const { return sessionActive_; }
    void notifyDisconnected(Owner& owner) {
        if(dispatching_) return;
        resetBaselines();
        if(!sessionActive_) return;
        sessionActive_=false;
        Guard guard(dispatching_);
        auto cb=disconnect_;
        if(cb) (*cb)(owner);
    }
    void clear() {
        for(auto& slot:slots_) slot=Slot{};
    }
    void resetBaselines() {
        for(auto& slot:slots_) { slot.seen=false; slot.known=false; slot.value=0; }
    }
    bool dispatching() const { return dispatching_; }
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
        explicit Guard(bool& f):flag(f){flag=true;}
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
