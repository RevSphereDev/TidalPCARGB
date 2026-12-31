#include "engine/Effects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace tidal {

namespace {

constexpr double kTurn = 2 * std::numbers::pi;

constexpr std::array kEffects{
    EffectInfo{EffectId::Tide, "tide", "Tide", 2, true, true},
    EffectInfo{EffectId::Static, "static", "Static", 1, false, false},
    EffectInfo{EffectId::Breathing, "breathing", "Breathing", 1, true, false},
    EffectInfo{EffectId::Rainbow, "rainbow", "Rainbow wave", 0, true, true},
    EffectInfo{EffectId::Cycle, "cycle", "Color cycle", 0, true, false},
    EffectInfo{EffectId::Comet, "comet", "Comet", 1, true, true},
    EffectInfo{EffectId::Twinkle, "twinkle", "Twinkle", 2, true, false},
    EffectInfo{EffectId::Bars, "bars", "Music bars", 2, false, true, true},
    EffectInfo{EffectId::Pulse, "pulse", "Music pulse", 2, false, false, true},
    EffectInfo{EffectId::Screen, "screen", "Screen colors", 0, false, true, false, true},
    EffectInfo{EffectId::Custom, "custom", "Custom colors", 0, false, false},
    EffectInfo{EffectId::Off, "off", "Off", 0, false, false},
};

// A script tells itself what it needs. This is for places that do not know the script.
constexpr EffectInfo kScript{EffectId::Script, "script", "Script", kMaxScriptColors, true, true};

double Fraction(double value)
{
    return value - std::floor(value);
}

// Repeatable pseudo-random number from 0 to 1.
double Noise(uint32_t a, uint32_t b)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0xC2B2AE3Du;
    h ^= h >> 13;
    return h / 4294967296.0;
}

Rgb PickColor(const ZoneSettings& settings, size_t index)
{
    if (index < settings.colors.size()) return settings.colors[index];
    return settings.colors.empty() ? kWhite : settings.colors.back();
}

Rgb TideColor(const ZoneSettings& s, double position, double cycles)
{
    // A long swell with a smaller, slower wave running against it.
    const double swell = 0.5 + 0.36 * std::sin(kTurn * (position - cycles)) +
                         0.14 * std::sin(kTurn * (1.7 * position + cycles / 2.3));
    return Lerp(PickColor(s, 0), PickColor(s, 1), swell);
}

Rgb TwinkleColor(const ZoneSettings& s, uint32_t led, double cycles)
{
    constexpr double kShare = 0.4; // Part of the LEDs that sparkle at any moment
    constexpr double kBaseLevel = 0.25;
    const Rgb base = Scale(PickColor(s, 0), kBaseLevel);
    const double local = cycles + Noise(led, 1);
    if (Noise(led, 2 + static_cast<uint32_t>(std::floor(local))) > kShare) return base;
    const double glow = std::sin(std::numbers::pi * Fraction(local));
    return Lerp(base, PickColor(s, 1), glow);
}

// How loud the tones between two places are. 0 is the lowest tone and 1 the highest.
double ToneLevel(const SoundLevels& sound, double from, double to)
{
    const auto count = static_cast<double>(sound.tones.size());
    from = std::clamp(from, 0.0, 1.0) * count;
    to = std::clamp(to, 0.0, 1.0) * count;
    if (to - from > 1) {
        // This LED stands for several tones, so it shows the loudest of them. A tone belongs to the LED that has
        // its middle.
        const auto first = static_cast<std::ptrdiff_t>(std::ceil(from - 0.5));
        const auto last = static_cast<std::ptrdiff_t>(std::ceil(to - 0.5));
        return *std::max_element(sound.tones.begin() + first, sound.tones.begin() + last);
    }
    const double place = std::clamp((from + to) / 2 - 0.5, 0.0, count - 1);
    const auto below = static_cast<size_t>(place);
    const size_t above = std::min(below + 1, sound.tones.size() - 1);
    return std::lerp(sound.tones[below], sound.tones[above], place - static_cast<double>(below));
}

// The space that the LEDs of a zone take up, in millimeters.
struct Area {
    static constexpr double kGap = 2; // Between two LEDs. Each of them gets half of it, so that nothing falls between them.

    double left;
    double width;
    double bottom; // Centers of the lowest and the highest row
    double height;

    explicit Area(std::span<const LedInfo> leds)
    {
        const auto [first, last] = std::ranges::minmax(leds, {}, &LedInfo::x);
        const auto [highest, lowest] = std::ranges::minmax(leds, {}, &LedInfo::y);
        left = first.x - (first.width + kGap) / 2;
        width = last.x + (last.width + kGap) / 2 - left;
        bottom = lowest.y;
        height = lowest.y - highest.y;
    }

    // 0 is the left edge of the zone and 1 the right one.
    double LeftOf(const LedInfo& led) const { return (led.x - (led.width + kGap) / 2 - left) / width; }
    double RightOf(const LedInfo& led) const { return (led.x + (led.width + kGap) / 2 - left) / width; }
};

// Low tones on the left, high ones on the right. On a keyboard the bars grow upwards. A strip has no height, so
// its LEDs get brighter instead, and a single light goes with the bass.
Rgb BarColor(const ZoneSettings& s, const LedInfo& led, const Area& area, bool single, const SoundLevels& sound)
{
    constexpr double kGlow = 0.15; // Without music it should look quiet, not broken.
    constexpr double kRow = 19;    // From one row of keys to the next

    double from = area.LeftOf(led);
    double to = area.RightOf(led);
    if (s.reverse) from = 1 - std::exchange(to, 1 - from);
    double lit = single ? sound.bass : ToneLevel(sound, from, to);
    if (area.height > 0) {
        const double top = area.height + kRow;
        lit = std::clamp((lit * top - (area.bottom - led.y)) / kRow, 0.0, 1.0);
    }
    const Rgb color = Lerp(PickColor(s, 0), PickColor(s, 1), single ? 0 : (from + to) / 2);
    return Scale(color, kGlow + (1 - kGlow) * lit);
}

Rgb PulseColor(const ZoneSettings& s, const SoundLevels& sound)
{
    constexpr double kGlow = 0.2;
    return Lerp(Scale(PickColor(s, 0), kGlow), PickColor(s, 1), sound.bass);
}

// The color of a part of the screen, from 0 to 1 in both directions.
Rgb ScreenColor(const ScreenColors& screen, double left, double right, double top, double bottom)
{
    // The first and last cell of a range that touches at least one.
    const auto cells = [](double from, double to, size_t count) {
        const auto size = static_cast<double>(count);
        const double last = size - 1;
        const double first = std::clamp(std::floor(from * size + 0.001), 0.0, last);
        return std::pair(static_cast<size_t>(first), static_cast<size_t>(std::clamp(std::ceil(to * size - 0.001) - 1, first, last)));
    };
    const auto [column0, column1] = cells(left, right, ScreenColors::kColumns);
    const auto [row0, row1] = cells(top, bottom, ScreenColors::kRows);

    // A plain average of a colorful picture is gray. So colorful cells count more.
    constexpr double kColorful = 4;
    double sums[3]{};
    double weights = 0;
    for (size_t row = row0; row <= row1; ++row) {
        for (size_t column = column0; column <= column1; ++column) {
            const Rgb cell = screen.cells[row * ScreenColors::kColumns + column];
            const auto [low, high] = std::minmax({cell.r, cell.g, cell.b});
            const double weight = 1 + kColorful * (high - low) / 255.0;
            sums[0] += weight * cell.r;
            sums[1] += weight * cell.g;
            sums[2] += weight * cell.b;
            weights += weight;
        }
    }
    const auto level = [&](double sum) { return static_cast<uint8_t>(std::lround(sum / weights)); };
    return {level(sums[0]), level(sums[1]), level(sums[2])};
}

// The zone is laid over the whole screen. A strip has no height, so each LED shows a full column.
Rgb ScreenColorFor(const ZoneSettings& s, const LedInfo& led, const Area& area, const ScreenColors& screen)
{
    double from = area.LeftOf(led);
    double to = area.RightOf(led);
    if (s.reverse) from = 1 - std::exchange(to, 1 - from);
    if (area.height <= 0) return ScreenColor(screen, from, to, 0, 1);
    const double all = area.height + led.height;
    const double top = (led.y - led.height / 2 - (area.bottom - area.height - led.height / 2)) / all;
    return ScreenColor(screen, from, to, top, top + led.height / all);
}

} // namespace

std::span<const EffectInfo> AllEffects()
{
    return kEffects;
}

const EffectInfo& GetEffect(EffectId id)
{
    if (id == EffectId::Script) return kScript;
    return *std::ranges::find(kEffects, id, &EffectInfo::id);
}

bool IsScriptId(std::string_view id)
{
    return !id.empty() && id.size() <= 40 && std::ranges::all_of(id, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

std::optional<EffectId> ParseEffect(std::string_view key)
{
    const auto found = std::ranges::find(kEffects, key, &EffectInfo::key);
    return found == kEffects.end() ? std::nullopt : std::optional(found->id);
}

double CyclesPerSecond(int speed)
{
    // Exponential, so that each step of the slider feels alike.
    return std::pow(20.0, (std::clamp(speed, 1, 100) - 1) / 99.0) / 20.0;
}

void UseScaleColor(ZoneSettings& settings, double place)
{
    place = 2 * std::clamp(place, 0.0, 1.0);
    const auto& [first, middle, last] = settings.scale;
    const Rgb color = place < 1 ? LerpBright(first, middle, place) : LerpBright(middle, last, place - 1);
    // The Tide needs two colors to have a wave. So do most scripts.
    constexpr double kValley = 0.25;
    const bool needsTwo = settings.effect == EffectId::Tide || settings.effect == EffectId::Script;
    settings.colors = {needsTwo ? Scale(color, kValley) : color, color};
}

std::vector<Rgb> RenderZone(const ZoneSettings& settings, std::span<const LedInfo> leds, double cycles,
                            const SoundLevels& sound, const ScreenColors& screen)
{
    std::vector<Rgb> colors(leds.size());
    if (leds.empty() || settings.effect == EffectId::Off) return colors;

    const auto [first, last] = std::ranges::minmax(leds, {}, &LedInfo::x);
    const double width = last.x - first.x;
    const Area area(leds);

    for (size_t i = 0; i < leds.size(); ++i) {
        // 0 at the left edge of the zone, 1 at the right edge.
        double position = width > 0 ? (leds[i].x - first.x) / width : 0;
        if (settings.reverse) position = 1 - position;

        switch (settings.effect) {
        case EffectId::Static:
            colors[i] = PickColor(settings, 0);
            break;
        case EffectId::Breathing: {
            const double level = 0.5 - 0.5 * std::cos(kTurn * cycles);
            colors[i] = Scale(PickColor(settings, 0), level);
            break;
        }
        case EffectId::Cycle:
            colors[i] = FromHsv(360 * cycles, 1, 1);
            break;
        case EffectId::Rainbow:
            colors[i] = FromHsv(360 * (position - cycles), 1, 1);
            break;
        case EffectId::Tide:
            colors[i] = TideColor(settings, position, cycles);
            break;
        case EffectId::Comet: {
            const double behindHead = Fraction(cycles - position);
            colors[i] = Scale(PickColor(settings, 0), std::exp(-6 * behindHead));
            break;
        }
        case EffectId::Twinkle:
            colors[i] = TwinkleColor(settings, static_cast<uint32_t>(i), cycles);
            break;
        case EffectId::Bars:
            colors[i] = BarColor(settings, leds[i], area, leds.size() == 1, sound);
            break;
        case EffectId::Pulse:
            colors[i] = PulseColor(settings, sound);
            break;
        case EffectId::Screen:
            colors[i] = ScreenColorFor(settings, leds[i], area, screen);
            break;
        case EffectId::Custom:
            if (i < settings.custom.size()) colors[i] = settings.custom[i];
            break;
        case EffectId::Script: // Drawn by ScriptEffects
        case EffectId::Off:
            break;
        }
        colors[i] = Scale(colors[i], settings.brightness / 100.0);
    }
    return colors;
}

} // namespace tidal
