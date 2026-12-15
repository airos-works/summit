/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitTempo.h"
#include <algorithm>
#include <charconv>
#include <cstring>

extern "C" {
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/frame.h>
}

namespace SummitMedia {

void AudioTempo::reset()
{
    // libavfilter is delay-loaded. Normal speed never needs to load it.
    if (m_graph)
        avfilter_graph_free(&m_graph);
    if (m_frame)
        av_frame_free(&m_frame);
    m_source = m_sink = nullptr;
    m_consumed = m_emitted = 0;
    m_rate = 0;
    m_samples.clear();
}

bool AudioTempo::configure(double rate)
{
    reset();
    if (!(rate >= .25 && rate <= 4))
        return false;
    m_frame = av_frame_alloc();
    m_graph = avfilter_graph_alloc();
    if (!m_frame || !m_graph)
        return false;
    m_graph->nb_threads = 1;
    auto create = [&](AVFilterContext*& node, const char* type, const char* name, const char* options) {
        auto* filter = avfilter_get_by_name(type);
        return filter && avfilter_graph_create_filter(&node, filter, name, options, nullptr, m_graph) >= 0;
    };
    if (!create(m_source, "abuffer", "source",
            "time_base=1/48000:sample_rate=48000:sample_fmt=flt:channel_layout=stereo")
        || !create(m_sink, "abuffersink", "sink", nullptr))
        return false;

    // Each stage uses overlap-add. Above 2x a single atempo stage
    // would drop samples and below 0.5x it would reject the rate.
    AVFilterContext* previous = m_source;
    auto add = [&](double factor, const char* name) {
        char option[32] { };
        auto result = std::to_chars(option, option + sizeof(option) - 1, factor);
        AVFilterContext* node = nullptr;
        if (result.ec != std::errc() || !create(node, "atempo", name, option)
            || avfilter_link(previous, 0, node, 0) < 0)
            return false;
        previous = node;
        return true;
    };
    double factor = std::clamp(rate, .5, 2.);
    if (!add(factor, "tempo") || (factor != rate && !add(rate / factor, "extra"))
        || avfilter_link(previous, 0, m_sink, 0) < 0 || avfilter_graph_config(m_graph, nullptr) < 0)
        return false;
    m_rate = rate;
    return true;
}

double AudioTempo::pendingSeconds() const
{
    if (!m_rate)
        return 0;
    // A filter can consume several packets before producing a block.
    // Give it that much headroom without letting it run far ahead.
    return std::clamp((m_consumed / m_rate - m_emitted) / sampleRate, 0., .5);
}

bool AudioTempo::receive()
{
    for (;;) {
        int result = av_buffersink_get_frame(m_sink, m_frame);
        if (result < 0)
            return result == AVERROR(EAGAIN) || result == AVERROR_EOF;
        if (m_frame->format != AV_SAMPLE_FMT_FLT || m_frame->ch_layout.nb_channels != 2
            || m_frame->sample_rate != sampleRate || m_frame->nb_samples <= 0)
            return false;
        size_t length = 2 * static_cast<size_t>(m_frame->nb_samples);
        // Bound each block like AudioConverter, allowing up to 4x expansion.
        if (length > 16 * 1024 * 1024 - m_samples.size())
            return false;
        auto* data = reinterpret_cast<const float*>(m_frame->data[0]);
        m_samples.insert(m_samples.end(), data, data + length);
        m_emitted += m_frame->nb_samples;
        av_frame_unref(m_frame);
    }
}

bool AudioTempo::process(std::span<const float> pcm, double rate)
{
    m_samples.clear();
    if (pcm.size() % 2)
        return false;
    if ((!active() || m_rate != rate) && !configure(rate)) {
        reset();
        return false;
    }
    while (!pcm.empty()) {
        int frames = static_cast<int>(std::min<size_t>(pcm.size() / 2, 1024));
        m_frame->format = AV_SAMPLE_FMT_FLT;
        m_frame->ch_layout = AV_CHANNEL_LAYOUT_STEREO;
        m_frame->sample_rate = sampleRate;
        m_frame->nb_samples = frames;
        m_frame->pts = m_consumed;
        if (av_frame_get_buffer(m_frame, 0) < 0)
            return false;
        std::memcpy(m_frame->data[0], pcm.data(), 2 * static_cast<size_t>(frames) * sizeof(float));
        if (av_buffersrc_add_frame(m_source, m_frame) < 0 || !receive())
            return false;
        pcm = pcm.subspan(2 * frames);
        m_consumed += frames;
    }
    return true;
}

bool AudioTempo::finish()
{
    m_samples.clear();
    return !m_rate || (av_buffersrc_add_frame(m_source, nullptr) >= 0 && receive());
}

} // namespace SummitMedia
