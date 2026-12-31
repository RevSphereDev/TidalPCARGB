#pragma once
// What the lights can follow: the music that plays, the temperatures of the PC, and the colors of the screen.
#include "common/Color.h"

#include <array>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tidal {

// How loud the music is right now. Everything goes from 0 (silent) to 1 (as loud as the music gets).
struct SoundLevels {
    std::array<double, 24> tones{}; // From the lowest to the highest
    double bass = 0;                // Goes up with every beat
    double loudness = 0;            // All tones together, slower
};

// The average colors of the main screen, row by row from the top left. Never the picture itself: there are so few
// cells that nothing can be read or recognized.
struct ScreenColors {
    static constexpr size_t kColumns = 32;
    static constexpr size_t kRows = 18;
    static constexpr size_t kCount = kColumns * kRows;
    std::array<Rgb, kCount> cells{};
};

// A temperature sensor, as the user sees it.
struct SensorInfo {
    std::string id; // Stays the same across restarts. Settings refer to it.
    std::string name;
    int coolAt = 40; // What is cool and what is hot for this part, in degrees Celsius
    int hotAt = 80;
    std::string problem; // Why it cannot be read, or empty

    friend bool operator==(const SensorInfo&, const SensorInfo&) = default;
};

// What was measured last. Only holds what is in use.
struct SignalReadings {
    std::map<std::string, double> temperatures; // By the ID of the sensor
    std::optional<double> loudness;             // Empty while nobody follows the music
    std::optional<bool> screen;                 // Whether the screen can be read. Empty while nobody follows it
};

// All functions return at once and can be called from any thread.
class Signals {
public:
    virtual ~Signals() = default;

    // Asking is enough: what somebody asks for is measured from then on, and no longer when nobody asks for some
    // seconds. A temperature is empty until the first measurement, and while the sensor does not answer.
    virtual SoundLevels Sound() = 0;
    virtual std::optional<double> Temperature(std::string_view sensor) = 0;
    virtual ScreenColors Screen() = 0;

    // These do not count as asking.
    virtual std::vector<SensorInfo> Sensors() = 0;
    virtual SignalReadings Readings() const = 0;

    // New colors from the program that reads the screen, see ScreenMonitor.
    virtual bool ReceiveScreen(std::span<const Rgb> colors) = 0;
};

} // namespace tidal
