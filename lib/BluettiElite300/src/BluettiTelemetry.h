#pragma once
#include <stdint.h>
#include <stddef.h>

// Hardware-independent telemetry snapshot. Optional words use NoReading, never zero.
struct BluettiElite300Telemetry {
    enum : uint16_t { NoReading = 0xffff };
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
    uint16_t acOutputDecihertz = NoReading; // V2 map; verify on this unit.
    uint16_t acStatus = NoReading; // Register 161, bit 1 = grid, bit 0 = AC output active.

    // V2 energy-counter mappings are provisional for EL300.
    // Two 16-bit words, low word first, units of 0.1 kWh.
    bool energyValid = false;
    uint32_t dcOutputEnergyTenthsKWh = 0;
    uint32_t acOutputEnergyTenthsKWh = 0;
    uint32_t dcChargeEnergyTenthsKWh = 0;
    uint32_t acChargeEnergyTenthsKWh = 0;

    // Optional raw diagnostics, sampled one block per poll in rotation.
    // These are NOT confirmed battery/cell/temperature/fault measurements.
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

    // Decode using only the documented register layout, not guessed units.
    void decodeTime(const uint16_t (&words)[3]) {
        flow = words[0] <= 2 ? static_cast<Flow>(words[0]) : Flow::Unknown;
        timeToFullMin = words[1];
        timeToEmptyMin = words[2];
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
