#include "SimulatedMemory.h"
#include "Test.h"
#include "devices/EneMemory.h"

using namespace tidal;
using namespace tidal::testing;

namespace {

std::unique_ptr<EneMemory> Open(SimulatedBus& bus)
{
    return EneMemory::Create(std::make_unique<FakeSmBus>(bus), kThisMemory);
}

} // namespace

TEST(SmBus_blocks_every_address_that_is_not_an_led_controller)
{
    SimulatedBus simulated;
    for (int address = 0; address < 256; ++address) {
        simulated.sticks.push_back({.address = static_cast<uint8_t>(address), .genuine = false});
    }
    FakeSmBus bus(simulated);
    const SmBusLock lock(bus);
    const std::array<uint8_t, 2> data{1, 2};
    int allowed = 0;
    for (int i = 0; i < 256; ++i) {
        const auto address = static_cast<uint8_t>(i);
        const int before = simulated.transfers;
        const bool done = bus.Ping(address) && bus.WriteByte(address, 1, 1) && bus.WriteWord(address, 0, 1) &&
                          bus.WriteBlock(address, 3, data) && bus.ReadByte(address, 0xA0).has_value();
        const bool expected = (i >= 0x70 && i <= 0x77) || (i >= 0x39 && i <= 0x3D);
        CHECK_EQUAL(done, expected);
        CHECK_EQUAL(simulated.transfers != before, expected); // Blocked ones never reach the bus.
        allowed += done;
    }
    CHECK_EQUAL(allowed, 13);
}

TEST(Memory_sticks_each_get_their_own_address)
{
    SimulatedBus bus = ThisPc();
    const auto memory = Open(bus);
    CHECK(memory != nullptr);
    CHECK_EQUAL(memory->Info().zones.size(), 4u);
    for (const ZoneInfo& zone : memory->Info().zones) CHECK_EQUAL(zone.leds.size(), 5u);
    for (uint8_t slot = 0; slot < 4; ++slot) CHECK_EQUAL(int{bus.sticks[slot].address}, 0x72 + slot);
    CHECK_EQUAL(bus.lockDepth, 0);
}

TEST(Memory_does_not_even_talk_to_the_other_chips_of_this_pc)
{
    SimulatedBus bus = ThisPc();
    for (int start = 0; start < 2; ++start) { // The second time, the sticks have their addresses already.
        const auto memory = Open(bus);
        CHECK(memory->Begin() && memory->Show(Frame(4, std::vector<Rgb>(5, {9, 9, 9})), true));
        memory->End();
    }
    for (size_t i = 4; i < bus.sticks.size(); ++i) CHECK_EQUAL(bus.sticks[i].touched, 0);
}

TEST(Memory_sticks_are_numbered_from_the_processor)
{
    // The slots of this board are numbered 0, 2, 1, 3 from left to right. You saw this on 2026-12-30.
    for (const bool knowsSlot : {true, false}) { // Without the slot, the order of the addresses gives the same.
        SimulatedBus bus = ThisPc();
        for (SimulatedStick& stick : bus.sticks) stick.knowsSlot = knowsSlot;
        const auto memory = Open(bus);
        Frame frame;
        for (uint8_t position = 1; position <= 4; ++position) frame.push_back(std::vector<Rgb>(5, {position, 0, 0}));
        CHECK(memory->Show(frame, true));
        const std::array<int, 4> positionOfSlot{1, 3, 2, 4};
        for (uint8_t slot = 0; slot < 4; ++slot) CHECK_EQUAL(int{bus.sticks[slot].Get(ene::kColorsV1)}, positionOfSlot[slot]);
    }
}

TEST(Memory_sticks_that_already_moved_stay_where_they_are)
{
    // For example because Armoury Crate or OpenRGB moved them first.
    SimulatedBus bus = ThisPc();
    for (uint8_t slot = 0; slot < 4; ++slot) {
        bus.sticks[slot].address = static_cast<uint8_t>(0x75 - slot);
        bus.sticks[slot].memory[ene::kSlotSelect] = slot;
    }
    const auto memory = Open(bus);
    CHECK(memory != nullptr);
    for (uint8_t slot = 0; slot < 4; ++slot) CHECK_EQUAL(int{bus.sticks[slot].address}, 0x75 - slot);

    // Even then, Stick 2 is the second one from the processor: slot 2.
    CHECK(memory->Show(Frame{std::vector<Rgb>(5), std::vector<Rgb>(5, {7, 0, 0}), std::vector<Rgb>(5), std::vector<Rgb>(5)}, true));
    CHECK_EQUAL(int{bus.sticks[2].Get(ene::kColorsV1)}, 7);
}

TEST(Memory_never_writes_to_another_chip_on_the_shared_address)
{
    SimulatedBus bus;
    bus.sticks.push_back({.address = 0x77, .genuine = false});
    CHECK(Open(bus) == nullptr);
    CHECK_EQUAL(bus.sticks[0].writes, 0);
}

TEST(Memory_does_not_take_an_address_that_is_in_use)
{
    SimulatedBus bus = ThisPc();
    bus.sticks.push_back({.slot = 0xFF, .address = 0x73, .genuine = false});
    const auto memory = Open(bus);
    CHECK_EQUAL(memory->Info().zones.size(), 4u);
    CHECK_EQUAL(bus.sticks.back().writes, 0);
    std::vector<int> addresses;
    for (uint8_t slot = 0; slot < 4; ++slot) addresses.push_back(bus.sticks[slot].address);
    CHECK(addresses == (std::vector<int>{0x72, 0x74, 0x75, 0x76}));
}

TEST(Memory_older_firmware_works_the_same)
{
    SimulatedBus bus = ThisPc();
    for (SimulatedStick& stick : bus.sticks) stick.version = "DIMM_LED-0102";
    CHECK_EQUAL(Open(bus)->Info().zones.size(), 4u);
}

TEST(Memory_leaves_unknown_firmware_alone)
{
    SimulatedBus bus = ThisPc();
    bus.sticks[2].version = "Micron";
    const auto memory = Open(bus);
    CHECK_EQUAL(memory->Info().zones.size(), 3u);
    memory->Begin();
    memory->Show(Frame(3, std::vector<Rgb>(5, {9, 9, 9})), true);
    CHECK(!bus.sticks[2].memory.contains(ene::kDirectMode));
    CHECK(!bus.sticks[2].memory.contains(ene::kColorsV1));
}

TEST(Memory_with_a_strange_led_count_stays_inside_the_color_registers)
{
    SimulatedBus bus = ThisPc();
    bus.sticks[0].leds = 200;
    bus.sticks[1].leds = 0; // Not usable
    const auto memory = Open(bus);
    CHECK_EQUAL(memory->Info().zones.size(), 3u);
    CHECK_EQUAL(memory->Info().zones[0].leds.size(), 5u);
}

TEST(Memory_shows_colors_and_gives_the_lights_back)
{
    SimulatedBus bus = ThisPc();
    const auto memory = Open(bus);
    CHECK(memory->Begin());
    CHECK_EQUAL(int{bus.At(0x72).Get(ene::kDirectMode)}, 1);

    Frame frame(4, std::vector<Rgb>(5));
    frame[2][3] = {0x11, 0x22, 0x33};
    CHECK(memory->Show(frame, true));
    const SimulatedStick& stick = bus.At(0x73); // The third stick from the processor
    CHECK_EQUAL(int{stick.Get(0x8009)}, 0x11); // Red
    CHECK_EQUAL(int{stick.Get(0x800A)}, 0x33); // Blue
    CHECK_EQUAL(int{stick.Get(0x800B)}, 0x22); // Green

    const int before = bus.transfers;
    CHECK(memory->Show(frame, false));
    CHECK_EQUAL(bus.transfers, before); // Nothing changed

    frame[0][0] = {1, 1, 1};
    CHECK(memory->Show(frame, false));
    CHECK_EQUAL(bus.transfers, before + 2); // One LED: select the register, write three bytes

    memory->End();
    for (uint8_t slot = 0; slot < 4; ++slot) CHECK_EQUAL(int{bus.sticks[slot].Get(ene::kDirectMode)}, 0);
    CHECK_EQUAL(bus.lockDepth, 0);
}

TEST(Memory_waits_its_turn_when_the_bus_is_busy)
{
    SimulatedBus bus = ThisPc();
    const auto memory = Open(bus);
    bus.busy = true;
    const int before = bus.transfers;
    CHECK(!memory->Show(Frame(4, std::vector<Rgb>(5)), true));
    CHECK_EQUAL(bus.transfers, before);
}

TEST(Memory_second_generation_uses_its_own_registers)
{
    SimulatedBus bus;
    bus.sticks.push_back({.version = "AUDA0-E6K5-0101", .leds = 8});
    const auto memory = Open(bus);
    CHECK_EQUAL(memory->Info().zones[0].leds.size(), 8u);
    memory->Begin();
    memory->Show({std::vector<Rgb>(8, {0x11, 0x22, 0x33})}, true);
    CHECK_EQUAL(int{bus.sticks[0].Get(0x8100 + 7 * 3)}, 0x11);
    CHECK(!bus.sticks[0].memory.contains(0x8000));
}

TEST(Memory_part_numbers)
{
    CHECK(ene::IsSupportedModule("F4-3600C18-16GTZR"));
    CHECK(!ene::IsSupportedModule("F4-3600C18-16GVK")); // Ripjaws, no LEDs
    CHECK(!ene::IsSupportedModule("BL16G36C16U4BL.M16FE"));
    CHECK(!ene::IsSupportedModule(""));
}
