#pragma once
// Temperatures that Windows itself knows. Reading them needs no special rights.
#include "common/Win32.h"

#include <optional>
#include <string>
#include <vector>

namespace tidal {

struct GraphicsAdapter {
    LUID id; // Changes when the graphics driver restarts
    std::string name;
};

// Only those that tell their temperature.
std::vector<GraphicsAdapter> FindGraphicsAdapters();

struct NvmeDrive {
    std::wstring path;
    std::string model;
};

// Other drives are left out: a hard disk takes long to answer, and the question may wake it up.
std::vector<NvmeDrive> FindNvmeDrives();

// In degrees Celsius. Empty when there is no answer, for example because the device is gone.
std::optional<double> ReadTemperature(const GraphicsAdapter& adapter);
std::optional<double> ReadTemperature(const NvmeDrive& drive);

} // namespace tidal
