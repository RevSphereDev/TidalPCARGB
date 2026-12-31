#include "Test.h"
#include "engine/Settings.h"
#include "engine/SettingsJson.h"

#include <windows.h>

#include <filesystem>
#include <fstream>

using namespace tidal;

namespace {

// A folder that is deleted again after the test.
struct TempFolder {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() / std::format("TidalPCARGB.Tests.{}", ::GetCurrentProcessId());
    TempFolder() { std::filesystem::create_directories(path); }
    ~TempFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

Settings Sample()
{
    Settings settings{.on = false, .brightness = 42, .memoryEnabled = true};
    DeviceSettings& device = settings.devices["usb-1"];
    device.enabled = false;
    device.zones["argb-1"] = {.light = {.effect = EffectId::Comet,
                                        .colors = {{1, 2, 3}},
                                        .speed = 7,
                                        .brightness = 80,
                                        .reverse = true,
                                        .custom = {{255, 0, 0}, {0, 255, 0}},
                                        .follow = "cpu",
                                        .scale = {{{1, 1, 1}, {2, 2, 2}, {3, 3, 3}}},
                                        .coolAt = 33,
                                        .hotAt = 77},
                              .ledCount = 60};
    return settings;
}

} // namespace

TEST(Settings_round_trip)
{
    Settings loaded;
    CHECK(SettingsFromText(SettingsToText(Sample()), loaded));
    CHECK(!loaded.on);
    CHECK_EQUAL(loaded.brightness, 42);
    CHECK(loaded.memoryEnabled);
    const DeviceSettings& device = loaded.devices["usb-1"];
    CHECK(!device.enabled);
    const ZoneState& zone = device.zones.at("argb-1");
    CHECK(zone.light == Sample().devices["usb-1"].zones["argb-1"].light);
    CHECK_EQUAL(zone.ledCount, 60);
}

TEST(Settings_correct_bad_values)
{
    Settings settings;
    CHECK(SettingsFromText(R"({
        "on": "yes", "brightness": 1e300, "memoryEnabled": 1, "surprise": [1, 2],
        "devices": {
            "a": 5,
            "b": {"enabled": null, "zones": {"z": {
                "effect": "disco", "colors": ["#FF0000", 7, "red"], "speed": -4, "brightness": 900,
                "reverse": "no", "custom": "FF0000XYZXYZ00", "ledCount": 99999999999,
                "follow": 5, "scale": ["#FF0000", "#00FF00"], "coolAt": 900, "hotAt": 20}}}
        }})",
                           settings));
    CHECK(settings.on);
    CHECK_EQUAL(settings.brightness, 100);
    CHECK(!settings.memoryEnabled); // Only a real "true" may switch the memory on.
    CHECK(!settings.devices.contains("a"));
    const ZoneState& zone = settings.devices["b"].zones["z"];
    CHECK(zone.light.effect == EffectId::Tide);
    CHECK(zone.light.colors == std::vector<Rgb>{{255, 0, 0}});
    CHECK_EQUAL(zone.light.speed, 1);
    CHECK_EQUAL(zone.light.brightness, 100);
    CHECK(zone.light.custom == std::vector<Rgb>{{255, 0, 0}, {0, 0, 0}});
    CHECK_EQUAL(zone.ledCount, 1024);
    CHECK(zone.light.follow.empty());
    CHECK(zone.light.scale == ZoneSettings{}.scale); // Takes all three or none.
    CHECK_EQUAL(zone.light.coolAt, 119);
    CHECK_EQUAL(zone.light.hotAt, 120); // Always above "cool"
}

TEST(Settings_from_before_the_temperatures_still_load)
{
    Settings settings;
    CHECK(SettingsFromText(R"({"devices": {"b": {"zones": {"z": {"effect": "static", "colors": ["#010203"]}}}}})", settings));
    const ZoneSettings& light = settings.devices["b"].zones["z"].light;
    CHECK(light == (ZoneSettings{.effect = EffectId::Static, .colors = {{1, 2, 3}}}));
    CHECK(ZoneSettingsFromJson(ParseJson("{\"follow\": \"" + std::string(5000, 'x') + "\"}"), light).follow.empty());
}

TEST(Settings_reject_text_that_is_not_json)
{
    Settings settings;
    for (const char* bad : {"", "{", "hello", "[]", "null", "42", "{\"on\": }", "\xFF\xFE\x00"}) {
        CHECK(!SettingsFromText(bad, settings));
    }
}

TEST(Deep_nesting_does_not_crash_the_parser)
{
    std::string deep;
    for (int i = 0; i < 200'000; ++i) deep += "{\"a\":";
    Settings settings;
    SettingsFromText(deep, settings);
    SettingsFromText(std::string(200'000, '['), settings);

    std::string closed = std::string(50'000, '[') + std::string(50'000, ']');
    CHECK(!ParseJson(closed).is_object());
}

TEST(Broken_text_does_not_crash_the_writer)
{
    CHECK(!DumpJson({{"name", "bad \xFF bytes"}}).empty());
}

TEST(Settings_file_is_saved_and_a_damaged_one_is_kept)
{
    const TempFolder folder;
    const auto file = folder.path / "sub" / "settings.json";
    CHECK(LoadSettings(file).on); // No file yet: defaults

    CHECK(SaveSettings(file, Sample()));
    CHECK(SaveSettings(file, Sample())); // Replaces the old one
    CHECK_EQUAL(LoadSettings(file).brightness, 42);

    std::ofstream(file, std::ios::trunc) << "{\"brightness\": 4";
    CHECK_EQUAL(LoadSettings(file).brightness, 100);
    CHECK(!std::filesystem::exists(file));
    CHECK(std::filesystem::exists(folder.path / "sub" / "settings.json.damaged"));
}

TEST(Settings_keep_scripts_by_their_name)
{
    const ZoneSettings light{.effect = EffectId::Script, .script = "my-fire-2"};
    CHECK_EQUAL(ToJson(light)["effect"].get<std::string>(), "script:my-fire-2");
    CHECK(ZoneSettingsFromJson(ToJson(light), {}) == light);
    for (const char* wrong : {"script", "script:", "script:../x", "script:Fire", "Script:fire"}) {
        CHECK(ZoneSettingsFromJson({{"effect", wrong}}, {}).effect == EffectId::Tide);
    }
}
