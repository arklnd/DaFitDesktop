#ifdef DAFIT_SQLITE_ENABLED

#include "DbReader.h"
#include <sqlite3.h>
#include <iostream>

namespace DaFit {

// ── Helpers ─────────────────────────────────────────────────────────────────

static sqlite3* OpenDb(const std::string& path)
{
    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr);
    if (rc != SQLITE_OK) {
        std::cerr << "SQLite error: " << sqlite3_errmsg(db) << "\n";
        sqlite3_close(db);
        return nullptr;
    }
    return db;
}

// ── ListTables ──────────────────────────────────────────────────────────────

std::vector<std::string> ListTables(const std::string& dbPath)
{
    std::vector<std::string> tables;
    sqlite3* db = OpenDb(dbPath);
    if (!db) return tables;

    const char* sql = "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name;";
    sqlite3_stmt* stmt = nullptr;

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const char* name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            if (name) tables.emplace_back(name);
        }
    }

    sqlite3_finalize(stmt);
    sqlite3_close(db);
    return tables;
}

// ── ReadSteps ───────────────────────────────────────────────────────────────

std::vector<DbStepRecord> ReadSteps(const std::string& dbPath)
{
    std::vector<DbStepRecord> records;
    sqlite3* db = OpenDb(dbPath);
    if (!db) return records;

    // Common table/column names across Da Fit database versions
    const char* queries[] = {
        "SELECT date, step_count, distance, calories FROM step_data ORDER BY date;",
        "SELECT date, steps, distance, calories FROM daily_activity ORDER BY date;",
        "SELECT date, step_count, distance_meters, calories_kcal FROM steps ORDER BY date;",
    };

    for (auto sql : queries) {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            sqlite3_finalize(stmt);
            continue;
        }

        while (sqlite3_step(stmt) == SQLITE_ROW) {
            DbStepRecord r;
            const char* d = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.date          = d ? d : "";
            r.stepCount     = sqlite3_column_int(stmt, 1);
            r.distanceMeters= sqlite3_column_int(stmt, 2);
            r.caloriesKcal  = sqlite3_column_int(stmt, 3);
            records.push_back(r);
        }
        sqlite3_finalize(stmt);

        if (!records.empty()) break;  // found a working query
    }

    sqlite3_close(db);
    return records;
}

// ── ReadHeartRate ────────────────────────────────────────────────────────────

std::vector<DbHeartRateRecord> ReadHeartRate(const std::string& dbPath)
{
    std::vector<DbHeartRateRecord> records;
    sqlite3* db = OpenDb(dbPath);
    if (!db) return records;

    const char* queries[] = {
        "SELECT datetime, heart_rate FROM heart_rate_data ORDER BY datetime;",
        "SELECT timestamp, bpm FROM heart_rate ORDER BY timestamp;",
        "SELECT time, hr FROM hr_data ORDER BY time;",
    };

    for (auto sql : queries) {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            sqlite3_finalize(stmt);
            continue;
        }

        while (sqlite3_step(stmt) == SQLITE_ROW) {
            DbHeartRateRecord r;
            const char* d = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.datetime = d ? d : "";
            r.bpm      = sqlite3_column_int(stmt, 1);
            records.push_back(r);
        }
        sqlite3_finalize(stmt);

        if (!records.empty()) break;
    }

    sqlite3_close(db);
    return records;
}

// ── ReadSleep ───────────────────────────────────────────────────────────────

std::vector<DbSleepRecord> ReadSleep(const std::string& dbPath)
{
    std::vector<DbSleepRecord> records;
    sqlite3* db = OpenDb(dbPath);
    if (!db) return records;

    const char* queries[] = {
        "SELECT date, light_sleep, deep_sleep, rem_sleep, total_sleep FROM sleep_data ORDER BY date;",
        "SELECT date, light_min, deep_min, rem_min, total_min FROM sleep ORDER BY date;",
    };

    for (auto sql : queries) {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
            sqlite3_finalize(stmt);
            continue;
        }

        while (sqlite3_step(stmt) == SQLITE_ROW) {
            DbSleepRecord r;
            const char* d = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            r.date         = d ? d : "";
            r.lightMinutes = sqlite3_column_int(stmt, 1);
            r.deepMinutes  = sqlite3_column_int(stmt, 2);
            r.remMinutes   = sqlite3_column_int(stmt, 3);
            r.totalMinutes = sqlite3_column_int(stmt, 4);
            records.push_back(r);
        }
        sqlite3_finalize(stmt);

        if (!records.empty()) break;
    }

    sqlite3_close(db);
    return records;
}

}  // namespace DaFit

#endif  // DAFIT_SQLITE_ENABLED
