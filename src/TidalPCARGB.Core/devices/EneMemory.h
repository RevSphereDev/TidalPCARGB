#pragma once
#include "devices/LightingDevice.h"
#include "hal/SmBus.h"

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tidal {

// ENE LED controller, used on G.Skill Trident Z RGB and similar memory modules.
//
// After power-on every stick listens on the same address, 0x77. Each one must first be moved to
// an address of its own. That is lost when the PC powers off, and nothing is written to flash.
namespace ene {

inline constexpr uint8_t kSharedAddress = 0x77;
inline constexpr size_t kMaxSticks = 8;

enum Register : uint16_t {
    kVersion = 0x1000,       // 16 characters
    kConfig = 0x1C00,        // 64 bytes
    kColorsV1 = 0x8000,      // 5 LEDs
    kDirectMode = 0x8020,    // 1 = show the color registers, 0 = built-in effect
    kApply = 0x80A0,
    kSlotSelect = 0x80F8,
    kSlotAddress = 0x80F9,
    kColorsV2 = 0x8100,      // Up to 10 LEDs
};

struct Stick {
    uint8_t address = 0;
    uint8_t slot = 0;
    std::string version;
    uint16_t colorRegister = kColorsV1;
    size_t leds = 0;
};

// True when an ENE controller answers here. Only reads.
bool IsController(SmBus& bus, uint8_t address);

std::optional<uint8_t> ReadRegister(SmBus& bus, uint8_t address, uint16_t reg);
bool WriteRegister(SmBus& bus, uint8_t address, uint16_t reg, uint8_t value);

// Such as "DIMM_LED-0102". Decides which registers hold the colors.
std::string ReadVersion(SmBus& bus, uint8_t address);

// Writes 1 to 3 bytes, starting at `reg`.
bool WriteRegisters(SmBus& bus, uint8_t address, uint16_t reg, std::span<const uint8_t> values);

// Gives every stick that still sits on the shared address one of its own. Returns how many moved.
size_t MoveSticksFromSharedAddress(SmBus& bus);

// Lists the sticks that have their own address. Only reads. Stops after `expected` sticks, because motherboards
// have other chips on some of these addresses.
std::vector<Stick> FindSticks(SmBus& bus, size_t expected);

// True for memory part numbers known to use this controller.
bool IsSupportedModule(std::string_view partNumber);

} // namespace ene

inline constexpr const char* kMemoryDeviceId = "smbus-ene-memory";

// What the PC says about its RGB memory, without talking to it.
struct RgbMemory {
    std::string partNumber;
    size_t sticks = 0;
    std::vector<uint8_t> slots; // In the order they sit on the board, starting next to the processor
};

class EneMemory final : public LightingDevice {
public:
    // Null when no supported stick is found.
    static std::unique_ptr<EneMemory> Create(std::unique_ptr<SmBus> bus, const RgbMemory& memory);

    const DeviceInfo& Info() const override { return info_; }
    bool Begin() override;
    bool Show(const Frame& frame, bool everything) override;
    void End() override;

private:
    EneMemory(std::unique_ptr<SmBus> bus, std::vector<ene::Stick> sticks, const std::string& partNumber);

    std::unique_ptr<SmBus> bus_;
    std::vector<ene::Stick> sticks_;
    DeviceInfo info_;
    Frame last_;
};

} // namespace tidal
