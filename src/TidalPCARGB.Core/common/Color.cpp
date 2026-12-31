#include "common/Color.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace tidal {

namespace {

uint8_t ToByte(double value)
{
    return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0, 255.0)));
}

constexpr double kScreenGamma = 2.2;

std::array<uint8_t, 256> MakeLedLevels()
{
    std::array<uint8_t, 256> levels{};
    for (size_t i = 0; i < levels.size(); ++i) levels[i] = ToByte(255 * std::pow(i / 255.0, kScreenGamma));
    return levels;
}

int HexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

Rgb Scale(Rgb color, double factor)
{
    factor = std::clamp(factor, 0.0, 1.0);
    return {ToByte(color.r * factor), ToByte(color.g * factor), ToByte(color.b * factor)};
}

Rgb Lerp(Rgb from, Rgb to, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return {ToByte(from.r + (to.r - from.r) * t),
            ToByte(from.g + (to.g - from.g) * t),
            ToByte(from.b + (to.b - from.b) * t)};
}

Rgb LerpBright(Rgb from, Rgb to, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    const double r = std::lerp(from.r, to.r, t);
    const double g = std::lerp(from.g, to.g, t);
    const double b = std::lerp(from.b, to.b, t);
    const double strongest = std::max({r, g, b});
    if (strongest <= 0) return kBlack;
    const double wanted = std::lerp(std::max({from.r, from.g, from.b}), std::max({to.r, to.g, to.b}), t);
    const double factor = wanted / strongest;
    return {ToByte(r * factor), ToByte(g * factor), ToByte(b * factor)};
}

Rgb ForLed(Rgb color)
{
    static const std::array<uint8_t, 256> levels = MakeLedLevels();
    const uint8_t strongest = std::max({color.r, color.g, color.b});
    const auto level = [&](uint8_t channel) {
        // Very dark is not off: without this, a light goes out at 5 % brightness.
        const bool keepOn = channel > 0 && channel == strongest;
        return keepOn ? std::max<uint8_t>(levels[channel], 1) : levels[channel];
    };
    return {level(color.r), level(color.g), level(color.b)};
}

Rgb FromHsv(double hue, double saturation, double value)
{
    hue = std::fmod(hue, 360.0);
    if (hue < 0) hue += 360.0;
    saturation = std::clamp(saturation, 0.0, 1.0);
    value = std::clamp(value, 0.0, 1.0);

    // Each channel is the same trapezoid, shifted by a third of the circle.
    const auto channel = [&](double shift) {
        const double k = std::fmod(shift + hue / 60.0, 6.0);
        return 255.0 * (value - value * saturation * std::clamp(std::min(k, 4.0 - k), 0.0, 1.0));
    };
    return {ToByte(channel(5)), ToByte(channel(3)), ToByte(channel(1))};
}

std::string ToHex(Rgb color)
{
    return std::format("#{:02X}{:02X}{:02X}", color.r, color.g, color.b);
}

std::optional<Rgb> ParseHex(std::string_view text)
{
    if (text.starts_with('#')) text.remove_prefix(1);
    if (text.size() != 6) return std::nullopt;

    int digits[6];
    for (size_t i = 0; i < 6; ++i) {
        digits[i] = HexDigit(text[i]);
        if (digits[i] < 0) return std::nullopt;
    }
    return Rgb{static_cast<uint8_t>(digits[0] * 16 + digits[1]),
               static_cast<uint8_t>(digits[2] * 16 + digits[3]),
               static_cast<uint8_t>(digits[4] * 16 + digits[5])};
}

} // namespace tidal
