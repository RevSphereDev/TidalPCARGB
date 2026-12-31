#include "engine/Settings.h"

#include "common/Log.h"
#include "common/Win32.h"
#include "engine/SettingsJson.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <span>

namespace tidal {

namespace {

using nlohmann::json;

constexpr int kFormatVersion = 1;
constexpr size_t kMaxColors = 8;
constexpr size_t kMaxCustomLeds = 2048;
constexpr int kMaxLedCount = 1024;
constexpr size_t kMaxFollowLength = 128;
constexpr int kHottest = 120; // Degrees Celsius

int ReadInt(const json& object, const char* key, int fallback, int min, int max)
{
    const auto found = object.find(key);
    if (found == object.end() || !found->is_number()) return fallback;
    // Through double, because converting a huge number straight to int is undefined.
    return static_cast<int>(std::clamp(found->get<double>(), static_cast<double>(min), static_cast<double>(max)));
}

bool ReadBool(const json& object, const char* key, bool fallback)
{
    const auto found = object.find(key);
    return found != object.end() && found->is_boolean() ? found->get<bool>() : fallback;
}

json ToJson(std::span<const Rgb> colors)
{
    json result = json::array();
    for (const Rgb color : colors) result.push_back(ToHex(color));
    return result;
}

// Leaves out what is not a color.
std::vector<Rgb> ReadColors(const json& object, const char* key)
{
    std::vector<Rgb> colors;
    const auto found = object.find(key);
    if (found == object.end() || !found->is_array()) return colors;
    for (const json& item : *found) {
        if (colors.size() == kMaxColors) break;
        if (!item.is_string()) continue;
        if (const auto color = ParseHex(item.get_ref<const std::string&>())) colors.push_back(*color);
    }
    return colors;
}

} // namespace

json ParseJson(std::string_view text)
{
    const auto limitDepth = [](int depth, json::parse_event_t, json&) { return depth <= kMaxNesting; };
    return json::parse(text, limitDepth, /*allow_exceptions*/ false);
}

std::string DumpJson(const json& value, int indent)
{
    return value.dump(indent, ' ', /*ensure_ascii*/ false, json::error_handler_t::replace);
}

json ToJson(const ZoneSettings& settings)
{
    const bool isScript = settings.effect == EffectId::Script;
    json result{{"effect", isScript ? std::string(kScriptPrefix) + settings.script : GetEffect(settings.effect).key},
                {"colors", ToJson(settings.colors)},
                {"speed", settings.speed},
                {"brightness", settings.brightness},
                {"reverse", settings.reverse},
                {"follow", settings.follow},
                {"scale", ToJson(settings.scale)},
                {"coolAt", settings.coolAt},
                {"hotAt", settings.hotAt}};
    if (!settings.custom.empty()) {
        // One string without '#', to keep it short.
        std::string custom;
        for (const Rgb color : settings.custom) custom += ToHex(color).substr(1);
        result["custom"] = std::move(custom);
    }
    return result;
}

ZoneSettings ZoneSettingsFromJson(const json& value, ZoneSettings base)
{
    if (!value.is_object()) return base;

    if (const auto effect = value.find("effect"); effect != value.end() && effect->is_string()) {
        const std::string_view key = effect->get_ref<const std::string&>();
        if (const auto id = ParseEffect(key)) {
            base.effect = *id;
        } else if (key.starts_with(kScriptPrefix) && IsScriptId(key.substr(kScriptPrefix.size()))) {
            // Also when there is no such script: it can come back.
            base.effect = EffectId::Script;
            base.script = key.substr(kScriptPrefix.size());
        }
    }
    if (std::vector<Rgb> colors = ReadColors(value, "colors"); !colors.empty()) base.colors = std::move(colors);
    if (const auto custom = value.find("custom"); custom != value.end() && custom->is_string()) {
        const std::string_view text = custom->get_ref<const std::string&>();
        std::vector<Rgb> parsed;
        for (size_t i = 0; i + 6 <= text.size() && parsed.size() < kMaxCustomLeds; i += 6) {
            parsed.push_back(ParseHex(text.substr(i, 6)).value_or(kBlack));
        }
        base.custom = std::move(parsed);
    }
    base.speed = ReadInt(value, "speed", base.speed, 1, 100);
    base.brightness = ReadInt(value, "brightness", base.brightness, 0, 100);
    base.reverse = ReadBool(value, "reverse", base.reverse);

    if (const auto follow = value.find("follow"); follow != value.end() && follow->is_string()) {
        const std::string& name = follow->get_ref<const std::string&>();
        if (name.size() <= kMaxFollowLength) base.follow = name;
    }
    if (const std::vector<Rgb> scale = ReadColors(value, "scale"); scale.size() == base.scale.size()) {
        std::ranges::copy(scale, base.scale.begin());
    }
    base.coolAt = ReadInt(value, "coolAt", base.coolAt, 0, kHottest - 1);
    base.hotAt = std::max(ReadInt(value, "hotAt", base.hotAt, 1, kHottest), base.coolAt + 1);
    return base;
}

std::string SettingsToText(const Settings& settings)
{
    json devices = json::object();
    for (const auto& [deviceId, device] : settings.devices) {
        json zones = json::object();
        for (const auto& [zoneId, zone] : device.zones) {
            json entry = ToJson(zone.light);
            if (zone.ledCount > 0) entry["ledCount"] = zone.ledCount;
            zones[zoneId] = std::move(entry);
        }
        devices[deviceId] = {{"enabled", device.enabled}, {"zones", std::move(zones)}};
    }
    const json root{{"version", kFormatVersion},
                    {"on", settings.on},
                    {"brightness", settings.brightness},
                    {"memoryEnabled", settings.memoryEnabled},
                    {"devices", std::move(devices)}};
    return DumpJson(root, 2);
}

bool SettingsFromText(std::string_view text, Settings& settings)
{
    const json root = ParseJson(text);
    if (!root.is_object()) return false;

    settings = {};
    settings.on = ReadBool(root, "on", true);
    settings.brightness = ReadInt(root, "brightness", 100, 0, 100);
    settings.memoryEnabled = ReadBool(root, "memoryEnabled", false);

    const auto devices = root.find("devices");
    if (devices == root.end() || !devices->is_object()) return true;
    for (const auto& [deviceId, deviceJson] : devices->items()) {
        if (!deviceJson.is_object()) continue;
        DeviceSettings device{.enabled = ReadBool(deviceJson, "enabled", true)};
        if (const auto zones = deviceJson.find("zones"); zones != deviceJson.end() && zones->is_object()) {
            for (const auto& [zoneId, zoneJson] : zones->items()) {
                if (!zoneJson.is_object()) continue;
                device.zones[zoneId] = {.light = ZoneSettingsFromJson(zoneJson, {}),
                                        .ledCount = ReadInt(zoneJson, "ledCount", 0, 0, kMaxLedCount)};
            }
        }
        settings.devices[deviceId] = std::move(device);
    }
    return true;
}

Settings LoadSettings(const std::filesystem::path& file)
{
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return {};
    const std::string text{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    stream.close();

    Settings settings;
    if (SettingsFromText(text, settings)) return settings;

    auto damaged = file;
    damaged += ".damaged";
    std::error_code ignored;
    std::filesystem::rename(file, damaged, ignored);
    LogError("The settings file is damaged. It was kept as {}, and defaults are used", damaged.string());
    return {};
}

bool SaveSettings(const std::filesystem::path& file, const Settings& settings)
{
    std::error_code ignored;
    std::filesystem::create_directories(file.parent_path(), ignored);

    auto temporary = file;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream << SettingsToText(settings);
        if (!stream.flush()) {
            LogError("Cannot write {}", temporary.string());
            return false;
        }
    }
    if (!::MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        LogError("Cannot save the settings: {}", Win32Message(::GetLastError()));
        return false;
    }
    return true;
}

} // namespace tidal
