#include "RecordingBios.h"
#include "SimulatedMemory.h"
#include "Test.h"
#include "hal/GigabyteSmBus.h"

#include <thread>

using namespace tidal;
using namespace tidal::testing;

namespace {

// Reads its input the way the BIOS code does, and passes it on to simulated sticks.
class SimulatedBios final : public BiosFunctions {
public:
    explicit SimulatedBios(SimulatedBus& bus) : bus_(bus) {}

    std::optional<uint32_t> Call(uint32_t function, std::span<const uint8_t> input) override
    {
        CHECK(input.size() >= 6); // Shorter input makes the BIOS code stop with an error.
        CHECK_EQUAL(int{input[0]}, 2);
        CHECK_EQUAL(input[1] & 1, 0);
        const uint8_t command = input[2];
        const auto listening = bus_.Listening(static_cast<uint8_t>(input[1] >> 1));
        uint32_t answer = listening.empty() ? 0u : 1u;
        if (function == 104) answer = listening.empty() ? 0xFFFFu : listening[0]->Read(command);
        for (SimulatedStick* stick : listening) {
            switch (function) {
            case 98:
            case 104: break;
            case 103: stick->WriteByte(command, input[3]); break;
            case 105: stick->WriteWord(command, input[4], input[5]); break;
            case 107: {
                const size_t length = input[3] | (input[4] << 8) | (input[5] << 16) | (input[6] << 24);
                CHECK_EQUAL(input.size() >= 7 + length, true);
                stick->WriteBlock(command, input.subspan(7, length));
                break;
            }
            default: Fail(__FILE__, __LINE__, std::format("BIOS function {} must never be used", function));
            }
        }
        return answer;
    }

private:
    SimulatedBus& bus_;
};

} // namespace

// These bytes were run through the BIOS code of the X570 AORUS PRO WIFI in a simulator. It turned them into exactly
// the transfers named here. Never change them without doing that again: a wrong address can reach the chips that
// hold the memory settings.
TEST(Bios_gets_the_bytes_that_were_checked_against_its_code)
{
    std::vector<std::string> calls;
    GigabyteSmBus bus(std::make_unique<RecordingBios>(calls, 1), NewMutex());
    const std::array<uint8_t, 3> block{0x11, 0x33, 0x22};

    CHECK(bus.Ping(0x77));
    CHECK(bus.ReadByte(0x77, 0xA5) == 1);
    CHECK(bus.WriteByte(0x70, 0x01, 0x55));
    CHECK(bus.WriteWord(0x70, 0x00, 0x1234));
    CHECK(bus.WriteBlock(0x70, 0x03, block));
    CHECK(calls == (std::vector<std::string>{
                       "98: 02 EE 00 00 00 00 00 00",
                       "104: 02 EE A5 00 00 00 00 00",
                       "103: 02 E0 01 55 00 00 00 00",
                       "105: 02 E0 00 00 34 12 00 00",
                       "107: 02 E0 03 03 00 00 00 11 33 22",
                   }));
}

TEST(Bios_is_never_asked_about_an_address_that_is_not_an_led_controller)
{
    std::vector<std::string> calls;
    GigabyteSmBus bus(std::make_unique<RecordingBios>(calls, 1), NewMutex());
    const std::array<uint8_t, 2> data{1, 2};
    for (int i = 0; i < 256; ++i) {
        const auto address = static_cast<uint8_t>(i);
        calls.clear();
        bus.Ping(address);
        bus.ReadByte(address, 0);
        bus.WriteByte(address, 0, 0);
        bus.WriteWord(address, 0, 0);
        bus.WriteBlock(address, 0, data);
        const bool allowed = (i >= 0x70 && i <= 0x77) || (i >= 0x39 && i <= 0x3D);
        CHECK_EQUAL(calls.size(), allowed ? 5u : 0u);
        for (const std::string& call : calls) CHECK(call.find(std::format(": 02 {:02X} ", i * 2)) != std::string::npos);
    }
}

TEST(Bios_answers_are_not_trusted_blindly)
{
    std::vector<std::string> calls;
    const auto with = [&](std::optional<uint32_t> answer) {
        return GigabyteSmBus(std::make_unique<RecordingBios>(calls, answer), NewMutex());
    };
    const std::array<uint8_t, 1> data{1};
    for (const std::optional<uint32_t> bad : {std::optional<uint32_t>{}, std::optional<uint32_t>{0}, std::optional<uint32_t>{0xFFFF}}) {
        GigabyteSmBus bus = with(bad);
        CHECK(!bus.Ping(0x70) && !bus.WriteByte(0x70, 1, 1) && !bus.WriteWord(0x70, 0, 1) && !bus.WriteBlock(0x70, 3, data));
    }
    CHECK(!with({}).ReadByte(0x70, 0xA0));
    CHECK(!with(0xFFFF).ReadByte(0x70, 0xA0)); // Nothing answered
    CHECK(with(0).ReadByte(0x70, 0xA0) == 0);
    CHECK(with(0xFF).ReadByte(0x70, 0xA0) == 0xFF);
}

TEST(Bus_waits_while_another_program_uses_it)
{
    std::vector<std::string> calls;
    UniqueHandle mutex = NewMutex();
    const HANDLE shared = mutex.get();
    GigabyteSmBus bus(std::make_unique<RecordingBios>(calls, 1), std::move(mutex));
    const UniqueHandle taken(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    const UniqueHandle finish(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    std::thread other([&] {
        ::WaitForSingleObject(shared, INFINITE);
        ::SetEvent(taken.get());
        ::WaitForSingleObject(finish.get(), INFINITE);
        ::ReleaseMutex(shared);
    });
    ::WaitForSingleObject(taken.get(), INFINITE);
    CHECK(!SmBusLock(bus));
    ::SetEvent(finish.get());
    other.join();
    CHECK(static_cast<bool>(SmBusLock(bus)));
}

TEST(Memory_lights_up_through_the_bios)
{
    SimulatedBus simulated = ThisPc();
    auto bus = std::make_unique<GigabyteSmBus>(std::make_unique<SimulatedBios>(simulated), NewMutex());
    const auto memory = EneMemory::Create(std::move(bus), kThisMemory);
    CHECK(memory != nullptr);
    CHECK_EQUAL(memory->Info().zones.size(), 4u);
    CHECK(memory->Begin());

    Frame frame(4, std::vector<Rgb>(5));
    frame[3][4] = {0x11, 0x22, 0x33};
    CHECK(memory->Show(frame, true));
    const SimulatedStick& stick = simulated.sticks[3];
    CHECK_EQUAL(int{stick.address}, 0x75);
    CHECK_EQUAL(int{stick.Get(ene::kDirectMode)}, 1);
    CHECK_EQUAL(int{stick.Get(0x800C)}, 0x11); // Red
    CHECK_EQUAL(int{stick.Get(0x800D)}, 0x33); // Blue
    CHECK_EQUAL(int{stick.Get(0x800E)}, 0x22); // Green
}

TEST(Bios_functions_are_only_used_on_boards_that_were_checked)
{
    CHECK(FindGigabyteBoard("X570 AORUS PRO WIFI") != nullptr);
    for (const char* other : {"", "X570 AORUS PRO", "X570 AORUS PRO WIFI rev. 2", "Z790 AORUS ELITE AX", "TUF GAMING X570-PLUS"}) {
        CHECK(FindGigabyteBoard(other) == nullptr);
    }
}
