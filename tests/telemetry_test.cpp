#include "../lib/BluettiElite300/src/BluettiTelemetry.h"
#include <cassert>
#include <cstdio>

int main() {
    using T = BluettiElite300Telemetry;
    T d;
    assert(!d.valid && !d.energyValid && !d.homeRaw.valid && !d.packRaw.valid);
    assert(d.remainingMinutes()==T::NoReading && !d.gridStatusKnown());
    assert(!T::hasReading(d.acInputDecivolts) && T::hasReading(0));
    d.dcInputW=200; d.acOutputW=500;
    assert(d.netPowerW()==-300);
    uint16_t times[3]={1,19,1987};
    d.decodeTime(times);
    assert(d.flow==T::Flow::Charging && d.remainingMinutes()==19);
    times[0]=2; d.decodeTime(times);
    assert(d.flow==T::Flow::Discharging && d.remainingMinutes()==1987);
    times[0]=0; d.decodeTime(times);
    assert(d.flow==T::Flow::Idle && d.remainingMinutes()==T::NoReading);
    times[0]=0xffff; d.decodeTime(times);
    assert(d.flow==T::Flow::Unknown && d.remainingMinutes()==T::NoReading);
    uint16_t energy[12]={2,1,3,0,4,0,5,0,0,0,0,3};
    d.decodeEnergyAndStatus(energy);
    assert(d.energyValid && d.dcOutputEnergyTenthsKWh==65538u);
    assert(d.acOutputEnergyTenthsKWh==3 && d.dcChargeEnergyTenthsKWh==4 &&
           d.acChargeEnergyTenthsKWh==5);
    assert(d.gridStatusKnown() && d.gridConnected());
    energy[11]=1; d.decodeEnergyAndStatus(energy);
    assert(d.gridStatusKnown() && !d.gridConnected());
    energy[11]=4; energy[0]=energy[1]=0xffff; d.decodeEnergyAndStatus(energy);
    assert(!d.gridStatusKnown() && !d.energyValid);
    puts("Telemetry: optional values, time, flow, counter word order, grid status: OK");
}
