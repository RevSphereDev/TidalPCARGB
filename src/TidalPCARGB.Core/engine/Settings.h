#pragma once
#include "engine/Effects.h"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace tidal {

struct ZoneState {
    ZoneSettings light;
    int ledCount = 0; // Only for zones with a user-set size. 0 = not set yet
};

struct DeviceSettings {
    bool enabled = true;
    std::map<std::string, ZoneState, std::less<>> zones;
};

struct Settings {
    bool on = true;
    int brightness = 100;
    bool memoryEnabled = false;
    std::map<std::string, DeviceSettings, std::less<>> devices;
};

std::string SettingsToText(const Settings& settings);

// Out-of-range values are corrected and unknown ones ignored, so an old or hand-edited file still
// loads. Returns false when the text is not a settings file at all.
bool SettingsFromText(std::string_view text, Settings& settings);

// Missing file: defaults. Damaged file: defaults, and the file is kept as *.damaged.
Settings LoadSettings(const std::filesystem::path& file);

// Writes a temporary file first, so a crash cannot leave a half-written one.
bool SaveSettings(const std::filesystem::path& file, const Settings& settings);

} // namespace tidal
