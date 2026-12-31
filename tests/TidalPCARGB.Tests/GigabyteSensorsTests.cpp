#include "RecordingBios.h"
#include "Test.h"
#include "hal/GigabyteSensors.h"

#include <map>
#include <thread>

using namespace tidal;

namespace {

const SensorChip& Chip()
{
    return FindGigabyteBoard("X570 AORUS PRO WIFI")->sensors;
}

// Reads its input the way the BIOS code does, and passes it on to a simulated chip.
class SimulatedChip final : public BiosFunctions {
public:
    explicit SimulatedChip(std::map<uint8_t, uint8_t> registers, bool listens = true)
        : registers_(std::move(registers)), listens_(listens)
    {
    }

    std::optional<uint32_t> Call(uint32_t function, std::span<const uint8_t> input) override
    {
        CHECK(input.size() >= 6); // Shorter input makes the BIOS code stop with an error.
        const int port = input[0] | (input[1] << 8);
        if (function == 111 && port == 0xA45) {
            if (listens_) selected_ = input[2];
            return std::nullopt;
        }
        if (function == 110 && port == 0xA46) return registers_[selected_];
        Fail(__FILE__, __LINE__, std::format("BIOS function {} must never be used on port {:#x}", function, port));
    }

private:
    std::map<uint8_t, uint8_t> registers_;
    bool listens_;
    uint8_t selected_ = 0x5C;
};

GigabyteSensors With(std::map<uint8_t, uint8_t> registers, bool listens = true)
{
    return GigabyteSensors(Chip(), std::make_unique<SimulatedChip>(std::move(registers), listens), NewMutex());
}

} // namespace

// These bytes were run through the BIOS code of the X570 AORUS PRO WIFI in a simulator. It turned them into exactly
// these accesses: 111 selects a register of the sensor chip, 110 reads it. Never change them without doing that
// again. The same functions reach every port of the PC, and the same chip runs the fans.
TEST(Sensor_chip_gets_the_bytes_that_were_checked_against_the_bios_code)
{
    std::vector<std::string> calls;
    GigabyteSensors sensors(Chip(), std::make_unique<RecordingBios>(calls, 0x90), NewMutex());
    const auto expected = [](const char* number) {
        return std::vector<std::string>{"111: 45 0A 58 00 00 00 00 00", "110: 46 0A 00 00 00 00 00 00",
                                        std::format("111: 45 0A {} 00 00 00 00 00", number), "110: 46 0A 00 00 00 00 00 00"};
    };
    sensors.Cpu();
    CHECK(calls == expected("2B"));
    calls.clear();
    sensors.Chipset();
    CHECK(calls == expected("2E"));
    calls.clear();
    sensors.Board();
    CHECK(calls == expected("29"));
}

TEST(Sensor_chip_tells_its_temperatures)
{
    GigabyteSensors sensors = With({{0x58, 0x90}, {0x2B, 61}, {0x2E, 57}, {0x29, 38}});
    CHECK(sensors.Cpu() == 61);
    CHECK(sensors.Chipset() == 57);
    CHECK(sensors.Board() == 38);
}

TEST(Sensor_chip_values_that_are_no_temperature_are_thrown_away)
{
    for (const uint8_t bad : std::initializer_list<uint8_t>{0, 127, 128, 200, 255}) CHECK(!With({{0x58, 0x90}, {0x2B, bad}}).Cpu());
    CHECK(With({{0x58, 0x90}, {0x2B, 126}}).Cpu() == 126);
}

TEST(Sensor_chip_of_another_maker_is_left_alone)
{
    std::vector<std::string> calls;
    for (const std::optional<uint32_t> maker : {std::optional<uint32_t>{}, std::optional<uint32_t>{0xFF}, std::optional<uint32_t>{0}}) {
        calls.clear();
        CHECK(!GigabyteSensors(Chip(), std::make_unique<RecordingBios>(calls, maker), NewMutex()).Cpu());
        CHECK_EQUAL(calls.size(), 2u); // Asked for the maker and nothing else
    }
    // A chip that ignores the number of the register always answers the same.
    CHECK(!With({{0x5C, 0x90}}, /*listens*/ false).Cpu());
    CHECK(!With({{0x5C, 45}}, /*listens*/ false).Cpu());
}

TEST(Sensor_chip_is_not_asked_while_another_program_uses_it)
{
    std::vector<std::string> calls;
    UniqueHandle mutex = NewMutex();
    const HANDLE shared = mutex.get();
    GigabyteSensors sensors(Chip(), std::make_unique<RecordingBios>(calls, 0x90), std::move(mutex));
    std::thread([&] {
        ::WaitForSingleObject(shared, INFINITE);
        std::thread([&] { CHECK(!sensors.Cpu()); }).join();
        ::ReleaseMutex(shared);
    }).join();
    CHECK(calls.empty());
    sensors.Cpu();
    CHECK(!calls.empty());
    CHECK_EQUAL(::WaitForSingleObject(shared, 0), WAIT_OBJECT_0); // It gave the lock back.
    ::ReleaseMutex(shared);
}
