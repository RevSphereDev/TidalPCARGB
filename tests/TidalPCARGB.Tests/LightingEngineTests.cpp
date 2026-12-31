#include "FakeDevice.h"
#include "FakeScripts.h"
#include "FakeSignals.h"
#include "Test.h"
#include "engine/LightingEngine.h"

#include <algorithm>
#include <atomic>
#include <cmath>

using namespace tidal;
using namespace std::chrono_literals;

namespace {

void SetColor(LightingEngine& engine, std::string_view device, std::string_view zone, Rgb color)
{
    CHECK(engine.EditZones(device, zone, [&](ZoneSettings& light) {
        light.effect = EffectId::Static;
        light.colors = {color};
    }));
}

// Whether the device got this color. It gets LED levels, not the color as on the screen.
bool Shows(DeviceLog& log, size_t zone, Rgb color)
{
    const Frame frame = log.LastFrame();
    return frame.size() > zone && !frame[zone].empty() &&
           std::ranges::all_of(frame[zone], [&](Rgb each) { return each == ForLed(color); });
}

} // namespace

TEST(Engine_lights_a_device_and_gives_it_back)
{
    const auto log = std::make_shared<DeviceLog>();
    {
        LightingEngine engine({});
        engine.AddDevice(std::make_unique<FakeDevice>(log));
        CHECK(WaitFor([&] { return log->Read(&DeviceLog::frames).size() > 5; }));
        CHECK(log->LastFrame().size() == 2 && log->LastFrame()[0].size() == 10 && log->LastFrame()[1].size() == 1);
        CHECK(engine.Colors()[0].colors.size() == 2);
    }
    CHECK_EQUAL(log->begins, 1);
    CHECK_EQUAL(log->ends, 1);
    CHECK(log->deleted);
    CHECK(std::ranges::all_of(log->threads, [&](auto id) { return id == log->threads[0]; }));
}

TEST(Engine_applies_colors_brightness_and_master_switch)
{
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));

    SetColor(engine, "fake", "strip", {200, 100, 0});
    SetColor(engine, "fake", "light", {0, 0, 200});
    CHECK(WaitFor([&] { return Shows(*log, 0, {200, 100, 0}) && Shows(*log, 1, {0, 0, 200}); }));

    engine.SetMaster(true, 50);
    CHECK(WaitFor([&] { return Shows(*log, 0, {100, 50, 0}); }));
    engine.SetMaster(false, 50);
    CHECK(WaitFor([&] { return Shows(*log, 0, kBlack) && Shows(*log, 1, kBlack); }));
    engine.SetMaster(true, 500); // Corrected to 100
    CHECK(WaitFor([&] { return Shows(*log, 0, {200, 100, 0}); }));

    SetColor(engine, LightingEngine::kAll, LightingEngine::kAll, {60, 120, 180});
    CHECK(WaitFor([&] { return Shows(*log, 0, {60, 120, 180}) && Shows(*log, 1, {60, 120, 180}); }));

    CHECK(!engine.EditZones("fake", "nope", [](ZoneSettings&) {}));
    CHECK(!engine.EditZones("nope", "strip", [](ZoneSettings&) {}));
}

TEST(Engine_corrects_colors_for_the_leds_but_not_for_the_picture_in_the_app)
{
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    SetColor(engine, "fake", "light", {200, 100, 0});
    CHECK(WaitFor([&] { return log->LastFrame().size() == 2 && log->LastFrame()[1][0] == Rgb(149, 33, 0); }));
    CHECK(WaitFor([&] { return engine.Colors()[0].colors[1][0] == Rgb(200, 100, 0); }));
}

TEST(Engine_only_repeats_unchanged_colors_at_the_refresh_time)
{
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    SetColor(engine, LightingEngine::kAll, LightingEngine::kAll, {50, 50, 50});
    CHECK(WaitFor([&] { return Shows(*log, 0, {50, 50, 50}); }));

    const size_t before = log->Read(&DeviceLog::frames).size();
    std::this_thread::sleep_for(2500ms); // Refresh time is 1 s
    const size_t repeats = log->Read(&DeviceLog::frames).size() - before;
    CHECK(repeats >= 1 && repeats <= 4);
    CHECK(log->Read(&DeviceLog::everything).back());
}

TEST(Engine_changes_the_led_count_before_the_next_frame)
{
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));

    CHECK(engine.SetLedCount("fake", "strip", 60));
    CHECK(WaitFor([&] { return log->LastFrame().size() == 2 && log->LastFrame()[0].size() == 60; }));
    CHECK(log->Read(&DeviceLog::ledCounts) == std::vector<size_t>{60});

    CHECK(engine.SetLedCount("fake", "strip", 100000));
    CHECK(WaitFor([&] { return log->LastFrame()[0].size() == 100; }));
    CHECK(engine.SetLedCount("fake", "strip", -5));
    CHECK(WaitFor([&] { return log->LastFrame()[0].size() == 1; }));

    CHECK(!engine.SetLedCount("fake", "light", 5)); // Fixed size
    CHECK(!engine.SetLedCount("fake", "nope", 5));
    CHECK_EQUAL(engine.CurrentSettings().devices["fake"].zones["strip"].ledCount, 1);
}

TEST(Engine_uses_saved_settings)
{
    Settings settings;
    ZoneState& strip = settings.devices["fake"].zones["strip"];
    strip.light.effect = EffectId::Static;
    strip.light.colors = {{70, 80, 90}};
    strip.ledCount = 25;

    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine(settings);
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    CHECK(WaitFor([&] { return Shows(*log, 0, {70, 80, 90}); }));
    CHECK_EQUAL(log->LastFrame()[0].size(), 25u);
    CHECK(log->Read(&DeviceLog::ledCounts) == std::vector<size_t>{25});
}

TEST(Engine_leaves_a_disabled_device_alone)
{
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    CHECK(WaitFor([&] { return !log->Read(&DeviceLog::frames).empty(); }));

    CHECK(engine.SetDeviceEnabled("fake", false));
    CHECK(WaitFor([&] { return log->Read(&DeviceLog::ends) == 1; }));
    const size_t before = log->Read(&DeviceLog::frames).size();
    std::this_thread::sleep_for(100ms);
    CHECK_EQUAL(log->Read(&DeviceLog::frames).size(), before);

    CHECK(engine.SetDeviceEnabled("fake", true));
    CHECK(WaitFor([&] { return log->Read(&DeviceLog::frames).size() > before; }));
    CHECK_EQUAL(log->Read(&DeviceLog::begins), 2);
}

TEST(Engine_never_starts_a_device_that_was_disabled_before)
{
    Settings settings;
    settings.devices["fake"].enabled = false;
    const auto log = std::make_shared<DeviceLog>();
    {
        LightingEngine engine(settings);
        engine.AddDevice(std::make_unique<FakeDevice>(log));
        std::this_thread::sleep_for(100ms);
    }
    CHECK_EQUAL(log->begins, 0);
    CHECK_EQUAL(log->ends, 0);
}

TEST(Engine_shows_a_test_for_a_while_without_changing_the_settings)
{
    using Kind = TestPattern::Kind;
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    SetColor(engine, "fake", LightingEngine::kAll, {50, 50, 50});
    const std::string before = SettingsToText(engine.CurrentSettings());

    CHECK(engine.ShowTest("fake", {.kind = Kind::Blink, .zone = "light"}, 10s));
    CHECK(WaitFor([&] { return Shows(*log, 1, kWhite) && Shows(*log, 0, kBlack); }));
    CHECK(WaitFor([&] { return Shows(*log, 1, kBlack) && Shows(*log, 0, kBlack); }));
    CHECK(WaitFor([&] { return Shows(*log, 1, kWhite); }));

    engine.SetMaster(false, 100); // The test shows even while the lights are off.
    CHECK(engine.ShowTest("fake", {.color = {255, 0, 0}}, 10s));
    CHECK(WaitFor([&] { return Shows(*log, 0, {255, 0, 0}) && Shows(*log, 1, {255, 0, 0}); }));
    engine.SetMaster(true, 100);

    CHECK(engine.ShowTest("fake", {.kind = Kind::Moving}, 10s));
    CHECK(WaitFor([&] { return !Shows(*log, 1, {255, 0, 0}); }));
    const Frame first = log->LastFrame();
    CHECK(WaitFor([&] { return log->LastFrame()[0] != first[0] && log->LastFrame()[1] != first[1]; }));

    CHECK(engine.EndTest("fake"));
    CHECK(WaitFor([&] { return Shows(*log, 0, {50, 50, 50}) && Shows(*log, 1, {50, 50, 50}); }));
    CHECK(engine.ShowTest("fake", {.color = {0, 0, 255}}, 200ms));
    CHECK(WaitFor([&] { return Shows(*log, 0, {0, 0, 255}); }));
    CHECK(WaitFor([&] { return Shows(*log, 0, {50, 50, 50}); })); // Ends by itself
    CHECK_EQUAL(SettingsToText(engine.CurrentSettings()), before);

    CHECK(!engine.ShowTest("fake", {.kind = Kind::Blink, .zone = "nope"}, 1s));
    CHECK(!engine.ShowTest("nope", {}, 1s));
    CHECK(!engine.EndTest("nope"));
}

TEST(Engine_recovers_from_a_short_failure)
{
    std::atomic<int> notified = 0;
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({}, {.devicesChanged = [&] { ++notified; }});
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    CHECK(WaitFor([&] { return !log->Read(&DeviceLog::frames).empty(); }));

    const int before = notified;
    log->Break(true);
    CHECK(WaitFor([&] { return !engine.Status().devices[0].responding; }));
    log->Break(false);
    CHECK(WaitFor([&] { return engine.Status().devices[0].responding; }));
    CHECK(engine.LostDevices().empty());
    CHECK_EQUAL(notified - before, 2);
}

TEST(Engine_gives_up_on_a_device_that_is_gone)
{
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    log->Break(true);
    CHECK(WaitFor([&] { return engine.LostDevices() == std::vector<std::string>{"fake"}; }));
    engine.RemoveDevice("fake");
    CHECK(engine.DeviceIds().empty());
    CHECK(log->Read(&DeviceLog::deleted));
    CHECK_EQUAL(log->ends, 0); // It does not listen anyway.
}

TEST(Engine_speed_change_does_not_make_the_effect_jump)
{
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    engine.EditZones("fake", "light", [](ZoneSettings& light) {
        light.effect = EffectId::Breathing;
        light.colors = {{255, 255, 255}};
        light.speed = 30;
    });
    std::this_thread::sleep_for(700ms);
    for (int speed = 31; speed <= 60; ++speed) {
        engine.EditZones("fake", "light", [&](ZoneSettings& light) { light.speed = speed; });
        std::this_thread::sleep_for(10ms);
    }
    const auto frames = log->Read(&DeviceLog::frames);
    CHECK(frames.size() > 40);
    int largest = 0;
    for (size_t i = frames.size() - 30; i < frames.size(); ++i) {
        largest = std::max(largest, std::abs(frames[i][1][0].r - frames[i - 1][1][0].r));
    }
    CHECK(largest < 40); // Before: anything up to 255
}

TEST(Engine_keeps_devices_in_step)
{
    const auto first = std::make_shared<DeviceLog>();
    const auto second = std::make_shared<DeviceLog>();
    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(first, "one"));
    engine.EditZones("one", "light", [](ZoneSettings& light) { light.speed = 90; });
    std::this_thread::sleep_for(300ms);
    engine.AddDevice(std::make_unique<FakeDevice>(second, "two"));

    engine.EditZones(LightingEngine::kAll, LightingEngine::kAll, [](ZoneSettings& light) {
        light = {.effect = EffectId::Breathing, .colors = {{255, 255, 255}}, .speed = 20};
    });
    std::this_thread::sleep_for(500ms);
    const auto colors = engine.Colors();
    CHECK_EQUAL(colors.size(), 2u);
    CHECK(std::abs(colors[0].colors[1][0].r - colors[1].colors[1][0].r) <= 4);
}

TEST(Engine_follows_a_temperature)
{
    FakeSignals signals;
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({}, {}, &signals);
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    CHECK(engine.EditZones("fake", LightingEngine::kAll, [](ZoneSettings& light) {
        light.effect = EffectId::Static;
        light.follow = "cpu";
        light.coolAt = 30;
        light.hotAt = 50;
    }));
    CHECK(WaitFor([&] { return Shows(*log, 0, {0, 40, 255}); })); // Not known yet, so it is cool.
    signals.Set("cpu", 40);
    CHECK(WaitFor([&] { return Shows(*log, 0, {0, 255, 0}) && Shows(*log, 1, {0, 255, 0}); }));
    signals.Set("cpu", 95);
    CHECK(WaitFor([&] { return Shows(*log, 0, {255, 0, 0}); }));
    CHECK(signals.TakeAsked() == std::set<std::string>{"cpu"});

    // The Tide goes on, in the color of the temperature.
    engine.EditZones("fake", "strip", [](ZoneSettings& light) { light.effect = EffectId::Tide; });
    CHECK(WaitFor([&] {
        const Frame frame = log->LastFrame();
        return std::ranges::all_of(frame[0], [](Rgb color) { return color.r > 0 && color.g == 0 && color.b == 0; }) &&
               frame[0].front() != frame[0][5];
    }));
}

TEST(Engine_moves_with_the_music)
{
    FakeSignals signals;
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({}, {}, &signals);
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    engine.EditZones("fake", "strip", [](ZoneSettings& light) { light.effect = EffectId::Pulse; });
    engine.EditZones("fake", "light", [](ZoneSettings& light) {
        light.effect = EffectId::Static;
        light.follow = "sound";
    });
    CHECK(WaitFor([&] { return Shows(*log, 0, {0, 8, 51}) && Shows(*log, 1, {0, 40, 255}); }));
    signals.Play({.bass = 1, .loudness = 0.5});
    CHECK(WaitFor([&] { return Shows(*log, 0, {0, 255, 170}) && Shows(*log, 1, {0, 255, 0}); }));
}

TEST(Engine_follows_the_screen)
{
    FakeSignals signals;
    signals.ReceiveScreen(std::vector<Rgb>(ScreenColors::kCount, {255, 0, 255}));
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({}, {}, &signals);
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    CHECK(WaitFor([&] { return log->Read(&DeviceLog::frames).size() > 5; }));
    CHECK(signals.TakeAsked().empty());

    engine.EditZones("fake", "light", [](ZoneSettings& light) { light.effect = EffectId::Screen; });
    CHECK(WaitFor([&] { return Shows(*log, 1, {255, 0, 255}); }));
    signals.ReceiveScreen(std::vector<Rgb>(ScreenColors::kCount, {0, 255, 255}));
    CHECK(WaitFor([&] { return Shows(*log, 1, {0, 255, 255}); }));
    CHECK(signals.TakeAsked() == std::set<std::string>{"screen"});

    // Dark lights need no screen.
    engine.SetMaster(false, 100);
    CHECK(WaitFor([&] { return Shows(*log, 1, kBlack); }));
    signals.TakeAsked();
    std::this_thread::sleep_for(100ms);
    CHECK(signals.TakeAsked().empty());
}

TEST(Engine_asks_for_nothing_that_no_light_follows)
{
    FakeSignals signals;
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({}, {}, &signals);
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    engine.EditZones("fake", "strip", [](ZoneSettings& light) {
        light.effect = EffectId::Rainbow; // Has no colors, so this makes no difference.
        light.follow = "cpu";
    });
    CHECK(WaitFor([&] { return log->Read(&DeviceLog::frames).size() > 20; }));
    CHECK(signals.TakeAsked().empty());

    engine.EditZones("fake", "strip", [](ZoneSettings& light) { light.effect = EffectId::Static; });
    CHECK(WaitFor([&] { return !signals.TakeAsked().empty(); }));
    engine.SetMaster(false, 100);
    CHECK(WaitFor([&] { return Shows(*log, 0, kBlack); }));
    signals.TakeAsked();
    std::this_thread::sleep_for(100ms);
    CHECK(signals.TakeAsked().empty());
}

TEST(Engine_shows_scripts_and_replaces_one_that_stops)
{
    FakeSignals signals;
    FakeScripts scripts;
    const auto log = std::make_shared<DeviceLog>();
    LightingEngine engine({}, {}, &signals, &scripts);
    engine.AddDevice(std::make_unique<FakeDevice>(log));
    engine.SetDeviceEnabled("fake", true);
    engine.EditZones("fake", "light", [](ZoneSettings& light) {
        light.effect = EffectId::Script;
        light.script = "test";
        light.colors = {{0, 0, 0}, {200, 100, 0}};
        light.brightness = 50;
    });
    CHECK(WaitFor([&] { return Shows(*log, 1, {100, 50, 0}); }));
    CHECK_EQUAL(scripts.LastZone(), "fake/light");
    CHECK(signals.TakeAsked().empty());

    scripts.sound = true;
    signals.Play({.bass = 0.25});
    engine.ScriptsChanged();
    CHECK(WaitFor([&] { return scripts.LastBass() == 0.25; }));

    engine.EditZones("fake", "light", [](ZoneSettings& light) { light.follow = "cpu"; });
    signals.Set("cpu", 100);
    CHECK(WaitFor([&] { return Shows(*log, 1, {128, 0, 0}); }));

    // The Tide in the same color. Its wave is never as still as the script.
    scripts.stopped = true;
    engine.ScriptsChanged();
    CHECK(WaitFor([&] {
        const Rgb color = log->LastFrame()[1][0];
        return color.r > 0 && color.g == 0 && color.b == 0 && color != ForLed({128, 0, 0});
    }));
    CHECK(engine.CurrentSettings().devices["fake"].zones["light"].light.effect == EffectId::Script);

    scripts.stopped = false;
    engine.ScriptsChanged();
    CHECK(WaitFor([&] { return Shows(*log, 1, {128, 0, 0}); }));
}

TEST(Engine_survives_many_changes_from_many_threads)
{
    LightingEngine engine({});
    std::atomic<bool> stop = false;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t] {
            const std::string id = std::format("fake-{}", t);
            for (int i = 0; !stop; ++i) {
                if (i % 10 == 0) engine.AddDevice(std::make_unique<FakeDevice>(std::make_shared<DeviceLog>(), id));
                engine.EditZones(LightingEngine::kAll, LightingEngine::kAll, [&](ZoneSettings& light) { light.speed = i % 100 + 1; });
                engine.SetLedCount(id, "strip", i % 50 + 1);
                engine.SetMaster(i % 3 != 0, i % 100);
                engine.SetDeviceEnabled(id, i % 4 != 0);
                engine.ShowTest(id, {.kind = TestPattern::Kind::Blink, .zone = "light"}, 4s);
                engine.Status();
                engine.Colors();
                if (i % 25 == 24) engine.RemoveDevice(id);
            }
        });
    }
    std::this_thread::sleep_for(1500ms);
    stop = true;
    for (std::thread& thread : threads) thread.join();
}
