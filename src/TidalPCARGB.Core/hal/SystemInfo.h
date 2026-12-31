#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace tidal {

struct MemoryModule {
    std::string slot;
    std::string partNumber;
};

struct SystemInfo {
    std::string boardVendor;
    std::string boardName;
    std::vector<MemoryModule> memory; // Only slots that hold a module.
};

// Read from the SMBIOS table that Windows already has in memory. Touches no hardware.
SystemInfo ReadSystemInfo();

// `structures` is the SMBIOS structure table without its Windows header.
SystemInfo ParseSmbios(std::span<const uint8_t> structures);

// File names of every running process, such as "OpenRGB.exe".
std::vector<std::string> RunningProcesses();

} // namespace tidal
