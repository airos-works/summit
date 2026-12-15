/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitScale.h"
#include <skia/core/SkColorSpace.h>
#include <skia/core/SkGraphics.h>
#include <skia/core/SkPixmap.h>
#include <skia/core/SkSamplingOptions.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <vector>

using SummitMedia::Scale::downsample;

static bool compare(int width, int height, int w, int h, bool benchmark = false)
{
    auto info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kOpaque_SkAlphaType, SkColorSpace::MakeSRGB());
    std::vector<uint8_t> src(width * height * 4);
    std::vector<uint8_t> expected(w * h * 4);
    auto actual = expected;
    // Non-flat opaque frames expose both rounding and coordinate errors.
    uint32_t seed = 1337;
    for (size_t i = 0; i < src.size(); ++i) {
        seed = seed * 214013 + 2531011;
        src[i] = i % 4 == 3 ? 255 : seed >> 24;
    }

    SkPixmap original(info, src.data(), width * 4);
    SkPixmap reference(info.makeWH(w, h), expected.data(), w * 4);
    auto skia = [&] { return original.scalePixels(reference, SkSamplingOptions(SkFilterMode::kLinear)); };
    auto worker = [&] { return downsample(src, width, height, actual, w, h); };
    if (!skia() || !worker() || actual != expected) {
        std::fprintf(stderr, "Scale mismatch %dx%d to %dx%d at byte %zu\n", width, height, w, h,
            static_cast<size_t>(std::mismatch(actual.begin(), actual.end(), expected.begin()).first - actual.begin()));
        return false;
    }
    if (benchmark) {
        using Clock = std::chrono::steady_clock;
        auto measure = [](auto scale) {
            constexpr int repetitions = 12;
            auto start = Clock::now();
            for (int i = 0; i < repetitions; ++i) {
                if (!scale()) return -1.;
            }
            return std::chrono::duration<double, std::milli>(Clock::now() - start).count() / repetitions;
        };
        std::array<double, 7> baseline, optimized;
        for (size_t i = 0; i < baseline.size(); ++i) {
            if (i % 2) optimized[i] = measure(worker);
            baseline[i] = measure(skia);
            if (!(i % 2)) optimized[i] = measure(worker);
            if (baseline[i] < 0 || optimized[i] < 0 || actual != expected) return false;
        }
        std::ranges::sort(baseline);
        std::ranges::sort(optimized);
        std::printf("%dx%d to %dx%d, median ms per frame, Skia %.3f, worker %.3f\n",
            width, height, w, h, baseline[baseline.size() / 2], optimized[optimized.size() / 2]);
    }
    return true;
}

int main(int argc, char** argv)
{
    bool benchmark = argc == 2 && std::string_view(argv[1]) == "--bench";
    if (argc != 1 && !benchmark) return 2;
    SkGraphics::Init();
    std::vector<uint8_t> src(64), dst(32);
    if (downsample(src, 4, 4, dst, 3, 2) || downsample(src, 4, 4, dst, 4, 2)
        || downsample(src, 4, 4, dst, 2, 4) || downsample(src, 5, 4, dst, 2, 2)
        || downsample(src, 4, 4, std::span(dst).first(15), 2, 2))
        return 1;
    if (libyuv::TestCpuFlag(libyuv::kCpuHasSSSE3)) {
        if (!compare(1920, 1080, 1280, 720, benchmark) || !compare(3840, 2160, 1920, 1080, benchmark)
            || !compare(1920, 1080, 532, 299) || !compare(1791, 959, 1262, 677)
            || !compare(16384, 4, 4096, 2) || !compare(16, 16384, 6, 5555))
            return 1;
        // Both axes use the fixed ratio. Cover narrow and odd input
        // sizes, unaligned rows, wide frames and generic fallbacks.
        for (int w : { 4, 8, 12, 28, 124, 132, 4096 }) {
            for (int h : { 2, 6, 14, 32, 98 }) {
                if (!compare(w * 2, h * 2, w, h) || !compare(w * 3 / 2, h * 3 / 2, w, h)
                    || !compare(w * 3 / 2, h * 3 / 2 + 1, w, h))
                    return 1;
            }
        }
        for (int i = 3; i < 160; ++i) {
            if (!compare(i, 163 - i, (i - 1) / 2 * 2, 1 + i * 31 % (162 - i)))
                return 1;
        }
    }
    libyuv::MaskCpuFlags(~libyuv::kCpuHasSSSE3);
    if (downsample(src, 4, 4, dst, 2, 2))
        return 1;
    std::puts("Video scaling and fallback passed.");
    return 0;
}
