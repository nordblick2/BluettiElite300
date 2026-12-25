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
    // Captured on the user's EL300 under approximately 47 W AC load.
    uint16_t load[10]={0x03e3,0x0050,0x005f,2,0x07db,0x07db,0,1,1,0};
    d.decodeHome(load);
    assert(d.batteryVoltageCentivolts==995 && d.batteryCurrentDeciamps==80);
    int32_t mw=0;
    assert(d.batteryPowerMilliW(mw) && mw==-79600);
    // Captured while charging from grid at 882 W with 60 W AC output.
    uint16_t charge[10]={0x03ec,0x02e9,0x005f,1,12,12,0,1,1,0};
    d.decodeHome(charge);
    assert(d.batteryVoltageCentivolts==1004 && d.batteryCurrentDeciamps==745);
    assert(d.batteryPowerMilliW(mw) && mw==747980);
    assert(d.remainingMinutes()==12);
    charge[3]=0; d.decodeHome(charge);
    assert(!d.batteryPowerMilliW(mw));
    uint16_t pack[13]={0,0,0,0x03e2,0x005b,0x005f,0x0064,0x003d,0x0022,2,0x006a,0x0274,0x24cc};
    d.decodePack(pack);
    assert(d.packVoltageCentivolts==994 && d.packSoc==95 && d.packSoh==100 && d.packTemperatureRaw==61);
    assert(d.packCurrentDeciamps==91 && d.packFlow==T::Flow::Discharging);
    // Exact pack capture while grid charging at 881 W.
    uint16_t packCharge[13]={0,0,0,0x03f6,0x02de,0x0060,0x0064,0x003e,0x0022,1,0x006a,0x04e8,0x24cc};
    d.decodePack(packCharge);
    assert(d.packVoltageCentivolts==1014 && d.packCurrentDeciamps==734);
    assert(d.packFlow==T::Flow::Charging && d.packSoc==96);
    packCharge[9]=0; d.decodePack(packCharge);
    assert(d.packFlow==T::Flow::Idle);
    packCharge[9]=0xffff; packCharge[4]=0xffff; d.decodePack(packCharge);
    assert(d.packFlow==T::Flow::Unknown && !d.hasReading(d.packCurrentDeciamps));
    uint16_t cells[16]={3,2,0x0cf5,0x0cf5,0x0cf5,0x3d3c};
    d.decodeSubPack(cells);
    assert(d.cellGroupsKnown() && d.cellGroupMillivolts[0]==3317 && d.cellGroupMillivolts[1]==3317 && d.cellGroupMillivolts[2]==3317);
    cells[2]=0x0d12; cells[3]=0x0d11; cells[4]=0x0d12;
    d.decodeSubPack(cells);
    assert(d.cellGroupsKnown() && d.cellGroupMillivolts[0]==3346 && d.cellGroupMillivolts[1]==3345 && d.cellTemperatureBytesRaw==0x3d3c);
    cells[0]=0; d.decodeSubPack(cells);
    assert(!d.cellGroupsKnown() && !d.hasReading(d.cellTemperatureBytesRaw));
    pack[3]=0; d.decodePack(pack);
    assert(!d.hasReading(d.packSoh) && !d.hasReading(d.packCurrentDeciamps) && d.packFlow==T::Flow::Unknown);
    charge[0]=0xffff; d.decodeHome(charge);
    assert(!d.hasReading(d.batteryVoltageCentivolts) && !d.hasReading(d.batteryCurrentDeciamps));
    // 20.7 C room, several hours after charging. Offset remains provisional.
    uint16_t idlePack[13]={0,0,0,0x03e5,2,97,100,0x003f,0x0022,0,0x006a,0x0274,0x24cc};
    d.decodePack(idlePack);
    assert(d.packTemperatureC==23 && d.packTemperatureRaw==63);
    assert(d.packFlow==T::Flow::Idle && d.packCurrentDeciamps==2);
    uint16_t idleCells[16]={3,2,0x0cfc,0x0cfd,0x0cfd,0x3f3e};
    d.decodeSubPack(idleCells);
    assert(d.sensorTemperatureC[0]==23 && d.sensorTemperatureC[1]==22);
    assert(T::decodeTemperatureC(30)==-10 && T::decodeTemperatureC(40)==0);
    assert(T::decodeTemperatureC(0xff)==T::NoTemperature);
    assert(T::decodeTemperatureC(0xffff)==T::NoTemperature);
    idleCells[5]=0xff3e; d.decodeSubPack(idleCells);
    assert(d.sensorTemperatureC[0]==T::NoTemperature && d.sensorTemperatureC[1]==22);
    idleCells[1]=1; d.decodeSubPack(idleCells);
    assert(!d.hasTemperature(d.sensorTemperatureC[0]) && !d.hasTemperature(d.sensorTemperatureC[1]));
    idlePack[7]=0xffff; d.decodePack(idlePack);
    assert(!d.hasTemperature(d.packTemperatureC));
    puts("Telemetry: optional values, time, flow, counter word order, grid status, battery, cell and temperature capture replay: OK");
}
