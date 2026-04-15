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
#include <format>
#include <iostream>
#include <mutex>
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
            // Avoid duplicates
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
    watcher.Received(token);   // unregister

    std::cout << "Scan complete. Found " << found.size() << " device(s).\n";
    return found;
}

// ── ConnectAndListen ────────────────────────────────────────────────────────

bool ConnectAndListen(uint64_t deviceAddress, DataCallback onData)
{
    init_apartment();

    std::cout << "Connecting to " << FormatAddress(deviceAddress) << " ...\n";

    // 1. Connect
    auto device = BluetoothLEDevice::FromBluetoothAddressAsync(deviceAddress).get();
    if (!device) {
        std::cerr << "ERROR: Could not connect to device.\n";
        return false;
    }
    std::cout << "Connected: " << WideToUtf8(device.Name()) << "\n";

    // 2. Try custom Da Fit service first, then standard Heart Rate
    const guid uuids[] = {
        guid(SERVICE_UUID),              // Da Fit custom service
        guid(STANDARD_HR_SERVICE_UUID),  // Standard HR
    };

    GattDeviceService targetService{nullptr};
    for (auto& uuid : uuids) {
        auto result = device.GetGattServicesForUuidAsync(uuid).get();
        if (result.Status() == GattCommunicationStatus::Success &&
            result.Services().Size() > 0) {
            targetService = result.Services().GetAt(0);
            std::cout << "Found GATT service: " << winrt::to_string(winrt::to_hstring(uuid)) << "\n";
            break;
        }
    }

    if (!targetService) {
        // Fallback: enumerate ALL services and pick ones with Notify characteristics
        std::cout << "Custom service not found. Enumerating all services...\n";
        auto allServices = device.GetGattServicesAsync().get();
        if (allServices.Status() != GattCommunicationStatus::Success) {
            std::cerr << "ERROR: Cannot enumerate GATT services.\n";
            return false;
        }
        for (auto&& svc : allServices.Services()) {
            auto chars = svc.GetCharacteristicsAsync().get();
            if (chars.Status() != GattCommunicationStatus::Success) continue;
            for (auto&& c : chars.Characteristics()) {
                auto props = c.CharacteristicProperties();
                if ((props & GattCharacteristicProperties::Notify) ==
                    GattCharacteristicProperties::Notify) {
                    targetService = svc;
                    break;
                }
            }
            if (targetService) break;
        }
    }

    if (!targetService) {
        std::cerr << "ERROR: No suitable GATT service found on this device.\n";
        return false;
    }

    // 3. Subscribe to every Notify characteristic
    auto charResult = targetService.GetCharacteristicsAsync().get();
    if (charResult.Status() != GattCommunicationStatus::Success) {
        std::cerr << "ERROR: Cannot read characteristics.\n";
        return false;
    }

    int subscribed = 0;
    for (auto&& c : charResult.Characteristics()) {
        auto props = c.CharacteristicProperties();
        if ((props & GattCharacteristicProperties::Notify) !=
            GattCharacteristicProperties::Notify)
            continue;

        auto writeResult = c.WriteClientCharacteristicConfigurationDescriptorAsync(
            GattClientCharacteristicConfigurationDescriptorValue::Notify).get();

        if (writeResult != GattCommunicationStatus::Success) continue;

        c.ValueChanged([&onData](GattCharacteristic const&,
                                  GattValueChangedEventArgs const& args)
        {
            auto buffer = args.CharacteristicValue();
            auto reader = DataReader::FromBuffer(buffer);
            std::vector<uint8_t> bytes(reader.UnconsumedBufferLength());
            reader.ReadBytes(bytes);
            if (onData) onData(bytes);
        });

        ++subscribed;
    }

    std::cout << "Subscribed to " << subscribed << " notification characteristic(s).\n";
    if (subscribed == 0) {
        std::cerr << "WARNING: No notify characteristics found.\n";
        return false;
    }

    std::cout << "Listening for data... Press Enter to stop.\n";
    std::cin.get();

    return true;
}

}  // namespace DaFit

#endif  // DAFIT_BLE_ENABLED
