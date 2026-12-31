#include "FakeLampArray.h"
#include "K3Lamps.h"
#include "Test.h"
#include "devices/AsusKeyboard.h"

#include <algorithm>
#include <deque>
#include <map>
#include <set>

using namespace tidal;
using namespace tidal::testing;

namespace {

struct KeyboardState {
    LampArrayState lampArray;
    std::map<int, Rgb> shown; // By the keyboard's own key numbers
    std::map<int, Rgb> pending;
    int keysLeft = 0; // Of the picture that is being sent
    int pictures = 0;
    int commands = 0;
    bool answers = true;
    bool otherProgram = false; // Answers to another program come first
};

class FakeCommands final : public HidCommandPort {
public:
    explicit FakeCommands(KeyboardState& state) : state_(state) {}

    bool Write(std::span<const uint8_t> command) override
    {
        CHECK_EQUAL(command.size(), asuskeyboard::kReportSize);
        CHECK_EQUAL(int{command[0]}, 0);
        ++state_.commands;
        std::vector<uint8_t> answer(command.begin(), command.end());
        if (command[1] == 0x12) {
            CHECK_EQUAL(int{command[2]}, 0);
            answer[5] = 0x18;
            answer[6] = 0x01;
        } else {
            CHECK_EQUAL(int{command[1]}, 0xC0); // Nothing else, because other commands can write to flash.
            CHECK_EQUAL(int{command[2]}, 0x81);
            CHECK(command[3] >= 1);
            if (state_.keysLeft > 0) CHECK_EQUAL(int{command[3]}, state_.keysLeft);
            state_.keysLeft = std::max(command[3] - 15, 0);
            for (size_t i = 0; i < std::min<size_t>(command[3], 15); ++i) {
                const auto key = command.subspan(5 + i * 4, 4);
                state_.pending[key[0]] = {key[1], key[2], key[3]};
            }
            if (state_.keysLeft > 0) return true; // It neither shows nor answers before the last command.
            state_.shown = state_.pending;
            ++state_.pictures;
            answer[2] = 0x82;
        }
        if (state_.otherProgram) waiting_.push_back(std::vector<uint8_t>(command.size(), 0x51));
        if (state_.answers) waiting_.push_back(std::move(answer));
        return true;
    }

    bool Read(std::span<uint8_t> answer, std::chrono::milliseconds timeout) override
    {
        CHECK(timeout.count() > 0);
        CHECK_EQUAL(answer.size(), asuskeyboard::kReportSize);
        if (waiting_.empty()) return false;
        std::ranges::copy(waiting_.front(), answer.begin());
        waiting_.pop_front();
        return true;
    }

private:
    KeyboardState& state_;
    std::deque<std::vector<uint8_t>> waiting_;
};

std::unique_ptr<AsusKeyboard> CreateKeyboard(KeyboardState& state)
{
    return AsusKeyboard::Create(std::make_unique<FakeCommands>(state), CreateLampArray(state.lampArray));
}

Frame OneColor(Rgb color)
{
    return {std::vector<Rgb>(97, color)};
}

} // namespace

TEST(AsusKeyboard_knows_every_key)
{
    std::set<uint8_t> numbers;
    for (const K3Lamp& lamp : kK3Lamps) {
        const auto number = asuskeyboard::KeyNumber(lamp.key);
        CHECK(number.has_value());
        CHECK(numbers.insert(*number).second);
    }
    CHECK_EQUAL(int{*asuskeyboard::KeyNumber(0x29)}, 0x00); // Esc
    CHECK_EQUAL(int{*asuskeyboard::KeyNumber(0x04)}, 0x0B); // A
    CHECK_EQUAL(int{*asuskeyboard::KeyNumber(0x00)}, 0x55); // Fn
    CHECK(!asuskeyboard::KeyNumber(0x64));                  // Not on this keyboard
}

TEST(AsusKeyboard_describes_itself)
{
    KeyboardState state;
    const auto keyboard = CreateKeyboard(state);
    CHECK(keyboard != nullptr);
    CHECK_EQUAL(keyboard->Info().id, "usb-0b05-1b30");
    CHECK_EQUAL(keyboard->Info().details, "ASUS Aura, 97 keys, firmware 0.01.18");
    CHECK_EQUAL(keyboard->Info().zones[0].id, "lamps"); // Settings are stored under it.
    CHECK_EQUAL(keyboard->Info().zones[0].leds[54].name, "A");
    CHECK(state.shown.empty()); // Opening must not change the lights.
}

TEST(AsusKeyboard_shows_the_right_color_on_every_key)
{
    KeyboardState state;
    const auto keyboard = CreateKeyboard(state);
    CHECK(keyboard->Begin());

    Frame frame(1);
    for (int i = 0; i < 97; ++i) frame[0].push_back({static_cast<uint8_t>(i), 7, static_cast<uint8_t>(200 - i)});
    state.commands = 0;
    CHECK(keyboard->Show(frame, true));
    CHECK_EQUAL(state.commands, 7); // 15 keys each
    CHECK_EQUAL(state.pictures, 1); // With more, the keyboard cannot keep up with an animation.
    CHECK_EQUAL(state.shown.size(), 97u);
    for (size_t i = 0; i < 97; ++i) CHECK(state.shown[*asuskeyboard::KeyNumber(kK3Lamps[i].key)] == frame[0][i]);

    state.commands = 0;
    CHECK(keyboard->Show(frame, false));
    CHECK_EQUAL(state.commands, 0); // Nothing changed, nothing sent

    frame[0][54] = {1, 2, 3};
    CHECK(keyboard->Show(frame, false));
    CHECK_EQUAL(state.pictures, 2);
    CHECK(state.shown[0x0B] == Rgb(1, 2, 3));

    CHECK(!keyboard->Show({}, false));
    CHECK(!keyboard->Show(Frame{std::vector<Rgb>(5)}, false));
}

TEST(AsusKeyboard_gets_the_keys_back_from_windows)
{
    KeyboardState state{.lampArray = {.firmwareControl = false}};
    const auto keyboard = CreateKeyboard(state);
    CHECK(keyboard->Begin());
    CHECK(keyboard->Show(OneColor({9, 8, 7}), true));
    CHECK(state.lampArray.firmwareControl);

    state.lampArray.firmwareControl = false; // Windows again
    CHECK(keyboard->Show(OneColor({9, 8, 7}), true));
    CHECK(state.lampArray.firmwareControl);
}

TEST(AsusKeyboard_skips_answers_for_other_programs)
{
    KeyboardState state{.otherProgram = true};
    const auto keyboard = CreateKeyboard(state);
    CHECK(keyboard != nullptr);
    CHECK_EQUAL(keyboard->Info().details, "ASUS Aura, 97 keys, firmware 0.01.18");
    CHECK(keyboard->Show(OneColor({1, 1, 1}), true));
}

TEST(AsusKeyboard_notices_when_nobody_answers)
{
    KeyboardState state;
    const auto keyboard = CreateKeyboard(state);
    state.answers = false;
    CHECK(!keyboard->Show(OneColor({1, 1, 1}), true));
    CHECK(CreateKeyboard(state) == nullptr);
}
