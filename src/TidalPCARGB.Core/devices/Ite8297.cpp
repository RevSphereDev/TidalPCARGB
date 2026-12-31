#include "devices/Ite8297.h"

#include "common/Log.h"

#include <algorithm>
#include <format>
#include <string_view>
#include <thread>

namespace tidal {

namespace ite8297 {

namespace {

constexpr uint8_t kReportId = 0xCC;
constexpr uint8_t kCommandZone = 0x20; // plus the zone index
constexpr uint8_t kCommandApply = 0x28;
constexpr uint8_t kCommandStrip = 0x58; // plus the header number
constexpr uint8_t kEffectStatic = 1;
constexpr size_t kLedsPerPacket = 19;

ColorOrder ParseOrder(const uint8_t* bytes)
{
    const ColorOrder order{.r = bytes[2], .g = bytes[1], .b = bytes[0]};
    const bool valid = order.r < 3 && order.g < 3 && order.b < 3 && order.r != order.g && order.r != order.b &&
                       order.g != order.b;
    return valid ? order : ColorOrder{}; // GRB, what nearly all ARGB strips use
}

} // namespace

Packet Command(uint8_t id, uint8_t a, uint8_t b)
{
    return Packet{kReportId, id, a, b};
}

std::optional<ChipInfo> ParseChipInfo(const Packet& reply)
{
    // Reply layout: 4-7 firmware, 9 strip sizes, 12-39 product name, 44 and 48 strip color orders.
    const std::string_view product(reinterpret_cast<const char*>(&reply[12]), 28);
    ChipInfo info;
    info.product = product.substr(0, product.find('\0'));
    if (!info.product.starts_with("IT")) return std::nullopt;

    info.firmware = std::format("{}.{}.{}.{}", reply[4], reply[5], reply[6], reply[7]);
    info.stripSizeCodes = {static_cast<uint8_t>(reply[9] & 0x0F), static_cast<uint8_t>(reply[9] >> 4)};
    info.stripOrders = {ParseOrder(&reply[44]), ParseOrder(&reply[48])};
    return info;
}

Packet ZoneColor(uint8_t zoneIndex, Rgb color)
{
    Packet packet = Command(static_cast<uint8_t>(kCommandZone + zoneIndex));
    packet[2] = static_cast<uint8_t>(1u << zoneIndex);
    packet[11] = kEffectStatic;
    packet[12] = 255; // Brightness. The engine has already dimmed the color.
    packet[14] = color.b;
    packet[15] = color.g;
    packet[16] = color.r;
    return packet;
}

Packet Apply(uint32_t zoneMask)
{
    return Command(kCommandApply, static_cast<uint8_t>(zoneMask & 0xFF), static_cast<uint8_t>((zoneMask >> 8) & 0xFF));
}

std::vector<Packet> StripColors(int header, std::span<const Rgb> colors, ColorOrder order)
{
    std::vector<Packet> packets;
    for (size_t first = 0; first < colors.size(); first += kLedsPerPacket) {
        const auto part = colors.subspan(first, std::min(kLedsPerPacket, colors.size() - first));
        const size_t offset = first * 3;

        Packet packet = Command(static_cast<uint8_t>(kCommandStrip + header), static_cast<uint8_t>(offset & 0xFF),
                                static_cast<uint8_t>(offset >> 8));
        packet[4] = static_cast<uint8_t>(part.size() * 3);
        for (size_t i = 0; i < part.size(); ++i) {
            uint8_t* led = &packet[5 + i * 3];
            led[order.r] = part[i].r;
            led[order.g] = part[i].g;
            led[order.b] = part[i].b;
        }
        packets.push_back(packet);
    }
    return packets;
}

uint8_t StripSizeCode(size_t leds)
{
    if (leds <= 32) return 0;
    if (leds <= 64) return 1;
    if (leds <= 256) return 2;
    if (leds <= 512) return 3;
    return 4;
}

size_t StripCapacity(uint8_t sizeCode)
{
    constexpr std::array<size_t, 5> kSteps{32, 64, 256, 512, 1024};
    return sizeCode < kSteps.size() ? kSteps[sizeCode] : kSteps.back();
}

} // namespace ite8297

namespace {

using namespace ite8297;

constexpr uint8_t kCommandBeat = 0x31;          // Music mode of the vendor software
constexpr uint8_t kCommandStripEffects = 0x32;  // A set bit stops the built-in effect of that header
constexpr uint8_t kCommandStripSizes = 0x34;
constexpr uint8_t kCommandInfo = 0x60;
constexpr size_t kDefaultStripLeds = 32;
constexpr std::chrono::milliseconds kSettleTime{50};

std::vector<OnboardZone> AllOutputs()
{
    std::vector<OnboardZone> zones;
    for (int output = 0; output <= kLastOnboardOutput; ++output) {
        zones.push_back({.id = std::format("zone-{}", output + 1),
                         .name = std::format("Zone {}", output + 1),
                         .output = static_cast<uint8_t>(output)});
    }
    return zones;
}

} // namespace

std::unique_ptr<Ite8297Motherboard> Ite8297Motherboard::Create(std::unique_ptr<HidPort> port,
                                                               const std::string& name, std::vector<OnboardZone> zones)
{
    Packet reply{0xCC};
    if (!port->SetFeature(Command(kCommandInfo)) || !port->GetFeature(reply)) {
        LogWarning("The motherboard RGB chip did not answer");
        return nullptr;
    }
    const auto chip = ParseChipInfo(reply);
    if (!chip) {
        LogWarning("The motherboard RGB chip sent an unexpected answer");
        return nullptr;
    }
    if (zones.empty()) zones = AllOutputs();
    return std::unique_ptr<Ite8297Motherboard>(new Ite8297Motherboard(std::move(port), *chip, name, zones));
}

Ite8297Motherboard::Ite8297Motherboard(std::unique_ptr<HidPort> port, const ChipInfo& chip,
                                       const std::string& name, const std::vector<OnboardZone>& zones)
    : port_(std::move(port)), chip_(chip)
{
    info_ = {.id = "usb-048d-8297",
             .name = name.empty() ? std::string("Gigabyte motherboard") : name,
             .vendor = "Gigabyte",
             .kind = DeviceKind::Motherboard,
             .connection = "USB 048D:8297",
             .details = std::format("{}, firmware {}", chip.product, chip.firmware)};

    // The ARGB headers come first, because that is where fans and strips are connected.
    for (uint8_t header = 0; header < 2; ++header) {
        info_.zones.push_back({.id = std::format("argb-{}", header + 1),
                               .name = std::format("ARGB header D_LED{}", header + 1),
                               .leds = MakeStrip(kDefaultStripLeds),
                               .maxLeds = kMaxStripLeds});
        targets_.push_back({.strip = true, .index = header});
        stripLeds_[header] = kDefaultStripLeds;
    }
    for (const OnboardZone& zone : zones) {
        info_.zones.push_back({.id = zone.id, .name = zone.name, .leds = MakeStrip(1)});
        targets_.push_back({.strip = false, .index = zone.output});
    }
}

bool Ite8297Motherboard::Send(const Packet& packet)
{
    return port_->SetFeature(packet);
}

bool Ite8297Motherboard::SendStripSizes()
{
    const std::array<uint8_t, 2> codes{StripSizeCode(stripLeds_[0]), StripSizeCode(stripLeds_[1])};
    if (codes == chip_.stripSizeCodes) return true;
    if (!Send(Command(kCommandStripSizes, static_cast<uint8_t>(codes[0] | (codes[1] << 4))))) return false;
    chip_.stripSizeCodes = codes;
    return true;
}

bool Ite8297Motherboard::DarkenStrip(uint8_t header)
{
    const std::vector<Rgb> dark(StripCapacity(chip_.stripSizeCodes[header]));
    return std::ranges::all_of(StripColors(header, dark, chip_.stripOrders[header]),
                               [this](const Packet& packet) { return Send(packet); });
}

bool Ite8297Motherboard::Begin()
{
    last_.clear();
    if (!Send(Command(kCommandBeat, 0)) || !Send(Command(kCommandStripEffects, 0x03))) return false;
    std::this_thread::sleep_for(kSettleTime); // The chip needs a moment to stop its own strip effects.

    // LEDs past the count we were given would otherwise freeze in the middle of the old effect.
    return SendStripSizes() && DarkenStrip(0) && DarkenStrip(1);
}

bool Ite8297Motherboard::Show(const Frame& frame, bool everything)
{
    uint32_t changedZones = 0;
    for (size_t i = 0; i < targets_.size() && i < frame.size(); ++i) {
        const auto& colors = frame[i];
        if (colors.empty()) continue;
        if (!everything && i < last_.size() && last_[i] == colors) continue;

        if (targets_[i].strip) {
            const uint8_t header = targets_[i].index;
            for (const Packet& packet : StripColors(header, colors, chip_.stripOrders[header])) {
                if (!Send(packet)) return false;
            }
        } else {
            if (!Send(ZoneColor(targets_[i].index, colors.front()))) return false;
            changedZones |= 1u << targets_[i].index;
        }
    }
    if (changedZones != 0 && !Send(Apply(changedZones))) return false;
    last_ = frame;
    return true;
}

void Ite8297Motherboard::End()
{
    // Onboard zones keep their last color: the chip has no "back to saved" command.
    Send(Command(kCommandStripEffects, 0));
}

void Ite8297Motherboard::SetLedCount(size_t zone, size_t count)
{
    if (zone >= targets_.size() || !targets_[zone].strip) return;
    const uint8_t header = targets_[zone].index;

    // LEDs keep their last color once the chip stops sending to them, so darken before getting shorter...
    DarkenStrip(header);
    std::this_thread::sleep_for(kSettleTime);
    stripLeds_[header] = count;
    SendStripSizes();
    // ...and after getting longer, because that part of the chip's memory can hold old colors.
    DarkenStrip(header);
}

} // namespace tidal
