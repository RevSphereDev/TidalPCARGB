#pragma once
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tidal {

// A temperature of this PC that lights can follow.
struct TemperatureSensor {
    std::string id;      // Stays the same across restarts. Settings refer to it.
    std::string name;    // "CPU"
    int coolAt = 40;     // What is cool and what is hot for this part, in degrees Celsius. The user can change both.
    int hotAt = 80;
    std::string problem; // Why it cannot be read, or empty
    std::function<std::optional<double>()> read;
};

// Every temperature that can be read here. The CPU is always in the list, if need be with its problem, because
// that is the one people look for.
std::vector<TemperatureSensor> FindTemperatureSensors(std::string_view boardName);

} // namespace tidal
