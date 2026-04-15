#include "DaFitProtocol.h"
#include <iostream>
#include <iomanip>

namespace DaFit {

std::string CommandToString(Command cmd)
{
    switch (cmd) {
        case Command::StepCount:   return "StepCount";
        case Command::Distance:    return "Distance";
        case Command::Calories:    return "Calories";
        case Command::HeartRate:   return "HeartRate";
        case Command::BloodOxygen: return "BloodOxygen";
        case Command::SleepData:   return "SleepData";
        case Command::Battery:     return "Battery";
        default:                   return "Unknown";
    }
}

ParsedPacket ParsePacket(const std::vector<uint8_t>& data)
{
    ParsedPacket pkt;
    pkt.rawBytes = data;

    if (data.empty()) return pkt;

    // ── Da Fit proprietary format: 0x5A <cmd> <payload...> ──────────────
    if (data[0] == HEADER_BAND_TO_PHONE && data.size() >= 3) {
        pkt.command = static_cast<Command>(data[1]);

        switch (pkt.command) {

        case Command::HeartRate: {
            // 5A 0A <bpm_byte>   or   5A 0A <bpm_hi> <bpm_lo>
            HeartRateReading hr{};
            if (data.size() == 3)
                hr.bpm = data[2];
            else if (data.size() >= 4)
                hr.bpm = (static_cast<uint16_t>(data[2]) << 8) | data[3];
            pkt.heartRate = hr;
            break;
        }

        case Command::StepCount: {
            // 5A 01 <step3> <step2> <step1> <step0> [dist2..0] [cal2..0]
            StepReading sr{};
            if (data.size() >= 6) {
                sr.steps = (uint32_t(data[2]) << 24) | (uint32_t(data[3]) << 16) |
                           (uint32_t(data[4]) <<  8) |  uint32_t(data[5]);
            }
            if (data.size() >= 9) {
                sr.distanceMeters = (uint32_t(data[6]) << 16) |
                                    (uint32_t(data[7]) <<  8) | uint32_t(data[8]);
            }
            if (data.size() >= 12) {
                sr.caloriesKcal = (uint32_t(data[9])  << 16) |
                                  (uint32_t(data[10]) <<  8) | uint32_t(data[11]);
            }
            pkt.steps = sr;
            break;
        }

        case Command::BloodOxygen: {
            // 5A 0B <spo2>
            if (data.size() >= 3) {
                BloodOxygenReading bo{};
                bo.spO2Percent = data[2];
                pkt.bloodOxygen = bo;
            }
            break;
        }

        case Command::Battery: {
            // 5A 20 <percent> <charging_flag>
            if (data.size() >= 3) {
                BatteryInfo bi{};
                bi.percent  = data[2];
                bi.charging = (data.size() >= 4) ? (data[3] != 0) : false;
                pkt.battery = bi;
            }
            break;
        }

        case Command::SleepData: {
            // 5A 10 [stage duration_hi duration_lo] ...
            for (size_t i = 2; i + 2 < data.size(); i += 3) {
                SleepSegment seg;
                seg.stage           = static_cast<SleepStage>(data[i] & 0x03);
                seg.durationMinutes = (uint16_t(data[i + 1]) << 8) | data[i + 2];
                pkt.sleepSegments.push_back(seg);
            }
            break;
        }

        default:
            break;
        }
        return pkt;
    }

    // ── Standard Bluetooth Heart Rate Measurement (0x00 flag byte) ──────
    //    Per Bluetooth SIG: byte[0] = flags, byte[1..] = HR value
    if (data.size() >= 2) {
        bool is16bit = data[0] & 0x01;
        HeartRateReading hr{};
        if (is16bit && data.size() >= 3)
            hr.bpm = (uint16_t(data[2]) << 8) | data[1];
        else
            hr.bpm = data[1];

        if (hr.bpm > 0 && hr.bpm < 300) {
            pkt.command   = Command::HeartRate;
            pkt.heartRate = hr;
        }
    }

    return pkt;
}

void PrintPacket(const ParsedPacket& pkt)
{
    std::cout << "[" << CommandToString(pkt.command) << "]  ";

    // Raw hex
    std::cout << "RAW: ";
    for (auto b : pkt.rawBytes)
        std::cout << std::hex << std::setw(2) << std::setfill('0')
                  << (int)b << " ";
    std::cout << std::dec << "\n";

    if (pkt.heartRate)
        std::cout << "  Heart Rate : " << pkt.heartRate->bpm << " BPM\n";

    if (pkt.steps) {
        std::cout << "  Steps      : " << pkt.steps->steps << "\n";
        std::cout << "  Distance   : " << pkt.steps->distanceMeters << " m\n";
        std::cout << "  Calories   : " << pkt.steps->caloriesKcal   << " kcal\n";
    }

    if (pkt.bloodOxygen)
        std::cout << "  SpO2       : " << (int)pkt.bloodOxygen->spO2Percent << "%\n";

    if (pkt.battery) {
        std::cout << "  Battery    : " << (int)pkt.battery->percent << "%"
                  << (pkt.battery->charging ? " (charging)" : "") << "\n";
    }

    if (!pkt.sleepSegments.empty()) {
        std::cout << "  Sleep segments:\n";
        for (auto& s : pkt.sleepSegments) {
            const char* stage = "?";
            switch (s.stage) {
                case SleepStage::Awake: stage = "Awake"; break;
                case SleepStage::Light: stage = "Light"; break;
                case SleepStage::Deep:  stage = "Deep";  break;
                case SleepStage::REM:   stage = "REM";   break;
            }
            std::cout << "    " << stage << "  " << s.durationMinutes << " min\n";
        }
    }
}

}  // namespace DaFit
