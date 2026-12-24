/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// RecorderEncodersTest OUT [WIDTH HEIGHT PROFILE]: ten seconds of a moving
// picture and of a tone with a click each second through Windows' H.264 and
// AAC encoders (#878), into OUT.h264 and OUT.aac (with ADTS headers).
#include "../../engine/windows/platform/RecorderEncodersWin.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv)
{
    using namespace WebCore;
    if (argc < 2) return 2;
    const std::string name = argv[1];
    const int width = argc > 3 ? atoi(argv[2]) : 1280, height = argc > 3 ? atoi(argv[3]) : 720;
    const unsigned profile = argc > 4 ? atoi(argv[4]) : 66;
    printf("available: H.264 %d, AAC %d\n", H264RecorderEncoderWin::isAvailable(), AACRecorderEncoderWin::isAvailable());
    auto video = H264RecorderEncoderWin::create(width, height, 2'500'000, 30, profile);
    auto audio = AACRecorderEncoderWin::create(128'000);
    if (!video || !audio) { printf("not created: video %d audio %d\n", !video, !audio); return 1; }

    FILE* file = fopen((name + ".h264").c_str(), "wb");
    size_t pictures = 0, keys = 0, bytes = 0; int64_t last = -1; bool ordered = true;
    auto take = [&](std::span<const uint8_t> data, int64_t time, bool key) {
        ++pictures; keys += key; bytes += data.size(); ordered &= time > last; last = time;
        fwrite(data.data(), 1, data.size(), file);
    };
    std::vector<uint8_t> y(width * height), u(width * height / 4), v(width * height / 4);
    const auto start = std::chrono::steady_clock::now();
    size_t delayed = 0;
    for (int frame = 0; frame < 300; ++frame) {
        for (int row = 0; row < height; ++row)
            for (int column = 0; column < width; ++column) y[row * width + column] = 16 + (row + column + frame * 4) % 220;
        std::fill(u.begin(), u.end(), 90 + frame % 60); std::fill(v.begin(), v.end(), 160 - frame % 60);
        const H264RecorderEncoderWin::Plane planes[3] { { y.data(), size_t(width) }, { u.data(), size_t(width / 2) }, { v.data(), size_t(width / 2) } };
        if (!video->encode(planes, frame * 1000 / 30, take)) { printf("picture %d failed\n", frame); return 1; }
        delayed = std::max(delayed, frame + 1 - pictures);
    }
    video->finish(take); fclose(file);
    printf("H.264: %zu pictures of 300, %zu key, %zu bytes, times rise %d, at most %zu waiting, last %lld ms, %lld ms of work\n", pictures, keys, bytes, ordered, delayed,
        static_cast<long long>(last), static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));

    file = fopen((name + ".aac").c_str(), "wb");
    size_t frames = 0; bytes = 0;
    auto takeAudio = [&](std::span<const uint8_t> data) {
        const size_t size = data.size() + 7;
        const uint8_t header[7] { 0xff, 0xf1, 0x4c, uint8_t(0x80 | (size >> 11)), uint8_t(size >> 3), uint8_t(size << 5 | 0x1f), 0xfc };
        fwrite(header, 1, 7, file); fwrite(data.data(), 1, data.size(), file); ++frames; bytes += data.size();
    };
    std::vector<float> samples(960 * 2);
    for (int block = 0; block < 500; ++block) {
        for (int index = 0; index < 960; ++index) {
            const int at = block * 960 + index;
            const float value = at % 48000 < 48 ? .9f : float(.2 * std::sin(at * 2 * 3.14159265358979 * 440 / 48000));
            samples[index * 2] = value; samples[index * 2 + 1] = value;
        }
        if (!audio->encode(samples, takeAudio)) { printf("sound %d failed\n", block); return 1; }
    }
    audio->finish(takeAudio); fclose(file);
    printf("AAC: %zu frames (468.75 are ten seconds), %zu bytes, %u bit/s, configuration", frames, bytes, audio->bitRate());
    for (uint8_t byte : audio->configuration()) printf(" %02x", byte);
    printf("\n");
}
