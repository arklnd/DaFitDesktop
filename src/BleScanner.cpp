#ifdef DAFIT_BLE_ENABLED

#include "BleScanner.h"
#include "DaFitProtocol.h"

#include <Windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Storage.Streams.h>

#include <chrono>
#include <fstream>
#include <format>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

using namespace winrt;
using namespace Windows::Devices::Bluetooth;
using namespace Windows::Devices::Bluetooth::Advertisement;
using namespace Windows::Devices::Bluetooth::GenericAttributeProfile;
using namespace Windows::Devices::Enumeration;
using namespace Windows::Storage::Streams;

namespace DaFit {

// ── Helpers ─────────────────────────────────────────────────────────────────

std::string FormatAddress(uint64_t addr)
{
    return std::format("{:02X}:{:02X}:{:02X}:{:02X}:{:02X}:{:02X}",
        (addr >> 40) & 0xFF, (addr >> 32) & 0xFF, (addr >> 24) & 0xFF,
        (addr >> 16) & 0xFF, (addr >>  8) & 0xFF, (addr      ) & 0xFF);
}

static std::string WideToUtf8(const std::wstring_view sv)
{
    if (sv.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, sv.data(), (int)sv.size(),
                                  nullptr, 0, nullptr, nullptr);
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, sv.data(), (int)sv.size(),
                        out.data(), len, nullptr, nullptr);
    return out;
}

static std::string GuidToString(const guid& g)
{
    return winrt::to_string(winrt::to_hstring(g));
}

static std::string PropsToString(GattCharacteristicProperties p)
{
    std::string s;
    if ((p & GattCharacteristicProperties::Read)      != GattCharacteristicProperties::None) s += "Read ";
    if ((p & GattCharacteristicProperties::Write)     != GattCharacteristicProperties::None) s += "Write ";
    if ((p & GattCharacteristicProperties::WriteWithoutResponse) != GattCharacteristicProperties::None) s += "WriteNoResp ";
    if ((p & GattCharacteristicProperties::Notify)    != GattCharacteristicProperties::None) s += "Notify ";
    if ((p & GattCharacteristicProperties::Indicate)  != GattCharacteristicProperties::None) s += "Indicate ";
    return s.empty() ? "(none)" : s;
}

static std::vector<uint8_t> BufferToBytes(IBuffer const& buffer)
{
    auto reader = DataReader::FromBuffer(buffer);
    std::vector<uint8_t> bytes(reader.UnconsumedBufferLength());
    reader.ReadBytes(bytes);
    return bytes;
}

static std::string BytesToHex(const std::vector<uint8_t>& bytes)
{
    std::ostringstream oss;
    for (auto b : bytes) oss << std::hex << std::setw(2) << std::setfill('0') << (int)b << " ";
    return oss.str();
}

static IBuffer BytesToBuffer(const std::vector<uint8_t>& bytes)
{
    DataWriter writer;
    writer.WriteBytes(bytes);
    return writer.DetachBuffer();
}

// ── ScanForDevices ──────────────────────────────────────────────────────────

std::vector<DiscoveredDevice> ScanForDevices(int timeoutSeconds,
                                             DeviceFoundCallback onFound)
{
    init_apartment();

    std::vector<DiscoveredDevice> found;
    std::mutex mtx;

    BluetoothLEAdvertisementWatcher watcher;
    watcher.ScanningMode(BluetoothLEScanningMode::Active);

    auto token = watcher.Received(
        [&](BluetoothLEAdvertisementWatcher const&,
            BluetoothLEAdvertisementReceivedEventArgs const& args)
    {
        DiscoveredDevice dev;
        dev.address    = args.BluetoothAddress();
        dev.addressStr = FormatAddress(dev.address);
        dev.rssi       = args.RawSignalStrengthInDBm();

        auto localName = args.Advertisement().LocalName();
        dev.name = localName.empty() ? "(unknown)" : WideToUtf8(localName);

        {
            std::lock_guard lk(mtx);
            for (auto& d : found)
                if (d.address == dev.address) return;
            found.push_back(dev);
        }

        if (onFound) onFound(dev);
    });

    std::cout << "Scanning for BLE devices (" << timeoutSeconds << "s)...\n";
    watcher.Start();

    std::this_thread::sleep_for(std::chrono::seconds(timeoutSeconds));

    watcher.Stop();
    watcher.Received(token);

    std::cout << "Scan complete. Found " << found.size() << " device(s).\n";
    return found;
}

// ── EnumerateServices ───────────────────────────────────────────────────────

static void EnumerateAllServices(BluetoothLEDevice const& device, std::ostream& log)
{
    auto allServices = device.GetGattServicesAsync().get();
    if (allServices.Status() != GattCommunicationStatus::Success) {
        log << "ERROR: Cannot enumerate GATT services.\n";
        return;
    }

    log << "\n========== GATT Service Map ==========\n";
    for (auto&& svc : allServices.Services()) {
        log << "\nService: " << GuidToString(svc.Uuid()) << "\n";
        auto chars = svc.GetCharacteristicsAsync().get();
        if (chars.Status() != GattCommunicationStatus::Success) {
            log << "  (cannot read characteristics)\n";
            continue;
        }
        for (auto&& c : chars.Characteristics()) {
            auto props = c.CharacteristicProperties();
            log << "  Char: " << GuidToString(c.Uuid())
                << "  [" << PropsToString(props) << "]\n";

            // Try to read readable characteristics
            if ((props & GattCharacteristicProperties::Read) != GattCharacteristicProperties::None) {
                try {
                    auto readResult = c.ReadValueAsync().get();
                    if (readResult.Status() == GattCommunicationStatus::Success) {
                        auto bytes = BufferToBytes(readResult.Value());
                        log << "    Value: " << BytesToHex(bytes) << "\n";
                        // Try as text
                        bool printable = true;
                        for (auto b : bytes) if (b < 0x20 && b != 0) { printable = false; break; }
                        if (printable && !bytes.empty()) {
                            std::string txt(bytes.begin(), bytes.end());
                            log << "    Text:  \"" << txt << "\"\n";
                        }
                    }
                } catch (...) {
                    log << "    (read failed)\n";
                }
            }
        }
    }
    log << "=======================================\n\n";
}

// ── ConnectAndListen ────────────────────────────────────────────────────────

bool ConnectAndListen(uint64_t deviceAddress, DataCallback onData)
{
    init_apartment();

    // Open log file
    std::ofstream logFile("dafit_ble_log.txt", std::ios::app);
    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    struct tm tmBuf;
    localtime_s(&tmBuf, &tt);
    logFile << "\n\n=== Session " << std::put_time(&tmBuf, "%Y-%m-%d %H:%M:%S") << " ===\n";

    std::cout << "Connecting to " << FormatAddress(deviceAddress) << " ...\n";

    // 1. Connect
    auto device = BluetoothLEDevice::FromBluetoothAddressAsync(deviceAddress).get();
    if (!device) {
        std::cerr << "ERROR: Could not connect to device.\n";
        return false;
    }
    std::string devName = WideToUtf8(device.Name());
    std::cout << "Connected: " << devName << "\n";
    logFile << "Device: " << devName << "  Addr: " << FormatAddress(deviceAddress) << "\n";

    // 2. Enumerate ALL services first (prints to console + log)
    EnumerateAllServices(device, std::cout);
    EnumerateAllServices(device, logFile);

    // 3. Collect ALL writable + notifiable characteristics across ALL services
    struct CharInfo {
        GattCharacteristic characteristic{nullptr};
        guid serviceUuid;
        bool canNotify;
        bool canIndicate;
        bool canWrite;
        bool canWriteNoResp;
        bool canRead;
    };
    std::vector<CharInfo> allChars;

    auto allServices = device.GetGattServicesAsync().get();
    if (allServices.Status() == GattCommunicationStatus::Success) {
        for (auto&& svc : allServices.Services()) {
            auto chars = svc.GetCharacteristicsAsync().get();
            if (chars.Status() != GattCommunicationStatus::Success) continue;
            for (auto&& c : chars.Characteristics()) {
                auto p = c.CharacteristicProperties();
                CharInfo ci;
                ci.characteristic = c;
                ci.serviceUuid    = svc.Uuid();
                ci.canNotify      = (p & GattCharacteristicProperties::Notify)    != GattCharacteristicProperties::None;
                ci.canIndicate    = (p & GattCharacteristicProperties::Indicate)  != GattCharacteristicProperties::None;
                ci.canWrite       = (p & GattCharacteristicProperties::Write)     != GattCharacteristicProperties::None;
                ci.canWriteNoResp = (p & GattCharacteristicProperties::WriteWithoutResponse) != GattCharacteristicProperties::None;
                ci.canRead        = (p & GattCharacteristicProperties::Read)      != GattCharacteristicProperties::None;
                allChars.push_back(ci);
            }
        }
    }

    // 4. Subscribe to ALL Notify/Indicate characteristics
    std::mutex dataMtx;
    int subscribed = 0;

    for (auto& ci : allChars) {
        if (!ci.canNotify && !ci.canIndicate) continue;

        auto configValue = ci.canNotify
            ? GattClientCharacteristicConfigurationDescriptorValue::Notify
            : GattClientCharacteristicConfigurationDescriptorValue::Indicate;

        try {
            auto writeResult = ci.characteristic.WriteClientCharacteristicConfigurationDescriptorAsync(configValue).get();
            if (writeResult != GattCommunicationStatus::Success) continue;
        } catch (...) { continue; }

        ci.characteristic.ValueChanged([&onData, &dataMtx, &logFile, ci](
            GattCharacteristic const&, GattValueChangedEventArgs const& args)
        {
            auto bytes = BufferToBytes(args.CharacteristicValue());
            std::lock_guard lk(dataMtx);

            // Log to file
            auto now = std::chrono::system_clock::now();
            auto tt = std::chrono::system_clock::to_time_t(now);
            struct tm tmBuf;
            localtime_s(&tmBuf, &tt);
            logFile << std::put_time(&tmBuf, "%H:%M:%S") << " "
                    << GuidToString(ci.serviceUuid) << " -> "
                    << BytesToHex(bytes) << "\n";
            logFile.flush();

            if (onData) onData(bytes);
        });

        std::cout << "  Subscribed: " << GuidToString(ci.characteristic.Uuid())
                  << " (service " << GuidToString(ci.serviceUuid) << ")\n";
        ++subscribed;
    }

    std::cout << "\nSubscribed to " << subscribed << " notification/indicate characteristic(s).\n";

    // 5. Send Da Fit request commands to writable characteristics
    //    Common request packets: AB <cmd> <len> <checksum>
    std::vector<std::vector<uint8_t>> requestCmds = {
        { 0xAB, 0x00, 0x04, 0x00, 0x01, 0x00, 0xFF },  // Get device info
        { 0xAB, 0x00, 0x04, 0x00, 0x04, 0x00, 0xFF },  // Get battery
        { 0xAB, 0x00, 0x04, 0x00, 0x09, 0x00, 0xFF },  // Get step data
        { 0xAB, 0x00, 0x04, 0x00, 0x0A, 0x00, 0xFF },  // Get heart rate
        { 0xAB, 0x00, 0x04, 0x00, 0x10, 0x00, 0xFF },  // Get sleep data
    };

    bool sentAny = false;
    for (auto& ci : allChars) {
        if (!ci.canWrite && !ci.canWriteNoResp) continue;

        for (auto& cmd : requestCmds) {
            auto writeType = ci.canWriteNoResp
                ? GattWriteOption::WriteWithoutResponse
                : GattWriteOption::WriteWithResponse;
            try {
                auto result = ci.characteristic.WriteValueAsync(
                    BytesToBuffer(cmd), writeType).get();
                if (result == GattCommunicationStatus::Success) {
                    std::cout << "  Sent cmd to " << GuidToString(ci.characteristic.Uuid())
                              << ": " << BytesToHex(cmd) << "\n";
                    logFile << "TX " << GuidToString(ci.characteristic.Uuid())
                            << " <- " << BytesToHex(cmd) << "\n";
                    sentAny = true;
                    // Small delay between commands
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }
            } catch (...) { }
        }
    }

    if (sentAny)
        std::cout << "\nSent data request commands to band.\n";
    else
        std::cout << "\nNo writable characteristics accepted commands.\n";

    // 6. Wait for data to arrive
    std::cout << "\nListening for data (30s, or press Enter to stop)...\n";
    logFile.flush();

    // Listen with timeout using a background thread for stdin
    std::atomic<bool> stopFlag{false};
    std::thread inputThread([&stopFlag]() {
        std::cin.get();
        stopFlag = true;
    });
    inputThread.detach();

    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!stopFlag && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    logFile << "=== Session end ===\n";
    logFile.close();

    std::cout << "\nSession complete. Log saved to dafit_ble_log.txt\n";
    return true;
}

// ── FetchBandInfo ───────────────────────────────────────────────────────────

// Known GATT UUIDs for MOYOUNG V2 devices
static constexpr const char* SVC_GENERIC_ACCESS  = "00001800-0000-1000-8000-00805f9b34fb";
static constexpr const char* SVC_DEVICE_INFO     = "0000180a-0000-1000-8000-00805f9b34fb";
static constexpr const char* SVC_BATTERY          = "0000180f-0000-1000-8000-00805f9b34fb";
static constexpr const char* SVC_MOYOUNG_DATA     = "0000feea-0000-1000-8000-00805f9b34fb";
static constexpr const char* SVC_HEART_RATE       = "0000180d-0000-1000-8000-00805f9b34fb";
static constexpr const char* SVC_MOYOUNG_STATUS   = "0000fee7-0000-1000-8000-00805f9b34fb";

static constexpr const char* CHR_DEVICE_NAME     = "00002a00-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_SERIAL          = "00002a25-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_HW_REV          = "00002a27-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_FW_REV          = "00002a28-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_MANUFACTURER    = "00002a29-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_BATTERY_LEVEL   = "00002a19-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_MOY_ACTIVITY    = "0000fee1-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_MOY_WRITE       = "0000fee2-0000-1000-8000-00805f9b34fb";
static constexpr const char* CHR_MOY_NOTIFY      = "0000fee3-0000-1000-8000-00805f9b34fb";

static std::string ReadCharAsString(BluetoothLEDevice const& device, const char* svcUuid, const char* chrUuid)
{
    auto svcResult = device.GetGattServicesForUuidAsync(guid(svcUuid)).get();
    if (svcResult.Status() != GattCommunicationStatus::Success || svcResult.Services().Size() == 0)
        return {};
    auto charResult = svcResult.Services().GetAt(0).GetCharacteristicsForUuidAsync(guid(chrUuid)).get();
    if (charResult.Status() != GattCommunicationStatus::Success || charResult.Characteristics().Size() == 0)
        return {};
    auto readResult = charResult.Characteristics().GetAt(0).ReadValueAsync().get();
    if (readResult.Status() != GattCommunicationStatus::Success)
        return {};
    auto bytes = BufferToBytes(readResult.Value());
    return std::string(bytes.begin(), bytes.end());
}

static std::vector<uint8_t> ReadCharAsBytes(BluetoothLEDevice const& device, const char* svcUuid, const char* chrUuid)
{
    auto svcResult = device.GetGattServicesForUuidAsync(guid(svcUuid)).get();
    if (svcResult.Status() != GattCommunicationStatus::Success || svcResult.Services().Size() == 0)
        return {};
    auto charResult = svcResult.Services().GetAt(0).GetCharacteristicsForUuidAsync(guid(chrUuid)).get();
    if (charResult.Status() != GattCommunicationStatus::Success || charResult.Characteristics().Size() == 0)
        return {};
    auto readResult = charResult.Characteristics().GetAt(0).ReadValueAsync().get();
    if (readResult.Status() != GattCommunicationStatus::Success)
        return {};
    return BufferToBytes(readResult.Value());
}

static bool WriteToChar(BluetoothLEDevice const& device, const char* svcUuid, const char* chrUuid,
                         const std::vector<uint8_t>& data)
{
    auto svcResult = device.GetGattServicesForUuidAsync(guid(svcUuid)).get();
    if (svcResult.Status() != GattCommunicationStatus::Success || svcResult.Services().Size() == 0)
        return false;
    auto charResult = svcResult.Services().GetAt(0).GetCharacteristicsForUuidAsync(guid(chrUuid)).get();
    if (charResult.Status() != GattCommunicationStatus::Success || charResult.Characteristics().Size() == 0)
        return false;
    auto c = charResult.Characteristics().GetAt(0);
    auto writeResult = c.WriteValueAsync(BytesToBuffer(data), GattWriteOption::WriteWithoutResponse).get();
    return writeResult == GattCommunicationStatus::Success;
}

BandInfo FetchBandInfo(uint64_t deviceAddress, int listenSeconds)
{
    init_apartment();
    BandInfo info;
    info.addressStr = FormatAddress(deviceAddress);

    std::cout << "\n  Connecting to " << info.addressStr << " ...\n";

    auto device = BluetoothLEDevice::FromBluetoothAddressAsync(deviceAddress).get();
    if (!device) {
        std::cerr << "  ERROR: Could not connect.\n";
        return info;
    }

    // ── Read device identity ──
    info.name         = WideToUtf8(device.Name());
    std::cout << "  Connected: " << info.name << "\n";
    std::cout << "  Reading device info...";
    info.serial       = ReadCharAsString(device, SVC_DEVICE_INFO, CHR_SERIAL);
    info.hardware     = ReadCharAsString(device, SVC_DEVICE_INFO, CHR_HW_REV);
    info.firmware     = ReadCharAsString(device, SVC_DEVICE_INFO, CHR_FW_REV);
    info.manufacturer = ReadCharAsString(device, SVC_DEVICE_INFO, CHR_MANUFACTURER);
    std::cout << " done\n";

    // ── Battery ──
    std::cout << "  Reading battery...";
    auto battBytes = ReadCharAsBytes(device, SVC_BATTERY, CHR_BATTERY_LEVEL);
    if (!battBytes.empty())
        info.batteryPercent = battBytes[0];
    std::cout << " done\n";

    // ── Activity snapshot (MOYOUNG 0xFEE1) ──
    // Format: 3 bytes steps (LE) | 3 bytes distance_m (LE) | 3 bytes calories (LE)
    std::cout << "  Reading activity data...";
    auto actBytes = ReadCharAsBytes(device, SVC_MOYOUNG_DATA, CHR_MOY_ACTIVITY);
    if (actBytes.size() >= 9) {
        info.steps        = actBytes[0] | (actBytes[1] << 8) | (actBytes[2] << 16);
        info.distanceM    = actBytes[3] | (actBytes[4] << 8) | (actBytes[5] << 16);
        info.caloriesKcal = actBytes[6] | (actBytes[7] << 8) | (actBytes[8] << 16);
    }
    std::cout << " done\n";

    // ── Subscribe to MOYOUNG data notify + HR notify for live data ──
    std::cout << "  Requesting heart rate & health data...";
    std::mutex dataMtx;

    // Subscribe to 0xFEE3 (MOYOUNG notify) and 0xFEE1
    auto subscribeNotify = [&](const char* svcUuid, const char* chrUuid) {
        try {
            auto svcResult = device.GetGattServicesForUuidAsync(guid(svcUuid)).get();
            if (svcResult.Status() != GattCommunicationStatus::Success || svcResult.Services().Size() == 0) return;
            auto charResult = svcResult.Services().GetAt(0).GetCharacteristicsForUuidAsync(guid(chrUuid)).get();
            if (charResult.Status() != GattCommunicationStatus::Success || charResult.Characteristics().Size() == 0) return;
            auto c = charResult.Characteristics().GetAt(0);
            c.WriteClientCharacteristicConfigurationDescriptorAsync(
                GattClientCharacteristicConfigurationDescriptorValue::Notify).get();
            c.ValueChanged([&info, &dataMtx](GattCharacteristic const& sender,
                                              GattValueChangedEventArgs const& args)
            {
                auto bytes = BufferToBytes(args.CharacteristicValue());
                std::lock_guard lk(dataMtx);

                // Store raw packet
                auto now = std::chrono::system_clock::now();
                auto tt = std::chrono::system_clock::to_time_t(now);
                struct tm tmBuf;
                localtime_s(&tmBuf, &tt);
                char timeBuf[16];
                std::strftime(timeBuf, sizeof(timeBuf), "%H:%M:%S", &tmBuf);
                info.rawPackets.push_back({timeBuf, GuidToString(sender.Service().Uuid()), bytes});

                // Parse MOYOUNG response: FE EA <type> <len> <data...>
                if (bytes.size() >= 4 && bytes[0] == 0xFE && bytes[1] == 0xEA) {
                    uint8_t type = bytes[2];
                    if (type == 0x20 && bytes.size() >= 5) {
                        // Health data sub-packet, byte[3]=subtype, byte[4]=value
                        uint8_t sub = bytes[3];
                        if (sub == 0x05 || sub == 0x06) {
                            // Heart rate response
                            info.heartRateBpm = bytes[4];
                        } else if (sub == 0x07) {
                            info.spO2Percent = bytes[4];
                        }
                    }
                }

                // Activity update from FEE1
                if (bytes.size() == 9 && bytes[0] != 0xFE) {
                    info.steps        = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16);
                    info.distanceM    = bytes[3] | (bytes[4] << 8) | (bytes[5] << 16);
                    info.caloriesKcal = bytes[6] | (bytes[7] << 8) | (bytes[8] << 16);
                }

                // Standard BLE Heart Rate format from 0x180D
                if (bytes.size() >= 2 && bytes.size() <= 4) {
                    bool is16bit = bytes[0] & 0x01;
                    int hr = 0;
                    if (is16bit && bytes.size() >= 3)
                        hr = bytes[1] | (bytes[2] << 8);
                    else
                        hr = bytes[1];
                    if (hr > 30 && hr < 220)
                        info.heartRateBpm = hr;
                }
            });
        } catch (...) {}
    };

    subscribeNotify(SVC_MOYOUNG_DATA, CHR_MOY_ACTIVITY);
    subscribeNotify(SVC_MOYOUNG_DATA, CHR_MOY_NOTIFY);
    subscribeNotify(SVC_HEART_RATE, "00002a37-0000-1000-8000-00805f9b34fb");

    // Send request commands to the MOYOUNG write characteristic
    std::vector<std::vector<uint8_t>> cmds = {
        { 0xAB, 0x00, 0x04, 0x00, 0x04, 0x00, 0xFF },  // battery
        { 0xAB, 0x00, 0x04, 0x00, 0x09, 0x00, 0xFF },  // steps
        { 0xAB, 0x00, 0x04, 0x00, 0x0A, 0x00, 0xFF },  // heart rate
        { 0xAB, 0x00, 0x04, 0x00, 0x0B, 0x00, 0xFF },  // blood oxygen
        { 0xAB, 0x00, 0x04, 0x00, 0x10, 0x00, 0xFF },  // sleep
    };

    for (auto& cmd : cmds) {
        WriteToChar(device, SVC_MOYOUNG_DATA, CHR_MOY_WRITE, cmd);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    std::cout << " done\n";

    // Wait for responses
    std::cout << "  Listening for " << listenSeconds << "s...";
    std::this_thread::sleep_for(std::chrono::seconds(listenSeconds));
    std::cout << " done\n";

    return info;
}

}  // namespace DaFit

#endif  // DAFIT_BLE_ENABLED
