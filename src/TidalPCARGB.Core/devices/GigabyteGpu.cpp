#include "devices/GigabyteGpu.h"

#include "common/Log.h"

#include <format>

namespace tidal {

namespace gigabytegpu {

namespace {

constexpr uint8_t kCommandMode = 0x88;
constexpr uint8_t kCommandColorA = 0xB0; // Zones 0 and 1
constexpr uint8_t kCommandColorB = 0xB1; // Zone 2
constexpr uint8_t kCommandColor = 0x40;  // Zone 3
constexpr uint8_t kModeStatic = 1;
constexpr uint8_t kSpeedNormal = 2;
constexpr uint8_t kFullBrightness = 0x63;

} // namespace

std::array<Packet, 2> ZoneColor(uint8_t zone, Rgb color)
{
    const Packet mode{kCommandMode, kModeStatic, kSpeedNormal, kFullBrightness, 0, static_cast<uint8_t>(zone + 1)};
    switch (zone) {
    case 0:
    case 1:
        // This command always sets both zones.
        return {mode, Packet{kCommandColorA, kModeStatic, color.r, color.g, color.b, color.r, color.g, color.b}};
    case 2:
        return {mode, Packet{kCommandColorB, kModeStatic, color.r, color.g, color.b}};
    default:
        return {mode, Packet{kCommandColor, color.r, color.g, color.b, static_cast<uint8_t>(zone + 1)}};
    }
}

} // namespace gigabytegpu

std::unique_ptr<GigabyteGpu> GigabyteGpu::Create(std::unique_ptr<I2cPort> port, const gigabytegpu::Model& model,
                                                 std::string id)
{
    // The controller answers this query with 0xAB, whatever the model.
    constexpr uint8_t kCommandQuery = 0xAB;
    std::array<uint8_t, 4> reply{}; // Not more: asking for 8 bytes blocks the chip for a while.
    if (!port->Write(gigabytegpu::Packet{kCommandQuery}) || !port->Read(reply) || reply[0] != kCommandQuery) {
        LogWarning("{}: the LED controller did not answer", model.name);
        return nullptr;
    }

    std::unique_ptr<GigabyteGpu> device(new GigabyteGpu(std::move(port)));
    device->info_ = {.id = std::move(id),
                     .name = model.name,
                     .vendor = "Gigabyte",
                     .kind = DeviceKind::GraphicsCard,
                     .connection = std::format("PCI {:04X}:{:04X}", model.vendorId, model.deviceId),
                     .details = std::format("LED controller {:02X} {:02X} {:02X}", reply[1], reply[2], reply[3]),
                     .zones = {{.id = "logo", .name = "Logo", .leds = MakeStrip(1)}},
                     .framesPerSecond = 10,
                     .refresh = std::chrono::seconds(10)};
    return device;
}

bool GigabyteGpu::Send(const gigabytegpu::Packet& packet)
{
    // Measured: the chip always refuses exactly one write after it was read from. So try twice.
    return port_->Write(packet) || port_->Write(packet);
}

bool GigabyteGpu::Begin()
{
    last_.reset();
    return true;
}

bool GigabyteGpu::Show(const Frame& frame, bool everything)
{
    if (frame.empty() || frame[0].empty()) return false;
    const Rgb color = frame[0][0];
    if (!everything && last_ == color) return true;

    // The card has one light, but which chip zone drives it is not documented. So set all of them.
    for (const uint8_t zone : {uint8_t{0}, uint8_t{1}, uint8_t{2}, uint8_t{3}}) {
        for (const gigabytegpu::Packet& packet : gigabytegpu::ZoneColor(zone, color)) {
            if (!Send(packet)) return false;
        }
    }
    last_ = color;
    return true;
}

} // namespace tidal
