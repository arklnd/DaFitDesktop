#pragma once
#ifdef DAFIT_SQLITE_ENABLED

#include <string>
#include <vector>

namespace DaFit {

struct DbStepRecord {
    std::string date;
    int stepCount;
    int distanceMeters;
    int caloriesKcal;
};

struct DbHeartRateRecord {
    std::string datetime;
    int bpm;
};

struct DbSleepRecord {
    std::string date;
    int lightMinutes;
    int deepMinutes;
    int remMinutes;
    int totalMinutes;
};

/// Open a Da Fit SQLite database pulled from an Android device and read
/// step data.  Returns empty vector on failure.
std::vector<DbStepRecord> ReadSteps(const std::string& dbPath);

/// Read heart-rate log entries.
std::vector<DbHeartRateRecord> ReadHeartRate(const std::string& dbPath);

/// Read sleep records.
std::vector<DbSleepRecord> ReadSleep(const std::string& dbPath);

/// List all table names in the database (useful for exploring unknown schemas).
std::vector<std::string> ListTables(const std::string& dbPath);

}  // namespace DaFit

#endif  // DAFIT_SQLITE_ENABLED
