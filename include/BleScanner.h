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

struct BandInfo {
    // Identity
    std::string  name;
    std::string  addressStr;
    std::string  serial;
    std::string  hardware;
    std::string  firmware;
    std::string  manufacturer;

    // Battery
    int          batteryPercent = -1;

    // Activity (from MOYOUNG 0xFEE1 snapshot)
    int          steps       = -1;
    int          distanceM   = -1;   // meters
    int          caloriesKcal= -1;

    // Heart rate (from FEEA response or 0x180D)
    int          heartRateBpm = -1;

    // SpO2 / blood oxygen
    int          spO2Percent  = -1;

    // Raw packets captured during session
    struct RawPacket {
        std::string timestamp;
        std::string serviceUuid;
        std::vector<uint8_t> bytes;
    };
    std::vector<RawPacket> rawPackets;
};

/// Callback invoked for every BLE notification received from the band.
using DataCallback = std::function<void(const std::vector<uint8_t>&)>;

/// Callback invoked when a BLE device is discovered during scanning.
using DeviceFoundCallback = std::function<void(const DiscoveredDevice&)>;

/// Scan for nearby BLE devices for `timeoutSeconds`.
std::vector<DiscoveredDevice> ScanForDevices(int timeoutSeconds,
                                             DeviceFoundCallback onFound = nullptr);

/// Connect to a band, enumerate services, send data request commands,
/// listen for responses, and return all collected info.
BandInfo FetchBandInfo(uint64_t deviceAddress, int listenSeconds = 15);

/// Connect to a band by Bluetooth address, subscribe to GATT notifications,
/// and call `onData` whenever the band sends a data packet.
bool ConnectAndListen(uint64_t deviceAddress, DataCallback onData);

/// Format a raw 6-byte Bluetooth address as "AA:BB:CC:DD:EE:FF".
std::string FormatAddress(uint64_t addr);

}  // namespace DaFit

#endif  // DAFIT_BLE_ENABLED
