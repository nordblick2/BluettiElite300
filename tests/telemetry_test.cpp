#include "../lib/BluettiElite300/src/BluettiTelemetry.h"
#include <cassert>
#include <cstdio>
#include <cmath>
#include <type_traits>

static bool near(double a,double b,double tolerance=0.0001) { return std::fabs(a-b)<tolerance; }

int main() {
    using T = BluettiElite300Telemetry;
    T d;
    using Mode=T::ChargeMode;
    assert(d.chargeMode==Mode::Unknown);
    assert(T::decodeChargeMode(0)==Mode::Standard && T::decodeChargeMode(1)==Mode::Silent);
    assert(T::decodeChargeMode(2)==Mode::Turbo && T::decodeChargeMode(4)==Mode::Custom);
    assert(T::decodeChargeMode(3)==Mode::Unknown && T::decodeChargeMode(0xffff)==Mode::Unknown);
    assert(!d.valid && !d.energyValid && !d.homeRaw.valid && !d.packRaw.valid);
    assert(d.remainingMinutes()==T::NoReading && !d.gridStatusKnown());
    static_assert(std::is_same<decltype(d.acInputW),float>::value,"Watts must be float");
    static_assert(std::is_same<decltype(d.acInputVoltageV),float>::value,"Volts must be float");
    static_assert(std::is_same<decltype(d.acChargeEnergyKWh),double>::value,"Energy must retain counter precision");
    assert(!T::hasReading(d.acInputVoltageV) && T::hasReading(0) && T::hasReading(0.0f));
    assert(T::hasReading(65535.0f) && !T::hasReading(uint16_t(65535)));
    assert(near(T::scaledReading(2309,10.0f),230.9));
    assert(near(T::scaledReading(38,10.0f),3.8));
    assert(near(T::scaledReading(499,10.0f),49.9));
    assert(!T::hasReading(T::scaledReading(0xffff,10.0f)));
    assert(T::scaledReading(0,10.0f)==0.0f);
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
    assert(d.energyValid && near(d.dcOutputEnergyKWh,6553.8));
    assert(near(d.acOutputEnergyKWh,0.3) && near(d.dcChargeEnergyKWh,0.4) &&
           near(d.acChargeEnergyKWh,0.5));
    assert(d.gridStatusKnown() && d.gridConnected());
    energy[11]=1; d.decodeEnergyAndStatus(energy);
    assert(d.gridStatusKnown() && !d.gridConnected());
    energy[11]=4; energy[0]=energy[1]=0xffff; d.decodeEnergyAndStatus(energy);
    assert(!d.gridStatusKnown() && !d.energyValid && !T::hasReading(d.dcOutputEnergyKWh));
    // Captured on the user's EL300 under approximately 47 W AC load.
    uint16_t load[10]={0x03e3,0x0050,0x005f,2,0x07db,0x07db,0,1,1,0};
    d.decodeHome(load);
    assert(near(d.batteryVoltageV,9.95) && near(d.batteryCurrentA,8.0));
    assert(near(d.batteryPowerW(),-79.6));
    // Captured while charging from grid at 882 W with 60 W AC output.
    uint16_t charge[10]={0x03ec,0x02e9,0x005f,1,12,12,0,1,1,0};
    d.decodeHome(charge);
    assert(near(d.batteryVoltageV,10.04) && near(d.batteryCurrentA,74.5));
    assert(near(d.batteryPowerW(),747.98));
    assert(d.remainingMinutes()==12);
    charge[3]=0; d.decodeHome(charge);
    assert(!T::hasReading(d.batteryPowerW()));
    uint16_t pack[13]={0,0,0,0x03e2,0x005b,0x005f,0x0064,0x003d,0x0022,2,0x006a,0x0274,0x24cc};
    d.decodePack(pack);
    assert(near(d.packVoltageV,9.94) && d.packSoc==95 && d.packSoh==100 && d.packTemperatureRaw==61);
    assert(near(d.packCurrentA,9.1) && d.packFlow==T::Flow::Discharging);
    // Exact pack capture while grid charging at 881 W.
    uint16_t packCharge[13]={0,0,0,0x03f6,0x02de,0x0060,0x0064,0x003e,0x0022,1,0x006a,0x04e8,0x24cc};
    d.decodePack(packCharge);
    assert(near(d.packVoltageV,10.14) && near(d.packCurrentA,73.4));
    assert(d.packFlow==T::Flow::Charging && d.packSoc==96);
    packCharge[9]=0; d.decodePack(packCharge);
    assert(d.packFlow==T::Flow::Idle);
    packCharge[9]=0xffff; packCharge[4]=0xffff; d.decodePack(packCharge);
    assert(d.packFlow==T::Flow::Unknown && !d.hasReading(d.packCurrentA));
    uint16_t cells[16]={3,2,0x0cf5,0x0cf5,0x0cf5,0x3d3c};
    d.decodeSubPack(cells);
    assert(d.cellGroupsKnown() && near(d.cellGroupVoltagesV[0],3.317) && near(d.cellGroupVoltagesV[1],3.317) && near(d.cellGroupVoltagesV[2],3.317));
    cells[2]=0x0d12; cells[3]=0x0d11; cells[4]=0x0d12;
    d.decodeSubPack(cells);
    assert(d.cellGroupsKnown() && near(d.cellGroupVoltagesV[0],3.346) && near(d.cellGroupVoltagesV[1],3.345) && d.cellTemperatureBytesRaw==0x3d3c);
    cells[0]=0; d.decodeSubPack(cells);
    assert(!d.cellGroupsKnown() && !d.hasReading(d.cellTemperatureBytesRaw));
    pack[3]=0; d.decodePack(pack);
    assert(!d.hasReading(d.packSoh) && !d.hasReading(d.packCurrentA) && d.packFlow==T::Flow::Unknown);
    charge[0]=0xffff; d.decodeHome(charge);
    assert(!d.hasReading(d.batteryVoltageV) && !d.hasReading(d.batteryCurrentA));
    // 20.7 C room, several hours after charging. Offset remains provisional.
    uint16_t idlePack[13]={0,0,0,0x03e5,2,97,100,0x003f,0x0022,0,0x006a,0x0274,0x24cc};
    d.decodePack(idlePack);
    assert(d.packTemperatureC==23 && d.packTemperatureRaw==63);
    assert(d.packFlow==T::Flow::Idle && near(d.packCurrentA,0.2));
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
    // 27–34 W DC output capture: a reported idle state can coexist with
    // real output and pack current. Do not invent a signed battery reading.
    T dc;
    dc.valid=true;
    dc.dcOutputW=34.0f;
    const uint16_t dcIdle[10]={0x03e4,0x002a,0x0057,0,0x1074,0x1074,0,1,1,0};
    dc.decodeHome(dcIdle);
    assert(dc.flow==T::Flow::Idle && near(dc.netPowerW(),-34.0));
    assert(!T::hasReading(dc.batteryPowerW()) && dc.remainingMinutes()==T::NoReading);
    const uint16_t dcDischarge[10]={0x03e4,0x0031,0x0057,2,0x1074,0x1074,0,1,1,0};
    dc.decodeHome(dcDischarge);
    assert(dc.flow==T::Flow::Discharging && near(dc.batteryPowerW(),-48.804));
    assert(dc.remainingMinutes()==4212 && !dc.dcOutputRaw.valid);
    static_assert(sizeof(dc.dcOutputRaw.words)/sizeof(uint16_t)==20,"DC output block length");
    puts("Telemetry: optional values, time, flow, counter word order, grid status, battery, cell and temperature capture replay: OK");
}
