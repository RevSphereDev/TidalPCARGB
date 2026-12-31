#pragma once
#include "Test.h"
#include "devices/EneMemory.h"

#include <algorithm>
#include <format>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace tidal::testing {

// One memory stick with an ENE LED controller, or another chip on the same bus.
struct SimulatedStick {
    uint8_t slot = 0;
    uint8_t address = 0x77;
    std::string version = "DIMM_LED-0102";
    uint8_t leds = 5;
    bool genuine = true;    // False: some other chip that answers at this address
    bool knowsSlot = true; // Remembers the slot number from when it moved
    uint16_t pointer = 0;
    std::map<uint16_t, uint8_t> memory;
    int writes = 0;
    int touched = 0; // Transfers of any kind

    uint8_t Get(uint16_t reg) const
    {
        if (reg == ene::kSlotSelect && !knowsSlot) return 0;
        if (reg >= 0x1000 && reg < 0x1010) {
            const size_t i = reg - 0x1000u;
            return i < version.size() ? static_cast<uint8_t>(version[i]) : uint8_t{0};
        }
        if (reg == 0x1C02) return leds;
        const auto found = memory.find(reg);
        return found == memory.end() ? uint8_t{0} : found->second;
    }

    uint8_t Read(uint8_t command) const
    {
        if (command >= 0xA0 && command <= 0xAF) return genuine ? static_cast<uint8_t>(command - 0xA0) : uint8_t{0xFF};
        return command == 0x81 ? Get(pointer) : uint8_t{0};
    }

    void WriteByte(uint8_t command, uint8_t value)
    {
        ++writes;
        CHECK_EQUAL(int{command}, 0x01);
        Set(pointer, value);
    }

    void WriteWord(uint8_t command, uint8_t first, uint8_t second)
    {
        ++writes;
        CHECK_EQUAL(int{command}, 0x00);
        pointer = static_cast<uint16_t>((first << 8) | second);
    }

    void WriteBlock(uint8_t command, std::span<const uint8_t> values)
    {
        ++writes;
        CHECK_EQUAL(int{command}, 0x03);
        CHECK(values.size() >= 1 && values.size() <= 3);
        for (size_t i = 0; i < values.size(); ++i) Set(static_cast<uint16_t>(pointer + i), values[i]);
    }

private:
    void Set(uint16_t reg, uint8_t value)
    {
        CHECK(!(reg == ene::kApply && value == 0xAA)); // Save to flash
        memory[reg] = value;
        if (reg == ene::kSlotAddress && memory[ene::kSlotSelect] == slot) address = static_cast<uint8_t>(value >> 1);
    }
};

struct SimulatedBus {
    std::vector<SimulatedStick> sticks;
    int transfers = 0;
    int lockDepth = 0;
    bool busy = false; // Another program holds the lock

    SimulatedStick& At(uint8_t address)
    {
        const auto found = std::ranges::find(sticks, address, &SimulatedStick::address);
        CHECK(found != sticks.end());
        return *found;
    }

    // Every chip that listens on the address takes part, as on a real bus.
    std::vector<SimulatedStick*> Listening(uint8_t address)
    {
        ++transfers;
        CHECK(address < 0x30 || address > 0x37);
        CHECK(address < 0x50 || address > 0x57);
        std::vector<SimulatedStick*> listening;
        for (SimulatedStick& stick : sticks) {
            if (stick.address != address) continue;
            ++stick.touched;
            listening.push_back(&stick);
        }
        return listening;
    }
};

// This PC after power-on: four sticks, all on the shared address. Three other chips use addresses that sticks could get.
inline SimulatedBus ThisPc()
{
    SimulatedBus bus;
    for (uint8_t slot = 0; slot < 4; ++slot) bus.sticks.push_back({.slot = slot, .version = "DIMM_LED-0103"});
    for (const uint8_t address : std::initializer_list<uint8_t>{0x3A, 0x70, 0x71}) bus.sticks.push_back({.slot = 0xFF, .address = address, .genuine = false});
    return bus;
}

inline const RgbMemory kThisMemory{.partNumber = "F4-3600C18-16GTZR", .sticks = 4, .slots = {0, 2, 1, 3}};

class FakeSmBus final : public SmBus {
public:
    explicit FakeSmBus(SimulatedBus& bus) : bus_(bus) {}

protected:
    bool Acquire() override
    {
        if (bus_.busy) return false;
        ++bus_.lockDepth;
        return true;
    }
    void Release() override { --bus_.lockDepth; }

    bool Execute(Transfer& transfer) override
    {
        CHECK(bus_.lockDepth > 0);
        const std::vector<SimulatedStick*> listening = bus_.Listening(transfer.address);
        for (SimulatedStick* stick : listening) Handle(*stick, transfer);
        return !listening.empty();
    }

private:
    static void Handle(SimulatedStick& stick, Transfer& transfer)
    {
        if (transfer.read) {
            CHECK(transfer.protocol == Protocol::ByteData);
            transfer.data[0] = stick.Read(transfer.command);
            return;
        }
        switch (transfer.protocol) {
        case Protocol::Quick: break;
        case Protocol::ByteData: stick.WriteByte(transfer.command, transfer.data[0]); break;
        case Protocol::WordData: stick.WriteWord(transfer.command, transfer.data[0], transfer.data[1]); break;
        case Protocol::BlockData:
            stick.WriteBlock(transfer.command, std::span(transfer.data).subspan(1, transfer.data[0]));
            break;
        }
    }

    SimulatedBus& bus_;
};

} // namespace tidal::testing
