#include "Test.h"
#include "scripts/ScriptMessages.h"

#include <random>

using namespace tidal;
using Result = ScriptAnswer::Result;

namespace {

ScriptPicture Picture(size_t leds)
{
    ScriptPicture picture{.width = 100, .height = 50, .cycles = 1.25, .seconds = 3, .colors = {{1, 2, 3}, {200, 100, 0}}};
    picture.sound.bass = 0.5;
    picture.sound.tones[23] = 0.75;
    picture.screen.assign(ScreenColors::kCount, kBlack);
    picture.screen.front() = {10, 20, 30};
    picture.screen.back() = {40, 50, 60};
    for (size_t i = 0; i < leds; ++i) {
        picture.leds.push_back({.name = "K" + std::to_string(i), .x = static_cast<double>(i) / static_cast<double>(leds), .y = 0.5});
    }
    return picture;
}

ScriptAnswer Run(const std::string& script, size_t leds = 1)
{
    return LuaScript(script).Draw(Picture(leds));
}

Rgb ColorOf(const std::string& expression)
{
    const ScriptAnswer answer = Run("function color(led, now) return " + expression + " end");
    if (answer.result != Result::Ok) throw TestFailure{expression + ": " + answer.error};
    return answer.colors.at(0);
}

bool Contains(const std::string& text, std::string_view part)
{
    return text.find(part) != std::string::npos;
}

} // namespace

TEST(Script_colors)
{
    CHECK(ColorOf("rgb(1, 2.6, 300)") == Rgb(1, 3, 255));
    CHECK(ColorOf("rgb(-5, 0/0, 1/0)") == Rgb(0, 0, 0));
    CHECK(ColorOf("hsv(120)") == Rgb(0, 255, 0));
    CHECK(ColorOf("hsv(-240, 1, 1)") == Rgb(0, 255, 0));
    CHECK(ColorOf("mix(rgb(0,0,0), rgb(200,100,0), 0.5)") == Rgb(100, 50, 0));
    CHECK(ColorOf("dim(rgb(200,100,0), 9)") == Rgb(200, 100, 0));
    CHECK(ColorOf("0x010203") == Rgb(1, 2, 3));
}

TEST(Script_knows_the_picture)
{
    CHECK(ColorOf("now.colors[2]") == Rgb(200, 100, 0));
    CHECK(ColorOf("rgb(now.width, now.height, now.cycles * 100)") == Rgb(100, 50, 125));
    CHECK(ColorOf("rgb(now.seconds, now.sound.bass * 100, now.sound.tones[24] * 100)") == Rgb(3, 50, 75));
    CHECK(ColorOf("led.name == 'K0' and rgb(led.index, led.count, led.y * 10)") == Rgb(1, 1, 5));
}

TEST(Script_sees_the_colors_of_the_screen)
{
    CHECK(ColorOf("screen(0, 0)") == Rgb(10, 20, 30));
    CHECK(ColorOf("screen(1, 1)") == Rgb(40, 50, 60));
    CHECK(ColorOf("screen(-5, -1/0)") == Rgb(10, 20, 30));
    CHECK(ColorOf("screen(1e300, 1e300)") == Rgb(40, 50, 60));
    ColorOf("screen(0/0, 0/0)"); // Any color, but no crash
    CHECK(ColorOf("screen(0.5, 0.5)") == kBlack);
    CHECK(Run("function color() return screen('a') end").result == Result::Error);
    ScriptPicture without = Picture(1);
    without.screen.clear();
    CHECK(Contains(LuaScript("function color() return screen(0, 0) end").Draw(without).error, "effect.json"));
}

TEST(Script_keeps_its_variables_and_notices_a_new_led_count)
{
    LuaScript script("local n = 0  function frame(now) n = n + 1 end  function color(led) return rgb(n, led.count, led.index) end");
    CHECK(script.Draw(Picture(2)).colors == (std::vector<Rgb>{{1, 2, 1}, {1, 2, 2}}));
    CHECK(script.Draw(Picture(3)).colors.at(2) == Rgb(2, 3, 3));
}

TEST(Script_mistakes_are_explained)
{
    CHECK(Contains(Run("function color() return rgb( end").error, "effect.lua:1:"));
    CHECK(Contains(Run("\n\nfunction color() return nothing.x end").error, "effect.lua:3:"));
    CHECK(Contains(Run("x = 1").error, "no function color"));
    CHECK(Contains(Run("function color() end").error, "must return a color"));
    CHECK(Contains(Run("function color() return -1 end").error, "must return a color"));
    CHECK(Contains(Run("function color() error({}) end").error, "Unknown error"));
    CHECK(Contains(Run("setmetatable(_G, {__index = function() error('mine') end})").error, "mine"));
    CHECK(Run("function color() error(string.rep('x', 5000)) end").error.size() <= 300);
    CHECK(Run("function color() return rgb( end").result == Result::Error);
}

TEST(Script_cannot_reach_anything_dangerous)
{
    for (const char* name : {"io", "os", "package", "debug", "coroutine", "require", "load", "loadfile", "dofile",
                             "loadstring", "collectgarbage", "print", "xpcall", "string.dump"}) {
        CHECK(ColorOf(std::string("(") + name + " == nil) and 1 or 2") == Rgb(0, 0, 1));
    }
    CHECK(Run("\x1bLua compiled code").result == Result::Error);
}

TEST(Script_that_never_ends_is_stopped)
{
    const std::string color = " function color() return 0 end";
    CHECK(Run("while true do end").result == Result::TooSlow);
    CHECK(Run("while true do pcall(function() while true do end end) end").result == Result::TooSlow);
    CHECK(Run("function frame() local function f() pcall(f) f() end f() end" + color).result != Result::Ok);

    LuaScript script("local slow = true  function color() while slow do slow = false; while true do end end return 0 end");
    CHECK(script.Draw(Picture(1)).result == Result::TooSlow);
    CHECK(script.Draw(Picture(1)).result == Result::TooSlow); // It starts from the beginning.
}

TEST(Script_cannot_take_all_memory)
{
    CHECK(Contains(Run("local s = 'x'  while true do s = s .. s end").error, "not enough memory"));
    CHECK(Contains(Run("string.rep('x', 1 << 40)").error, "not enough memory") ||
          Contains(Run("string.rep('x', 1 << 40)").error, "too large"));
    CHECK(Run("local t = {}  for i = 1, 1e9 do t[i] = {} end").result != Result::Ok);
}

TEST(Script_messages_arrive_as_they_were)
{
    const auto request = ParseRequest(ToBytes(DrawScript{.script = 7, .zone = "board/io", .picture = Picture(3)}));
    CHECK(request.has_value());
    const auto& draw = std::get<DrawScript>(*request);
    CHECK_EQUAL(draw.script, 7u);
    CHECK_EQUAL(draw.zone, "board/io");
    CHECK(draw.picture.leds == Picture(3).leds && draw.picture.colors == Picture(3).colors);
    CHECK_EQUAL(draw.picture.sound.tones[23], 0.75);
    CHECK(draw.picture.screen == Picture(3).screen);
    CHECK_EQUAL(std::get<LoadScript>(*ParseRequest(ToBytes(LoadScript{.script = 1, .text = "abc"}))).text, "abc");

    const std::vector<std::byte> answer = ToBytes(ScriptAnswer{.colors = {{1, 2, 3}, {4, 5, 6}}});
    CHECK(ParseAnswer(answer, 2)->colors == (std::vector<Rgb>{{1, 2, 3}, {4, 5, 6}}));
    CHECK(!ParseAnswer(answer, 1) && !ParseAnswer(answer, 3));
    CHECK(!ParseAnswer(std::span(answer).first(answer.size() - 1), 2));
}

TEST(Script_messages_can_be_damaged)
{
    std::mt19937 random(5);
    const std::vector<std::byte> request = ToBytes(DrawScript{.script = 7, .zone = "z", .picture = Picture(3)});
    const std::vector<std::byte> answer = ToBytes(ScriptAnswer{.colors = {{1, 2, 3}, {4, 5, 6}}});
    for (int i = 0; i < 20'000; ++i) {
        for (auto bytes : {request, answer}) {
            for (unsigned changes = random() % 5; changes > 0; --changes) bytes[random() % bytes.size()] = std::byte(random());
            bytes.resize(random() % 2 == 0 ? bytes.size() : random() % bytes.size());
            ParseRequest(bytes);
            const auto parsed = ParseAnswer(bytes, 2);
            CHECK(!parsed || parsed->colors.size() == (parsed->result == Result::Ok ? 2u : 0u));
        }
    }
}
