#pragma once
// Effects that are scripts in a folder of their own, as the rest of the program sees them.
#include "devices/LightingDevice.h"
#include "engine/Effects.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tidal {

struct ScriptInfo {
    std::string id; // Name of its folder
    std::string name;
    std::string author;
    int colors = 0;
    bool animated = true;
    bool directional = false;
    bool sound = false;
    bool screen = false;
    std::vector<Rgb> preview; // What it looks like on a few LEDs, or empty
    std::string problem;      // Why it does not run, or empty

    friend bool operator==(const ScriptInfo&, const ScriptInfo&) = default;
};

// All functions can be called from any thread.
class ScriptEffects {
public:
    virtual ~ScriptEffects() = default;

    virtual std::vector<ScriptInfo> List() const = 0;
    virtual std::optional<ScriptInfo> Find(std::string_view id) const = 0;

    // Where users put their own effects.
    virtual std::string Folder() const = 0;

    // The colors before the brightness. `zone` names the zone on this PC. Empty when the script does not run. Can take
    // longer than a normal effect, but never more than about a second.
    virtual std::optional<std::vector<Rgb>> Render(const ZoneSettings& settings, const std::string& zone,
                                                   std::span<const LedInfo> leds, double cycles, double seconds,
                                                   const SoundLevels& sound, const ScreenColors& screen) = 0;
};

} // namespace tidal
