#include "../lib/BluettiElite300/src/BluettiMonitor.h"
#include <cassert>
#include <cstdio>

struct Owner {
    BluettiElite300Telemetry data;
    bluetti_detail::MeasurementMonitor<Owner> monitor;
    void publish() { monitor.notify(*this,data); }
};

int main() {
    using M=MeasurementType;
    Owner o;
    int acCalls=0, voltCalls=0, cellCalls=0, energyCalls=0, enabledCalls=0;
    assert(o.monitor.onChange(M::AcOutput,[&](Owner& b){
        assert(&b==&o && b.data.valid && b.monitor.dispatching());
        ++acCalls;
        b.publish(); // Recursive dispatch is ignored.
    }));
    assert(o.monitor.onChange(M::AcOutputVoltage,[&](Owner&){++voltCalls;}));
    assert(o.monitor.onChange(M::CellGroups,[&](Owner&){++cellCalls;}));
    assert(o.monitor.onChange(M::AcChargeEnergy,[&](Owner&){++energyCalls;}));
    assert(o.monitor.onChange(M::AcOutputEnabled,[&](Owner&){++enabledCalls;}));
    assert(!o.monitor.onChange(M::Count,[](Owner&){}));
    o.publish(); // Invalid sample does not notify.
    assert(acCalls==0);
    o.data.valid=true;
    o.publish(); // Zero is a valid first core value; optional unavailable ignored.
    assert(acCalls==1 && voltCalls==0 && cellCalls==0 && energyCalls==0 && enabledCalls==1);
    o.data.updatedMs=100;
    o.publish(); // Timestamp alone never notifies.
    assert(acCalls==1);
    o.data.acOutputW=59;
    o.data.acOutputVoltageV=230.8f;
    o.data.acOn=true;
    o.data.cellGroupVoltagesV[0]=3.335f;
    o.data.cellGroupVoltagesV[1]=3.336f;
    o.data.cellGroupVoltagesV[2]=3.336f;
    o.data.energyValid=true;
    o.data.dcOutputEnergyKWh=o.data.acOutputEnergyKWh=o.data.dcChargeEnergyKWh=0.0;
    o.data.acChargeEnergyKWh=214748364.8;
    o.publish();
    assert(acCalls==2 && voltCalls==1 && cellCalls==1 && energyCalls==1 && enabledCalls==2);
    o.data.cellGroupVoltagesV[1]=3.335f;
    o.data.acChargeEnergyKWh+=0.1;
    o.publish();
    assert(acCalls==2 && cellCalls==2 && energyCalls==2);
    o.data.acOutputVoltageV=NAN;
    o.publish();
    assert(voltCalls==2); // Available -> unavailable.
    o.publish();
    assert(voltCalls==2);
    o.data.acOutputVoltageV=230.8f;
    o.publish();
    assert(voltCalls==3); // Recovered.
    o.monitor.resetBaselines();
    o.publish();
    assert(acCalls==3 && voltCalls==4 && cellCalls==3 && energyCalls==3 && enabledCalls==3);
    o.data.acOutputW=59.5f;
    o.data.acOutputVoltageV=230.9f;
    o.publish();
    assert(acCalls==4 && voltCalls==5);
    o.publish();
    assert(acCalls==4 && voltCalls==5);
    int replacements=0;
    o.monitor.onChange(M::AcOutput,[&](Owner& b){
        ++replacements;
        b.monitor.onChange(M::AcOutput,nullptr); // self-removal
    });
    o.publish();
    o.data.acOutputW=60;
    o.publish();
    assert(acCalls==4 && replacements==1);
    // Mutable capture state is retained between calls.
    struct Counter {
        int n=0;
        int* result;
        explicit Counter(int* r):result(r){}
        void operator()(Owner&) { *result=++n; }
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
    o.data.acInputVoltageV=o.data.acInputCurrentA=o.data.acOutputCurrentA=o.data.acOutputFrequencyHz=1;
    o.data.batteryVoltageV=10.0f;
    o.data.batteryCurrentA=2.0f;
    o.data.packVoltageV=10.0f;
    o.data.packCurrentA=2.0f;
    o.data.packSoc=95;
    o.data.packSoh=100;
    o.data.packTemperatureRaw=62;
    o.data.cellTemperatureBytesRaw=0x3e3d;
    o.data.packTemperatureC=22;
    o.data.sensorTemperatureC[0]=22;
    o.data.sensorTemperatureC[1]=21;
    o.data.chargeMode=BluettiElite300Telemetry::ChargeMode::Standard;
    for(unsigned i=0;i<static_cast<unsigned>(M::Count);++i)
        assert(bluetti_detail::measurementValue(o.data,static_cast<M>(i)).known);
    int tempCalls=0, sensorCalls=0;
    o.monitor.onChange(M::PackTemperature,[&](Owner&){++tempCalls;});
    o.monitor.onChange(M::SensorTemperatures,[&](Owner&){++sensorCalls;});
    o.publish();
    assert(tempCalls==1 && sensorCalls==1);
    o.data.packTemperatureC=-5;
    o.data.sensorTemperatureC[1]=BluettiElite300Telemetry::NoTemperature;
    o.publish();
    assert(tempCalls==2 && sensorCalls==2);
    o.publish();
    assert(tempCalls==2 && sensorCalls==2);
    using Mode=BluettiElite300Telemetry::ChargeMode;
    int modeCalls=0;
    o.data.chargeMode=Mode::Unknown;
    o.monitor.onChange(M::ChargeMode,[&](Owner&){++modeCalls;});
    o.publish(); assert(modeCalls==0);
    o.data.chargeMode=Mode::Standard; o.publish(); assert(modeCalls==1);
    o.publish(); assert(modeCalls==1);
    o.data.chargeMode=Mode::Silent; o.publish(); assert(modeCalls==2);
    o.data.chargeMode=Mode::Unknown; o.publish(); assert(modeCalls==3);
    o.publish(); assert(modeCalls==3);
    int remainingCalls=0;
    o.monitor.onChange(M::RemainingTime,[&](Owner&){++remainingCalls;});
    o.publish();
    o.data.flow=BluettiElite300Telemetry::Flow::Discharging;
    o.publish(); // Same minutes, opposite meaning.
    assert(remainingCalls==2);
    // Lifecycle events: no event before a complete valid snapshot; onConnect
    // precedes measurements and onDisconnect is emitted once per lost session.
    Owner session;
    int eventOrder=0, connects=0, disconnects=0, measurements=0;
    session.monitor.onConnect([&](Owner& b){
        assert(&b==&session && b.data.valid && b.monitor.sessionActive());
        assert(b.monitor.dispatching() && eventOrder==0);
        ++connects;
        eventOrder=1;
        b.publish(); // Recursive polling is ignored.
    });
    session.monitor.onDisconnect([&](Owner& b){
        assert(&b==&session && !b.data.valid && !b.monitor.sessionActive());
        assert(b.monitor.dispatching() && eventOrder==2);
        ++disconnects;
        eventOrder=0;
        b.monitor.notifyDisconnected(b); // No duplicate/reentry.
    });
    session.monitor.onChange(M::AcOutput,[&](Owner& b){
        assert(b.data.valid && eventOrder==1);
        ++measurements;
        eventOrder=2;
    });
    session.publish();
    session.monitor.notifyDisconnected(session); // Failed connection attempt.
    assert(connects==0 && disconnects==0 && measurements==0);
    session.data.valid=true;
    session.data.acOutputW=50;
    session.publish();
    session.publish();
    assert(connects==1 && disconnects==0 && measurements==1);
    session.data.valid=false;
    session.monitor.notifyDisconnected(session);
    session.monitor.notifyDisconnected(session);
    assert(connects==1 && disconnects==1 && measurements==1);
    session.data.valid=true;
    session.publish(); // Same 50 W after reconnect must notify again.
    assert(connects==2 && disconnects==1 && measurements==2);
    session.monitor.onConnect(nullptr); // Remove registration.
    session.monitor.clearLifecycleCallbacks();
    session.data.valid=false;
    session.monitor.notifyDisconnected(session);
    assert(disconnects==1 && !session.monitor.sessionActive());
    session.monitor.clear();
    // A later registration is not replayed for an already active session.
    session.data.valid=true;
    session.publish();
    session.monitor.onConnect([&](Owner&){++connects;});
    session.publish();
    assert(connects==2);
    session.data.valid=false;
    session.monitor.notifyDisconnected(session);
    session.data.valid=true;
    session.publish();
    assert(connects==3);
    puts("Monitoring: initial, change, availability, reconnect, removal, replacement, reentry, session lifecycle: OK");
}
