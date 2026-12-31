#pragma once
#include "devices/LightingDevice.h"
#include "hal/Hid.h"

#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace tidal {

// HID LampArray, the public standard behind Windows Dynamic Lighting (HID Usage Tables, page 0x59).
// Works with any keyboard, mouse or other device that follows it, without knowing the model.
namespace lamparray {

inline constexpr uint16_t kUsagePage = 0x59;
inline constexpr uint16_t kUsage = 0x01;
inline constexpr size_t kLampsPerUpdate = 8;

// Report IDs differ per device, so they are read from its report descriptor.
struct Reports {
    uint8_t attributes = 0;
    uint8_t lampRequest = 0;
    uint8_t lampResponse = 0;
    uint8_t multiUpdate = 0;
    uint8_t rangeUpdate = 0;
    uint8_t control = 0;
};

struct Attributes {
    uint16_t lampCount = 0;
    uint32_t kind = 0;
    uint32_t minUpdateMicroseconds = 0;
};

struct Lamp {
    uint16_t id = 0;
    float x = 0; // Millimeters
    float y = 0;
    uint8_t key = 0; // HID keyboard usage of the key this lamp belongs to, or 0
};

struct LampColor {
    uint16_t id = 0;
    Rgb color;
};

// Null when the device does not use the standard report layout.
std::optional<Reports> FindReports(std::span<const HidFeatureField> fields);

Attributes ParseAttributes(std::span<const uint8_t> report);
Lamp ParseLamp(std::span<const uint8_t> report);

// `size` is the device's feature report length. The device shows the change once `last` is set.
std::vector<uint8_t> MultiUpdate(const Reports& reports, size_t size, std::span<const LampColor> lamps, bool last);
std::vector<uint8_t> RangeUpdate(const Reports& reports, size_t size, uint16_t first, uint16_t last, Rgb color);

// "A", "Enter", "F5"
std::string_view KeyName(uint8_t key);

// The standard gives only key centers. This works out the key sizes from the gaps between them.
std::vector<LedInfo> LayOutKeys(std::span<const Lamp> lamps);

} // namespace lamparray

class HidLampArray final : public LightingDevice {
public:
    // Null when the device does not follow the standard.
    static std::unique_ptr<HidLampArray> Create(std::unique_ptr<HidPort> port, const HidInfo& hid,
                                                std::span<const HidFeatureField> fields, std::string id,
                                                std::string name);

    const DeviceInfo& Info() const override { return info_; }

    // One for each LED, in the same order.
    std::span<const lamparray::Lamp> Lamps() const { return lamps_; }

    bool Begin() override;
    bool Show(const Frame& frame, bool everything) override;
    void End() override;

private:
    HidLampArray(std::unique_ptr<HidPort> port, const lamparray::Reports& reports, size_t reportSize);
    bool SetFirmwareControl(bool on);

    std::unique_ptr<HidPort> port_;
    lamparray::Reports reports_;
    size_t reportSize_;
    DeviceInfo info_;
    std::vector<lamparray::Lamp> lamps_;
    std::vector<Rgb> last_;
};

} // namespace tidal
