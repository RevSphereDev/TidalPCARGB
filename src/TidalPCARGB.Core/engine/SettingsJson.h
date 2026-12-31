#pragma once
// JSON form of the lighting settings, shared by the settings file and the pipe API.
// Kept apart from Settings.h because json.hpp is slow to compile.
#include "engine/Settings.h"

#include <nlohmann/json.hpp>

namespace tidal {

inline constexpr int kMaxNesting = 16;

// Returns a "discarded" value for bad input and never throws. Values nested deeper than
// kMaxNesting are dropped.
nlohmann::json ParseJson(std::string_view text);

// Never throws either: bytes that are not valid UTF-8 are replaced. indent -1 = everything on one line.
std::string DumpJson(const nlohmann::json& value, int indent = -1);

nlohmann::json ToJson(const ZoneSettings& settings);

// Fields that are missing or invalid keep their value from `base`.
ZoneSettings ZoneSettingsFromJson(const nlohmann::json& json, ZoneSettings base);

} // namespace tidal
