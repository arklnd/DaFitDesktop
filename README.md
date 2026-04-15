# DaFitDesktop

A Windows C++ application to fetch health data from **Da Fit** compatible smart bands (MO YOUNG / CRREPA devices).

## Two Operating Modes

### 1. BLE Mode (Direct Bluetooth LE)
Connects directly to your smart band via Windows Bluetooth LE, subscribes to GATT notifications, and parses incoming health data packets in real time.

**Protocol:** Da Fit bands use a `Header–Command–Payload` format:
- `0x5A` = Band → Phone (health data)
- `0xAB` = Phone → Band (commands)
- Custom Service UUID: `000018d0-0000-1000-8000-00805f9b34fb`

### 2. DB Mode (SQLite Database Extraction)
Reads a Da Fit SQLite database pulled from an Android device via ADB. Extracts steps, heart rate, and sleep records.

## Prerequisites

- **Windows 10/11** with Bluetooth LE adapter
- **Visual Studio 2022** with "Desktop development with C++" and "Universal Windows Platform development" workloads
- **CMake 3.20+**
- **SQLite3** (optional, for DB mode — or place `sqlite3.c` + `sqlite3.h` in `third_party/`)

## Building

```powershell
mkdir build
cd build
cmake .. -G "Visual Studio 17 2022"
cmake --build . --config Release
```

To disable BLE or SQLite support:
```powershell
cmake .. -DDAFIT_ENABLE_BLE=OFF        # Disable Bluetooth LE
cmake .. -DDAFIT_ENABLE_SQLITE=OFF     # Disable SQLite reader
```

## Usage

```
# Scan for nearby BLE devices (disconnect band from phone first!)
DaFitDesktop.exe scan

# Connect to a band and stream live data
DaFitDesktop.exe ble AA:BB:CC:DD:EE:FF

# Read a pulled Da Fit database
DaFitDesktop.exe db dafit_data.db

# List all tables in the database (for exploration)
DaFitDesktop.exe db dafit_data.db tables
```

## Pulling the Database from Android (requires root)

```bash
adb shell su -c "cp /data/data/com.crrepa.band.dafit/databases/*.db /sdcard/"
adb pull /sdcard/dafit_data.db .
```

## Finding Your Band's BLE UUIDs

1. Install **nRF Connect** (Android/iOS) or **Bluetooth LE Explorer** (Windows Store)
2. Connect to your band
3. Look for services with **Notify** characteristics
4. Trigger a heart rate test — observe which UUID starts sending hex data
5. Use that UUID in the code (update `SERVICE_UUID` in `DaFitProtocol.h`)

## Data Packet Examples

| Raw Bytes | Meaning |
|-----------|---------|
| `5A 0A 78` | Heart Rate: 120 BPM |
| `5A 0B 62` | Blood Oxygen: 98% |
| `5A 20 4B 01` | Battery: 75%, charging |

## Project Structure

```
DaFitDesktop/
├── CMakeLists.txt
├── README.md
├── include/
│   ├── BleScanner.h        # BLE device discovery & connection
│   ├── DaFitProtocol.h     # Packet parsing & data structures
│   └── DbReader.h          # SQLite database reader
├── src/
│   ├── main.cpp            # CLI entry point
│   ├── BleScanner.cpp      # WinRT Bluetooth LE implementation
│   ├── DaFitProtocol.cpp   # Protocol parser
│   └── DbReader.cpp        # SQLite queries
└── third_party/            # Place sqlite3.c + sqlite3.h here
```
