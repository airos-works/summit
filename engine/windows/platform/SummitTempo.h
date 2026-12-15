/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstdint>
#include <span>
#include <vector>

struct AVFilterGraph;
struct AVFilterContext;
struct AVFrame;

namespace SummitMedia {

// One instance per audio worker. Input and output are interleaved stereo
// floats at the device rate. The frame clock is independent of the rate.
class AudioTempo {
public:
    AudioTempo() = default;
    ~AudioTempo() { reset(); }
    AudioTempo(const AudioTempo&) = delete;
    AudioTempo& operator=(const AudioTempo&) = delete;

    static constexpr int sampleRate = 48000;
    void reset();
    bool process(std::span<const float>, double rate);
    bool finish();
    std::span<const float> samples() const { return m_samples; }
    bool active() const { return m_rate > 0; }
    double rate() const { return m_rate; }
    double pendingSeconds() const;

private:
    bool configure(double);
    bool receive();
    AVFilterGraph* m_graph { nullptr };
    AVFilterContext* m_source { nullptr };
    AVFilterContext* m_sink { nullptr };
    AVFrame* m_frame { nullptr };
    std::vector<float> m_samples;
    double m_rate { 0 };
    int64_t m_consumed { 0 };
    int64_t m_emitted { 0 };
};

} // namespace SummitMedia
