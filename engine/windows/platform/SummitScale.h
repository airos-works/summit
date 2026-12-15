/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstdint>
#include <libyuv/cpu_id.h>
#include <span>
#include <tmmintrin.h>

namespace SummitMedia::Scale {

// Each pair of output pixels needs only two contiguous BGRA pairs per
// source row. Keep the channels interleaved and the weights in the same
// fixed-point format as the pinned Skia CPU raster pipeline.
__attribute__((target("ssse3"))) static inline __m128i horizontal(const uint8_t* row, uint32_t a, uint32_t b, __m128i weight)
{
    auto first = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(row + (a >> 16) * 4));
    auto second = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(row + (b >> 16) * 4));
    auto pairs = _mm_unpacklo_epi32(first, second);
    auto p = _mm_unpacklo_epi8(pairs, _mm_setzero_si128());
    auto q = _mm_unpackhi_epi8(pairs, _mm_setzero_si128());
    auto centre = _mm_slli_epi16(_mm_add_epi16(p, q), 7);
    auto width = _mm_slli_epi16(_mm_sub_epi16(q, p), 7);
    auto sum = _mm_add_epi16(centre, _mm_mulhrs_epi16(width, weight));
    return _mm_avg_epu16(sum, _mm_setzero_si128());
}

static inline uint32_t samplePoint(int pixel, float inverse)
{
    return static_cast<uint32_t>((pixel + 0.5f) * inverse * 65536.0f + 0.5f) - 32768;
}

__attribute__((target("ssse3"))) static inline bool reduce(const uint8_t* src, int width, int height, uint8_t* dst, int w, int h)
{
    // Reproduce SkMatrix's reciprocal of the forward scale. Computing
    // width / w directly can change rounding at pixel boundaries.
    float dx = 1.0f / (static_cast<float>(w) / width);
    float dy = 1.0f / (static_cast<float>(h) / height);
    if ((samplePoint(w - 1, dx) >> 16) >= static_cast<unsigned>(width - 1)
        || (samplePoint(h - 1, dy) >> 16) >= static_cast<unsigned>(height - 1))
        return false;

    // Precompute the horizontal coordinates once per frame. Each high
    // word selects a source pixel and the low word gives the fraction.
    uint32_t offsets[4096];
    for (int x = 0; x < w; ++x)
        offsets[x] = samplePoint(x, dx);
    for (int y = 0; y < h; ++y) {
        uint32_t row = samplePoint(y, dy);
        auto* top = src + (row >> 16) * width * 4;
        auto* bottom = top + width * 4;
        auto v = _mm_set1_epi16(static_cast<short>(row ^ 0x8000));
        for (int x = 0; x < w; x += 2) {
            auto a = offsets[x];
            auto b = offsets[x + 1];
            // Broadcast the two fractional parts to BGRA. Flip the high
            // bit to center each fraction in [-1, 1) for PMULHRSW.
            auto wx = _mm_set_epi32(b, b, a, a);
            wx = _mm_xor_si128(_mm_shufflehi_epi16(_mm_shufflelo_epi16(wx, 0), 0), _mm_set1_epi16(-32768));
            auto p = horizontal(top, a, b, wx);
            auto q = horizontal(bottom, a, b, wx);
            auto centre = _mm_add_epi16(_mm_add_epi16(p, q), _mm_set1_epi16(128));
            auto delta = _mm_mulhrs_epi16(_mm_sub_epi16(q, p), v);
            auto pixels = _mm_srli_epi16(_mm_add_epi16(centre, delta), 8);
            _mm_storel_epi64(reinterpret_cast<__m128i*>(dst + x * 4), _mm_packus_epi16(pixels, pixels));
        }
        dst += w * 4;
    }
    return true;
}

// Tight, opaque BGRA buffers only. The caller falls back to Skia on
// earlier processors, odd widths or any unrepresentable sample footprint.
inline bool downsample(std::span<const uint8_t> src, int width, int height, std::span<uint8_t> dst, int w, int h)
{
    if (width > 16384 || height > 16384 || w < 2 || h < 1 || w >= width || h >= height
        || w > 4096 || w % 2 || src.size() < static_cast<size_t>(width) * height * 4
        || dst.size() < static_cast<size_t>(w) * h * 4 || !libyuv::TestCpuFlag(libyuv::kCpuHasSSSE3))
        return false;
    return reduce(src.data(), width, height, dst.data(), w, h);
}

} // namespace SummitMedia::Scale
