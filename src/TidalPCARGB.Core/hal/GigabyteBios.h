#pragma once
#include "common/Win32.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace tidal {

// The functions that a Gigabyte BIOS offers to Windows, called by number.
//
// Windows passes the calls on with its own ACPI driver, so this needs no driver from anyone else. The BIOS also
// has functions that set voltages or write anywhere in the PC. So each class that uses this keeps to a short
// list, and every call was first run through the BIOS code in a simulator.
class BiosFunctions {
public:
    // The BIOS reads this many bytes in every function, even if it does not use them all.
    static constexpr size_t kShortestInput = 8;

    // Needs administrator rights. Returns null and fills `error` on failure.
    static std::unique_ptr<BiosFunctions> Open(std::string& error);

    virtual ~BiosFunctions() = default;

    // Returns the number that the function answers with. Empty when the call failed, or when this function
    // never answers.
    virtual std::optional<uint32_t> Call(uint32_t function, std::span<const uint8_t> input) = 0;
};

// The chip on the motherboard that measures temperatures.
struct SensorChip {
    uint16_t selectPort; // Takes the number of a register. The next port then has its content
    uint8_t cpu;         // Registers, as this motherboard uses them
    uint8_t chipset;
    uint8_t board;
};

// A motherboard whose BIOS code was checked.
struct GigabyteBoard {
    std::string_view name;
    std::array<uint8_t, 4> memorySlots; // In the order they sit on the board, starting next to the processor
    SensorChip sensors;
};

// Null for every other board, because its BIOS may number the functions differently.
const GigabyteBoard* FindGigabyteBoard(std::string_view name);

// Opens a lock that all hardware tools on Windows share, such as HWiNFO, OpenRGB and Armoury Crate.
// Returns null and fills `error` on failure.
UniqueHandle OpenSharedLock(const wchar_t* name, std::string& error);

// Waits half a second at most. Must be given back with ReleaseMutex, on the same thread.
bool TakeSharedLock(HANDLE lock);

} // namespace tidal
