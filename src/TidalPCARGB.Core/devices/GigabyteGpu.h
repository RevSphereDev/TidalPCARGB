#pragma once
#include "devices/LightingDevice.h"
#include "hal/AdlI2c.h"

#include <array>
#include <memory>
#include <optional>

namespace tidal {

// Gigabyte graphics cards with the "RGB Fusion 2" LED controller, on the card's I2C bus.
namespace gigabytegpu {

using Packet = std::array<uint8_t, 8>;

// A card is only recognized by all four PCI IDs. The address differs per model, and a wrong one could
// reach a voltage controller, so there is no guessing here.
struct Model {
    uint16_t vendorId = 0;
    uint16_t deviceId = 0;
    uint16_t subVendorId = 0;
    uint16_t subDeviceId = 0;
    uint8_t address = 0; // I2C address of the LED controller
    std::string name;
};

// The two writes that give one chip zone (0 to 3) a fixed color.
std::array<Packet, 2> ZoneColor(uint8_t zone, Rgb color);

} // namespace gigabytegpu

class GigabyteGpu final : public LightingDevice {
public:
    // Null when the LED controller does not answer.
    static std::unique_ptr<GigabyteGpu> Create(std::unique_ptr<I2cPort> port, const gigabytegpu::Model& model,
                                               std::string id);

    const DeviceInfo& Info() const override { return info_; }
    bool Begin() override;
    bool Show(const Frame& frame, bool everything) override;
    void End() override {} // Keeps the last color: the card has no "back to saved" command.

private:
    explicit GigabyteGpu(std::unique_ptr<I2cPort> port) : port_(std::move(port)) {}
    bool Send(const gigabytegpu::Packet& packet);

    std::unique_ptr<I2cPort> port_;
    DeviceInfo info_;
    std::optional<Rgb> last_;
};

} // namespace tidal
