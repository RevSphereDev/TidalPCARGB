#pragma once
#include "common/Color.h"
#include "engine/Signals.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct lua_State;

namespace tidal {

struct ScriptLed {
    std::string name;
    double x = 0; // 0 is the left edge of the zone and 1 the right one
    double y = 0; // 0 is the top and 1 the bottom

    friend bool operator==(const ScriptLed&, const ScriptLed&) = default;
};

// Everything a script gets to know for one picture of one zone.
struct ScriptPicture {
    std::vector<ScriptLed> leds;
    double width = 0; // Of the zone, in millimeters
    double height = 0;
    double cycles = 0;
    double seconds = 0;
    std::vector<Rgb> colors;
    SoundLevels sound;
    std::vector<Rgb> screen; // As in ScreenColors, or empty when the effect does not use it
};

struct ScriptAnswer {
    enum class Result : uint8_t { Ok, Error, TooSlow, NoSandbox };
    Result result = Result::Ok;
    std::vector<Rgb> colors; // One per LED, for Ok
    std::string error;       // For the user, for everything else
};

// Runs the script of an effect for one zone, see effects/README.md.
//
// A script can only calculate: there are no functions for files, programs or the network. Its time and memory are
// limited. One long operation inside Lua (such as a search with a bad pattern) cannot be interrupted here, so
// somebody else has to watch the time too, see ScriptHost.
class LuaScript {
public:
    static constexpr std::chrono::milliseconds kMaxTime{50};
    static constexpr size_t kMaxMemory = 4 * 1024 * 1024;

    explicit LuaScript(std::string text);
    ~LuaScript();
    LuaScript(const LuaScript&) = delete;
    LuaScript& operator=(const LuaScript&) = delete;

    // Loads the script before its first picture. After anything but Ok, it starts from the beginning.
    ScriptAnswer Draw(const ScriptPicture& picture);

private:
    struct Closer {
        void operator()(lua_State* state) const noexcept;
    };

    std::string text_;
    std::vector<ScriptLed> leds_; // As the script knows them
    size_t memory_ = 0;           // Must outlive state_
    std::unique_ptr<lua_State, Closer> state_;
};

} // namespace tidal
