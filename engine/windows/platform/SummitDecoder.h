/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstdint>
#include <span>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace SummitMedia {

// Device creation can take hundreds of milliseconds. Retain one reference
// on the playback worker while a seek or an adaptive stream replaces its
// decoder. Release it when the track stays idle so the GPU can power down.
class VideoDevice {
public:
    VideoDevice() = default;
    VideoDevice(const VideoDevice&) = delete;
    VideoDevice& operator=(const VideoDevice&) = delete;
    ~VideoDevice() { release(); }
    bool active() const { return m_device; }
    void release() { av_buffer_unref(&m_device); }
    bool attach(AVCodecContext&, AVHWDeviceType);

private:
    AVBufferRef* m_device { nullptr };
    bool m_noD3D { false };
    bool m_noCUDA { false };
};

// A CPU picture, either a reference to software planes or a transfer
// from GPU memory. Never keep a reference to a hardware surface.
class VideoPicture {
public:
    VideoPicture() = default;
    VideoPicture(const VideoPicture&) = delete;
    VideoPicture& operator=(const VideoPicture&) = delete;
    ~VideoPicture();
    bool read(const AVFrame&);
    bool copyBGRA(std::span<uint8_t>);
    bool downsample(std::span<uint8_t>, int width, int height, std::vector<uint8_t>&);

private:
    bool rows(uint8_t*, int first, int count) const;
    AVFrame* m_pixels { nullptr };
    SwsContext* m_scale { nullptr };
    bool m_readback { false };
    int m_matrix { 0 };
    bool m_full { false };
};

// One decoder per track, confined to its worker thread. A packet can yield
// zero or many frames, and draining is required for reordered pictures.
class Decoder {
public:
    Decoder() = default;
    ~Decoder();
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    int open(const AVCodecParameters&, AVRational timeBase, VideoDevice* = nullptr);
    int send(const AVPacket* packet) { return avcodec_send_packet(m_codec, packet); }
    int receive();
    // After draining (a null packet), before decoding more.
    void flushBuffers() { avcodec_flush_buffers(m_codec); }
    AVFrame& frame() { return *m_frame; }
    const char* backend() const;
    const char* codecName() const { return m_codec->codec->name; }
    static constexpr int64_t maxPixels = 8192LL * 4320;

private:
    AVCodecContext* m_codec { nullptr };
    AVFrame* m_frame { nullptr };
};

// Convert arbitrary PCM to interleaved float samples at the mixer's rate.
class AudioConverter {
public:
    AudioConverter() = default;
    ~AudioConverter();
    AudioConverter(const AudioConverter&) = delete;
    AudioConverter& operator=(const AudioConverter&) = delete;
    bool convert(const AVFrame*, int rate, int channels, std::vector<float>&);

private:
    SwrContext* m_resampler { nullptr };
    AVChannelLayout m_input { };
    int m_rate { 0 };
    int m_format { AV_SAMPLE_FMT_NONE };
};

// FFmpeg has no URL protocols in this build. These callbacks can only read
// the buffer passed by WebKit. The caller retains the bytes until close.
class MemoryInput {
public:
    MemoryInput() = default;
    ~MemoryInput();
    MemoryInput(const MemoryInput&) = delete;
    MemoryInput& operator=(const MemoryInput&) = delete;
    AVFormatContext* open(std::span<const uint8_t>);

private:
    static int read(void*, uint8_t*, int);
    static int64_t seek(void*, int64_t, int);
    size_t m_position { 0 };
    std::span<const uint8_t> m_data;
    AVIOContext* m_io { nullptr };
    AVFormatContext* m_input { nullptr };
};

} // namespace SummitMedia
