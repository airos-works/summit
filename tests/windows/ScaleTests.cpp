/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitDecoder.h"
#include "SummitScale.h"
#include <skia/core/SkColorSpace.h>
#include <skia/core/SkGraphics.h>
#include <skia/core/SkPixmap.h>
#include <skia/core/SkSamplingOptions.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string_view>
#include <vector>

using SummitMedia::Scale::downsample;

// Exercise the same software layouts as dav1d, FFmpeg and GPU readback.
// The picture must survive a decoder recycling its frame and produce the
// same full image before and after the reduced paint.
static bool comparePlanes(SummitMedia::VideoPicture& picture, AVPixelFormat layout, int width, int height, bool flipped)
{
    auto release = [](AVFrame* f) { av_frame_free(&f); };
    std::unique_ptr<AVFrame, decltype(release)> frame(av_frame_alloc(), release);
    if (!frame)
        return false;
    frame->format = layout;
    frame->width = width;
    frame->height = height;
    frame->colorspace = flipped ? AVCOL_SPC_BT2020_NCL : AVCOL_SPC_BT709;
    frame->color_range = flipped ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    if (av_frame_get_buffer(frame.get(), 64) < 0)
        return false;
    uint32_t seed = 42;
    for (int plane = 0; plane < 3 && frame->data[plane]; ++plane) {
        int rows = plane ? (height + 1) / 2 : height;
        int stride = frame->linesize[plane];
        for (int i = 0; i < rows * stride; ++i) {
            seed = seed * 214013 + 2531011;
            uint8_t byte = seed >> 24;
            if (layout == AV_PIX_FMT_YUV420P10LE && i % 2)
                byte &= 3;
            if (layout == AV_PIX_FMT_P010LE && !(i % 2))
                byte &= 0xc0;
            frame->data[plane][i] = byte;
        }
        if (flipped) {
            frame->data[plane] += (rows - 1) * stride;
            frame->linesize[plane] = -stride;
        }
    }
    if (!picture.read(*frame))
        return false;
    frame.reset();
    std::vector<uint8_t> original(width * height * 4), scratch;
    if (!picture.copyBGRA(original))
        return false;
    for (auto [w, h] : { std::pair { 128, 72 }, { 127, 71 }, { 96, 54 }, { 95, 54 }, { 66, 37 },
             { 64, 36 }, { 48, 27 }, { 46, 23 }, { 32, 18 }, { 21, 12 }, { 16, 9 }, { 3, 2 }, { 2, 1 } }) {
        std::vector<uint8_t> expected(w * h * 4), actual(expected.size());
        if (!downsample(original, width, height, expected, w, h)
            || !picture.downsample(actual, w, h, scratch) || expected != actual
            || picture.downsample(std::span(actual).first(actual.size() - 1), w, h, scratch)) {
            std::fprintf(stderr, "Plane mismatch %d %dx%d to %dx%d flipped %d\n", layout, width, height, w, h, flipped);
            return false;
        }
    }
    std::vector<uint8_t> copy(original.size());
    return picture.copyBGRA(copy) && copy == original;
}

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
    if (downsample(src, 4, 4, dst, 1, 2) || downsample(src, 4, 4, dst, 4, 2)
        || downsample(src, 4, 4, dst, 2, 4) || downsample(src, 5, 4, dst, 2, 2)
        || downsample(src, 4, 4, std::span(dst).first(15), 2, 2))
        return 1;
    if (libyuv::TestCpuFlag(libyuv::kCpuHasSSSE3)) {
        SummitMedia::VideoPicture picture;
        // Here the final coordinate rounds to the last source pixel.
        // A two-pixel load there would cross the row. Let Skia clamp it.
        std::vector<uint8_t> edge(4096 * 7 * 4), narrow(4095 * 5 * 4);
        if (downsample(edge, 4096, 7, narrow, 4095, 5))
            return 1;
        for (auto layout : { AV_PIX_FMT_NV12, AV_PIX_FMT_YUV420P, AV_PIX_FMT_P010LE, AV_PIX_FMT_YUV420P10LE, AV_PIX_FMT_YUVJ420P }) {
            if (!comparePlanes(picture, layout, 192, 108, false)
                || !comparePlanes(picture, layout, 193, 113, true) || !comparePlanes(picture, layout, 189, 108, true))
                return 1;
        }
        if (!compare(1920, 1080, 1280, 720, benchmark) || !compare(3840, 2160, 1920, 1080, benchmark)
            || !compare(1920, 1080, 532, 299) || !compare(1791, 959, 1262, 677)
            || !compare(3840, 2160, 475, 267) || !compare(4104, 7, 4095, 5)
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
        // Integer reductions can land on a single pixel or exactly
        // between four pixels. Include odd widths and non-exact inverses.
        for (int step : { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 16, 31 }) {
            for (int w : { 2, 3, 4, 7, 41, 64, 475 }) {
                if (!compare(step * w, step, w, 1) || !compare(step * w, step * 3, w, 3))
                    return 1;
            }
        }
        if (!compare(3840, 2160, 1280, 720, benchmark) || !compare(3840, 2160, 960, 540, benchmark)
            || !compare(3840, 2160, 640, 360) || !compare(1920, 1080, 384, 216))
            return 1;
        for (int i = 3; i < 160; ++i) {
            if (!compare(i, 163 - i, (i - 1) / 2 * 2, 1 + i * 31 % (162 - i)))
                return 1;
            if (i >= 4 && !compare(i, 163 - i, (i - 2) / 2 * 2 + 1, 1 + i * 29 % (162 - i)))
                return 1;
        }
    }
    libyuv::MaskCpuFlags(~libyuv::kCpuHasSSSE3);
    if (downsample(src, 4, 4, dst, 2, 2))
        return 1;
    std::puts("Video scaling and fallback passed.");
    return 0;
}
