/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstdint>
#include <memory>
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

// Device creation can take hundreds of milliseconds, and the first CUDA
// context after Windows starts several seconds (#600). Retain one reference
// on the playback worker while a seek or an adaptive stream replaces its
// decoder. Release it when the track stays idle so the GPU can power down.
// Playback up to 1080p does not wait for a slow device: it creates it on a
// thread of its own, decodes in software meanwhile and moves to the device
// at a key frame. Larger pictures wait for it.
class VideoDevice {
public:
    VideoDevice() = default;
    VideoDevice(const VideoDevice&) = delete;
    VideoDevice& operator=(const VideoDevice&) = delete;
    ~VideoDevice() { release(); }
    bool active() const { return m_device; }
    void release();
    bool attach(AVCodecContext&, AVHWDeviceType);
    // Starts creating the first available device of these types, unless
    // one is attached already. True when attach() can go ahead without
    // creating one: a device is there or each type is known to fail.
    bool prepare(std::span<const AVHWDeviceType>, int waitMilliseconds);
    // Whether the attached D3D11 device decodes this AV1 stream. Its
    // configuration (av1C) has the profile and bit depth.
    bool decodesAV1(const AVCodecParameters&) const;
    // Whether this computer's adapter decodes 4:2:0 video like this. Not for
    // the main thread: the first answer creates a device.
    static bool adapterDecodes(AVCodecID, bool tenBit, int width, int height);
    // A creation started by prepare() has finished.
    bool settled();

private:
    struct Creation;
    void adopt();
    AVBufferRef* m_device { nullptr };
    bool m_noD3D { false };
    bool m_noCUDA { false };
    std::shared_ptr<Creation> m_creation;
};

// A CPU picture, either a reference to software planes or a transfer
// from GPU memory. Never keep a reference to a hardware surface.
class VideoPicture {
public:
    VideoPicture();
    VideoPicture(const VideoPicture&) = delete;
    VideoPicture& operator=(const VideoPicture&) = delete;
    ~VideoPicture();
    struct Timing {
        double submit { 0 }, wait { 0 }, convert { 0 }; // milliseconds
        unsigned frames { 0 };
    };
    bool read(const AVFrame&);
    // One-shot full image. Use read() for retained planes and downsampling.
    bool readBGRA(const AVFrame&, std::span<uint8_t>, Timing* = nullptr);
    bool copyBGRA(std::span<uint8_t>);
    bool downsample(std::span<uint8_t>, int width, int height, std::vector<uint8_t>&);

private:
    bool rows(uint8_t*, int first, int count) const;
    struct Readback;
    std::unique_ptr<Readback> m_staging;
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

    // With Hardware::Later, a device that is still being created is not
    // waited for: the decoder opens in software and awaitingHardware() says
    // so. Reopen it at a key frame once the device settled().
    enum class Hardware { Wait, Later };
    int open(const AVCodecParameters&, AVRational timeBase, VideoDevice* = nullptr, Hardware = Hardware::Wait);
    int send(const AVPacket* packet) { return avcodec_send_packet(m_codec, packet); }
    int receive();
    // After draining (a null packet), before decoding more.
    void flushBuffers() { avcodec_flush_buffers(m_codec); }
    AVFrame& frame() { return *m_frame; }
    const char* backend() const;
    AVCodecID codecID() const { return m_codec->codec_id; }
    const char* codecName() const { return m_codec->codec->name; }
    bool usesHardware() const { return m_codec && m_codec->hw_device_ctx; }
    bool awaitingHardware() const { return m_awaitingHardware; }
    void stopAwaitingHardware() { m_awaitingHardware = false; }
    static constexpr int64_t maxPixels = 8192LL * 4320;

private:
    AVCodecContext* m_codec { nullptr };
    AVFrame* m_frame { nullptr };
    bool m_awaitingHardware { false };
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
