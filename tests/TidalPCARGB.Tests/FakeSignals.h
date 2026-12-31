#pragma once
#include "engine/Signals.h"

#include <algorithm>
#include <mutex>
#include <set>

// Music and temperatures that a test sets itself.
class FakeSignals final : public tidal::Signals {
public:
    tidal::SoundLevels Sound() override
    {
        const std::scoped_lock lock(mutex_);
        asked_.insert("sound");
        return sound_;
    }
    std::optional<double> Temperature(std::string_view sensor) override
    {
        const std::scoped_lock lock(mutex_);
        asked_.insert(std::string(sensor));
        const auto found = temperatures_.find(std::string(sensor));
        return found == temperatures_.end() ? std::nullopt : std::optional(found->second);
    }
    tidal::ScreenColors Screen() override
    {
        const std::scoped_lock lock(mutex_);
        asked_.insert("screen");
        return screen_;
    }
    bool ReceiveScreen(std::span<const tidal::Rgb> colors) override
    {
        const std::scoped_lock lock(mutex_);
        if (!colors.empty()) std::ranges::copy(colors, screen_.cells.begin());
        return !colors.empty();
    }
    std::vector<tidal::SensorInfo> Sensors() override
    {
        return {{.id = "cpu", .name = "CPU", .coolAt = 40, .hotAt = 80, .problem = "Too shy"}, {.id = "gpu", .name = "Graphics card"}};
    }
    tidal::SignalReadings Readings() const override
    {
        const std::scoped_lock lock(mutex_);
        return {.temperatures = temperatures_, .loudness = sound_.loudness, .screen = true};
    }

    void Set(const std::string& sensor, double temperature)
    {
        const std::scoped_lock lock(mutex_);
        temperatures_[sensor] = temperature;
    }
    void Play(const tidal::SoundLevels& sound)
    {
        const std::scoped_lock lock(mutex_);
        sound_ = sound;
    }
    // What the lights wanted to know since the last call
    std::set<std::string> TakeAsked()
    {
        const std::scoped_lock lock(mutex_);
        return std::exchange(asked_, {});
    }

private:
    mutable std::mutex mutex_;
    std::map<std::string, double> temperatures_;
    tidal::SoundLevels sound_;
    std::set<std::string> asked_;
    tidal::ScreenColors screen_;
};
