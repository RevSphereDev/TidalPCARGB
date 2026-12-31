#pragma once
#include "devices/LightingDevice.h"
#include "engine/ScriptEffects.h"
#include "engine/Settings.h"
#include "engine/Signals.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tidal {

struct DeviceStatus {
    DeviceInfo info;                  // Strips have their current LED count
    Trust trust;
    std::vector<ZoneSettings> lights; // One per zone, in the same order
    bool enabled = true;
    bool responding = true;
};

struct EngineStatus {
    bool on = true;
    int brightness = 100;
    std::vector<DeviceStatus> devices;
};

// Shown instead of the user's lighting for a short time, so that the user can check the lights.
struct TestPattern {
    enum class Kind { Color, Moving, Blink };
    Kind kind = Kind::Color;
    Rgb color;        // For Color: on every LED
    std::string zone; // For Blink: this zone blinks white, and the others are dark
};

// What one device shows right now.
struct DeviceColors {
    std::string id;
    Frame colors;
};

// Runs the effects and sends the colors to the devices.
//
// Every device has its own thread, so a slow one (memory) never holds up a fast one (keyboard).
// All functions can be called from any thread.
class LightingEngine {
public:
    // Called without any lock held, but from engine threads: they must not block.
    struct Events {
        std::function<void()> devicesChanged; // Added, removed, or (no longer) responding
        std::function<void()> settingsChanged;
    };

    // Stands for "every device" or "every zone" below.
    static constexpr std::string_view kAll = "*";

    // `signals` is what the lights can follow, and `scripts` are more effects. Both must outlive the engine. Without
    // them, the lights follow nothing, and a script looks like the Tide.
    explicit LightingEngine(Settings settings, Events events = {}, Signals* signals = nullptr,
                            ScriptEffects* scripts = nullptr);
    ~LightingEngine(); // Gives all lights back to their firmware.
    LightingEngine(const LightingEngine&) = delete;
    LightingEngine& operator=(const LightingEngine&) = delete;

    void AddDevice(std::unique_ptr<LightingDevice> device, Trust trust = {});
    void RemoveDevice(std::string_view id);
    std::vector<std::string> DeviceIds() const;

    // Devices that failed several times in a row, for example because they were unplugged. The
    // engine has given up on them; they have to be removed and opened again.
    std::vector<std::string> LostDevices() const;

    EngineStatus Status() const;
    std::vector<DeviceColors> Colors() const;
    Settings CurrentSettings() const;

    // These return false when there is no such device or zone.
    bool EditZones(std::string_view device, std::string_view zone, const std::function<void(ZoneSettings&)>& edit);
    bool SetLedCount(std::string_view device, std::string_view zone, int count);
    bool SetDeviceEnabled(std::string_view device, bool enabled);

    // Shows a pattern for a while, whatever is set. The settings stay as they are.
    bool ShowTest(std::string_view device, const TestPattern& pattern, std::chrono::milliseconds time);
    bool EndTest(std::string_view device);

    void SetMaster(bool on, int brightness);
    void SetMemoryEnabled(bool enabled);

    // Has to be called when a script has changed.
    void ScriptsChanged();

    // Remembers that the user wants a device that is not here yet.
    void EnableNewDevice(std::string_view id);

private:
    using Clock = std::chrono::steady_clock;
    struct Worker;
    struct Scene;
    struct SceneZone;

    void Run(Worker& worker);
    Scene CopyScene(const Worker& worker) const;
    Frame Draw(const Scene& scene, Clock::time_point now) const;
    std::vector<Rgb> DrawZone(const SceneZone& zone, double seconds) const;
    void StopWorker(std::unique_ptr<Worker> worker);
    void SetHealth(Worker& worker, bool responding, bool lost);
    double SecondsSinceStart(Clock::time_point now) const;

    const Events events_;
    Signals* const signals_;
    ScriptEffects* const scripts_;
    const Clock::time_point start_ = Clock::now();

    mutable std::mutex mutex_;
    Settings settings_;
    std::map<std::string, std::unique_ptr<Worker>, std::less<>> workers_;
};

} // namespace tidal
