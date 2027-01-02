// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "VideoColorMatrixSummit.h"

#include <cmath>
#include <cstdio>

using Matrix = std::array<float, 16>;

// Limited-range shader constants from CoordinatedPlatformLayerBufferYUV.
constexpr Matrix bt601 {
    1.164383561643836,  0.0,                1.596026785714286, -0.874202217873451,
    1.164383561643836, -0.391762290094914, -0.812967647237771,  0.531667823499146,
    1.164383561643836,  2.017232142857143,  0.0,               -1.085630789302022,
    0.0,                0.0,                0.0,                1.0,
};
constexpr Matrix bt709 {
    1.164383561643836,  0.0,                1.792741071428571, -0.972945075016308,
    1.164383561643836, -0.213248614273730, -0.532909328559444,  0.301482665475862,
    1.164383561643836,  2.112401785714286,  0.0,               -1.133402217873451,
    0.0,                0.0,                0.0,                1.0,
};

// Compare before clipping, in units of one code value. Green follows
// from the definition of luma, independently of the matrix coefficients.
static bool check(const Matrix& matrix, double kr, double kb)
{
    if (matrix[12] || matrix[13] || matrix[14] || matrix[15] != 1)
        return false;
    for (int y = 0; y < 256; ++y) {
        for (int u : { 0, 16, 64, 127, 128, 129, 192, 240, 255 }) {
            for (int v : { 0, 16, 64, 127, 128, 129, 192, 240, 255 }) {
                double red = y + 2 * (1 - kr) * (v - 128);
                double blue = y + 2 * (1 - kb) * (u - 128);
                double green = (y - kr * red - kb * blue) / (1 - kr - kb);
                size_t row = 0;
                for (double expected : { red, green, blue }) {
                    double actual = matrix[row] * y + matrix[row + 1] * u + matrix[row + 2] * v + matrix[row + 3] * 255;
                    if (!(std::abs(expected - actual) < 0.001)) {
                        std::fprintf(stderr, "YCbCr %d %d %d, row %zu: got %f, expected %f\n",
                            y, u, v, row / 4, actual, expected);
                        return false;
                    }
                    row += 4;
                }
            }
        }
    }
    return true;
}

int main()
{
    constexpr auto sd = WebCore::fullRangeVideoMatrixSummit(bt601);
    constexpr auto hd = WebCore::fullRangeVideoMatrixSummit(bt709);
    return check(sd, 0.299, 0.114) && check(hd, 0.2126, 0.0722) ? 0 : 1;
}
