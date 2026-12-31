#include "engine/LightingEngine.h"

#include "common/Log.h"
#include "common/Win32.h"

#include <algorithm>
#include <thread>

namespace tidal {

namespace {

using namespace std::chrono_literals;

constexpr auto kBlink = 250ms;
constexpr auto kRetryDelay = 1s;
constexpr int kMaxFailures = 3;

Frame ForLeds(Frame frame)
{
    for (std::vector<Rgb>& zone : frame) std::ranges::transform(zone, zone.begin(), ForLed);
    return frame;
}

void Notify(const std::function<void()>& callback)
{
    if (callback) callback();
}

// Sleeps until a point in time, but can be woken early. Plain Windows waits are only accurate to
// 15 ms, which makes animations stutter, so this uses a high-resolution timer.
class FrameTimer {
public:
    explicit FrameTimer(HANDLE wake)
        : wake_(wake), timer_(::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                       TIMER_ALL_ACCESS))
    {
    }

    void WaitUntil(std::chrono::steady_clock::time_point when) const
    {
        const auto left = when - std::chrono::steady_clock::now();
        if (left <= 0ns) return;

        // Negative means "from now on", in steps of 100 ns.
        LARGE_INTEGER due{.QuadPart = -(left / 100ns)};
        if (!timer_ || !::SetWaitableTimer(timer_.get(), &due, 0, nullptr, nullptr, FALSE)) {
            ::WaitForSingleObject(wake_, static_cast<DWORD>(left / 1ms) + 1);
            return;
        }
        const HANDLE handles[]{wake_, timer_.get()};
        ::WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    }

    void WaitForWake() const { ::WaitForSingleObject(wake_, INFINITE); }

private:
    HANDLE wake_;
    UniqueHandle timer_;
};

} // namespace

// Everything except `device`, `wake` and `thread` is guarded by the engine's mutex.
struct LightingEngine::Worker {
    std::unique_ptr<LightingDevice> device; // Used only by `thread`.
    DeviceInfo info;
    Trust trust;
    std::vector<double> phases; // Per zone. Added to its cycle count, to keep it steady when the speed changes.
    Frame shown;
    bool responding = true;
    bool lost = false;
    bool stop = false;
    uint64_t revision = 1; // Goes up with every change that the thread has to notice.
    TestPattern test;
    Clock::time_point testUntil{};

    UniqueHandle wake{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::thread thread;

    void Changed()
    {
        ++revision;
        ::SetEvent(wake.get());
    }
};

struct LightingEngine::SceneZone {
    std::string id;
    std::string name; // With the device, so it is the only one on this PC
    std::vector<LedInfo> leds;
    ZoneSettings light;
    double phase = 0;
    bool resizable = false;
    // What the effect needs
    int colors = 0;
    bool animated = false;
    bool sound = false;
    bool screen = false;

    // Whether the colors come from the music or a temperature. Effects without colors never follow anything.
    bool Follows() const { return colors > 0 && !light.follow.empty(); }
};

// A copy of all that is needed to draw, so that drawing and sending run without the lock.
struct LightingEngine::Scene {
    uint64_t revision = 0;
    bool enabled = true;
    bool on = true;
    double brightness = 1;
    std::vector<SceneZone> zones;
    TestPattern test;
    Clock::time_point testUntil{};

    bool Animated() const
    {
        return on && std::ranges::any_of(zones, [](const SceneZone& zone) {
            return zone.animated || zone.sound || zone.screen || zone.Follows();
        });
    }
};

LightingEngine::LightingEngine(Settings settings, Events events, Signals* signals, ScriptEffects* scripts)
    : events_(std::move(events)), signals_(signals), scripts_(scripts), settings_(std::move(settings))
{
}

LightingEngine::~LightingEngine()
{
    std::map<std::string, std::unique_ptr<Worker>, std::less<>> workers;
    {
        const std::scoped_lock lock(mutex_);
        workers.swap(workers_);
        for (const auto& [id, worker] : workers) {
            worker->stop = true;
            ::SetEvent(worker->wake.get());
        }
    }
    for (auto& [id, worker] : workers) worker->thread.join();
}

double LightingEngine::SecondsSinceStart(Clock::time_point now) const
{
    return std::chrono::duration<double>(now - start_).count();
}

void LightingEngine::AddDevice(std::unique_ptr<LightingDevice> device, Trust trust)
{
    auto worker = std::make_unique<Worker>();
    worker->info = device->Info();
    worker->device = std::move(device);
    worker->trust = std::move(trust);
    worker->phases.assign(worker->info.zones.size(), 0.0);
    const std::string id = worker->info.id;
    LogInfo("Found {} ({})", worker->info.name, worker->info.details);

    RemoveDevice(id); // Only if it is still there.
    {
        const std::scoped_lock lock(mutex_);
        DeviceSettings& saved = settings_.devices[id];
        for (ZoneInfo& zone : worker->info.zones) {
            ZoneState& state = saved.zones[zone.id]; // Creates the default look for a new zone.
            if (zone.maxLeds > 0 && state.ledCount > 0) {
                zone.leds = MakeStrip(static_cast<size_t>(std::min(state.ledCount, zone.maxLeds)));
            }
        }
        Worker& added = *(workers_[id] = std::move(worker));
        added.thread = std::thread([this, &added] { Run(added); });
    }
    Notify(events_.devicesChanged);
}

void LightingEngine::RemoveDevice(std::string_view id)
{
    std::unique_ptr<Worker> worker;
    {
        const std::scoped_lock lock(mutex_);
        const auto found = workers_.find(id);
        if (found == workers_.end()) return;
        worker = std::move(found->second);
        workers_.erase(found);
    }
    LogInfo("Closing {}", worker->info.name);
    StopWorker(std::move(worker));
    Notify(events_.devicesChanged);
}

void LightingEngine::StopWorker(std::unique_ptr<Worker> worker)
{
    {
        const std::scoped_lock lock(mutex_);
        worker->stop = true;
    }
    ::SetEvent(worker->wake.get());
    worker->thread.join(); // Without the lock, because the thread needs it to finish.
}

std::vector<std::string> LightingEngine::DeviceIds() const
{
    const std::scoped_lock lock(mutex_);
    std::vector<std::string> ids;
    for (const auto& [id, worker] : workers_) ids.push_back(id);
    return ids;
}

std::vector<std::string> LightingEngine::LostDevices() const
{
    const std::scoped_lock lock(mutex_);
    std::vector<std::string> ids;
    for (const auto& [id, worker] : workers_) {
        if (worker->lost) ids.push_back(id);
    }
    return ids;
}

EngineStatus LightingEngine::Status() const
{
    const std::scoped_lock lock(mutex_);
    EngineStatus status{.on = settings_.on, .brightness = settings_.brightness};
    for (const auto& [id, worker] : workers_) {
        const DeviceSettings& saved = settings_.devices.find(id)->second;
        DeviceStatus device{
            .info = worker->info, .trust = worker->trust, .enabled = saved.enabled, .responding = worker->responding};
        for (const ZoneInfo& zone : worker->info.zones) device.lights.push_back(saved.zones.find(zone.id)->second.light);
        status.devices.push_back(std::move(device));
    }
    std::ranges::stable_sort(status.devices, {}, [](const DeviceStatus& device) { return device.info.kind; });
    return status;
}

std::vector<DeviceColors> LightingEngine::Colors() const
{
    const std::scoped_lock lock(mutex_);
    std::vector<DeviceColors> colors;
    for (const auto& [id, worker] : workers_) colors.push_back({.id = id, .colors = worker->shown});
    return colors;
}

Settings LightingEngine::CurrentSettings() const
{
    const std::scoped_lock lock(mutex_);
    return settings_;
}

bool LightingEngine::EditZones(std::string_view device, std::string_view zone,
                               const std::function<void(ZoneSettings&)>& edit)
{
    bool found = false;
    {
        const std::scoped_lock lock(mutex_);
        const double seconds = SecondsSinceStart(Clock::now());
        double sharedPhase = 0;

        for (const auto& [id, worker] : workers_) {
            if (device != kAll && device != id) continue;
            DeviceSettings& saved = settings_.devices.find(id)->second;
            for (size_t i = 0; i < worker->info.zones.size(); ++i) {
                const std::string& zoneId = worker->info.zones[i].id;
                if (zone != kAll && zone != zoneId) continue;

                ZoneSettings& light = saved.zones.find(zoneId)->second.light;
                const double before = worker->phases[i] + seconds * CyclesPerSecond(light.speed);
                edit(light);

                // Go on from the same point of the effect. Zones that are edited together get the
                // same phase, so that they run in step.
                if (!found) sharedPhase = before - seconds * CyclesPerSecond(light.speed);
                worker->phases[i] = sharedPhase;
                found = true;
            }
            worker->Changed();
        }
    }
    if (found) Notify(events_.settingsChanged);
    return found;
}

bool LightingEngine::SetLedCount(std::string_view device, std::string_view zone, int count)
{
    {
        const std::scoped_lock lock(mutex_);
        const auto worker = workers_.find(device);
        if (worker == workers_.end()) return false;
        auto& zones = worker->second->info.zones;
        const auto info = std::ranges::find(zones, zone, &ZoneInfo::id);
        if (info == zones.end() || info->maxLeds == 0) return false;

        count = std::clamp(count, 1, info->maxLeds);
        info->leds = MakeStrip(static_cast<size_t>(count));
        settings_.devices.find(device)->second.zones.find(zone)->second.ledCount = count;
        worker->second->Changed();
    }
    Notify(events_.settingsChanged);
    return true;
}

bool LightingEngine::SetDeviceEnabled(std::string_view device, bool enabled)
{
    {
        const std::scoped_lock lock(mutex_);
        const auto worker = workers_.find(device);
        if (worker == workers_.end()) return false;
        settings_.devices.find(device)->second.enabled = enabled;
        worker->second->Changed();
    }
    Notify(events_.settingsChanged);
    return true;
}

bool LightingEngine::ShowTest(std::string_view device, const TestPattern& pattern, std::chrono::milliseconds time)
{
    const std::scoped_lock lock(mutex_);
    const auto worker = workers_.find(device);
    if (worker == workers_.end()) return false;
    const auto& zones = worker->second->info.zones;
    if (pattern.kind == TestPattern::Kind::Blink && std::ranges::find(zones, pattern.zone, &ZoneInfo::id) == zones.end()) {
        return false;
    }
    worker->second->test = pattern;
    worker->second->testUntil = Clock::now() + time;
    worker->second->Changed();
    return true;
}

bool LightingEngine::EndTest(std::string_view device)
{
    const std::scoped_lock lock(mutex_);
    const auto worker = workers_.find(device);
    if (worker == workers_.end()) return false;
    worker->second->testUntil = {};
    worker->second->Changed();
    return true;
}

void LightingEngine::SetMaster(bool on, int brightness)
{
    {
        const std::scoped_lock lock(mutex_);
        settings_.on = on;
        settings_.brightness = std::clamp(brightness, 0, 100);
        for (const auto& [id, worker] : workers_) worker->Changed();
    }
    Notify(events_.settingsChanged);
}

void LightingEngine::SetMemoryEnabled(bool enabled)
{
    {
        const std::scoped_lock lock(mutex_);
        settings_.memoryEnabled = enabled;
    }
    Notify(events_.settingsChanged);
}

void LightingEngine::ScriptsChanged()
{
    const std::scoped_lock lock(mutex_);
    for (const auto& [id, worker] : workers_) worker->Changed();
}

void LightingEngine::EnableNewDevice(std::string_view id)
{
    {
        const std::scoped_lock lock(mutex_);
        settings_.devices[std::string(id)].enabled = true;
    }
    Notify(events_.settingsChanged);
}

LightingEngine::Scene LightingEngine::CopyScene(const Worker& worker) const
{
    const DeviceSettings& saved = settings_.devices.find(worker.info.id)->second;
    Scene scene{.revision = worker.revision,
                .enabled = saved.enabled,
                .on = settings_.on,
                .brightness = settings_.brightness / 100.0,
                .test = worker.test,
                .testUntil = worker.testUntil};
    for (size_t i = 0; i < worker.info.zones.size(); ++i) {
        const ZoneInfo& zone = worker.info.zones[i];
        SceneZone added{.id = zone.id,
                        .name = worker.info.id + "/" + zone.id,
                        .leds = zone.leds,
                        .light = saved.zones.find(zone.id)->second.light,
                        .phase = worker.phases[i],
                        .resizable = zone.maxLeds > 0};
        std::optional<ScriptInfo> script;
        if (added.light.effect == EffectId::Script) {
            if (scripts_ != nullptr) script = scripts_->Find(added.light.script);
            if (!script || !script->problem.empty()) {
                script.reset();
                added.light.effect = EffectId::Tide; // Better than dark lights
            }
        }
        const EffectInfo& effect = GetEffect(added.light.effect);
        added.colors = script ? script->colors : effect.colors;
        added.animated = script ? script->animated : effect.animated;
        added.sound = script ? script->sound : effect.sound;
        added.screen = script ? script->screen : effect.screen;
        scene.zones.push_back(std::move(added));
    }
    return scene;
}

Frame LightingEngine::Draw(const Scene& scene, Clock::time_point now) const
{
    const double seconds = SecondsSinceStart(now);
    const bool testing = now < scene.testUntil;
    const bool blinkOn = (now.time_since_epoch() / kBlink) % 2 == 0;
    const ZoneSettings moving{.effect = EffectId::Rainbow};

    Frame frame;
    for (size_t i = 0; i < scene.zones.size(); ++i) {
        const SceneZone& zone = scene.zones[i];
        if (testing && scene.test.kind == TestPattern::Kind::Moving) {
            frame.push_back(RenderZone(moving, zone.leds, seconds * CyclesPerSecond(moving.speed)));
        } else if (testing && scene.test.kind == TestPattern::Kind::Blink) {
            frame.emplace_back(zone.leds.size(), blinkOn && zone.id == scene.test.zone ? kWhite : kBlack);
        } else if (testing) {
            frame.emplace_back(zone.leds.size(), scene.test.color);
        } else if (!scene.on) {
            frame.emplace_back(zone.leds.size(), kBlack);
        } else {
            frame.push_back(DrawZone(zone, seconds));
            for (Rgb& color : frame.back()) color = Scale(color, scene.brightness);
        }
    }
    return frame;
}

std::vector<Rgb> LightingEngine::DrawZone(const SceneZone& zone, double seconds) const
{
    ZoneSettings light = zone.light;
    const double cycles = zone.phase + seconds * CyclesPerSecond(light.speed);
    SoundLevels sound;
    ScreenColors screen;
    if (signals_ != nullptr) {
        if (zone.screen) screen = signals_->Screen();
        const bool toSound = light.follow == kFollowSound;
        if (zone.sound || (zone.Follows() && toSound)) sound = signals_->Sound();
        if (zone.Follows()) {
            double place = sound.loudness;
            if (!toSound) {
                // Cool for as long as the temperature is not known.
                const double temperature = signals_->Temperature(light.follow).value_or(light.coolAt);
                place = (temperature - light.coolAt) / std::max(light.hotAt - light.coolAt, 1);
            }
            UseScaleColor(light, place);
            if (zone.colors == 1) light.colors = {light.colors.back()}; // Not the dark one
        }
    }
    if (light.effect == EffectId::Script) {
        if (auto colors = scripts_->Render(light, zone.name, zone.leds, cycles, seconds, sound, screen)) {
            for (Rgb& color : *colors) color = Scale(color, light.brightness / 100.0);
            return std::move(*colors);
        }
        light.effect = EffectId::Tide; // It has just been stopped.
    }
    return RenderZone(light, zone.leds, cycles, sound, screen);
}

void LightingEngine::SetHealth(Worker& worker, bool responding, bool lost)
{
    {
        const std::scoped_lock lock(mutex_);
        if (worker.responding == responding && worker.lost == lost) return;
        worker.responding = responding;
        worker.lost = lost;
    }
    Notify(events_.devicesChanged);
}

void LightingEngine::Run(Worker& worker)
{
    LightingDevice& device = *worker.device;
    const DeviceInfo& initial = device.Info();
    const auto frameTime = std::chrono::nanoseconds(1s) / std::max(initial.framesPerSecond, 1);
    const FrameTimer timer(worker.wake.get());

    std::vector<size_t> ledCounts; // As the driver knows them
    for (const ZoneInfo& zone : initial.zones) ledCounts.push_back(zone.leds.size());

    Scene scene;
    Frame last;
    bool begun = false;
    bool everything = true;
    int failures = 0;
    int64_t framesSent = 0;
    Clock::duration sendTime{};
    auto nextFrame = Clock::now();
    auto nextRefresh = nextFrame;

    for (;;) {
        {
            const std::scoped_lock lock(mutex_);
            if (worker.stop) break;
            if (scene.revision != worker.revision) scene = CopyScene(worker);
        }

        if (!scene.enabled) {
            if (begun) {
                device.End();
                begun = false;
                const std::scoped_lock lock(mutex_);
                worker.shown.clear();
            }
            failures = 0;
            timer.WaitForWake();
            continue;
        }

        if (!begun) {
            begun = device.Begin();
            everything = true;
        }
        for (size_t i = 0; begun && i < scene.zones.size(); ++i) {
            const size_t count = scene.zones[i].leds.size();
            if (!scene.zones[i].resizable || count == ledCounts[i]) continue;
            device.SetLedCount(i, count);
            ledCounts[i] = count;
            everything = true;
        }

        const auto now = Clock::now();
        if (now >= nextRefresh) everything = true;
        Frame frame = Draw(scene, now);

        bool shown = begun;
        if (begun && (everything || frame != last)) {
            const auto sendStart = Clock::now();
            shown = device.Show(ForLeds(frame), everything);
            sendTime += Clock::now() - sendStart;
            ++framesSent;
        }
        if (!shown) {
            begun = false;
            ++failures;
            LogWarning("{} did not accept the colors (attempt {} of {})", initial.name, failures, kMaxFailures);
            if (failures == kMaxFailures) {
                SetHealth(worker, false, /*lost*/ true);
                return; // No End(): the device does not listen anyway.
            }
            SetHealth(worker, false, false);
            timer.WaitUntil(Clock::now() + kRetryDelay);
            continue;
        }

        failures = 0;
        SetHealth(worker, true, false);
        if (everything) {
            everything = false;
            nextRefresh = now + initial.refresh;
        }
        if (frame != last) {
            const std::scoped_lock lock(mutex_);
            worker.shown = frame;
        }
        last = std::move(frame);

        if (scene.Animated() || now < scene.testUntil) {
            // Skip frames instead of falling behind when the device is slow.
            nextFrame = std::max(nextFrame + frameTime, Clock::now());
            timer.WaitUntil(nextFrame);
        } else {
            timer.WaitUntil(nextRefresh);
            nextFrame = Clock::now();
        }
    }
    if (begun) device.End();
    if (framesSent > 0) {
        LogInfo("{}: {} frames, {:.1f} ms each", initial.name, framesSent,
                std::chrono::duration<double, std::milli>(sendTime).count() / static_cast<double>(framesSent));
    }
}

} // namespace tidal
