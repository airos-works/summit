// Flat runs in the canvas readback loop (#475). The preceding pixel
// may have been adjusted already. Always compare its current value.
#include "config.h"
#include "CanvasNoisePixelsSummit.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <random>
#include <cstdio>
#include <limits>
#include <vector>

using namespace WebCore::CanvasNoisePixelsSummit;

static bool check(std::span<const uint8_t> bytes, size_t start, size_t x, size_t width, bool expected)
{
    if (!!unchangedRun(bytes, start, x, width) == expected)
        return true;
    std::fprintf(stderr, "Wrong run at byte %zu, column %zu, width %zu, size %zu\n", start, x, width, bytes.size());
    return false;
}

// Reference the four opposite pairs in order. A closer pair must
// improve all four channels together. A flat triple always wins.
#if defined(__SSE2__) || defined(_M_X64)
static Bounds scalarBounds(const uint8_t* pixel, size_t rowBytes)
{
    auto color = [](const uint8_t* p) -> std::array<int, 4> { return { p[0], p[1], p[2], p[3] }; };
    auto difference = [](auto a, auto b) {
        std::array<int, 4> distance;
        for (size_t i = 0; i < distance.size(); ++i)
            distance[i] = std::abs(a[i] - b[i]);
        return distance;
    };
    auto within = [](auto distances, int limit) {
        return std::ranges::all_of(distances, [limit](int d) { return d <= limit; });
    };
    auto current = color(pixel);
    Bounds result { { 0, 0, 0, 0 }, { 255, 255, 255, 255 } };
    auto best = result.second;
    for (size_t offset : std::array<size_t, 4> { 4, rowBytes, rowBytes + 4, rowBytes - 4 }) {
        auto a = color(pixel - offset);
        auto b = color(pixel + offset);
        auto left = difference(current, a);
        auto right = difference(current, b);
        auto span = difference(a, b);
        if (!within(left, 8) && !within(right, 8))
            continue;
        if (within(left, 1) && within(right, 1) && within(span, 1))
            return { current, current };
        if (span[0] < best[0] && span[1] < best[1] && span[2] < best[2] && span[3] < best[3]) {
            best = span;
            result = a == b ? Bounds { current, current } : Bounds { a, b };
        }
    }
    return result;
}

static bool checkBounds()
{
    std::mt19937 random(475);
    // Put the last load exactly at the end of a row. Include unaligned
    // rows and pixels that straddle a 16-byte boundary.
    for (size_t offset = 0; offset < 16; ++offset) {
        for (size_t rowBytes : { 16, 20, 32 }) {
            std::vector<uint8_t> bytes(offset + 3 * rowBytes);
            auto* center = bytes.data() + offset + 2 * rowBytes - 12;
            for (unsigned trial = 0; trial < 5000; ++trial) {
                const unsigned range = std::array<unsigned, 6> { 2, 3, 9, 16, 24, 256 }[trial % 6];
                for (auto& byte : bytes)
                    byte = static_cast<uint8_t>(random() % range);
                if (trial % 7 == 0) {
                    for (size_t i = offset + 3; i < bytes.size(); i += 4)
                        bytes[i] = 255;
                }
                if (trial % 11 == 0) {
                    // Distance 255 cannot improve the initial bound.
                    center[0] = center[-4] = 0;
                    center[4] = 255;
                }
                if (scalarBounds(center, rowBytes) != nearbyBounds(center, rowBytes)) {
                    std::fprintf(stderr, "Wrong pair at offset %zu, stride %zu, trial %u\n", offset, rowBytes, trial);
                    return false;
                }
            }
        }
    }
    return true;
}
#endif

static bool checkColumns()
{
    constexpr size_t width = columnCount + 1;
    constexpr size_t stride = width * 4;
    std::array<uint8_t, stride * 3> bytes;
    for (size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<uint8_t>(i % stride);
    if (!unchangedColumns(bytes, stride, 0, width) || unchangedColumns(bytes, stride + 4, 1, width)
        || unchangedColumns(bytes, 0, 0, width) || unchangedColumns(bytes, 2 * stride, 0, width)
        || unchangedColumns(bytes, stride, 0, std::numeric_limits<size_t>::max())
        || unchangedColumns(bytes, std::numeric_limits<size_t>::max(), 0, width))
        return false;
    for (size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] ^= 1;
        if (unchangedColumns(bytes, stride, 0, width) != (i % stride >= columnCount * 4))
            return false;
        bytes[i] ^= 1;
    }
    for (size_t length = 0; length < 2 * stride + columnCount * 4; ++length) {
        if (unchangedColumns(std::span { bytes }.first(length), stride, 0, width))
            return false;
    }
    return true;
}

static bool checkRows()
{
    constexpr size_t maximum = std::numeric_limits<size_t>::max();
    if (unchangedRows({ }, 0, 0) || unchangedRows({ }, 4, maximum))
        return false;
    for (size_t width : { 1u, 2u, 7u, 8u, 31u, 32u, 73u, 800u }) {
        size_t stride = 4 * width;
        std::vector<uint8_t> bytes(6 * stride);
        for (size_t i = 0; i < bytes.size(); ++i)
            bytes[i] = static_cast<uint8_t>(i % stride);
        if (unchangedRows(bytes, 0, width) || unchangedRows(bytes, 5 * stride, width)
            || unchangedRows(bytes, maximum, width) || unchangedRows(bytes, stride, maximum)
            || unchangedRows(bytes, stride + 1, width) || unchangedRows(bytes, stride, 0)
            || unchangedRows(bytes, stride, width) != 4 || unchangedRows(bytes, 4 * stride, width) != 1)
            return false;
        // Include the live row above the starting point. Stop one
        // row before the first change, including a change in alpha.
        for (size_t i = 0; i < bytes.size(); ++i) {
            bytes[i] ^= 1;
            size_t expected = i / stride > 2 ? i / stride - 2 : 0;
            if (unchangedRows(bytes, stride, width) != expected)
                return false;
            bytes[i] ^= 1;
        }
        for (size_t length = 0; length <= bytes.size(); ++length) {
            size_t expected = length / stride > 2 ? length / stride - 2 : 0;
            if (unchangedRows(std::span { bytes }.first(length), stride, width) != expected)
                return false;
        }
    }
    return true;
}

static bool checkLongRuns()
{
    constexpr size_t extra = 15;
    constexpr size_t width = 100;
    constexpr size_t stride = width * 4;
    std::vector<uint8_t> bytes(stride * 2, 0x42);
    // Move a single differing byte from the previous pixel through
    // every colour and alpha in this row, then into the next one.
    for (size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] ^= 1;
        auto count = unchangedRun(bytes, 4, 1, width);
        size_t equal = std::min(i / 4, width);
        size_t expected = equal < runLength + 2 ? 0 : runLength + extra * ((equal - runLength - 2) / extra);
        if (count != expected || (count && count + 1 >= width))
            return false;
        bytes[i] ^= 1;
        if (unchangedRun(std::span { bytes }.first(i), 4, 1, width) != expected)
            return false;
    }
    return true;
}

int main()
{
    if (!checkLongRuns() || !checkRows()) {
        std::fprintf(stderr, "Unexpected comparison of rows\n");
        return 1;
    }
    if (!checkColumns()) {
        std::fprintf(stderr, "Unexpected comparison of columns\n");
        return 1;
    }
#if defined(__SSE2__) || defined(_M_X64)
    if (!checkBounds())
        return 1;
#endif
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
