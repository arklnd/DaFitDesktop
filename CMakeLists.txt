cmake_minimum_required(VERSION 3.20)
project(DaFitDesktop LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── Options ──────────────────────────────────────────────────────────────────
option(DAFIT_ENABLE_BLE    "Build with Bluetooth LE support (requires Windows 10+ SDK)" ON)
option(DAFIT_ENABLE_SQLITE "Build with SQLite database reader"                          ON)

# ── Sources ──────────────────────────────────────────────────────────────────
set(SOURCES
    src/main.cpp
    src/DaFitProtocol.cpp
)

if(DAFIT_ENABLE_BLE)
    list(APPEND SOURCES src/BleScanner.cpp)
endif()

if(DAFIT_ENABLE_SQLITE)
    list(APPEND SOURCES src/DbReader.cpp)
endif()

add_executable(DaFitDesktop ${SOURCES})

target_include_directories(DaFitDesktop PRIVATE ${CMAKE_SOURCE_DIR}/include)

# ── BLE / WinRT ──────────────────────────────────────────────────────────────
if(DAFIT_ENABLE_BLE)
    target_compile_definitions(DaFitDesktop PRIVATE DAFIT_BLE_ENABLED)
    # C++/WinRT headers are part of the Windows SDK (10.0.17763+)
    target_link_libraries(DaFitDesktop PRIVATE windowsapp)
endif()

# ── SQLite ───────────────────────────────────────────────────────────────────
if(DAFIT_ENABLE_SQLITE)
    target_compile_definitions(DaFitDesktop PRIVATE DAFIT_SQLITE_ENABLED)

    # Try system-installed SQLite first, fall back to bundled
    find_package(SQLite3 QUIET)
    if(SQLite3_FOUND)
        target_link_libraries(DaFitDesktop PRIVATE SQLite::SQLite3)
    else()
        message(STATUS "SQLite3 not found – using bundled sqlite3.c (download it from https://sqlite.org/download.html)")
        if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/sqlite3.c")
            target_sources(DaFitDesktop PRIVATE third_party/sqlite3.c)
            target_include_directories(DaFitDesktop PRIVATE ${CMAKE_SOURCE_DIR}/third_party)
        else()
            message(FATAL_ERROR "Place sqlite3.c and sqlite3.h in third_party/ or install SQLite3 system-wide.")
        endif()
    endif()
endif()
