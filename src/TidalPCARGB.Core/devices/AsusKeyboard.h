#pragma once
#include "devices/HidLampArray.h"
#include "devices/LightingDevice.h"
#include "hal/Hid.h"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tidal {

// The color commands of ASUS keyboards. For models that accept colors over HID LampArray but stay dark.
namespace asuskeyboard {

inline constexpr uint16_t kUsagePage = 0xFF00;
inline constexpr size_t kReportSize = 65; // Report ID 0 and 64 bytes
inline constexpr size_t kKeysPerCommand = 15;

struct KeyColor {
    uint8_t key = 0; // The keyboard's own number for it
    Rgb color;
};

// The keyboard's own number for a key. `usage` is its HID usage, or 0 for the Fn key.
std::optional<uint8_t> KeyNumber(uint8_t usage);

std::vector<uint8_t> AskVersion();

// The commands for one picture, 15 keys each. The keyboard shows it, and answers, after the last one.
std::vector<std::vector<uint8_t>> SetColors(std::span<const KeyColor> keys);

} // namespace asuskeyboard

class AsusKeyboard final : public LightingDevice {
public:
    // `lamps` tells which keys there are and where. Null when the keyboard does not answer.
    static std::unique_ptr<AsusKeyboard> Create(std::unique_ptr<HidCommandPort> port,
                                                std::unique_ptr<HidLampArray> lamps);

    const DeviceInfo& Info() const override { return info_; }
    bool Begin() override;
    bool Show(const Frame& frame, bool everything) override;
    void End() override {} // Keeps the last colors: no "back to your own effect" command is known.

private:
    AsusKeyboard(std::unique_ptr<HidCommandPort> port, std::unique_ptr<HidLampArray> lamps);

    // Waits for the answer to a command that was sent. Empty when there is none.
    std::vector<uint8_t> Answer(uint8_t command);

    std::unique_ptr<HidCommandPort> port_;
    std::unique_ptr<HidLampArray> lamps_;
    DeviceInfo info_;
    std::vector<std::optional<uint8_t>> keys_; // Number of the key at each LED
    std::vector<Rgb> last_;
};

} // namespace tidal
