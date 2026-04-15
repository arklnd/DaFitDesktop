// DaFitDesktop – Fetch health data from Da Fit smart bands on Windows
//
// Two modes:
//   1. BLE mode  – Connects directly to the band via Bluetooth LE
//   2. DB mode   – Reads a Da Fit SQLite database pulled from an Android device
//
// Usage:
//   DaFitDesktop scan                  Scan for nearby BLE devices
//   DaFitDesktop ble <address>         Connect to band and stream data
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

// ── Helpers ─────────────────────────────────────────────────────────────────

static void PrintUsage(const char* exe)
{
    std::cout << "DaFitDesktop – Da Fit Smart Band Data Fetcher\n\n"
              << "Usage:\n";
#ifdef DAFIT_BLE_ENABLED
    std::cout << "  " << exe << " scan                  Scan for nearby BLE devices\n"
              << "  " << exe << " ble <address_hex>     Connect & stream data (e.g. AABBCCDDEEFF)\n";
#endif
#ifdef DAFIT_SQLITE_ENABLED
    std::cout << "  " << exe << " db  <path.db>         Read health data from a pulled database\n"
              << "  " << exe << " db  <path.db> tables  List all table names\n";
#endif
    std::cout << "\n";
}

static uint64_t ParseHexAddress(const std::string& s)
{
    // Accept "AA:BB:CC:DD:EE:FF" or "AABBCCDDEEFF"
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
static int CmdScan()
{
    auto devices = DaFit::ScanForDevices(10, [](const DaFit::DiscoveredDevice& d) {
        std::cout << "  [" << d.addressStr << "]  RSSI=" << d.rssi
                  << "  " << d.name << "\n";
    });

    if (devices.empty()) {
        std::cout << "\nNo devices found.  Make sure your band is disconnected from your phone.\n";
    } else {
        std::cout << "\nTo connect, run:  DaFitDesktop ble <address>\n"
                  << "Example:          DaFitDesktop ble " << devices[0].addressStr << "\n";
    }
    return 0;
}

static int CmdBle(const std::string& addressArg)
{
    uint64_t addr = ParseHexAddress(addressArg);
    if (addr == 0) {
        std::cerr << "Invalid address: " << addressArg << "\n";
        return 1;
    }

    std::cout << "Connecting to " << DaFit::FormatAddress(addr) << " ...\n\n";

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
            std::cerr << "Missing BLE address.  Run 'scan' first to discover devices.\n";
            return 1;
        }
        return CmdBle(argv[2]);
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

    std::cerr << "Unknown command: " << cmd << "\n";
    PrintUsage(argv[0]);
    return 1;
}
