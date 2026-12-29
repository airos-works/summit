// Flat runs in the canvas readback loop (#475). The preceding pixel
// may have been adjusted already. Always compare its current value.
#include "config.h"
#include "CanvasNoisePixelsSummit.h"

#include <array>
#include <cstdio>
#include <limits>
#include <vector>

using namespace WebCore::CanvasNoisePixelsSummit;

static bool check(std::span<const uint8_t> bytes, size_t start, size_t x, size_t width, bool expected)
{
    if (unchangedRun(bytes, start, x, width) == expected)
        return true;
    std::fprintf(stderr, "Wrong run at byte %zu, column %zu, width %zu, size %zu\n", start, x, width, bytes.size());
    return false;
}

int main()
{
    constexpr size_t width = runLength + 2;
    std::array<uint8_t, 4 * width> bytes { };
    for (unsigned alpha = 0; alpha < 256; ++alpha) {
        for (size_t i = 0; i < bytes.size(); i += 4) {
            bytes[i] = 83;
            bytes[i + 1] = 17;
            bytes[i + 2] = 209;
            bytes[i + 3] = static_cast<uint8_t>(alpha);
        }
        if (!check(bytes, 4, 1, width, true))
            return 1;
        for (auto& component : bytes) {
            component ^= 1;
            if (!check(bytes, 4, 1, width, false))
                return 1;
            component ^= 1;
        }
    }
    for (size_t length = 0; length < bytes.size(); ++length) {
        if (!check(std::span { bytes }.first(length), 4, 1, width, false))
            return 1;
    }
    if (!check(bytes, 0, 1, width, false)
        || !check(bytes, std::numeric_limits<size_t>::max(), 1, width, false))
        return 1;

    // Row-end, row-start and short rows must be handled individually,
    // even when the next row contains exactly the same data.
    for (size_t w = 1; w <= 100; ++w) {
        std::vector<uint8_t> pixels(w * 4 * 3, 97);
        for (size_t y = 0; y < 3; ++y) {
            for (size_t x = 0; x < w; ++x) {
                auto index = (w * y + x) * 4;
                if (!check(pixels, index, x, w, x && x + runLength < w))
                    return 1;
            }
        }
    }
    return 0;
}
