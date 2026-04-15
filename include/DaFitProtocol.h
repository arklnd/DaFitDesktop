#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <optional>

namespace DaFit {

// ── Known Protocol Constants ────────────────────────────────────────────────
// Based on community reverse-engineering of CRREPA / MO YOUNG devices.

constexpr uint8_t HEADER_BAND_TO_PHONE = 0x5A;
constexpr uint8_t HEADER_PHONE_TO_BAND = 0xAB;

// Common custom service UUID used by Da Fit compatible devices
inline constexpr const char* SERVICE_UUID = "000018d0-0000-1000-8000-00805f9b34fb";

// Standard Bluetooth SIG Heart Rate Service (some bands expose this)
inline constexpr const char* STANDARD_HR_SERVICE_UUID = "0000180d-0000-1000-8000-00805f9b34fb";

// ── Command IDs (byte[1] in a 0x5A packet) ──────────────────────────────────
enum class Command : uint8_t {
    StepCount   = 0x01,
    Distance    = 0x02,
    Calories    = 0x03,
    HeartRate   = 0x0A,
    BloodOxygen = 0x0B,
    SleepData   = 0x10,
    Battery     = 0x20,
    Unknown     = 0xFF
};

// ── Parsed data structures ──────────────────────────────────────────────────

struct HeartRateReading {
    uint16_t bpm;
    uint64_t timestampMs;  // 0 if not available
};

struct StepReading {
    uint32_t steps;
    uint32_t distanceMeters;
    uint32_t caloriesKcal;
};

struct BloodOxygenReading {
    uint8_t spO2Percent;
};

enum class SleepStage : uint8_t {
    Awake = 0,
    Light = 1,
    Deep  = 2,
    REM   = 3
};

struct SleepSegment {
    SleepStage stage;
    uint16_t durationMinutes;
};

struct BatteryInfo {
    uint8_t percent;
    bool    charging;
};

// ── Packet parser ───────────────────────────────────────────────────────────

struct ParsedPacket {
    Command command = Command::Unknown;

    std::optional<HeartRateReading>   heartRate;
    std::optional<StepReading>        steps;
    std::optional<BloodOxygenReading> bloodOxygen;
    std::optional<BatteryInfo>        battery;
    std::vector<SleepSegment>         sleepSegments;

    std::vector<uint8_t> rawBytes;  // full packet for debugging
};

/// Parse a raw BLE notification payload from the band.
ParsedPacket ParsePacket(const std::vector<uint8_t>& data);

/// Pretty-print a parsed packet to stdout.
void PrintPacket(const ParsedPacket& pkt);

/// Convert a Command enum to a human-readable string.
std::string CommandToString(Command cmd);

}  // namespace DaFit
