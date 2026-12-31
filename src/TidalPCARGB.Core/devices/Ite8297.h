#pragma once
#include "devices/LightingDevice.h"
#include "hal/Hid.h"

#include <array>
#include <memory>
#include <optional>
#include <span>

namespace tidal {

// ITE IT8297, the RGB controller on Gigabyte X570 boards ("RGB Fusion 2").
// Everything is a 64-byte HID feature report that starts with 0xCC.
namespace ite8297 {

inline constexpr uint16_t kVendorId = 0x048D;
inline constexpr uint16_t kProductId = 0x8297;
inline constexpr uint16_t kUsagePage = 0xFF89;
inline constexpr uint16_t kUsage = 0x00CC;
inline constexpr int kMaxStripLeds = 1024;
inline constexpr int kLastOnboardOutput = 4;

using Packet = std::array<uint8_t, 64>;

// Position of each channel within the 3 bytes of one LED.
struct ColorOrder {
    uint8_t r = 1;
    uint8_t g = 0;
    uint8_t b = 2;

    friend constexpr bool operator==(const ColorOrder&, const ColorOrder&) = default;
};

struct ChipInfo {
    std::string product;
    std::string firmware;
    std::array<uint8_t, 2> stripSizeCodes{};
    std::array<ColorOrder, 2> stripOrders{};
};

// One light on the board, or one 12 V header. Which output of the chip drives which light differs per board.
struct OnboardZone {
    std::string id;
    std::string name;
    uint8_t output = 0;
};

Packet Command(uint8_t id, uint8_t a = 0, uint8_t b = 0);
std::optional<ChipInfo> ParseChipInfo(const Packet& reply);

// Sets one onboard zone to a fixed color. Takes effect after Apply.
Packet ZoneColor(uint8_t zoneIndex, Rgb color);
Packet Apply(uint32_t zoneMask);

// Colors for all LEDs on an ARGB header (0 or 1), 19 per packet.
std::vector<Packet> StripColors(int header, std::span<const Rgb> colors, ColorOrder order);

// The chip knows strip lengths only in steps: up to 32, 64, 256, 512 or 1024.
uint8_t StripSizeCode(size_t leds);
size_t StripCapacity(uint8_t sizeCode);

} // namespace ite8297

class Ite8297Motherboard final : public LightingDevice {
public:
    // Without `zones`, all outputs are shown with a number, and "Identify" tells which is which.
    // Null when the chip does not answer.
    static std::unique_ptr<Ite8297Motherboard> Create(std::unique_ptr<HidPort> port, const std::string& name,
                                                      std::vector<ite8297::OnboardZone> zones = {});

    const DeviceInfo& Info() const override { return info_; }
    bool Begin() override;
    bool Show(const Frame& frame, bool everything) override;
    void End() override;
    void SetLedCount(size_t zone, size_t count) override;

private:
    // What each entry of info_.zones is on the chip.
    struct Target {
        bool strip = false;
        uint8_t index = 0; // Zone register, or ARGB header number
    };

    Ite8297Motherboard(std::unique_ptr<HidPort> port, const ite8297::ChipInfo& chip, const std::string& name,
                       const std::vector<ite8297::OnboardZone>& zones);
    bool Send(const ite8297::Packet& packet);
    bool SendStripSizes();
    bool DarkenStrip(uint8_t header);

    std::unique_ptr<HidPort> port_;
    ite8297::ChipInfo chip_;
    DeviceInfo info_;
    std::vector<Target> targets_;
    std::array<size_t, 2> stripLeds_{};
    Frame last_;
};

} // namespace tidal
