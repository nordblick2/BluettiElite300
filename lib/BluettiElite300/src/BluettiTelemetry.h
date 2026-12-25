/** @file BluettiTelemetry.h
 * @brief Telemetry snapshot, availability sentinels and decoding helpers.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

/**
 * @brief Hardware-independent telemetry snapshot.
 * @details Core fields require valid == true. Optional unsigned words use
 * NoReading; signed temperature estimates use NoTemperature. Zero is a valid
 * reading. Energy and raw register blocks have independent validity flags.
 */
struct BluettiElite300Telemetry {
    /**
     * @brief Unavailable optional unsigned reading sentinel.
     */
    enum : uint16_t { NoReading = 0xffff };
    /**
     * @brief Unavailable signed temperature sentinel.
     */
    enum : int16_t { NoTemperature = INT16_MIN };
    /**
     * @brief Operating direction as reported by the system or pack.
     */
    enum class Flow : uint8_t { Idle, Charging, Discharging, Unknown };
    /**
     * @brief Raw register block with an independent validity flag.
     * @note N is the number of 16-bit host-order words.
     */
    template<size_t N> struct RawBlock {
        bool valid = false; ///< True if this block was read in the current snapshot.
        uint16_t words[N]{}; ///< Host-order register words; use only when valid.
    };

    // Core readings (required for a valid snapshot).
    uint16_t soc = 0; ///< System state of charge (%), register 102.
    uint16_t dcInputW = 0; ///< DC/PV input power (W), register 144.
    uint16_t acInputW = 0; ///< AC input power (W), register 146.
    uint16_t dcOutputW = 0; ///< DC output power (W), register 140.
    uint16_t acOutputW = 0; ///< AC output power (W), register 142.
    bool acOn = false; ///< AC output enable state, register 2011.
    bool dcOn = false; ///< DC output enable state, register 2012.
    uint32_t updatedMs = 0; ///< Publication timestamp from millis(), in milliseconds.
    bool valid = false; ///< True for a successfully published core snapshot.

    // Extended readings. Units are encoded in field names.
    Flow flow = Flow::Unknown; ///< System power-flow direction, register 103.
    uint16_t timeToFullMin = NoReading; ///< Reported charging time (minutes), register 104.
    uint16_t timeToEmptyMin = NoReading; ///< Reported discharging time (minutes), register 105.
    uint16_t acInputDecivolts = NoReading; ///< AC input voltage (0.1 V), register 1314.
    uint16_t acInputDeciamps = NoReading; ///< AC input current (0.1 A), register 1315.
    uint16_t acOutputDecivolts = NoReading; ///< AC output voltage (0.1 V), register 1431.
    uint16_t acOutputDeciamps = NoReading; ///< AC output current (0.1 A), register 1432.
    uint16_t acOutputDecihertz = NoReading; ///< AC output frequency (0.1 Hz), register 1500.
    uint16_t acStatus = NoReading; ///< Register 161: bit 0 AC output active; bit 1 grid input present.

    // Battery summary: correlated with idle, AC load and grid-charging captures.
    uint16_t batteryVoltageCentivolts = NoReading; ///< System battery voltage (0.01 V), register 100.
    uint16_t batteryCurrentDeciamps = NoReading; ///< System battery current magnitude (0.1 A), register 101.
    uint16_t packVoltageCentivolts = NoReading; ///< Pack voltage (0.01 V), register 6003.
    uint16_t packCurrentDeciamps = NoReading; ///< Pack current magnitude (0.1 A), register 6004.
    Flow packFlow = Flow::Unknown; ///< Pack operating direction, register 6009.
    uint16_t packSoc = NoReading; ///< Pack state of charge (%), register 6005.
    uint16_t packSoh = NoReading; ///< Provisional state of health (%), register 6006.
    uint16_t packTemperatureRaw = NoReading; ///< Raw pack temperature word, register 6007.
    int16_t packTemperatureC = NoTemperature; ///< Provisional signed pack temperature (degrees Celsius).
    int16_t sensorTemperatureC[2]{NoTemperature,NoTemperature}; ///< Two provisional signed sensor temperatures (degrees Celsius), register 6305 high/low byte.
    uint16_t cellGroupMillivolts[3]{NoReading,NoReading,NoReading}; ///< Three cell-group voltages (mV), registers 6302–6304.
    uint16_t cellTemperatureBytesRaw = NoReading; ///< Unscaled temperature sensor bytes packed into register 6305.

    // V2 energy-counter mappings are provisional for EL300.
    // Two 16-bit words, low word first, units of 0.1 kWh.
    bool energyValid = false; ///< True if all four provisional lifetime energy counters are valid.
    uint32_t dcOutputEnergyTenthsKWh = 0; ///< Provisional lifetime DC output energy (0.1 kWh).
    uint32_t acOutputEnergyTenthsKWh = 0; ///< Provisional lifetime AC output energy (0.1 kWh).
    uint32_t dcChargeEnergyTenthsKWh = 0; ///< Provisional lifetime DC/PV charging energy (0.1 kWh).
    uint32_t acChargeEnergyTenthsKWh = 0; ///< Provisional lifetime AC charging energy (0.1 kWh).

    // Home, pack and sub-pack are sampled each poll; DC input/fault diagnostics
    // rotate only when explicitly enabled. Undecoded words remain raw.
    RawBlock<10> homeRaw; ///< Raw registers 100–109, requested every poll.
    RawBlock<13> packRaw; ///< Raw registers 6000–6012, requested every poll.
    RawBlock<2> dcInputRaw; ///< Experimental DC/PV registers 1213–1214.
    RawBlock<10> faultRaw; ///< Experimental fault-history registers 3000–3009.
    RawBlock<16> subPackRaw; ///< Raw registers 6300–6315, requested every poll.

    /**
     * @brief Calculate total input power minus output power.
     * @return Signed watts; positive indicates net input.
     * @note This is not measured battery power; conversion losses are not included.
     */
    int32_t netPowerW() const {
        return int32_t(dcInputW) + acInputW - dcOutputW - acOutputW;
    }
    /**
     * @brief Check whether the AC status word is recognised.
     * @return True if register 161 contains a known 0–3 bitmask.
     */
    bool gridStatusKnown() const { return acStatus <= 3; }
    /**
     * @brief Check the grid-input flag in the AC status word.
     * @return True if grid input is indicated; false if absent or unknown.
     * @note Check gridStatusKnown() to distinguish absent from unavailable.
     */
    bool gridConnected() const { return gridStatusKnown() && (acStatus & 2); }
    /**
     * @brief Select the remaining-time reading for the current flow direction.
     * @return Minutes to full/empty, or NoReading while idle/unknown/unavailable.
     */
    uint16_t remainingMinutes() const {
        if (flow == Flow::Charging) return timeToFullMin;
        if (flow == Flow::Discharging) return timeToEmptyMin;
        return NoReading;
    }
    /**
     * @brief Test availability of an optional unsigned field.
     * @param word Raw or scaled unsigned field.
     * @return True unless word equals NoReading.
     */
    static bool hasReading(uint16_t word) { return word != NoReading; }
    /**
     * @brief Test availability of a signed temperature estimate.
     * @param value Signed Celsius value or NoTemperature.
     * @return True unless value equals NoTemperature.
     */
    static bool hasTemperature(int16_t value) { return value != NoTemperature; }
    // Community V2 encoding; not independently calibrated on EL300.
    // Accept only the plausible sensor range -40..125 C, not sentinel words.
    /**
     * @brief Decode the provisional V2 temperature encoding.
     * @param raw Encoded temperature word (Celsius + 40).
     * @return Signed Celsius for raw 0–165, otherwise NoTemperature.
     * @note Not independently calibrated on EL300.
     */
    static int16_t decodeTemperatureC(uint16_t raw) {
        return raw<=165 ? int16_t(int32_t(raw)-40) : int16_t(NoTemperature);
    }

    // Decode using only the documented register layout, not guessed units.
    /**
     * @brief Decode operating direction and both time registers.
     * @param words Three host-order words from registers 103–105.
     */
    void decodeTime(const uint16_t (&words)[3]) {
        flow = words[0] <= 2 ? static_cast<Flow>(words[0]) : Flow::Unknown;
        timeToFullMin = words[1];
        timeToEmptyMin = words[2];
    }
    /**
     * @brief Decode the home battery summary and time fields.
     * @param words Ten host-order words from registers 100–109.
     * @note Rejects implausible voltage/current placeholders; flow/time are decoded independently.
     */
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
    /**
     * @brief Decode pack voltage, current, SOC, provisional SOH and temperature.
     * @param words Thirteen host-order words from registers 6000–6012.
     * @note An implausible pack voltage clears all decoded pack fields.
     */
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
    /**
     * @brief Decode three cell-group voltages and up to two temperature estimates.
     * @param words Sixteen host-order words from registers 6300–6315.
     * @note Requires three plausible cell-group voltages; sensor decoding additionally requires 6301 == 2.
     */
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
    /**
     * @brief Check that all three group voltages are available.
     * @return True if all three millivolt values are valid.
     */
    bool cellGroupsKnown() const {
        return hasReading(cellGroupMillivolts[0]) &&
            hasReading(cellGroupMillivolts[1]) && hasReading(cellGroupMillivolts[2]);
    }
    // Estimated battery power from measured voltage and current magnitude.
    // Positive = charging, negative = discharging; idle direction is ambiguous.
    /**
     * @brief Estimate signed battery power from voltage and current magnitude.
     * @param out Signed output in milliwatts; positive charging, negative discharging.
     * @return True if both readings and direction are known and the product fits int32_t; false otherwise.
     * @note On failure, out remains unchanged. Idle direction is ambiguous.
     */
    bool batteryPowerMilliW(int32_t& out) const {
        if (!hasReading(batteryVoltageCentivolts) || !hasReading(batteryCurrentDeciamps) ||
            flow==Flow::Unknown || flow==Flow::Idle) return false;
        const int64_t product=int64_t(batteryVoltageCentivolts)*batteryCurrentDeciamps;
        if(product>INT32_MAX) return false;
        const int32_t magnitude=int32_t(product);
        out=flow==Flow::Charging ? magnitude : -magnitude;
        return true;
    }
    /**
     * @brief Combine two 16-bit words in low-word-first register order.
     * @param low Least significant word.
     * @param high Most significant word.
     * @return Combined unsigned 32-bit value.
     */
    static uint32_t lowWordFirst(uint16_t low, uint16_t high) {
        return uint32_t(low) | (uint32_t(high) << 16);
    }
    /**
     * @brief Decode provisional lifetime energy counters and independent AC status.
     * @param words Twelve host-order words from registers 150–161.
     * @note Energy counters use 0.1 kWh and are invalid if any equals 0xFFFFFFFF.
     */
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
