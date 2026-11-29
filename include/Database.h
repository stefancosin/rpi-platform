#ifndef RPI_PLATFORM_DATABASE_H
#define RPI_PLATFORM_DATABASE_H

#include <SQLiteCpp/SQLiteCpp.h>
#include <mutex>
#include <string>
#include <vector>

#define DB_PATH                         "/var/lib/rpi-platform/rpi-platform.db"
#define SENSOR_READINGS_DEFAULT_LIMIT   50

// One row from the sensors table //
struct SensorReading {
    int         id;         ///< Auto-incremented primary key, unique per reading
    std::string name;       ///< Sensor name the value came from (e.g. "temperature")
    double      value;      ///< Measured value
    std::string timestamp;  ///< Time the row was inserted (UTC, "YYYY-MM-DD HH:MM:SS")
};

class Database {
public:
    explicit Database(const std::string& rDbPath);
    ~Database() = default;

    /// Non-copyable
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    /// Non-movable
    Database(Database&&) = delete;
    Database& operator=(Database&&) = delete;

    int createSchema();
    int insertSensorReading(const std::string& rName, double value);
    int getLatestSensorReadings(std::vector<SensorReading>& rOutReadings,
                                int limit = SENSOR_READINGS_DEFAULT_LIMIT);
    int setPeripheralState(const std::string& rName, const std::string& rState);
    int getPeripheralState(const std::string& rName, std::string& rOutState);

private:
    SQLite::Database db_;
    std::mutex mutex_;
};

#endif /* RPI_PLATFORM_DATABASE_H */
