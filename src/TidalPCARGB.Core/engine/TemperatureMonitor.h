#pragma once
#include "devices/TemperatureSensors.h"
#include "engine/Signals.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace tidal {

// Measures temperatures once per second, but only those that somebody asks for.
class TemperatureMonitor {
public:
    using Find = std::function<std::vector<TemperatureSensor>()>;

    // Tests use shorter times.
    struct Times {
        std::chrono::milliseconds measure{1000};
        std::chrono::milliseconds smooth{1500};      // After this time, two thirds of a change are visible.
        std::chrono::milliseconds stillWanted{5000}; // Effects ask many times per second.
        std::chrono::milliseconds searchPause{10000};
    };

    // `find` runs on a thread of its own, when somebody asks for the first time and when a sensor is missing.
    // `changed` is called from there when the list of sensors has changed.
    TemperatureMonitor(Find find, std::function<void()> changed, const Times& times);
    ~TemperatureMonitor();
    TemperatureMonitor(const TemperatureMonitor&) = delete;
    TemperatureMonitor& operator=(const TemperatureMonitor&) = delete;

    // Starts to measure if necessary, and returns at once. The value moves softly from one measurement to the
    // next, because the CPU temperature alone jumps up and down all the time. Empty when it is not known.
    std::optional<double> Temperature(std::string_view sensor);

    // Waits until the first search is over, but only for a moment. Later calls return at once and let it look
    // for new ones in the background.
    std::vector<SensorInfo> Sensors();
    std::map<std::string, double> Readings() const;

    void Stop(); // After this, `changed` is not called any more.

private:
    using Clock = std::chrono::steady_clock;

    struct Reading {
        Clock::time_point asked;
        Clock::time_point changed; // When `target` was measured
        double start = 0;          // What was shown then
        std::optional<double> target;
        int failures = 0;

    };

    void Run(std::stop_token stop);
    void Search();

    // With the mutex held
    bool IsSearchDue() const;
    bool IsWanted(const Reading& reading, Clock::time_point now) const;
    std::optional<double> Value(const Reading& reading, Clock::time_point now) const;
    void Store(Reading& reading, std::optional<double> value) const;
    std::vector<std::string> Wanted();

    const Find find_;
    const std::function<void()> onChange_;
    const Times times_;
    std::vector<TemperatureSensor> sensors_; // Used only by `thread_`

    mutable std::mutex mutex_;
    std::condition_variable_any wake_;
    std::condition_variable searchDone_;
    std::vector<SensorInfo> infos_;                        // This and the rest are guarded by mutex_.
    std::map<std::string, Reading, std::less<>> readings_; // Of the sensors that somebody asked for
    std::optional<Clock::time_point> searched_;
    bool searchAsked_ = false;
    bool newReading_ = false;
    std::jthread thread_; // Last, so that it stops before the rest goes away.
};

} // namespace tidal
