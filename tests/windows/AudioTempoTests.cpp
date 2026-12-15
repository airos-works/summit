/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitTempo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <numbers>

namespace {
constexpr int sampleRate = SummitMedia::AudioTempo::sampleRate;

double frequency(std::span<const float> samples, unsigned channel)
{
    // Exclude each end of the fade and count positive crossings.
    size_t begin = sampleRate / 20;
    size_t end = samples.size() / 2 - begin;
    int count = 0;
    for (size_t i = begin; i < end; ++i)
        count += samples[2 * i + channel] > 0 && samples[2 * i + channel - 2] <= 0;
    return static_cast<double>(count) * sampleRate / (end - begin);
}

bool run(SummitMedia::AudioTempo& tempo, double rate)
{
    constexpr size_t frames = 4 * sampleRate;
    std::vector<float> input(2 * frames);
    for (size_t i = 0; i < frames; ++i) {
        auto phase = 2 * std::numbers::pi * i / sampleRate;
        input[2 * i] = .3f * static_cast<float>(std::sin(phase * 600));
        input[2 * i + 1] = .2f * static_cast<float>(std::sin(phase * 900));
    }
    std::vector<float> output;
    double maxPending = 0;
    for (size_t i = 0, packet = 0; i < frames; ++packet) {
        auto length = std::min<size_t>(packet % 2 ? 1024 : 960, frames - i);
        if (!tempo.process(std::span(input).subspan(2 * i, 2 * length), rate))
            return false;
        maxPending = std::max(maxPending, tempo.pendingSeconds());
        output.insert(output.end(), tempo.samples().begin(), tempo.samples().end());
        i += length;
    }
    if (!tempo.finish())
        return false;
    output.insert(output.end(), tempo.samples().begin(), tempo.samples().end());
    double duration = static_cast<double>(output.size()) / (2 * sampleRate);
    if (duration < .5)
        return false;
    double left = frequency(output, 0);
    double right = frequency(output, 1);
    std::printf("%gx: %.4fs, %.2f/%.2f Hz, peak pending %.1f ms\n",
        rate, duration, left, right, maxPending * 1000.);
    return std::abs(duration - 4 / rate) < .08 && maxPending > 0 && maxPending < .5
        && std::abs(left - 600) < 4 && std::abs(right - 900) < 4;
}

bool resetDuringPlayback()
{
    // Feed one packet, then switch rates with unplayed sound in the filter.
    SummitMedia::AudioTempo tempo;
    float packet[2048] { };
    std::fill(std::begin(packet), std::end(packet), .5f);
    if (!tempo.process(packet, .5) || !tempo.active() || !tempo.pendingSeconds())
        return false;
    std::fill(std::begin(packet), std::end(packet), 0.f);
    for (unsigned i = 0; i < 16; ++i) {
        if (!tempo.process(packet, 1.5) || tempo.rate() != 1.5)
            return false;
        for (auto sample : tempo.samples()) {
            if (sample)
                return false;
        }
    }
    tempo.reset();
    return !tempo.active() && !tempo.pendingSeconds() && tempo.samples().empty();
}
} // namespace

int main()
{
    SummitMedia::AudioTempo tempo;
    constexpr float silence[2] { };
    if (!resetDuringPlayback() || tempo.process(std::span(silence).first(1), 1.25))
        return 1;
    for (double rate : { 0., -.5, .24, 4.1, std::numeric_limits<double>::quiet_NaN() }) {
        if (tempo.process(silence, rate) || tempo.active())
            return 1;
    }
    int status = 0;
    for (double rate : { .25, .375, .5, .75, 1.25, 1.5, 2., 2.5, 3., 4. }) {
        if (!run(tempo, rate)) {
            std::fprintf(stderr, "Pitch or duration out of range at %gx\n", rate);
            status = 1;
        }
        tempo.reset();
    }
    return status;
}
