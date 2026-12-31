#include "devices/EneMemory.h"

#include "common/Log.h"

#include <algorithm>
#include <format>
#include <set>

namespace tidal {

namespace ene {

namespace {

// Bus commands of the controller.
constexpr uint8_t kSetPointer = 0x00;
constexpr uint8_t kWriteOne = 0x01;
constexpr uint8_t kWriteSeveral = 0x03;
constexpr uint8_t kReadOne = 0x81;
constexpr uint8_t kSignature = 0xA0; // Reading 0xA0 to 0xAF returns 0 to 15

constexpr size_t kConfigLedCount = 0x02;
constexpr size_t kMaxLedsV1 = 5;
constexpr size_t kMaxLedsV2 = 10;

// Addresses to hand out, in order. All are on the SmBus allow-list. 0x70, 0x71 and 0x3A are other chips on the
// X570 AORUS PRO WIFI, so they come last.
constexpr std::array<uint8_t, 12> kOwnAddresses{0x72, 0x73, 0x74, 0x75, 0x76, 0x39, 0x3B, 0x3C, 0x3D, 0x70, 0x71, 0x3A};

bool SetPointer(SmBus& bus, uint8_t address, uint16_t reg)
{
    // The controller wants the high byte first, SMBus sends the low byte first.
    return bus.WriteWord(address, kSetPointer, static_cast<uint16_t>((reg << 8) | (reg >> 8)));
}

} // namespace

std::optional<uint8_t> ReadRegister(SmBus& bus, uint8_t address, uint16_t reg)
{
    const SmBusLock lock(bus);
    if (!lock || !SetPointer(bus, address, reg)) return std::nullopt;
    return bus.ReadByte(address, kReadOne);
}

std::string ReadVersion(SmBus& bus, uint8_t address)
{
    std::string version;
    for (uint16_t i = 0; i < 16; ++i) {
        const auto character = ReadRegister(bus, address, static_cast<uint16_t>(kVersion + i));
        if (!character || *character < 0x20 || *character > 0x7E) break;
        version += static_cast<char>(*character);
    }
    return version;
}

bool WriteRegister(SmBus& bus, uint8_t address, uint16_t reg, uint8_t value)
{
    const SmBusLock lock(bus);
    return lock && SetPointer(bus, address, reg) && bus.WriteByte(address, kWriteOne, value);
}

bool WriteRegisters(SmBus& bus, uint8_t address, uint16_t reg, std::span<const uint8_t> values)
{
    if (values.empty() || values.size() > 3) return false;
    const SmBusLock lock(bus);
    return lock && SetPointer(bus, address, reg) && bus.WriteBlock(address, kWriteSeveral, values);
}

bool IsController(SmBus& bus, uint8_t address)
{
    const SmBusLock lock(bus);
    if (!lock) return false;
    for (uint8_t i = 0; i < 16; ++i) {
        if (bus.ReadByte(address, static_cast<uint8_t>(kSignature + i)) != i) return false;
    }
    return true;
}

size_t MoveSticksFromSharedAddress(SmBus& bus)
{
    size_t moved = 0;
    size_t nextAddress = 0;
    for (uint8_t slot = 0; slot < kMaxSticks; ++slot) {
        // One lock for the whole move, so that no other RGB program does the same at the same time.
        const SmBusLock lock(bus);
        // Never write to the shared address before knowing that it really is this controller. When all sticks
        // have moved, nothing answers there any more.
        if (!lock || !IsController(bus, kSharedAddress)) break;

        while (nextAddress < kOwnAddresses.size() && bus.Ping(kOwnAddresses[nextAddress])) ++nextAddress;
        if (nextAddress == kOwnAddresses.size()) break;
        const uint8_t target = kOwnAddresses[nextAddress];

        // All sticks hear this, but only the one in this slot reacts.
        if (!WriteRegister(bus, kSharedAddress, kSlotSelect, slot) ||
            !WriteRegister(bus, kSharedAddress, kSlotAddress, static_cast<uint8_t>(target << 1))) {
            break;
        }
        if (IsController(bus, target)) {
            LogInfo("Memory stick in slot {} now uses SMBus address 0x{:02X}", slot, target);
            ++moved;
        }
    }
    return moved;
}

std::vector<Stick> FindSticks(SmBus& bus, size_t expected)
{
    std::vector<Stick> sticks;
    for (const uint8_t address : kOwnAddresses) {
        if (sticks.size() >= std::min(expected, kMaxSticks)) break;
        if (!IsController(bus, address)) continue;

        Stick stick{.address = address, .version = ReadVersion(bus, address)};

        // The register layout depends on the firmware, so only accept versions we know.
        size_t maxLeds = 0;
        if (stick.version == "DIMM_LED-0102" || stick.version == "DIMM_LED-0103") {
            stick.colorRegister = kColorsV1;
            maxLeds = kMaxLedsV1;
        } else if (stick.version == "AUDA0-E6K5-0101") {
            stick.colorRegister = kColorsV2;
            maxLeds = kMaxLedsV2;
        } else {
            LogWarning("Skipping the memory controller at 0x{:02X}: unknown version \"{}\"", address, stick.version);
            continue;
        }

        const auto leds = ReadRegister(bus, address, static_cast<uint16_t>(kConfig + kConfigLedCount));
        if (!leds || *leds == 0) {
            LogWarning("Skipping the memory controller at 0x{:02X}: no LED count", address);
            continue;
        }
        stick.leds = std::min<size_t>(*leds, maxLeds);
        // Every program that moves a stick to its own address does it by slot, and the stick keeps that number.
        stick.slot = ReadRegister(bus, address, kSlotSelect).value_or(0xFF);
        sticks.push_back(std::move(stick));
    }

    std::set<uint8_t> slots;
    for (const Stick& stick : sticks) slots.insert(stick.slot);
    if (!sticks.empty() && (slots.size() != sticks.size() || *slots.rbegin() >= kMaxSticks)) {
        LogWarning("The memory sticks do not know their slots. Using the order of their addresses");
        std::ranges::sort(sticks, {}, &Stick::address);
        for (size_t i = 0; i < sticks.size(); ++i) sticks[i].slot = static_cast<uint8_t>(i);
    }
    for (const Stick& stick : sticks) {
        LogInfo("Memory stick at 0x{:02X}: slot {}, {}, {} LEDs", stick.address, stick.slot, stick.version, stick.leds);
    }
    return sticks;
}

bool IsSupportedModule(std::string_view partNumber)
{
    // G.Skill Trident Z RGB: F4-<speed>C<latency>-<size>GTZR. Add other series when they are requested.
    return partNumber.starts_with("F4-") && partNumber.ends_with("GTZR");
}

} // namespace ene

std::unique_ptr<EneMemory> EneMemory::Create(std::unique_ptr<SmBus> bus, const RgbMemory& memory)
{
    ene::MoveSticksFromSharedAddress(*bus);
    std::vector<ene::Stick> sticks = ene::FindSticks(*bus, memory.sticks);
    if (sticks.empty()) {
        LogWarning("No supported RGB memory answered on the SMBus");
        return nullptr;
    }
    // Stick 1 is the one next to the processor.
    std::ranges::sort(sticks, {}, [&](const ene::Stick& stick) {
        return std::pair(std::ranges::find(memory.slots, stick.slot) - memory.slots.begin(), stick.slot);
    });
    return std::unique_ptr<EneMemory>(new EneMemory(std::move(bus), std::move(sticks), memory.partNumber));
}

EneMemory::EneMemory(std::unique_ptr<SmBus> bus, std::vector<ene::Stick> sticks, const std::string& partNumber)
    : bus_(std::move(bus)), sticks_(std::move(sticks))
{
    info_ = {.id = kMemoryDeviceId,
             .name = "G.Skill Trident Z RGB",
             .vendor = "G.Skill",
             .kind = DeviceKind::Memory,
             .connection = "SMBus",
             .details = std::format("{} x {}", sticks_.size(), partNumber),
             // The bus is slow and shared with sensors, so go easy on it.
             .framesPerSecond = 10,
             .refresh = std::chrono::seconds(10)};
    for (size_t i = 0; i < sticks_.size(); ++i) {
        info_.zones.push_back({.id = std::format("stick-{}", i + 1),
                               .name = std::format("Stick {}", i + 1),
                               .leds = MakeStrip(sticks_[i].leds)});
    }
}

bool EneMemory::Begin()
{
    last_.clear();
    for (const ene::Stick& stick : sticks_) {
        if (!ene::WriteRegister(*bus_, stick.address, ene::kDirectMode, 1) ||
            !ene::WriteRegister(*bus_, stick.address, ene::kApply, 1)) {
            return false;
        }
    }
    return true;
}

bool EneMemory::Show(const Frame& frame, bool everything)
{
    if (frame.size() != sticks_.size()) return false;
    const bool all = everything || last_.size() != frame.size();

    for (size_t s = 0; s < sticks_.size(); ++s) {
        const ene::Stick& stick = sticks_[s];
        for (size_t led = 0; led < stick.leds && led < frame[s].size(); ++led) {
            const Rgb color = frame[s][led];
            if (!all && last_[s][led] == color) continue;

            // This controller stores red, blue, green.
            const std::array<uint8_t, 3> bytes{color.r, color.b, color.g};
            const auto reg = static_cast<uint16_t>(stick.colorRegister + led * 3);
            if (!ene::WriteRegisters(*bus_, stick.address, reg, bytes)) return false;
        }
    }
    last_ = frame;
    return true;
}

void EneMemory::End()
{
    // Back to the effect stored in each stick.
    for (const ene::Stick& stick : sticks_) {
        ene::WriteRegister(*bus_, stick.address, ene::kDirectMode, 0);
        ene::WriteRegister(*bus_, stick.address, ene::kApply, 1);
    }
}

} // namespace tidal
