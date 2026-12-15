/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <libyuv/cpu_id.h>
#include <span>
#include <tmmintrin.h>
#include <utility>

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

template<typename Rows>
__attribute__((target("ssse3"))) static inline bool reduce(Rows rows, int width, int height, uint8_t* dst, int w, int h)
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
        auto* top = rows(row >> 16, 2);
        if (!top)
            return false;
        auto* bottom = top + width * 4;
        auto v = _mm_set1_epi16(static_cast<short>(row ^ 0x8000));
        // On an odd row, finish with the last two pixels. Recomputing
        // the penultimate pixel keeps both reads and the store in bounds
        // and uses the same rounding as the rest of the row.
        for (int i = 0; i < w; i += 2) {
            int x = std::min(i, w - 2);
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

__attribute__((target("ssse3"))) static inline __m128i mixPairs(const uint8_t* src, __m128i channels, __m128i weights)
{
    auto pixels = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
    return _mm_maddubs_epi16(_mm_shuffle_epi8(pixels, channels), weights);
}

// At 1/2 and 2/3 scale the pixel centres always land on halves or
// quarters. Combine both axes in one weighted sum, with no intermediate
// rounding. For 2/3 each group A B C becomes (3A+B)/4 and (B+3C)/4.
template<int inputPixels, typename Rows>
__attribute__((target("ssse3"))) static inline bool fixedRatio(Rows rows, int width, uint8_t* dst, int w, int h)
{
    static_assert(inputPixels == 3 || inputPixels == 4);
    constexpr bool half = inputPixels == 4;
    constexpr int bytes = inputPixels * 2 * 4; // Four output pixels.
    // Interleave pairs of pixels channel by channel for PMADDUBSW.
    auto left = half ? _mm_setr_epi8(0, 4, 1, 5, 2, 6, 3, 7, 8, 12, 9, 13, 10, 14, 11, 15)
                     : _mm_setr_epi8(0, 4, 1, 5, 2, 6, 3, 7, 8, 4, 9, 5, 10, 6, 11, 7);
    // Align the last load to the end of the block, even for the final
    // row of a tightly packed frame. The two 16-byte loads can overlap.
    auto right = half ? left : _mm_add_epi8(left, _mm_set1_epi8(4));
    // Each 16-bit lane contains two byte weights. At half size all
    // four samples have weight 1. At 2/3 size the nearer row has
    // weights (9,3) and the farther one (3,1). The sum fits in 12 bits.
    auto major = _mm_set1_epi16(half ? 0x0101 : 0x0309);
    auto minor = _mm_set1_epi16(half ? 0x0101 : 0x0103);
    auto rounding = _mm_set1_epi16(half ? 2 : 8);
    for (int y = 0; y < h; ++y) {
        auto* a = rows(y * inputPixels / 2, 2);
        if (!a)
            return false;
        auto* b = a + width * 4;
        if (!half && (y & 1))
            std::swap(a, b);
        for (int x = 0; x < w; x += 4) {
            auto p = mixPairs(a, left, major);
            auto q = mixPairs(b, left, minor);
            auto r = mixPairs(a + (bytes - 16), right, major);
            auto s = mixPairs(b + (bytes - 16), right, minor);
            auto lo = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(p, q), rounding), half ? 2 : 4);
            auto hi = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(r, s), rounding), half ? 2 : 4);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + x * 4), _mm_packus_epi16(lo, hi));
            a += bytes;
            b += bytes;
        }
        dst += w * 4;
    }
    return true;
}

// At an exact integer reduction each centre is either a source
// pixel (odd step) or the midpoint between four of them (even step).
// Only read the samples that contribute to the result.
__attribute__((target("ssse3"))) static inline __m128i midpointPairs(const uint8_t* src, int stride)
{
    auto a = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(src));
    auto b = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(src + stride));
    auto channels = _mm_setr_epi8(0, 4, 1, 5, 2, 6, 3, 7, 8, 12, 9, 13, 10, 14, 11, 15);
    auto pairs = _mm_shuffle_epi8(_mm_unpacklo_epi64(a, b), channels);
    return _mm_maddubs_epi16(pairs, _mm_set1_epi8(1));
}

template<typename Rows>
__attribute__((target("ssse3"))) static inline bool integerRatio(Rows rows, int width, uint8_t* dst, int w, int h, int step)
{
    int offset = (step - 1) / 2;
    for (int y = 0; y < h; ++y) {
        auto* src = rows(y * step + offset, step & 1 ? 1 : 2);
        if (!src)
            return false;
        src += offset * 4;
        if (step & 1) {
            for (int x = 0; x < w; ++x)
                std::memcpy(dst + x * 4, src + x * step * 4, 4);
        } else {
            for (int i = 0; i < w; i += 2) {
                int x = std::min(i, w - 2);
                auto* p = src + x * step * 4;
                auto top = midpointPairs(p, step * 4);
                auto bottom = midpointPairs(p + width * 4, step * 4);
                auto sum = _mm_add_epi16(_mm_add_epi16(top, bottom), _mm_set1_epi16(2));
                auto pixels = _mm_srli_epi16(sum, 2);
                _mm_storel_epi64(reinterpret_cast<__m128i*>(dst + x * 4), _mm_packus_epi16(pixels, pixels));
            }
        }
        dst += w * 4;
    }
    return true;
}

// Supply one or two consecutive opaque BGRA rows. Decoders can produce the
// rows actually sampled without writing a full image on every frame.
template<typename Rows>
inline bool downsampleRows(Rows rows, int width, int height, std::span<uint8_t> dst, int w, int h)
{
    if (width > 16384 || height > 16384 || w < 2 || h < 1 || w >= width || h >= height
        || w > 4096 || dst.size() < static_cast<size_t>(w) * h * 4
        || !libyuv::TestCpuFlag(libyuv::kCpuHasSSSE3))
        return false;
    if (!(w % 4) && width == 2 * w && height == 2 * h)
        return fixedRatio<4>(rows, width, dst.data(), w, h);
    if (!(w % 4) && 2 * width == 3 * w && 2 * height == 3 * h)
        return fixedRatio<3>(rows, width, dst.data(), w, h);
    // Match the reciprocal in reduce(). At some ratios the float
    // inverse lands just short of the integer step.
    int step = width / w;
    if (step >= 3 && width == step * w && height == step * h
        && 1.0f / (static_cast<float>(w) / width) == step)
        return integerRatio(rows, width, dst.data(), w, h, step);
    return reduce(rows, width, height, dst.data(), w, h);
}

inline bool downsample(std::span<const uint8_t> src, int width, int height, std::span<uint8_t> dst, int w, int h)
{
    if (width <= 0 || height <= 0 || src.size() < static_cast<size_t>(width) * height * 4)
        return false;
    return downsampleRows([&](int y, int) { return src.data() + y * width * 4; }, width, height, dst, w, h);
}

} // namespace SummitMedia::Scale
