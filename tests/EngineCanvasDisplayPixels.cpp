// Display conversion used when WebGL and WebGPU send a bitmap (#475).
#include "config.h"
#include "CanvasDisplayPixelsSummit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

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

// Give each channel each possible binary16 value, in both the vector
// and scalar paths. Exercise unaligned rows, padding and every tail.
static bool checkHalfRows()
{
    std::vector<uint16_t> input(4 * 65536 + 16);
    for (size_t i = 0; i < input.size(); ++i)
        input[i] = static_cast<uint16_t>(i / 4 + 1933 * (i % 4));
    for (bool opaque : { false, true }) {
        for (unsigned padding = 0; padding < 8; ++padding) {
            size_t length = 4 * (65536 - padding);
            auto source = std::span { input }.subspan(padding, length);
            std::vector<uint8_t> expected(input.size(), 0xa5);
            for (size_t i = 0; i < length; i += 4) {
                expected[padding + i] = referenceHalf(source[i + 2]);
                expected[padding + i + 1] = referenceHalf(source[i + 1]);
                expected[padding + i + 2] = referenceHalf(source[i]);
                expected[padding + i + 3] = opaque ? 255 : referenceHalf(source[i + 3]);
            }
            for (bool allowVector : { false, true }) {
                std::vector<uint8_t> output(input.size(), 0xa5);
                auto row = std::span { output }.subspan(padding, length);
                if (!writeHalfFloatRow(source, row, opaque, allowVector) || output != expected)
                    return false;
            }
        }
    }
    std::array<uint8_t, 4> shortRow { };
    return !writeHalfFloatRow(input, shortRow, true)
        && !writeHalfFloatRow(std::span { input }.first(3), std::span { shortRow }.first(3), false)
        && writeHalfFloatRow({ }, { }, true);
}

int main()
{
    if (!checkHalfRows()) {
        std::fprintf(stderr, "Wrong WebGPU half-float row conversion\n");
        return 1;
    }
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
