#pragma once
#include "engine/ScriptEffects.h"

#include <atomic>
#include <mutex>
#include <string>

// Two scripts: "test", which shows its last color, and "broken".
class FakeScripts final : public tidal::ScriptEffects {
public:
    std::vector<tidal::ScriptInfo> List() const override { return {*Find("broken"), *Find("test")}; }
    std::optional<tidal::ScriptInfo> Find(std::string_view id) const override
    {
        if (id == "broken") return tidal::ScriptInfo{.id = "broken", .name = "Broken", .problem = "Too bad"};
        if (id != "test") return std::nullopt;
        return tidal::ScriptInfo{.id = "test",
                                 .name = "Test",
                                 .author = "Somebody",
                                 .colors = colors,
                                 .sound = sound,
                                 .preview = {{1, 2, 3}, {255, 0, 0}},
                                 .problem = stopped ? "Stopped" : ""};
    }
    std::string Folder() const override { return "C:\\Effects"; }
    std::optional<std::vector<tidal::Rgb>> Render(const tidal::ZoneSettings& settings, const std::string& zone,
                                                  std::span<const tidal::LedInfo> leds, double, double,
                                                  const tidal::SoundLevels& levels, const tidal::ScreenColors&) override
    {
        const std::scoped_lock lock(mutex_);
        lastZone_ = zone;
        lastBass_ = levels.bass;
        if (stopped) return std::nullopt;
        return std::vector<tidal::Rgb>(leds.size(), settings.colors.back());
    }

    std::string LastZone() const
    {
        const std::scoped_lock lock(mutex_);
        return lastZone_;
    }
    double LastBass() const
    {
        const std::scoped_lock lock(mutex_);
        return lastBass_;
    }

    std::atomic<int> colors = 2;
    std::atomic<bool> sound = false;
    std::atomic<bool> stopped = false;

private:
    mutable std::mutex mutex_;
    std::string lastZone_;
    double lastBass_ = 0;
};
