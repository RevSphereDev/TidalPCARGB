#include "Demo.h"

#include "FakeLampArray.h"
#include "common/Log.h"
#include "engine/SystemSignals.h"
#include "hal/ScreenHelper.h"
#include "ipc/Api.h"
#include "ipc/PipeServer.h"
#include "scripts/ScriptLibrary.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <numbers>
#include <thread>

using namespace tidal;
using namespace tidal::testing;

namespace {

constexpr const wchar_t* kDemoPipe = L"\\\\.\\pipe\\TidalPCARGB-Demo";

std::filesystem::path ProgramFolder()
{
    wchar_t path[MAX_PATH]{};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path();
}

// Accepts all colors and shows them to nobody.
class DemoDevice final : public LightingDevice {
public:
    explicit DemoDevice(DeviceInfo info) : info_(std::move(info)) {}
    const DeviceInfo& Info() const override { return info_; }
    bool Begin() override { return true; }
    bool Show(const Frame&, bool) override { return true; }
    void End() override {}

private:
    DeviceInfo info_;
};

class DemoSignals final : public Signals {
public:
    SoundLevels Sound() override { return real_.Sound(); }
    ScreenColors Screen() override { return real_.Screen(); }
    bool ReceiveScreen(std::span<const Rgb> colors) override { return real_.ReceiveScreen(colors); }
    std::optional<double> Temperature(std::string_view sensor) override
    {
        if (sensor != "cpu") return real_.Temperature(sensor);
        asksForCpu_ = true;
        return Cpu();
    }
    std::vector<SensorInfo> Sensors() override
    {
        std::vector<SensorInfo> sensors = real_.Sensors();
        // The CPU cannot be read without a known motherboard. It is shown once without and once with this problem.
        const auto cpu = std::ranges::find(sensors, "cpu", &SensorInfo::id);
        SensorInfo broken = *cpu;
        cpu->problem.clear();
        broken.id = "broken";
        broken.name = "Broken sensor";
        sensors.push_back(std::move(broken));
        return sensors;
    }
    SignalReadings Readings() const override
    {
        SignalReadings readings = real_.Readings();
        if (asksForCpu_) readings.temperatures["cpu"] = Cpu();
        return readings;
    }

private:
    // From 35 to 85 degrees and back, in 20 seconds.
    static double Cpu()
    {
        const std::chrono::duration<double> now = std::chrono::steady_clock::now().time_since_epoch();
        return 60 - 25 * std::cos(2 * std::numbers::pi * now.count() / 20);
    }

    SystemSignals real_{{}, [](std::string& error) {
        return StartScreenHelper(ProgramFolder() / L"TidalPCARGB.Screen.exe", kDemoPipe, error);
    }};
    std::atomic<bool> asksForCpu_ = false;
};

// Has a mouse without lights, and an experimental lamp that can be turned on and off.
class DemoDirectory final : public DeviceDirectory {
public:
    explicit DemoDirectory(LightingEngine& engine) : engine_(engine)
    {
        for (const std::string& id : engine.DeviceIds()) found_.candidates.push_back({.id = id, .askFirst = false});
        found_.candidates.push_back({.id = "lamp",
                                     .name = "Demo lamp",
                                     .trust = {.confirmedBy = 2},
                                     .open = [] {
                                         return std::make_unique<DemoDevice>(DeviceInfo{
                                             .id = "lamp",
                                             .name = "Demo lamp",
                                             .zones = {{.id = "lamp", .name = "Lamp", .leds = MakeStrip(12)}}});
                                     }});
        found_.unlit.push_back(
            {.name = "Demo mouse", .kind = DeviceKind::Mouse, .title = "No lights", .message = "This is only a demo."});
        RequestScan();
    }
    std::vector<OtherDevice> Others() const override
    {
        const std::scoped_lock lock(mutex_);
        return others_;
    }
    std::vector<std::string> Rivals() const override { return {}; }
    void RequestScan() override
    {
        ApplyScan(engine_, found_, [this](std::vector<OtherDevice> others) {
            const std::scoped_lock lock(mutex_);
            others_ = std::move(others);
        });
    }
    bool TurnOn(std::string_view id) override
    {
        if (id != "lamp") return false;
        engine_.EnableNewDevice(id);
        RequestScan();
        return true;
    }

private:
    LightingEngine& engine_;
    ScanResult found_;
    mutable std::mutex mutex_;
    std::vector<OtherDevice> others_; // Guarded by mutex_
};

ZoneInfo Zone(const char* id, const char* name, size_t leds, int maxLeds = 0)
{
    return {.id = id, .name = name, .leds = MakeStrip(leds), .maxLeds = maxLeds};
}

} // namespace

int RunDemo(int seconds)
{
    DemoSignals signals;
    std::atomic<Api*> client = nullptr;
    // Effects in this folder can be changed while the demo runs.
    const std::filesystem::path program = ProgramFolder();
    std::filesystem::create_directory(program / L"demo-effects");
    ScriptLibrary scripts(program / L"effects", program / L"demo-effects", program / L"TidalPCARGB.EffectHost.exe",
                          L"TidalPCARGB.Effects.Demo");
    LightingEngine engine({}, {.devicesChanged = [&] { if (Api* api = client) api->NotifyChanged(); }}, &signals, &scripts);
    engine.AddDevice(std::make_unique<DemoDevice>(
        DeviceInfo{.id = "board",
                   .name = "Demo motherboard",
                   .kind = DeviceKind::Motherboard,
                   .zones = {Zone("argb-1", "ARGB header D_LED1", 32, 1024), Zone("argb-2", "ARGB header D_LED2", 32, 1024),
                             Zone("io", "Back I/O cover", 1), Zone("pcie", "PCIe area", 1)}}),
        {.confirmedBy = 4});
    engine.AddDevice(std::make_unique<DemoDevice>(
        DeviceInfo{.id = "memory",
                   .name = "Demo memory",
                   .kind = DeviceKind::Memory,
                   .zones = {Zone("1", "Stick 1", 5), Zone("2", "Stick 2", 5), Zone("3", "Stick 3", 5), Zone("4", "Stick 4", 5)}}),
        {.confirmedBy = 1});
    engine.AddDevice(std::make_unique<DemoDevice>(DeviceInfo{
        .id = "gpu", .name = "Demo graphics card", .kind = DeviceKind::GraphicsCard, .zones = {Zone("logo", "Logo", 1)}}));
    LampArrayState keyboard;
    DeviceInfo keys = CreateLampArray(keyboard)->Info();
    keys.name = "Demo keyboard";
    engine.AddDevice(std::make_unique<DemoDevice>(std::move(keys)));

    DemoDirectory directory(engine);
    Api api(engine, directory, signals, scripts, {});
    PipeServer server(api);
    api.Attach(&server);
    client = &api;
    std::string error;
    if (!server.Start(kDemoPipe, error)) {
        std::puts(error.c_str());
        return 1;
    }
    scripts.Watch([&] {
        engine.ScriptsChanged();
        api.NotifyChanged();
    });
    std::printf("The demo runs for %d seconds on the pipe TidalPCARGB-Demo.\n", seconds);
    std::fflush(stdout);
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    scripts.Stop();
    client = nullptr;
    api.Attach(nullptr);
    return 0;
}
