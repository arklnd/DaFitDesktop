// DaFitDesktop – Fetch health data from Da Fit / MOYOUNG smart bands on Windows
//
// Three operating modes:
//   1. BLE Dashboard  – Connects directly to the band via Bluetooth LE,
//                        reads GATT services (battery, activity, heart rate),
//                        sends MOYOUNG V2 protocol commands (0xAB header),
//                        and displays a formatted health dashboard.
//   2. BLE Raw Stream – Same BLE connection but streams raw hex packets
//                        for protocol analysis / reverse engineering.
//   3. DB Reader      – Reads a Da Fit SQLite database pulled from an
//                        Android device via ADB. Extracts steps, heart rate,
//                        and sleep records from known table schemas.
//
// Supported protocol: MOYOUNG V2 (manufacturer string "MOYOUNG-V2")
//   - Custom Service  : 0xFEEA (activity data, commands, notifications)
//   - Write Char      : 0xFEE2 (send AB-header request commands)
//   - Notify Chars    : 0xFEE1 (activity snapshot), 0xFEE3 (responses)
//   - Status Service  : 0xFEE7 (real-time heartbeat / keep-alive)
//   - Standard HR     : 0x180D / 0x2A37 (BLE SIG Heart Rate)
//   - Battery         : 0x180F / 0x2A19 (BLE SIG Battery)
//
// Data packet format (band → phone):  FE EA <type> <subtype> <value...>
// Command packet format (phone → band): AB 00 04 00 <cmd> 00 FF
//
// Usage:
//   DaFitDesktop scan                  Scan for nearby BLE devices
//   DaFitDesktop ble <address>         Connect & show health dashboard
//   DaFitDesktop ble-raw <address>     Connect & stream raw data packets
//   DaFitDesktop db  <path.db>         Read a pulled SQLite database
//   DaFitDesktop db  <path.db> tables  List all tables in the database

#include "DaFitProtocol.h"

#ifdef DAFIT_BLE_ENABLED
#include "BleScanner.h"
#endif

#ifdef DAFIT_SQLITE_ENABLED
#include "DbReader.h"
#endif

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

// ── ANSI Color Helpers ──────────────────────────────────────────────────────

#ifdef _WIN32
#include <Windows.h>
static void EnableAnsiColors()
{
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(hOut, &mode);
    SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    // Set UTF-8 output
    SetConsoleOutputCP(CP_UTF8);
}
#else
static void EnableAnsiColors() {}
#endif

namespace Color {
    const char* Reset   = "\033[0m";
    const char* Bold    = "\033[1m";
    const char* Dim     = "\033[2m";
    const char* Red     = "\033[31m";
    const char* Green   = "\033[32m";
    const char* Yellow  = "\033[33m";
    const char* Blue    = "\033[34m";
    const char* Magenta = "\033[35m";
    const char* Cyan    = "\033[36m";
    const char* White   = "\033[37m";
    const char* BgBlue  = "\033[44m";
    const char* BgGreen = "\033[42m";
    const char* BgRed   = "\033[41m";
}

// ── Box Drawing ─────────────────────────────────────────────────────────────
// BOX_INNER is the visible character width between the two side borders.
// Each border char (║, ═, etc.) is 1 visible column despite being 3 UTF-8 bytes.

static constexpr int BOX_INNER = 56;  // visible columns inside the box

// UTF-8 box-drawing constants
static const char* CH_TL  = "\xE2\x95\x94";  // ╔
static const char* CH_TR  = "\xE2\x95\x97";  // ╗
static const char* CH_BL  = "\xE2\x95\x9A";  // ╚
static const char* CH_BR  = "\xE2\x95\x9D";  // ╝
static const char* CH_H   = "\xE2\x95\x90";  // ═
static const char* CH_V   = "\xE2\x95\x91";  // ║
static const char* CH_HL  = "\xE2\x94\x80";  // ─
static const char* CH_ML  = "\xE2\x95\x9F";  // ╟
static const char* CH_MR  = "\xE2\x95\xA2";  // ╢
static const char* CH_DL  = "\xE2\x95\xA0";  // ╠
static const char* CH_DR  = "\xE2\x95\xA3";  // ╣

static void BoxHLine(const char* left, const char* fill, const char* right)
{
    std::cout << Color::Cyan << left;
    for (int i = 0; i < BOX_INNER; i++) std::cout << fill;
    std::cout << right << Color::Reset << "\n";
}

static void BoxTop()     { BoxHLine(CH_TL, CH_H,  CH_TR); }
static void BoxBot()     { BoxHLine(CH_BL, CH_H,  CH_BR); }
static void BoxSep()     { BoxHLine(CH_ML, CH_HL, CH_MR); }
static void BoxSepBold() { BoxHLine(CH_DL, CH_H,  CH_DR); }

// Count visible characters (skip ANSI escape sequences and count
// multi-byte UTF-8 as single display columns for ASCII-range chars).
static int VisibleLength(const std::string& s)
{
    int len = 0;
    bool inEsc = false;
    auto it = s.begin();
    while (it != s.end()) {
        uint8_t ch = static_cast<uint8_t>(*it);
        if (ch == 0x1B) { inEsc = true; ++it; continue; }
        if (inEsc) { if (ch == 'm') inEsc = false; ++it; continue; }
        // Count one visible column per UTF-8 code point
        if (ch < 0x80)       { len++; ++it; }
        else if (ch < 0xC0)  { ++it; }            // continuation byte (skip)
        else if (ch < 0xE0)  { len++; it += 2; }  // 2-byte sequence
        else if (ch < 0xF0)  { len++; it += 3; }  // 3-byte sequence (box chars)
        else                 { len++; it += 4; }  // 4-byte sequence
    }
    return len;
}

static void BoxLine(const std::string& content, const std::string& color = "")
{
    int vis = VisibleLength(content);
    int pad = BOX_INNER - 2 - vis;  // 1 space each side
    if (pad < 0) pad = 0;

    std::cout << Color::Cyan << CH_V << Color::Reset << " "
              << (color.empty() ? "" : color)
              << content
              << std::string(pad, ' ')
              << " " << Color::Cyan << CH_V << Color::Reset << "\n";
}

static void BoxLineCenter(const std::string& text, const char* color = "")
{
    int visLen = VisibleLength(text);
    int total = BOX_INNER - 2;  // space inside padding
    int leftPad  = (total - visLen) / 2;
    int rightPad = total - visLen - leftPad;
    if (leftPad < 0)  leftPad = 0;
    if (rightPad < 0) rightPad = 0;

    std::cout << Color::Cyan << CH_V << Color::Reset << " "
              << std::string(leftPad, ' ')
              << color << text << Color::Reset
              << std::string(rightPad, ' ')
              << " " << Color::Cyan << CH_V << Color::Reset << "\n";
}

static void BoxEmpty()
{
    std::cout << Color::Cyan << CH_V << Color::Reset
              << std::string(BOX_INNER, ' ')
              << Color::Cyan << CH_V << Color::Reset << "\n";
}

static std::string BatteryBar(int percent)
{
    if (percent < 0) return "N/A";
    int filled = percent / 5;  // 20 blocks max
    int empty  = 20 - filled;

    std::string bar;
    const char* barColor = (percent > 50) ? Color::Green : (percent > 20) ? Color::Yellow : Color::Red;

    // U+2588 FULL BLOCK = \xE2\x96\x88  (1 visible column)
    // U+2591 LIGHT SHADE = \xE2\x96\x91  (1 visible column)
    bar += barColor;
    bar += "[";
    for (int i = 0; i < filled; i++) bar += "\xE2\x96\x88";
    for (int i = 0; i < empty;  i++) bar += "\xE2\x96\x91";
    bar += "] ";
    bar += Color::Bold;
    bar += std::to_string(percent) + "%";
    bar += Color::Reset;
    return bar;
}

static std::string FormatNumber(int n)
{
    if (n < 0) return "---";
    std::string s = std::to_string(n);
    int pos = (int)s.length() - 3;
    while (pos > 0) {
        s.insert(pos, ",");
        pos -= 3;
    }
    return s;
}

// ── Helpers ─────────────────────────────────────────────────────────────────

static void PrintUsage(const char* exe)
{
    EnableAnsiColors();
    std::cout << Color::Bold << Color::Cyan
              << "DaFitDesktop" << Color::Reset
              << " - Da Fit Smart Band Data Fetcher\n\n"
              << Color::Bold << "Usage:" << Color::Reset << "\n";
#ifdef DAFIT_BLE_ENABLED
    std::cout << "  " << Color::Green << exe << " scan" << Color::Reset
              << "                  Scan for nearby BLE devices\n"
              << "  " << Color::Green << exe << " ble <address>" << Color::Reset
              << "       Connect & show health dashboard\n"
              << "  " << Color::Green << exe << " ble-raw <address>" << Color::Reset
              << "   Connect & stream raw data packets\n";
#endif
#ifdef DAFIT_SQLITE_ENABLED
    std::cout << "  " << Color::Green << exe << " db  <path.db>" << Color::Reset
              << "       Read health data from a pulled database\n"
              << "  " << Color::Green << exe << " db  <path.db> tables" << Color::Reset
              << "  List all table names\n";
#endif
    std::cout << "\n";
}

static uint64_t ParseHexAddress(const std::string& s)
{
    std::string clean;
    for (char c : s)
        if (c != ':') clean += c;
    uint64_t addr = 0;
    std::istringstream iss(clean);
    iss >> std::hex >> addr;
    return addr;
}

// ── BLE commands ────────────────────────────────────────────────────────────

#ifdef DAFIT_BLE_ENABLED

static void PrintDashboard(const DaFit::BandInfo& info)
{
    std::cout << "\n";
    BoxTop();

    // Title
    std::string title = std::string(Color::Bold) + Color::White + info.name + " - SMART BAND DASHBOARD" + Color::Reset;
    BoxLineCenter(title);

    BoxSepBold();

    // Battery
    BoxLine(std::string(Color::Bold) + "  BATTERY" + Color::Reset);
    BoxLine("  " + BatteryBar(info.batteryPercent));

    BoxSepBold();

    // Activity
    BoxLine(std::string(Color::Bold) + Color::Green + "  TODAY'S ACTIVITY" + Color::Reset);
    BoxSep();

    // Steps
    std::string stepsVal = FormatNumber(info.steps);
    BoxLine(std::string(Color::Bold) + Color::Yellow + "    Steps       " + Color::Reset + Color::Bold + stepsVal + Color::Reset);

    // Distance
    std::string distStr;
    if (info.distanceM >= 0) {
        double km = info.distanceM / 1000.0;
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << km << " km";
        distStr = oss.str();
    } else {
        distStr = "---";
    }
    BoxLine(std::string(Color::Bold) + Color::Cyan + "    Distance    " + Color::Reset + Color::Bold + distStr + Color::Reset);

    // Calories
    std::string calStr = (info.caloriesKcal >= 0) ? (FormatNumber(info.caloriesKcal) + " kcal") : "---";
    BoxLine(std::string(Color::Bold) + Color::Magenta + "    Calories    " + Color::Reset + Color::Bold + calStr + Color::Reset);

    BoxSepBold();

    // Heart Rate
    BoxLine(std::string(Color::Bold) + Color::Red + "  HEART RATE" + Color::Reset);
    if (info.heartRateBpm > 0) {
        std::string hrStr = std::to_string(info.heartRateBpm) + " BPM";
        // ASCII heart animation
        BoxLine(std::string("    ") + Color::Red + "<3  " + Color::Reset + Color::Bold + hrStr + Color::Reset);
    } else {
        BoxLine(std::string("    ") + Color::Dim + "(Wear band & keep still to measure)" + Color::Reset);
    }

    // SpO2
    if (info.spO2Percent > 0) {
        BoxSep();
        BoxLine(std::string(Color::Bold) + Color::Blue + "  BLOOD OXYGEN (SpO2)" + Color::Reset);
        BoxLine(std::string("    ") + Color::Bold + std::to_string(info.spO2Percent) + "%" + Color::Reset);
    }

    BoxSepBold();

    // Device Info
    BoxLine(std::string(Color::Bold) + "  DEVICE INFO" + Color::Reset);
    BoxSep();
    BoxLine(std::string(Color::Dim) + "    Address     " + Color::Reset + info.addressStr);
    if (!info.serial.empty())
        BoxLine(std::string(Color::Dim) + "    Serial      " + Color::Reset + info.serial);
    if (!info.hardware.empty())
        BoxLine(std::string(Color::Dim) + "    Hardware    " + Color::Reset + info.hardware);
    if (!info.firmware.empty())
        BoxLine(std::string(Color::Dim) + "    Firmware    " + Color::Reset + info.firmware);
    if (!info.manufacturer.empty())
        BoxLine(std::string(Color::Dim) + "    Platform    " + Color::Reset + info.manufacturer);

    // Raw packets summary
    if (!info.rawPackets.empty()) {
        BoxSepBold();
        BoxLine(std::string(Color::Bold) + "  RAW DATA PACKETS (" + std::to_string(info.rawPackets.size()) + " captured)" + Color::Reset);
        BoxSep();
        int shown = 0;
        for (auto& p : info.rawPackets) {
            if (shown >= 10) {
                BoxLine(std::string(Color::Dim) + "    ... and " + std::to_string(info.rawPackets.size() - 10) + " more" + Color::Reset);
                break;
            }
            std::string hex;
            for (auto b : p.bytes) {
                char buf[4];
                snprintf(buf, sizeof(buf), "%02X ", b);
                hex += buf;
            }
            BoxLine(std::string(Color::Dim) + "    " + p.timestamp + "  " + Color::Reset + hex);
            shown++;
        }
    }

    BoxBot();
    std::cout << "\n";
}

static int CmdScan()
{
    EnableAnsiColors();
    std::cout << "\n";
    BoxTop();
    BoxLineCenter(std::string(Color::Bold) + "BLE DEVICE SCANNER" + Color::Reset);
    BoxBot();
    std::cout << "\n";

    auto devices = DaFit::ScanForDevices(10, [](const DaFit::DiscoveredDevice& d) {
        std::cout << "  " << Color::Cyan << "[" << d.addressStr << "]"
                  << Color::Reset << "  RSSI=" << Color::Yellow << d.rssi
                  << Color::Reset << "  " << Color::Bold << d.name
                  << Color::Reset << "\n";
    });

    if (devices.empty()) {
        std::cout << "\n  " << Color::Red << "No devices found."
                  << Color::Reset << " Make sure your band is disconnected from your phone.\n\n";
    } else {
        std::cout << "\n  To connect:\n"
                  << "  " << Color::Green << "DaFitDesktop ble " << devices[0].addressStr
                  << Color::Reset << "\n\n";
    }
    return 0;
}

static int CmdBle(const std::string& addressArg)
{
    EnableAnsiColors();
    uint64_t addr = ParseHexAddress(addressArg);
    if (addr == 0) {
        std::cerr << Color::Red << "Invalid address: " << addressArg << Color::Reset << "\n";
        return 1;
    }

    auto info = DaFit::FetchBandInfo(addr, 8);
    PrintDashboard(info);
    return 0;
}

static int CmdBleRaw(const std::string& addressArg)
{
    EnableAnsiColors();
    uint64_t addr = ParseHexAddress(addressArg);
    if (addr == 0) {
        std::cerr << Color::Red << "Invalid address: " << addressArg << Color::Reset << "\n";
        return 1;
    }

    bool ok = DaFit::ConnectAndListen(addr, [](const std::vector<uint8_t>& raw) {
        auto pkt = DaFit::ParsePacket(raw);
        DaFit::PrintPacket(pkt);
    });
    return ok ? 0 : 1;
}

#endif  // DAFIT_BLE_ENABLED

// ── DB commands ─────────────────────────────────────────────────────────────

#ifdef DAFIT_SQLITE_ENABLED
static int CmdDb(const std::string& dbPath, bool listTablesOnly)
{
    if (listTablesOnly) {
        auto tables = DaFit::ListTables(dbPath);
        if (tables.empty()) {
            std::cerr << "No tables found (or file could not be opened).\n";
            return 1;
        }
        std::cout << "Tables in " << dbPath << ":\n";
        for (auto& t : tables) std::cout << "  " << t << "\n";
        return 0;
    }

    // ── Steps ──
    auto steps = DaFit::ReadSteps(dbPath);
    if (!steps.empty()) {
        std::cout << "=== Step Data (" << steps.size() << " records) ===\n";
        std::cout << std::left << std::setw(14) << "Date"
                  << std::setw(10) << "Steps"
                  << std::setw(12) << "Distance(m)"
                  << "Calories\n";
        std::cout << std::string(46, '-') << "\n";
        for (auto& r : steps) {
            std::cout << std::setw(14) << r.date
                      << std::setw(10) << r.stepCount
                      << std::setw(12) << r.distanceMeters
                      << r.caloriesKcal << " kcal\n";
        }
        std::cout << "\n";
    }

    // ── Heart Rate ──
    auto hr = DaFit::ReadHeartRate(dbPath);
    if (!hr.empty()) {
        std::cout << "=== Heart Rate (" << hr.size() << " records) ===\n";
        std::cout << std::setw(24) << "Datetime" << "BPM\n";
        std::cout << std::string(30, '-') << "\n";
        for (auto& r : hr)
            std::cout << std::setw(24) << r.datetime << r.bpm << "\n";
        std::cout << "\n";
    }

    // ── Sleep ──
    auto sleep = DaFit::ReadSleep(dbPath);
    if (!sleep.empty()) {
        std::cout << "=== Sleep Data (" << sleep.size() << " records) ===\n";
        std::cout << std::setw(14) << "Date"
                  << std::setw(8) << "Light"
                  << std::setw(8) << "Deep"
                  << std::setw(8) << "REM"
                  << "Total (min)\n";
        std::cout << std::string(46, '-') << "\n";
        for (auto& r : sleep) {
            std::cout << std::setw(14) << r.date
                      << std::setw(8) << r.lightMinutes
                      << std::setw(8) << r.deepMinutes
                      << std::setw(8) << r.remMinutes
                      << r.totalMinutes << "\n";
        }
        std::cout << "\n";
    }

    if (steps.empty() && hr.empty() && sleep.empty()) {
        std::cout << "No recognized health data found.  Try listing tables:\n"
                  << "  DaFitDesktop db " << dbPath << " tables\n";
        return 1;
    }
    return 0;
}
#endif  // DAFIT_SQLITE_ENABLED

// ── main ────────────────────────────────────────────────────────────────────

int main(int argc, char* argv[])
{
    EnableAnsiColors();

    if (argc < 2) {
        PrintUsage(argv[0]);
        return 1;
    }

    std::string cmd = argv[1];

#ifdef DAFIT_BLE_ENABLED
    if (cmd == "scan")
        return CmdScan();

    if (cmd == "ble") {
        if (argc < 3) {
            std::cerr << Color::Red << "Missing BLE address." << Color::Reset
                      << " Run 'scan' first to discover devices.\n";
            return 1;
        }
        return CmdBle(argv[2]);
    }

    if (cmd == "ble-raw") {
        if (argc < 3) {
            std::cerr << Color::Red << "Missing BLE address." << Color::Reset << "\n";
            return 1;
        }
        return CmdBleRaw(argv[2]);
    }
#endif

#ifdef DAFIT_SQLITE_ENABLED
    if (cmd == "db") {
        if (argc < 3) {
            std::cerr << "Missing database path.\n";
            return 1;
        }
        bool listOnly = (argc >= 4 && std::string(argv[3]) == "tables");
        return CmdDb(argv[2], listOnly);
    }
#endif

    std::cerr << Color::Red << "Unknown command: " << cmd << Color::Reset << "\n";
    PrintUsage(argv[0]);
    return 1;
}
