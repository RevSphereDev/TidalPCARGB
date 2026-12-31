#pragma once
#include "common/Color.h"

#include <chrono>
#include <string>
#include <vector>

namespace tidal {

enum class DeviceKind { Motherboard, Keyboard, Mouse, Memory, GraphicsCard, Other };

// Where one LED sits, in millimeters from the top left corner of its zone.
struct LedInfo {
    std::string name; // Empty when a number is enough, as on a strip.
    float x = 0;      // Center
    float y = 0;      // Center
    float width = 8;
    float height = 8;
};

// A group of LEDs that is set up together, such as "Back I/O" or one ARGB header.
struct ZoneInfo {
    std::string id;
    std::string name;
    std::vector<LedInfo> leds;
    int maxLeds = 0; // Above 0 when the user chooses the LED count, as for ARGB headers.
};

// How well a device model was tested on real hardware.
struct Trust {
    int confirmedBy = 0; // Users for whom everything in the light test was right
    std::string problem; // What another user reported as wrong, or empty

    friend bool operator==(const Trust&, const Trust&) = default;
};

// A mistake in a driver for memory or graphics cards can do more harm, so these need more users.
constexpr int ConfirmationsNeeded(DeviceKind kind)
{
    return kind == DeviceKind::Memory || kind == DeviceKind::GraphicsCard ? 5 : 3;
}

// Other devices are experimental.
inline bool IsConfirmed(DeviceKind kind, const Trust& trust)
{
    return trust.problem.empty() && trust.confirmedBy >= ConfirmationsNeeded(kind);
}

struct DeviceInfo {
    std::string id; // Stays the same across restarts. Settings are stored under it.
    std::string name;
    std::string vendor;
    DeviceKind kind = DeviceKind::Other;
    std::string connection; // "USB 0B05:1B30"
    std::string details;    // Chip, firmware
    std::vector<ZoneInfo> zones;
    int framesPerSecond = 30;
    std::chrono::seconds refresh{2}; // How often unchanged colors are sent again, in case other software changed them.
};

// colors[zone][led]. Drivers get LED levels, see ForLed. Everything else uses the colors as on the screen.
using Frame = std::vector<std::vector<Rgb>>;

// One controllable device. To support new hardware, implement this and add it to DeviceCatalog.cpp.
//
// After construction, all calls come from a single thread owned by the lighting engine.
// Drivers write colors to temporary memory only and never send "save to flash" commands.
class LightingDevice {
public:
    virtual ~LightingDevice() = default;

    // The initial description. The engine keeps its own copy, so this does not have to follow SetLedCount.
    virtual const DeviceInfo& Info() const = 0;

    // Takes the lights over from the firmware.
    virtual bool Begin() = 0;

    // Shows a frame. Drivers may skip LEDs that did not change, unless `everything` is set.
    virtual bool Show(const Frame& frame, bool everything) = 0;

    // Gives the lights back to the firmware, as far as the hardware allows it.
    virtual void End() = 0;

    // Called for zones with maxLeds > 0, before the first frame of the new size.
    virtual void SetLedCount(size_t /*zone*/, size_t /*count*/) {}
};

// LEDs in a straight line, as on a strip.
inline std::vector<LedInfo> MakeStrip(size_t count)
{
    std::vector<LedInfo> leds(count);
    for (size_t i = 0; i < count; ++i) {
        leds[i].x = 5.0f + 10.0f * static_cast<float>(i);
        leds[i].y = 5.0f;
    }
    return leds;
}

} // namespace tidal
