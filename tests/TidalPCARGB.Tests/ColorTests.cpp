#include "Test.h"
#include "common/Color.h"

using namespace tidal;

TEST(Hex_colors_round_trip)
{
    CHECK_EQUAL(ToHex({255, 160, 0}), "#FFA000");
    CHECK(ParseHex("#ffa000") == Rgb(255, 160, 0));
    CHECK(ParseHex("FFA000") == Rgb(255, 160, 0));
    for (const char* bad : {"", "#", "#FFF", "#GG0000", "#FFA0000", "FFA00 ", "0xFFA0", "-FFA00"}) CHECK(!ParseHex(bad));
}

TEST(Hsv_gives_the_main_colors)
{
    CHECK(FromHsv(0, 1, 1) == Rgb(255, 0, 0));
    CHECK(FromHsv(60, 1, 1) == Rgb(255, 255, 0));
    CHECK(FromHsv(120, 1, 1) == Rgb(0, 255, 0));
    CHECK(FromHsv(240, 1, 1) == Rgb(0, 0, 255));
    CHECK(FromHsv(0, 0, 1) == kWhite);
    CHECK(FromHsv(200, 1, 0) == kBlack);
    CHECK(FromHsv(-120, 1, 1) == FromHsv(240, 1, 1));
    CHECK(FromHsv(3720, 1, 1) == FromHsv(120, 1, 1));
}

TEST(Led_levels_are_lower_for_middle_values)
{
    CHECK(ForLed(kBlack) == kBlack);
    CHECK(ForLed(kWhite) == kWhite);
    CHECK(ForLed({255, 128, 0}) == Rgb(255, 56, 0));
    for (int i = 1; i < 256; ++i) {
        const auto value = static_cast<uint8_t>(i);
        const uint8_t before = ForLed({static_cast<uint8_t>(i - 1), 0, 0}).r;
        CHECK(ForLed({value, 0, 0}).r >= before && ForLed({value, 0, 0}).r <= value);
    }
}

TEST(Led_levels_never_turn_a_dark_color_off)
{
    CHECK(ForLed({1, 1, 1}) == Rgb(1, 1, 1));
    CHECK(ForLed({0, 4, 13}) == Rgb(0, 0, 1)); // Still blue, not blue-green
}

TEST(Scale_and_lerp_stay_in_range)
{
    CHECK(Scale({200, 100, 50}, 0.5) == Rgb(100, 50, 25));
    CHECK(Scale({200, 100, 50}, 7) == Rgb(200, 100, 50));
    CHECK(Scale({200, 100, 50}, -1) == kBlack);
    CHECK(Lerp(kBlack, kWhite, 0) == kBlack);
    CHECK(Lerp(kBlack, kWhite, 1) == kWhite);
    CHECK(Lerp(kBlack, kWhite, 9) == kWhite);
    CHECK(Lerp({0, 0, 200}, {100, 0, 0}, 0.5) == Rgb(50, 0, 100));
}

TEST(Bright_lerp_keeps_the_light_up_between_two_colors)
{
    CHECK(LerpBright({0, 0, 255}, {0, 255, 0}, 0) == Rgb(0, 0, 255));
    CHECK(LerpBright({0, 0, 255}, {0, 255, 0}, 0.5) == Rgb(0, 255, 255));
    CHECK(LerpBright({0, 255, 0}, {255, 0, 0}, 0.5) == Rgb(255, 255, 0));
    CHECK(LerpBright({0, 255, 0}, {255, 0, 0}, 7) == Rgb(255, 0, 0));
    CHECK(LerpBright(kBlack, {200, 100, 0}, 0.5) == Rgb(100, 50, 0));
    CHECK(LerpBright(kBlack, kBlack, 0.5) == kBlack);
}
