#include "../lib/BluettiElite300/src/BluettiMonitor.h"
#include <cassert>
#include <cstdio>

struct Owner {
    BluettiElite300Telemetry data;
    bluetti_detail::MeasurementMonitor<Owner> monitor;
    void publish() { monitor.notify(this,data); }
};

int main() {
    using M=MeasurementType;
    Owner o;
    int acCalls=0, voltCalls=0, cellCalls=0, energyCalls=0, enabledCalls=0;
    assert(o.monitor.onChange(M::AcOutput,[&](Owner* b){
        assert(b==&o && b->data.valid && b->monitor.dispatching());
        ++acCalls;
        b->publish(); // Recursive dispatch is ignored.
    }));
    assert(o.monitor.onChange(M::AcOutputVoltage,[&](Owner*){++voltCalls;}));
    assert(o.monitor.onChange(M::CellGroups,[&](Owner*){++cellCalls;}));
    assert(o.monitor.onChange(M::AcChargeEnergy,[&](Owner*){++energyCalls;}));
    assert(o.monitor.onChange(M::AcOutputEnabled,[&](Owner*){++enabledCalls;}));
    assert(!o.monitor.onChange(M::Count,[](Owner*){}));
    o.publish(); // Invalid sample does not notify.
    assert(acCalls==0);
    o.data.valid=true;
    o.publish(); // Zero is a valid first core value; optional unavailable ignored.
    assert(acCalls==1 && voltCalls==0 && cellCalls==0 && energyCalls==0 && enabledCalls==1);
    o.data.updatedMs=100;
    o.publish(); // Timestamp alone never notifies.
    assert(acCalls==1);
    o.data.acOutputW=59;
    o.data.acOutputDecivolts=2308;
    o.data.acOn=true;
    o.data.cellGroupMillivolts[0]=3335;
    o.data.cellGroupMillivolts[1]=3336;
    o.data.cellGroupMillivolts[2]=3336;
    o.data.energyValid=true;
    o.data.acChargeEnergyTenthsKWh=0x80000000u;
    o.publish();
    assert(acCalls==2 && voltCalls==1 && cellCalls==1 && energyCalls==1 && enabledCalls==2);
    o.data.cellGroupMillivolts[1]=3335;
    o.data.acChargeEnergyTenthsKWh++;
    o.publish();
    assert(acCalls==2 && cellCalls==2 && energyCalls==2);
    o.data.acOutputDecivolts=BluettiElite300Telemetry::NoReading;
    o.publish();
    assert(voltCalls==2); // Available -> unavailable.
    o.publish();
    assert(voltCalls==2);
    o.data.acOutputDecivolts=2308;
    o.publish();
    assert(voltCalls==3); // Recovered.
    o.monitor.resetBaselines();
    o.publish();
    assert(acCalls==3 && voltCalls==4 && cellCalls==3 && energyCalls==3 && enabledCalls==3);
    int replacements=0;
    o.monitor.onChange(M::AcOutput,[&](Owner* b){
        ++replacements;
        b->monitor.onChange(M::AcOutput,nullptr); // self-removal
    });
    o.publish();
    o.data.acOutputW=60;
    o.publish();
    assert(acCalls==3 && replacements==1);
    // Mutable capture state is retained between calls.
    struct Counter {
        int n=0;
        int* result;
        explicit Counter(int* r):result(r){}
        void operator()(Owner*) { *result=++n; }
    };
    int mutableCount=0;
    o.monitor.onChange(M::AcOutput,Counter(&mutableCount));
    o.publish();
    o.data.acOutputW=61;
    o.publish();
    assert(mutableCount==2);
    o.monitor.clear();
    o.data.acOutputW=62;
    o.publish();
    assert(mutableCount==2);
    // Every declared event maps to an available value for a full sample.
    o.data.flow=BluettiElite300Telemetry::Flow::Charging;
    o.data.packFlow=BluettiElite300Telemetry::Flow::Charging;
    o.data.timeToFullMin=o.data.timeToEmptyMin=10;
    o.data.acStatus=3;
    o.data.acInputDecivolts=o.data.acInputDeciamps=o.data.acOutputDeciamps=o.data.acOutputDecihertz=1;
    o.data.batteryVoltageCentivolts=1000;
    o.data.batteryCurrentDeciamps=20;
    o.data.packVoltageCentivolts=1000;
    o.data.packCurrentDeciamps=20;
    o.data.packSoc=95;
    o.data.packSoh=100;
    o.data.packTemperatureRaw=62;
    o.data.cellTemperatureBytesRaw=0x3e3d;
    for(unsigned i=0;i<static_cast<unsigned>(M::Count);++i)
        assert(bluetti_detail::measurementValue(o.data,static_cast<M>(i)).known);
    int remainingCalls=0;
    o.monitor.onChange(M::RemainingTime,[&](Owner*){++remainingCalls;});
    o.publish();
    o.data.flow=BluettiElite300Telemetry::Flow::Discharging;
    o.publish(); // Same minutes, opposite meaning.
    assert(remainingCalls==2);
    puts("Monitoring: initial, change, availability, reconnect, removal, replacement, reentry: OK");
}
