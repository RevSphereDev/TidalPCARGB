#include "K3Lamps.h"
#include "Test.h"
#include "engine/Effects.h"

#include <algorithm>
#include <cmath>

using namespace tidal;

namespace {

ZoneSettings With(EffectId effect, std::vector<Rgb> colors = {{255, 0, 0}, {0, 0, 255}})
{
    return {.effect = effect, .colors = std::move(colors)};
}

int Brightness(Rgb color)
{
    return std::max({color.r, color.g, color.b});
}

} // namespace

TEST(Every_effect_has_a_unique_key_that_parses_back)
{
    for (const EffectInfo& effect : AllEffects()) {
        CHECK(ParseEffect(effect.key) == effect.id);
        CHECK(&GetEffect(effect.id) == &effect);
        CHECK_EQUAL(std::ranges::count(AllEffects(), effect.key, &EffectInfo::key), 1);
    }
    CHECK(!ParseEffect("disco"));
    CHECK(!ParseEffect(""));
}

TEST(Every_effect_fills_every_led_and_obeys_brightness)
{
    for (const EffectInfo& effect : AllEffects()) {
        for (const size_t count : {size_t{0}, size_t{1}, size_t{2}, size_t{97}}) {
            const auto leds = MakeStrip(count);
            for (const double cycles : {0.0, 0.3, 17.77, 5e6}) {
                ZoneSettings settings = With(effect.id);
                CHECK_EQUAL(RenderZone(settings, leds, cycles).size(), count);

                settings.brightness = 0;
                const auto dark = RenderZone(settings, leds, cycles);
                CHECK(std::ranges::all_of(dark, [](Rgb color) { return color == kBlack; }));

                settings.colors.clear(); // Must not crash without colors.
                RenderZone(settings, leds, cycles);
            }
        }
    }
}

TEST(Static_shows_the_chosen_color)
{
    const auto leds = MakeStrip(5);
    ZoneSettings settings = With(EffectId::Static, {{10, 200, 30}});
    CHECK(RenderZone(settings, leds, 3.3) == std::vector<Rgb>(5, {10, 200, 30}));
    settings.brightness = 50;
    CHECK(RenderZone(settings, leds, 3.3) == std::vector<Rgb>(5, {5, 100, 15}));
}

TEST(Custom_shows_each_led_and_leaves_missing_ones_dark)
{
    ZoneSettings settings = With(EffectId::Custom);
    settings.custom = {{1, 2, 3}, {4, 5, 6}};
    CHECK(RenderZone(settings, MakeStrip(3), 0) == std::vector<Rgb>{{1, 2, 3}, {4, 5, 6}, {0, 0, 0}});
}

TEST(Rainbow_repeats_after_one_cycle_and_can_run_backwards)
{
    const auto leds = MakeStrip(30);
    ZoneSettings settings = With(EffectId::Rainbow);
    const auto forward = RenderZone(settings, leds, 0.25);
    CHECK(forward == RenderZone(settings, leds, 1.25));
    CHECK(forward != RenderZone(settings, leds, 0.75));

    settings.reverse = true;
    auto backward = RenderZone(settings, leds, 0.25);
    std::ranges::reverse(backward);
    CHECK(backward == forward);
}

TEST(Rainbow_moves_to_the_right_by_default)
{
    // The red spot must be further right a little later.
    const auto leds = MakeStrip(101);
    const auto redAt = [&](double cycles) {
        const auto colors = RenderZone(With(EffectId::Rainbow), leds, cycles);
        return std::ranges::find(colors, Rgb{255, 0, 0}) - colors.begin();
    };
    CHECK_EQUAL(redAt(0.2), 20);
    CHECK_EQUAL(redAt(0.3), 30);
}

TEST(Tide_only_mixes_its_two_colors)
{
    const auto leds = MakeStrip(60);
    for (double cycles = 0; cycles < 4; cycles += 0.037) {
        for (const Rgb color : RenderZone(With(EffectId::Tide), leds, cycles)) {
            CHECK_EQUAL(static_cast<int>(color.g), 0);
            CHECK(std::abs(color.r + color.b - 255) <= 1);
        }
    }
}

TEST(Breathing_goes_from_dark_to_full)
{
    const auto leds = MakeStrip(1);
    CHECK(RenderZone(With(EffectId::Breathing), leds, 0)[0] == kBlack);
    CHECK(RenderZone(With(EffectId::Breathing), leds, 0.5)[0] == Rgb(255, 0, 0));
}

TEST(Comet_has_one_bright_head)
{
    const auto colors = RenderZone(With(EffectId::Comet), MakeStrip(101), 0.5);
    CHECK(colors[50] == Rgb(255, 0, 0));
    CHECK(colors[40].r < colors[50].r && colors[40].r > colors[30].r); // Tail behind it
    CHECK(colors[51].r < 5);                                           // Dark in front of it
}

TEST(Speed_goes_from_20_seconds_to_1_second)
{
    CHECK(std::abs(1 / CyclesPerSecond(1) - 20) < 0.001);
    CHECK(std::abs(1 / CyclesPerSecond(100) - 1) < 0.001);
    for (int speed = 2; speed <= 100; ++speed) CHECK(CyclesPerSecond(speed) > CyclesPerSecond(speed - 1));
    CHECK_EQUAL(CyclesPerSecond(-5), CyclesPerSecond(1));
    CHECK_EQUAL(CyclesPerSecond(5000), CyclesPerSecond(100));
}

TEST(Bars_show_low_tones_on_the_left)
{
    const auto leds = MakeStrip(48);
    ZoneSettings settings = With(EffectId::Bars, {kWhite, kWhite});
    const auto quiet = RenderZone(settings, leds, 0);
    CHECK(std::ranges::all_of(quiet, [&](Rgb color) { return color == quiet[0] && color.r > 20 && color.r < 60; }));

    SoundLevels sound;
    sound.tones[3] = 1; // Belongs to LEDs 6 and 7
    const auto colors = RenderZone(settings, leds, 0, sound);
    CHECK(colors[6].r > 150 && colors[7].r > 150);
    CHECK(colors[4] == quiet[0] && colors[9] == quiet[0]);
    settings.reverse = true;
    auto reversed = RenderZone(settings, leds, 0, sound);
    std::ranges::reverse(reversed);
    CHECK(reversed == colors);
}

TEST(Bars_miss_no_tone_when_there_are_only_a_few_leds)
{
    for (size_t tone = 0; tone < 24; ++tone) {
        SoundLevels sound;
        sound.tones[tone] = 1;
        const auto colors = RenderZone(With(EffectId::Bars, {kWhite, kWhite}), MakeStrip(5), 0, sound);
        CHECK(std::ranges::max(colors, {}, &Rgb::r).r == 255);
    }
}

TEST(Bars_grow_upwards_on_a_keyboard)
{
    std::vector<LedInfo> keys;
    for (const K3Lamp& lamp : kK3Lamps) keys.push_back({.x = lamp.x, .y = lamp.y, .width = 16, .height = 16});
    const ZoneSettings settings = With(EffectId::Bars, {kWhite, kWhite});
    const auto lit = [&](double level) {
        SoundLevels sound;
        sound.tones.fill(level);
        return RenderZone(settings, keys, 0, sound);
    };
    const auto isRow = [&](size_t key, float y) { return std::abs(keys[key].y - y) < 4; };
    for (size_t key = 0; key < keys.size(); ++key) {
        CHECK(lit(1)[key] == kWhite);
        CHECK(lit(0)[key].r < 60);
        if (isRow(key, 132.3f)) CHECK(lit(0.25)[key].r == 255);
        if (isRow(key, 29.2f)) CHECK(lit(0.8)[key].r < 60);
        if (isRow(key, 94.2f)) CHECK(lit(0.3)[key].r < 60 && lit(0.55)[key].r == 255);
    }
}

TEST(Single_lights_and_the_pulse_go_with_the_bass)
{
    SoundLevels sound;
    sound.tones.fill(1);
    CHECK(Brightness(RenderZone(With(EffectId::Bars), MakeStrip(1), 0, sound)[0]) < 60);
    CHECK(Brightness(RenderZone(With(EffectId::Pulse), MakeStrip(9), 0, sound)[8]) < 60);
    sound.bass = 1;
    CHECK(RenderZone(With(EffectId::Bars), MakeStrip(1), 0, sound)[0] == Rgb(255, 0, 0));
    CHECK(RenderZone(With(EffectId::Pulse), MakeStrip(9), 0, sound)[8] == Rgb(0, 0, 255));
}

TEST(Scale_colors_go_from_cool_to_hot)
{
    const auto at = [](EffectId effect, double place) {
        ZoneSettings settings = With(effect);
        UseScaleColor(settings, place);
        CHECK_EQUAL(settings.colors.size(), 2u);
        return settings.colors;
    };
    const Rgb blue{0, 40, 255};
    const Rgb green{0, 255, 0};
    const Rgb red{255, 0, 0};
    CHECK(at(EffectId::Static, -3)[0] == blue && at(EffectId::Static, 0)[0] == blue);
    CHECK(at(EffectId::Static, 0.5)[0] == green);
    CHECK(at(EffectId::Static, 1)[0] == red && at(EffectId::Static, 44)[0] == red);
    CHECK(at(EffectId::Static, 0.75)[0] == Rgb(255, 255, 0));
    CHECK(at(EffectId::Twinkle, 1) == (std::vector<Rgb>{red, red}));
    CHECK(at(EffectId::Tide, 1) == (std::vector<Rgb>{{64, 0, 0}, red})); // A wave needs two different colors.
}

namespace {

// Red on the left half, blue on the right half, and green in the lowest third of both.
ScreenColors TestScreen()
{
    ScreenColors screen;
    for (size_t i = 0; i < ScreenColors::kCount; ++i) {
        const size_t column = i % ScreenColors::kColumns;
        const size_t row = i / ScreenColors::kColumns;
        screen.cells[i] = row >= ScreenColors::kRows * 2 / 3 ? Rgb(0, 255, 0) : column < ScreenColors::kColumns / 2 ? Rgb(255, 0, 0) : Rgb(0, 0, 255);
    }
    return screen;
}

} // namespace

TEST(Screen_colors_on_a_strip_go_from_left_to_right)
{
    ZoneSettings settings = With(EffectId::Screen);
    const auto colors = RenderZone(settings, MakeStrip(10), 0, {}, TestScreen());
    for (size_t i = 0; i < 10; ++i) CHECK(colors[i] == (i < 5 ? Rgb(170, 85, 0) : Rgb(0, 85, 170))); // A full column each
    settings.reverse = true;
    auto reversed = RenderZone(settings, MakeStrip(10), 0, {}, TestScreen());
    std::ranges::reverse(reversed);
    CHECK(reversed == colors);

    // More LEDs than columns, and a single light for the whole screen
    CHECK(RenderZone(settings, MakeStrip(300), 0, {}, TestScreen()).back() == Rgb(170, 85, 0));
    CHECK(RenderZone(settings, MakeStrip(1), 0, {}, TestScreen())[0] == Rgb(85, 85, 85));
}

TEST(Screen_colors_on_a_keyboard_lie_like_the_screen)
{
    std::vector<LedInfo> keys;
    for (int i = 0; i < 18; ++i) keys.push_back({.x = 19.0f * (i % 6), .y = 19.0f * (i / 6), .width = 19, .height = 19});
    const auto colors = RenderZone(With(EffectId::Screen), keys, 0, {}, TestScreen());
    CHECK(colors[0] == Rgb(255, 0, 0));
    CHECK(colors[5] == Rgb(0, 0, 255));
    CHECK(colors[6] == Rgb(255, 0, 0));
    CHECK(colors[12] == Rgb(0, 255, 0) && colors[17] == Rgb(0, 255, 0));
}

TEST(Screen_colors_do_not_turn_gray)
{
    ScreenColors screen; // A colorful thing on a gray page
    screen.cells.fill({100, 100, 100});
    for (size_t i = 0; i < ScreenColors::kCount / 2; ++i) screen.cells[i] = {255, 0, 0};
    const Rgb color = RenderZone(With(EffectId::Screen), MakeStrip(1), 0, {}, screen)[0];
    CHECK(color.r > 220 && color.g < 25 && color.b < 25);
}
