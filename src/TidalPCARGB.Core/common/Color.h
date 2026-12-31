#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace tidal {

struct Rgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    friend constexpr bool operator==(const Rgb&, const Rgb&) = default;
};

inline constexpr Rgb kBlack{0, 0, 0};
inline constexpr Rgb kWhite{255, 255, 255};

// factor and t are clamped to 0..1.
Rgb Scale(Rgb color, double factor);
Rgb Lerp(Rgb from, Rgb to, double t);

// Like Lerp, but as bright as the two colors all the way. Halfway between blue and green, Lerp gives a dark
// teal and this a bright one.
Rgb LerpBright(Rgb from, Rgb to, double t);

// The levels an LED needs to look like this color on a screen. LEDs show middle values much brighter than
// screens do, so without this colors look pale and a soft wave hardly seems to move.
Rgb ForLed(Rgb color);

// hue in degrees (any value, it wraps), saturation and value 0..1.
Rgb FromHsv(double hue, double saturation, double value);

// "#RRGGBB"
std::string ToHex(Rgb color);

// Accepts "#RRGGBB" and "RRGGBB".
std::optional<Rgb> ParseHex(std::string_view text);

} // namespace tidal
