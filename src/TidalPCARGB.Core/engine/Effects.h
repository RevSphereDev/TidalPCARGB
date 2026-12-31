#pragma once
#include "devices/LightingDevice.h"
#include "engine/Signals.h"

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tidal {

enum class EffectId { Off, Static, Breathing, Cycle, Rainbow, Tide, Comet, Twinkle, Bars, Pulse, Screen, Custom, Script };

struct EffectInfo {
    EffectId id;
    std::string_view key;  // Used in the settings file and by the client
    std::string_view name;
    int colors;            // How many colors the user picks
    bool animated;         // Has a speed
    bool directional;      // Can run the other way
    bool sound = false;    // Moves with the music
    bool screen = false;   // Shows the colors of the screen
};

std::span<const EffectInfo> AllEffects(); // Without scripts, see ScriptEffects.h
const EffectInfo& GetEffect(EffectId id); // For a script only a placeholder
std::optional<EffectId> ParseEffect(std::string_view key);

// In the settings and for the client, a script is "script:" and its ID.
inline constexpr std::string_view kScriptPrefix = "script:";
inline constexpr int kMaxScriptColors = 2;
bool IsScriptId(std::string_view id); // 1 to 40 small letters, digits and "-"

inline constexpr std::string_view kFollowSound = "sound";

// How one zone is lit.
struct ZoneSettings {
    EffectId effect = EffectId::Tide;
    std::vector<Rgb> colors{{0, 40, 255}, {0, 255, 170}};
    int speed = 40;       // 1 to 100
    int brightness = 100; // 0 to 100
    bool reverse = false;
    std::vector<Rgb> custom; // One color per LED, for EffectId::Custom
    std::string script;      // ID of the script, for EffectId::Script

    // What decides on the color: kFollowSound, the ID of a temperature sensor, or empty for the colors above.
    // The color then moves along `scale`: from cool to hot, or from quiet to loud.
    std::string follow;
    std::array<Rgb, 3> scale{{{0, 40, 255}, {0, 255, 0}, {255, 0, 0}}};
    int coolAt = 40; // Where the scale of a temperature starts and ends, in degrees Celsius
    int hotAt = 80;

    friend bool operator==(const ZoneSettings&, const ZoneSettings&) = default;
};

// How often an effect repeats per second at this speed: once in 20 seconds at 1, once a second at 100.
double CyclesPerSecond(int speed);

// Sets the colors to a place on the scale: 0 is its first color and 1 its last.
void UseScaleColor(ZoneSettings& settings, double place);

// Colors of one zone after `cycles` repetitions of its effect (0 or more, fractions included).
// Taking cycles instead of time lets the caller change the speed without a visible jump.
std::vector<Rgb> RenderZone(const ZoneSettings& settings, std::span<const LedInfo> leds, double cycles,
                            const SoundLevels& sound = {}, const ScreenColors& screen = {});

} // namespace tidal
