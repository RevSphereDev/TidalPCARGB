#include "FakeLampArray.h"
#include "K3Lamps.h"
#include "Test.h"
#include "devices/HidLampArray.h"

#include <algorithm>
#include <cmath>

using namespace tidal;
using namespace tidal::lamparray;
using namespace tidal::testing;

namespace {

const LedInfo& Key(const std::vector<LedInfo>& leds, std::string_view name)
{
    const auto found = std::ranges::find(leds, name, &LedInfo::name);
    if (found == leds.end()) Fail(__FILE__, __LINE__, std::format("No key named {}", name));
    return *found;
}

} // namespace

TEST(LampArray_finds_the_reports_of_the_real_keyboard)
{
    const auto reports = FindReports(RealFields());
    CHECK(reports.has_value());
    CHECK((reports->attributes == 1 && reports->lampRequest == 2 && reports->lampResponse == 3));
    CHECK((reports->multiUpdate == 4 && reports->rangeUpdate == 5 && reports->control == 6));
}

TEST(LampArray_rejects_an_unknown_report_layout)
{
    CHECK(!FindReports({}));
    auto missing = RealFields();
    missing.pop_back();
    CHECK(!FindReports(missing));
    auto tooLong = RealFields();
    tooLong.push_back({.reportId = 4, .collectionPage = 0x59, .collectionUsage = 0x50, .bits = 8, .count = 1});
    CHECK(!FindReports(tooLong));
}

TEST(LampArray_reads_all_keys)
{
    LampArrayState state;
    const auto keyboard = CreateLampArray(state);
    CHECK(keyboard != nullptr);
    CHECK(keyboard->Info().kind == DeviceKind::Keyboard);
    CHECK_EQUAL(keyboard->Info().vendor, "ASUS");
    const auto& leds = keyboard->Info().zones[0].leds;
    CHECK_EQUAL(leds.size(), 97u);
    CHECK_EQUAL(leds[0].name, "Esc");
    CHECK_EQUAL(leds[96].name, "Num .");
    CHECK(state.firmwareControl); // Reading must not change the lights.
}

TEST(LampArray_copes_with_another_program_reading_at_the_same_time)
{
    LampArrayState state;
    state.stealPositionAt = 12;
    const auto keyboard = CreateLampArray(state);
    CHECK(keyboard != nullptr);
    CHECK_EQUAL(keyboard->Info().zones[0].leds[12].name, "F12");
}

TEST(LampArray_takes_and_returns_control)
{
    LampArrayState state;
    const auto keyboard = CreateLampArray(state);
    CHECK(keyboard->Begin());
    CHECK(!state.firmwareControl);
    keyboard->End();
    CHECK(state.firmwareControl);
}

TEST(LampArray_takes_control_when_other_software_had_it_before)
{
    // Windows has already said "the PC is in control", so saying it again changes nothing.
    LampArrayState state{.firmwareControl = false, .ignoresColors = true};
    const auto keyboard = CreateLampArray(state);
    CHECK(keyboard->Begin());
    CHECK(!state.firmwareControl);
    CHECK(keyboard->Show(Frame{std::vector<Rgb>(97, Rgb{9, 8, 7})}, true));
    CHECK(state.shown[96] == Rgb(9, 8, 7));
}

TEST(LampArray_shows_the_right_color_on_every_key)
{
    LampArrayState state;
    const auto keyboard = CreateLampArray(state);
    keyboard->Begin();

    Frame frame(1);
    for (int i = 0; i < 97; ++i) frame[0].push_back({static_cast<uint8_t>(i), 7, static_cast<uint8_t>(200 - i)});
    CHECK(keyboard->Show(frame, true));
    for (int i = 0; i < 97; ++i) CHECK(state.shown[i] == frame[0][static_cast<size_t>(i)]);

    state.reports = 0;
    CHECK(keyboard->Show(frame, false));
    CHECK_EQUAL(state.reports, 0); // Nothing changed, nothing sent

    frame[0][50] = {1, 1, 1};
    CHECK(keyboard->Show(frame, false));
    CHECK_EQUAL(state.reports, 1);
    CHECK(state.shown[50] == Rgb(1, 1, 1));

    state.reports = 0;
    std::ranges::fill(frame[0], Rgb{0, 90, 0});
    CHECK(keyboard->Show(frame, false));
    CHECK_EQUAL(state.reports, 1); // One color for all keys needs only one report.
    for (int i = 0; i < 97; ++i) CHECK(state.shown[i] == Rgb(0, 90, 0));

    CHECK(!keyboard->Show({}, false));
    CHECK(!keyboard->Show(Frame{std::vector<Rgb>(5)}, false));
}

TEST(Key_sizes_match_a_real_keyboard)
{
    std::vector<Lamp> lamps;
    for (const K3Lamp& lamp : kK3Lamps) {
        lamps.push_back({.id = static_cast<uint16_t>(lamps.size()), .x = lamp.x, .y = lamp.y, .key = lamp.key});
    }
    const auto leds = LayOutKeys(lamps);
    const auto width = [&](std::string_view name) { return Key(leds, name).width + 1.5f; }; // Plus the gap

    // Standard key widths, in units of 19.05 mm.
    const std::vector<std::pair<std::string_view, float>> expected{
        {"A", 1.f},      {"Esc", 1.f},         {"F1", 1.f},    {"Tab", 1.5f},    {"Caps", 1.75f},
        {"Shift", 2.25f}, {"Right Shift", 1.75f}, {"Enter", 2.25f}, {"Backspace", 2.f}, {"\\", 1.5f},
        {"Space", 6.25f}, {"Ctrl", 1.25f},      {"Win", 1.25f}, {"Alt", 1.25f},   {"Fn", 1.25f},
        {"Right Ctrl", 1.25f}, {"Num 0", 1.f},  {"Up", 1.f}};
    for (const auto& [name, units] : expected) {
        if (std::abs(width(name) - units * 19.05f) > 1) {
            Fail(__FILE__, __LINE__, std::format("{} is {} mm wide, expected {}", name, width(name), units * 19.05f));
        }
    }
    CHECK(Key(leds, "Num +").height > 30);
    CHECK(Key(leds, "Num Enter").height > 30);

    // No two keys may overlap.
    for (size_t a = 0; a < leds.size(); ++a) {
        for (size_t b = a + 1; b < leds.size(); ++b) {
            const bool apart = std::abs(leds[a].x - leds[b].x) * 2 >= leds[a].width + leds[b].width - 0.5f ||
                               std::abs(leds[a].y - leds[b].y) * 2 >= leds[a].height + leds[b].height - 0.5f;
            if (!apart) Fail(__FILE__, __LINE__, std::format("{} overlaps {}", leds[a].name, leds[b].name));
        }
    }
}

TEST(Key_layout_accepts_odd_positions)
{
    // Rows that drift by less than the tolerance, and all lamps in one spot.
    std::vector<Lamp> drifting;
    for (int i = 0; i < 200; ++i) {
        drifting.push_back({.id = static_cast<uint16_t>(i), .x = static_cast<float>((i * 37) % 200), .y = i * 0.7f, .key = 0x2C});
    }
    CHECK_EQUAL(LayOutKeys(drifting).size(), 200u);
    CHECK_EQUAL(LayOutKeys(std::vector<Lamp>(50)).size(), 50u);
    CHECK(LayOutKeys({}).empty());
}
