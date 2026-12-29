// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "ReadbackRowsHaiku.h"

#include <array>
#include <cstdio>
#include <vector>

struct Rect {
    int left;
    int top;
    int w;
    int h;

    int x() const { return left; }
    int y() const { return top; }
    int width() const { return w; }
    int height() const { return h; }
    int maxY() const { return top + h; }
};

static uint8_t color(int byte, int row)
{
    return static_cast<uint8_t>((row * 73 + byte * 37) % 251);
}

static bool check(int width, int padding, bool pack, int bandRows)
{
    constexpr int height = 39;
    constexpr size_t guard = 31;
    const size_t stride = width * 4 + padding;
    const std::array<Rect, 5> updates { {
        { 0, 0, width, height },
        { width - 1, height - 1, 1, 1 },
        { 0, 1, width - 1, height - 1 },
        { 1, 0, width - 1, height },
        { 3, 4, width - 5, 17 },
    } };
    std::vector<uint8_t> scratch;
    for (const auto& rect : updates) {
        std::vector<uint8_t> expected(stride * height + guard * 2, 255);
        auto actual = expected;
        for (int y = rect.y(); y < rect.maxY(); ++y) {
            for (int byte = rect.x() * 4; byte < (rect.x() + rect.width()) * 4; ++byte)
                expected[guard + y * stride + byte] = color(byte, y);
        }
        bool badBand = false;
        int nextY = rect.y();
        bool strided = WebKit::readBackRectangleHaiku(actual.data() + guard, stride, rect, bandRows, pack, scratch,
            [&](int y, int rows, uint8_t* out) {
                if (y != nextY || rows <= 0 || rows > rect.maxY() - y || (bandRows && rows > bandRows)) {
                    badBand = true;
                    return;
                }
                nextY += rows;
                // GL writes consecutive rows unless GL_PACK_ROW_LENGTH
                // supplies the actual destination stride.
                const size_t step = pack ? stride : rect.width() * 4;
                for (int j = 0; j < rows; ++j) {
                    for (int i = 0; i < rect.width() * 4; ++i)
                        out[j * step + i] = color(rect.x() * 4 + i, y + j);
                }
            });
        if (badBand || nextY != rect.maxY() || actual != expected
            || strided != (pack && static_cast<size_t>(rect.width()) * 4 != stride)) {
            std::fprintf(stderr, "Readback mismatch at %d,%d %dx%d, stride %zu, pack %d, band %d\n",
                rect.x(), rect.y(), rect.width(), rect.height(), stride, pack, bandRows);
            return false;
        }
    }
    return true;
}

int main()
{
    for (int width : { 17, 257, 513, 1682 }) {
        for (int padding : { 0, 1, 2, 4, 7, 20 }) {
            for (int bandRows : { 0, 1, 8, 27, 39, 40 }) {
                if (!check(width, padding, false, bandRows)
                    || (!(padding % 4) && !check(width, padding, true, bandRows)))
                    return 1;
            }
        }
    }
    return 0;
}
