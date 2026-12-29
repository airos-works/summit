// Display conversion used when WebGL and WebGPU send a bitmap (#475).
#include "config.h"
#include "CanvasDisplayPixelsSummit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

using namespace WebCore::CanvasDisplayPixelsSummit;

static uint8_t referenceHalf(uint16_t bits)
{
    auto sign = bits >> 15;
    auto exponent = (bits >> 10) & 31;
    auto fraction = bits & 1023;
    if (sign || (exponent == 31 && fraction))
        return 0;
    if (exponent == 31)
        return 255;
    double value = exponent ? std::ldexp(1.0 + fraction / 1024.0, exponent - 15) : std::ldexp(fraction, -24);
    return static_cast<uint8_t>(std::round(std::clamp(value, 0.0, 1.0) * 255));
}

int main()
{
    const auto& table = halfToUnorm8Table();
    for (unsigned bits = 0; bits < 65536; ++bits) {
        if (table[bits] != referenceHalf(static_cast<uint16_t>(bits))) {
            std::fprintf(stderr, "Wrong byte for half 0x%04x\n", bits);
            return 1;
        }
    }

    // Exercise every channel value with every possible alpha. Use
    // different permutations so accidentally exchanging R and B fails.
    for (uint32_t alpha = 0; alpha < 256; ++alpha) {
        for (uint32_t red = 0; red < 256; ++red) {
            auto green = red ^ 0x55;
            auto blue = 255 - red;
            auto input = red | (green << 8) | (blue << 16) | (alpha << 24);
            auto scale = [alpha](uint32_t component) {
                return static_cast<uint32_t>(std::round(component * alpha / 255.0));
            };
            auto opaque = blue | (green << 8) | (red << 16) | 0xff000000u;
            auto premultiplied = scale(blue) | (scale(green) << 8) | (scale(red) << 16) | (alpha << 24);
            if (opaqueBGRA(input) != opaque || premultipliedBGRA(input) != premultiplied) {
                std::fprintf(stderr, "Wrong BGRA conversion of 0x%08x\n", input);
                return 1;
            }
        }
    }
    return 0;
}
