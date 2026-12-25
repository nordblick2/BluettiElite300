#pragma once
#include <stdint.h>
#include <stddef.h>

// Hardware-independent telemetry snapshot. Optional words use NoReading, never zero.
struct BluettiElite300Telemetry {
    enum : uint16_t { NoReading = 0xffff };
    enum : int16_t { NoTemperature = INT16_MIN };
    enum class Flow : uint8_t { Idle, Charging, Discharging, Unknown };
    template<size_t N> struct RawBlock {
        bool valid = false;
        uint16_t words[N]{};
    };

    // Core readings (required for a valid snapshot).
    uint16_t soc = 0;
    uint16_t dcInputW = 0; // Solar or another DC source.
    uint16_t acInputW = 0;
    uint16_t dcOutputW = 0;
    uint16_t acOutputW = 0;
    bool acOn = false;
    bool dcOn = false;
    uint32_t updatedMs = 0;
    bool valid = false;

    // Extended readings. Units are encoded in field names.
    Flow flow = Flow::Unknown;
    uint16_t timeToFullMin = NoReading;
    uint16_t timeToEmptyMin = NoReading;
    uint16_t acInputDecivolts = NoReading;
    uint16_t acInputDeciamps = NoReading;
    uint16_t acOutputDecivolts = NoReading;
    uint16_t acOutputDeciamps = NoReading;
    uint16_t acOutputDecihertz = NoReading; // Verified in EL300 load/grid logs.
    uint16_t acStatus = NoReading; // Register 161, bit 1 = grid, bit 0 = AC output active.

    // Battery summary: correlated with idle, AC load and grid-charging captures.
    uint16_t batteryVoltageCentivolts = NoReading; // Register 100.
    uint16_t batteryCurrentDeciamps = NoReading; // Register 101, magnitude in both directions.
    uint16_t packVoltageCentivolts = NoReading; // Register 6003.
    uint16_t packCurrentDeciamps = NoReading; // Register 6004, magnitude.
    Flow packFlow = Flow::Unknown; // Register 6009, 0 idle / 1 charge / 2 discharge.
    uint16_t packSoc = NoReading; // Register 6005, matches system SOC.
    uint16_t packSoh = NoReading; // Register 6006, probable percentage (not independently validated).
    uint16_t packTemperatureRaw = NoReading; // Register 6007.
    int16_t packTemperatureC = NoTemperature; // Provisional V2 encoding: raw - 40.
    int16_t sensorTemperatureC[2]{NoTemperature,NoTemperature}; // Register 6305, high/low bytes.
    uint16_t cellGroupMillivolts[3]{NoReading,NoReading,NoReading}; // Registers 6302–6304.
    uint16_t cellTemperatureBytesRaw = NoReading; // Register 6305, possible sensor bytes.

    // V2 energy-counter mappings are provisional for EL300.
    // Two 16-bit words, low word first, units of 0.1 kWh.
    bool energyValid = false;
    uint32_t dcOutputEnergyTenthsKWh = 0;
    uint32_t acOutputEnergyTenthsKWh = 0;
    uint32_t dcChargeEnergyTenthsKWh = 0;
    uint32_t acChargeEnergyTenthsKWh = 0;

    // Home, pack and sub-pack are sampled each poll; DC input/fault diagnostics
    // rotate only when explicitly enabled. Undecoded words remain raw.
    RawBlock<10> homeRaw;       // 100–109
    RawBlock<13> packRaw;       // 6000–6012
    RawBlock<2> dcInputRaw;     // 1213–1214
    RawBlock<10> faultRaw;      // 3000–3009
    RawBlock<16> subPackRaw;    // 6300–6315

    int32_t netPowerW() const {
        return int32_t(dcInputW) + acInputW - dcOutputW - acOutputW;
    }
    bool gridStatusKnown() const { return acStatus <= 3; }
    bool gridConnected() const { return gridStatusKnown() && (acStatus & 2); }
    uint16_t remainingMinutes() const {
        if (flow == Flow::Charging) return timeToFullMin;
        if (flow == Flow::Discharging) return timeToEmptyMin;
        return NoReading;
    }
    static bool hasReading(uint16_t word) { return word != NoReading; }
    static bool hasTemperature(int16_t value) { return value != NoTemperature; }
    // Community V2 encoding; not independently calibrated on EL300.
    // Accept only the plausible sensor range -40..125 C, not sentinel words.
    static int16_t decodeTemperatureC(uint16_t raw) {
        return raw<=165 ? int16_t(int32_t(raw)-40) : int16_t(NoTemperature);
    }

    // Decode using only the documented register layout, not guessed units.
    void decodeTime(const uint16_t (&words)[3]) {
        flow = words[0] <= 2 ? static_cast<Flow>(words[0]) : Flow::Unknown;
        timeToFullMin = words[1];
        timeToEmptyMin = words[2];
    }
    void decodeHome(const uint16_t (&words)[10]) {
        // This 9.6 V nominal pack reads around 10 V. Reject zero or implausible
        // placeholders before presenting a battery voltage/current.
        batteryVoltageCentivolts=NoReading;
        batteryCurrentDeciamps=NoReading;
        if (words[0]>=500 && words[0]<=1500) {
            batteryVoltageCentivolts=words[0];
            if (words[1]<=10000) batteryCurrentDeciamps=words[1];
        }
        const uint16_t times[3]={words[3],words[4],words[5]};
        decodeTime(times);
    }
    void decodePack(const uint16_t (&words)[13]) {
        packVoltageCentivolts=packCurrentDeciamps=packSoc=packSoh=packTemperatureRaw=NoReading;
        packFlow=Flow::Unknown;
        packTemperatureC=NoTemperature;
        if (words[3]<500 || words[3]>1500) return;
        packVoltageCentivolts=words[3];
        if (words[5]<=100) packSoc=words[5];
        if (words[6]<=100) packSoh=words[6];
        packTemperatureRaw=words[7];
        packTemperatureC=decodeTemperatureC(packTemperatureRaw);
        // The hardware captures show positive current in both directions.
        // 6009 independently reports the same flow enum as the home block.
        if (words[4]<=10000) packCurrentDeciamps=words[4];
        if (words[9]<=2) packFlow=static_cast<Flow>(words[9]);
    }
    void decodeSubPack(const uint16_t (&words)[16]) {
        for(size_t i=0;i<3;++i) cellGroupMillivolts[i]=NoReading;
        cellTemperatureBytesRaw=NoReading;
        sensorTemperatureC[0]=sensorTemperatureC[1]=NoTemperature;
        if (words[0]!=3) return;
        for (size_t i=0;i<3;++i)
            if (words[2+i]<1000 || words[2+i]>5000) return;
        for (size_t i=0;i<3;++i) cellGroupMillivolts[i]=words[2+i];
        cellTemperatureBytesRaw=words[5];
        // Count at 6301 must report two sensors for this layout.
        if (words[1]==2) {
            sensorTemperatureC[0]=decodeTemperatureC(uint16_t(words[5]>>8));
            sensorTemperatureC[1]=decodeTemperatureC(uint16_t(words[5]&0xff));
        }
    }
    bool cellGroupsKnown() const {
        return hasReading(cellGroupMillivolts[0]) &&
            hasReading(cellGroupMillivolts[1]) && hasReading(cellGroupMillivolts[2]);
    }
    // Estimated battery power from measured voltage and current magnitude.
    // Positive = charging, negative = discharging; idle direction is ambiguous.
    bool batteryPowerMilliW(int32_t& out) const {
        if (!hasReading(batteryVoltageCentivolts) || !hasReading(batteryCurrentDeciamps) ||
            flow==Flow::Unknown || flow==Flow::Idle) return false;
        const int64_t product=int64_t(batteryVoltageCentivolts)*batteryCurrentDeciamps;
        if(product>INT32_MAX) return false;
        const int32_t magnitude=int32_t(product);
        out=flow==Flow::Charging ? magnitude : -magnitude;
        return true;
    }
    static uint32_t lowWordFirst(uint16_t low, uint16_t high) {
        return uint32_t(low) | (uint32_t(high) << 16);
    }
    void decodeEnergyAndStatus(const uint16_t (&words)[12]) {
        dcOutputEnergyTenthsKWh = lowWordFirst(words[0], words[1]);
        acOutputEnergyTenthsKWh = lowWordFirst(words[2], words[3]);
        dcChargeEnergyTenthsKWh = lowWordFirst(words[4], words[5]);
        acChargeEnergyTenthsKWh = lowWordFirst(words[6], words[7]);
        energyValid = dcOutputEnergyTenthsKWh != 0xffffffffu &&
            acOutputEnergyTenthsKWh != 0xffffffffu &&
            dcChargeEnergyTenthsKWh != 0xffffffffu &&
            acChargeEnergyTenthsKWh != 0xffffffffu;
        acStatus = words[11] <= 3 ? words[11] : uint16_t(NoReading);
    }
};
