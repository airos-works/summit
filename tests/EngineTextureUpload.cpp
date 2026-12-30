// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "TextureUploadSummit.h"

#include <cstdio>
#include <limits>

using namespace WebCore::TextureUploadSummit;

static bool check(int width, int height, unsigned bpp, size_t stride, bool intel)
{
    constexpr size_t limit = 512 * 1024;
    size_t rowBytes = static_cast<size_t>(width) * bpp;
    size_t bytes = rowBytes * height;
    bool candidate = bytes > limit && bytes <= 2 * limit && rowBytes <= limit && height >= 2;
    int queries = 0;
    int calls = 0;
    int rows = 0;
    bool valid = true;
    uploadRows(width, height, bpp, stride, [&] {
        ++queries;
        return intel;
    }, [&](int y, int count, size_t offset) {
        if (y != rows || count <= 0 || count > height - rows || offset != stride * rows)
            valid = false;
        if (candidate && intel && rowBytes * count > limit)
            valid = false;
        ++calls;
        rows += count;
    });
    if (valid && rows == height && queries == static_cast<int>(candidate) && ((candidate && intel) ? calls >= 2 && calls <= 3 : calls == 1))
        return true;
    std::fprintf(stderr, "Bad upload of %dx%d, bpp %u, stride %zu, Intel %d, queries %d, calls %d, rows %d\n",
        width, height, bpp, stride, intel, queries, calls, rows);
    return false;
}

int main()
{
    if (!isMesaIntel("Mesa Intel(R) Iris(R) Xe Graphics (TGL GT2)") || isMesaIntel(nullptr)
        || isMesaIntel("zink Vulkan 1.4(Intel(R) Iris(R) Xe Graphics)") || isMesaIntel("llvmpipe"))
        return 1;
    // Odd byte strides on interleaved NV12 rows must take the existing
    // packed copy path. A byte of padding on a luma row is representable.
    if (!canSetRowLength(643, 1) || canSetRowLength(643, 2) || !canSetRowLength(642, 2)
        || canSetRowLength(642, 4) || !canSetRowLength(644, 4))
        return 1;
    for (auto bpp : { 1u, 2u, 4u }) {
        for (int width : { 1, 3, 127, 256, 321, 512, 640, 960, 1024, 1280, 1920, 3840, 8192, 16384 }) {
            int stride = width * bpp;
            for (int height : { 1, 181, 360, 511, 512, 540, 720, 1080, 2160, 8192,
                     524288 / stride, 524288 / stride + 1, 1048576 / stride, 1048576 / stride + 1 }) {
                for (int padding : { 0, 28, 256 }) {
                    for (bool intel : { false, true }) {
                        if (!check(width, height, bpp, stride + padding, intel))
                            return 1;
                    }
                }
            }
        }
    }
    return check(std::numeric_limits<int>::max(), 1, 4, 0, true) ? 0 : 1;
}
