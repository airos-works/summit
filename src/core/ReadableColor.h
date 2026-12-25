#pragma once
// Colours that others chose, such as the system's accent colour, made so that
// text and marks in them can be read. A colour is 0xRRGGBB.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace summit {
// WCAG's relative luminance and contrast (1 to 21).
inline double Luminance(uint32_t color)
{
    const auto linear = [](uint32_t channel) {
        const double value = (channel & 255) / 255.;
        return value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    };
    return .2126 * linear(color >> 16) + .7152 * linear(color >> 8) + .0722 * linear(color);
}
inline double ContrastRatio(uint32_t a, uint32_t b)
{
    const double x = Luminance(a), y = Luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
// Black or white, whichever is easier to read on the colour.
inline uint32_t TextOn(uint32_t back) { return ContrastRatio(back, 0) >= ContrastRatio(back, 0xffffff) ? 0 : 0xffffff; }
// The colour, moved towards black or white only as far as the contrast to
// `back` asks for.
inline uint32_t ReadableOn(uint32_t color, uint32_t back, double contrast = 4.5)
{
    color &= 0xffffff;
    const auto to = TextOn(back);
    for (int step = 0; step <= 20; ++step) {
        uint32_t next = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int from = int(color >> shift & 255), end = int(to >> shift & 255);
            next |= uint32_t(from + (end - from) * step / 20) << shift;
        }
        if (ContrastRatio(next, back) >= contrast) return next;
    }
    return to;
}
} // namespace summit
