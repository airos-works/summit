// The edge of a bucketed texture must look clamped when sampled (#475).
#include "config.h"
#include "TileUploadSummit.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <vector>

using namespace WebCore::TileUploadSummit;

static bool check(int x, int y, int width, int height, int padding, bool right, bool bottom)
{
    const int stride = (x + width) * 4 + padding;
    std::vector<uint8_t> original((height + y) * stride);
    for (size_t i = 0; i < original.size(); ++i)
        original[i] = static_cast<uint8_t>(i * 79 + (i >> 4) * 57);
    const size_t columns = width + right;
    const size_t rows = height + bottom;
    std::vector<uint8_t> packed(73, 42);
    const bool expected = (right || bottom) && columns * rows <= maximumPixels;
    if (pack(original, stride, x, y, width, height, right, bottom, packed) != expected)
        return false;
    if (!expected)
        return packed == std::vector<uint8_t>(73, 42);
    if (packed.size() != rows * columns * 4)
        return false;
    for (int row = 0; row < height + bottom; ++row) {
        for (int col = 0; col < width + right; ++col) {
            const size_t source = (y + std::min(row, height - 1)) * stride + (x + std::min(col, width - 1)) * 4;
            const size_t destination = (row * columns + col) * 4;
            for (unsigned channel = 0; channel < 4; ++channel) {
                if (original[source + channel] != packed[destination + channel])
                    return false;
            }
        }
    }
    return true;
}

int main()
{
    for (int width : { 1, 2, 7, 75, 127, 128, 256 }) {
        for (int height : { 1, 3, 64, 75, 127, 128 }) {
            for (int flags = 0; flags < 4; ++flags) {
                for (int padding : { 0, 3, 12 }) {
                    for (int offset : { 0, 3 }) {
                        if (!check(offset, offset * 2, width, height, padding, flags & 1, flags & 2)) {
                            std::fprintf(stderr, "Wrong edge pixels for %dx%d, edges %d, padding %d, offset %d\n", width, height, flags, padding, offset);
                            return 1;
                        }
                    }
                }
            }
        }
    }

    // Requests that do not fit the input must leave the staging buffer alone.
    const std::vector<uint8_t> source(24, 4);
    std::vector<uint8_t> packed;
    constexpr int large = std::numeric_limits<int>::max();
    if (pack(source, 12, 1, 0, 3, 2, true, true, packed)
        || pack(source, 12, 0, 1, 3, 2, true, false, packed)
        || pack(source, 11, 0, 0, 3, 2, false, true, packed)
        || pack(source, 0, 0, 0, 1, 1, true, true, packed)
        || pack(source, 12, -1, 0, 1, 1, true, true, packed)
        || pack(source, 12, 0, -1, 1, 1, true, true, packed)
        || pack(source, 12, 0, 0, 0, 1, true, true, packed)
        || pack(source, 12, 0, 0, 1, 0, true, true, packed)
        || pack(source, large, large, large, large, large, true, true, packed)
        || !packed.empty()) {
        std::fprintf(stderr, "Accepted an invalid edge update\n");
        return 1;
    }
    return 0;
}
