#include "engine/TemperatureMonitor.h"

#include "common/Log.h"

#include <algorithm>
#include <cmath>

namespace tidal {

namespace {

using namespace std::chrono_literals;

constexpr auto kLongestFirstSearch = 1s;
constexpr int kMaxFailures = 5; // One failure means little: another program may just use the same chip.

} // namespace

TemperatureMonitor::TemperatureMonitor(Find find, std::function<void()> changed, const Times& times)
    : find_(std::move(find)),
      onChange_(std::move(changed)),
      times_(times),
      thread_([this](std::stop_token stop) { Run(stop); })
{
}

TemperatureMonitor::~TemperatureMonitor() = default;

bool TemperatureMonitor::IsWanted(const Reading& reading, Clock::time_point now) const
{
    return now - reading.asked < times_.stillWanted;
}

std::optional<double> TemperatureMonitor::Value(const Reading& reading, Clock::time_point now) const
{
    if (!reading.target) return std::nullopt;
    const double age = std::chrono::duration<double>(now - reading.changed) / times_.smooth;
    return *reading.target + (reading.start - *reading.target) * std::exp(-age);
}

void TemperatureMonitor::Store(Reading& reading, std::optional<double> value) const
{
    if (!value) {
        if (++reading.failures >= kMaxFailures) reading.target.reset();
        return;
    }
    const auto now = Clock::now();
    reading.failures = 0;
    reading.start = Value(reading, now).value_or(*value);
    reading.target = value;
    reading.changed = now;
}

std::optional<double> TemperatureMonitor::Temperature(std::string_view sensor)
{
    const std::scoped_lock lock(mutex_);
    const auto now = Clock::now(); // With the lock, so that it is never before the last measurement.
    auto reading = readings_.find(sensor);
    if (reading == readings_.end()) {
        reading = readings_.emplace(sensor, Reading{.asked = now}).first;
        newReading_ = true;
        wake_.notify_all();
    }
    reading->second.asked = now;
    return Value(reading->second, now);
}

std::vector<SensorInfo> TemperatureMonitor::Sensors()
{
    std::unique_lock lock(mutex_);
    searchAsked_ = true;
    wake_.notify_all();
    searchDone_.wait_for(lock, kLongestFirstSearch, [this] { return searched_.has_value(); });
    return infos_;
}

std::map<std::string, double> TemperatureMonitor::Readings() const
{
    const std::scoped_lock lock(mutex_);
    const auto now = Clock::now(); // With the lock, so that it is never before the last measurement.
    std::map<std::string, double> values;
    for (const auto& [id, reading] : readings_) {
        const std::optional<double> value = Value(reading, now);
        if (value && IsWanted(reading, now)) values[id] = *value;
    }
    return values;
}

void TemperatureMonitor::Stop()
{
    thread_.request_stop();
    if (thread_.joinable()) thread_.join();
}

bool TemperatureMonitor::IsSearchDue() const
{
    return searchAsked_ && (!searched_ || Clock::now() - *searched_ > times_.searchPause);
}

std::vector<std::string> TemperatureMonitor::Wanted()
{
    const auto now = Clock::now();
    std::erase_if(readings_, [&](const auto& entry) { return !IsWanted(entry.second, now); });
    std::vector<std::string> wanted;
    for (const auto& [id, reading] : readings_) wanted.push_back(id);
    return wanted;
}

void TemperatureMonitor::Run(std::stop_token stop)
{
    for (;;) {
        std::vector<std::string> wanted;
        bool search = false;
        {
            std::unique_lock lock(mutex_);
            if (!wake_.wait(lock, stop, [this] { return !readings_.empty() || IsSearchDue(); })) return;
            wanted = Wanted();
            newReading_ = false;
            search = IsSearchDue() || (!searched_ && !wanted.empty());
        }
        if (search) Search();

        bool missing = false;
        for (const std::string& id : wanted) {
            const auto sensor = std::ranges::find(sensors_, id, &TemperatureSensor::id);
            const bool readable = sensor != sensors_.end() && sensor->read;
            const std::optional<double> value = readable ? sensor->read() : std::nullopt;

            const std::scoped_lock lock(mutex_);
            Reading& reading = readings_.find(id)->second; // Only this thread removes readings.
            Store(reading, value);
            missing = missing || !reading.target;
        }

        std::unique_lock lock(mutex_);
        searchAsked_ = searchAsked_ || missing; // The graphics driver may have been restarted, for example.
        if (!wanted.empty()) wake_.wait_for(lock, stop, times_.measure, [this] { return newReading_; });
    }
}

void TemperatureMonitor::Search()
{
    sensors_ = find_();
    std::vector<SensorInfo> infos;
    for (const TemperatureSensor& sensor : sensors_) {
        infos.push_back({.id = sensor.id,
                         .name = sensor.name,
                         .coolAt = sensor.coolAt,
                         .hotAt = sensor.hotAt,
                         .problem = sensor.problem});
    }
    {
        const std::scoped_lock lock(mutex_);
        searched_ = Clock::now();
        searchAsked_ = false;
        searchDone_.notify_all();
        if (infos == infos_) return;
        infos_ = infos;
    }
    for (const SensorInfo& info : infos) {
        if (info.problem.empty()) {
            LogInfo("Found a temperature: {} ({})", info.name, info.id);
        } else {
            LogWarning("No temperature of the {}: {}", info.name, info.problem);
        }
    }
    if (onChange_) onChange_();
}

} // namespace tidal
