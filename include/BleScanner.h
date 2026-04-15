#pragma once
#ifdef DAFIT_BLE_ENABLED

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace DaFit {

struct DiscoveredDevice {
    std::string  name;
    uint64_t     address;       // raw Bluetooth address
    std::string  addressStr;    // "AA:BB:CC:DD:EE:FF"
    int16_t      rssi;
};

/// Callback invoked for every BLE notification received from the band.
using DataCallback = std::function<void(const std::vector<uint8_t>&)>;

/// Callback invoked when a BLE device is discovered during scanning.
using DeviceFoundCallback = std::function<void(const DiscoveredDevice&)>;

/// Scan for nearby BLE devices for `timeoutSeconds`.
/// Calls `onFound` for each device discovered.  Returns all found devices.
std::vector<DiscoveredDevice> ScanForDevices(int timeoutSeconds,
                                             DeviceFoundCallback onFound = nullptr);

/// Connect to a band by Bluetooth address, subscribe to GATT notifications,
/// and call `onData` whenever the band sends a data packet.
/// Blocks until the connection is closed or an error occurs.
bool ConnectAndListen(uint64_t deviceAddress, DataCallback onData);

/// Format a raw 6-byte Bluetooth address as "AA:BB:CC:DD:EE:FF".
std::string FormatAddress(uint64_t addr);

}  // namespace DaFit

#endif  // DAFIT_BLE_ENABLED
