/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitDecoder.h"
#include <libyuv/convert_argb.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <thread>

namespace SummitMedia {

static AVPixelFormat chooseFormat(AVCodecContext* codec, const AVPixelFormat* formats)
{
    auto* device = reinterpret_cast<AVHWDeviceContext*>(codec->hw_device_ctx->data);
    auto preferred = device->type == AV_HWDEVICE_TYPE_CUDA ? AV_PIX_FMT_CUDA : AV_PIX_FMT_D3D11;
    auto software = AV_PIX_FMT_NONE;
    for (auto* p = formats; *p != AV_PIX_FMT_NONE; ++p) {
        if (*p == preferred)
            return preferred;
        auto* descriptor = av_pix_fmt_desc_get(*p);
        if (descriptor && !(descriptor->flags & AV_PIX_FMT_FLAG_HWACCEL) && software == AV_PIX_FMT_NONE)
            software = *p;
    }
    // FFmpeg calls us again without a failed hardware format, for example
    // for 10-bit H.264 on an 8-bit decoder.
    return software;
}

bool VideoDevice::attach(AVCodecContext& context, AVHWDeviceType type)
{
    for (int i = 0; auto* config = avcodec_get_hw_config(context.codec, i); ++i) {
        if (config->device_type != type || !(config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))
            continue;
        auto& unavailable = type == AV_HWDEVICE_TYPE_CUDA ? m_noCUDA : m_noD3D;
        if (unavailable)
            return false;
        if (!m_device || reinterpret_cast<AVHWDeviceContext*>(m_device->data)->type != type) {
            AVBufferRef* device = nullptr;
            if (av_hwdevice_ctx_create(&device, type, nullptr, nullptr, 0) < 0) {
                unavailable = true;
                return false;
            }
            av_buffer_unref(&m_device);
            m_device = device;
        }
        context.hw_device_ctx = av_buffer_ref(m_device);
        if (!context.hw_device_ctx)
            return false;
        context.get_format = chooseFormat;
        // Keep a few frames in flight on NVDEC. Submitting just one at a
        // time serializes decoding and readback for streams without B frames.
        // D3D11VA uses a bounded driver-managed surface pool.
        context.thread_count = type == AV_HWDEVICE_TYPE_CUDA ? 4 : 1;
        return true;
    }
    return false;
}

int Decoder::open(const AVCodecParameters& parameters, AVRational timeBase, VideoDevice* hardware)
{
    if (m_codec || parameters.width < 0 || parameters.height < 0
        || int64_t(parameters.width) * parameters.height > maxPixels || parameters.ch_layout.nb_channels > 32)
        return AVERROR(EINVAL);
    // The native AV1 decoder in this FFmpeg build requires hardware. dav1d
    // also works on the many Windows GPUs without an AV1 video unit.
    auto* codec = parameters.codec_id == AV_CODEC_ID_AV1
        ? avcodec_find_decoder_by_name("libdav1d") : avcodec_find_decoder(parameters.codec_id);
    if (!codec)
        return AVERROR_DECODER_NOT_FOUND;
    m_codec = avcodec_alloc_context3(codec);
    m_frame = av_frame_alloc();
    if (!m_codec || !m_frame)
        return AVERROR(ENOMEM);
    int result = avcodec_parameters_to_context(m_codec, &parameters);
    if (result < 0)
        return result;
    m_codec->pkt_timebase = timeBase;
    m_codec->max_pixels = maxPixels;
    m_codec->thread_count = 1;
    if (codec->type == AVMEDIA_TYPE_VIDEO) {
        unsigned processors = std::thread::hardware_concurrency();
        unsigned workers = std::clamp(processors / 2, 1u, parameters.height >= 1440 ? 8u : 4u);
        // Two frame threads on a four-core CPU can fall behind at 4K.
        // Allow up to four on smaller machines for HD H.264 and HEVC.
        // Keep the smaller pool for low resolutions to save frame buffers.
        // Attaching a hardware device below sets its own surface budget.
        if ((parameters.codec_id == AV_CODEC_ID_H264 || parameters.codec_id == AV_CODEC_ID_HEVC)
            && int64_t(parameters.width) * parameters.height >= 1920 * 1080)
            workers = std::max(workers, std::min(processors, 4u));
        m_codec->thread_count = workers;
        auto* setting = std::getenv("SUMMIT_VIDEO_DECODER");
        std::string_view mode = setting ? setting : "auto";
        if (hardware && mode != "software") {
            if (mode == "nvdec")
                hardware->attach(*m_codec, AV_HWDEVICE_TYPE_CUDA);
            else if (!hardware->attach(*m_codec, AV_HWDEVICE_TYPE_D3D11VA) && mode != "d3d11va")
                hardware->attach(*m_codec, AV_HWDEVICE_TYPE_CUDA);
        }
    }
    return avcodec_open2(m_codec, codec, nullptr);
}

Decoder::~Decoder()
{
    sws_freeContext(m_scale);
    av_frame_free(&m_transfer);
    av_frame_free(&m_frame);
    avcodec_free_context(&m_codec);
}

int Decoder::receive()
{
    int result = avcodec_receive_frame(m_codec, m_frame);
    if (!result && (m_frame->flags & AV_FRAME_FLAG_DISCARD)) {
        do {
            result = avcodec_receive_frame(m_codec, m_frame);
        } while (!result && (m_frame->flags & AV_FRAME_FLAG_DISCARD));
    }
    return result;
}

const char* Decoder::backend() const
{
    switch (m_frame->format) {
    case AV_PIX_FMT_D3D11: return "D3D11VA";
    case AV_PIX_FMT_CUDA: return "NVDEC";
    default: return "software";
    }
}

bool Decoder::copyBGRA(std::span<uint8_t> output)
{
    auto* frame = m_frame;
    if (frame->width <= 0 || frame->height <= 0 || frame->width > 16384 || frame->height > 16384
        || int64_t(frame->width) * frame->height > maxPixels
        || output.size() < static_cast<size_t>(frame->width) * frame->height * 4)
        return false;
    if (frame->hw_frames_ctx) {
        if (!m_transfer)
            m_transfer = av_frame_alloc();
        if (!m_transfer)
            return false;
        // Reuse the transfer buffer unless a resolution change needs a new one.
        if (m_transfer->width != frame->width || m_transfer->height != frame->height
            || m_transfer->format != reinterpret_cast<AVHWFramesContext*>(frame->hw_frames_ctx->data)->sw_format)
            av_frame_unref(m_transfer);
        if (av_hwframe_transfer_data(m_transfer, frame, 0) < 0)
            return false;
        frame = m_transfer;
    }
    int matrix = m_frame->colorspace == AVCOL_SPC_BT709 ? SWS_CS_ITU709
        : m_frame->colorspace == AVCOL_SPC_BT2020_NCL ? SWS_CS_BT2020
        : m_frame->colorspace == AVCOL_SPC_UNSPECIFIED && frame->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    // Convert the common layouts directly into Skia's output allocation.
    // ARGB is packed as BGRA bytes on little-endian Windows. libyuv selects
    // SIMD kernels for the CPU at runtime and is already used by libavif.
    bool full = m_frame->color_range == AVCOL_RANGE_JPEG || frame->format == AV_PIX_FMT_YUVJ420P;
    if (frame->format == AV_PIX_FMT_NV12 || frame->format == AV_PIX_FMT_YUV420P || frame->format == AV_PIX_FMT_YUVJ420P
        || frame->format == AV_PIX_FMT_P010LE || frame->format == AV_PIX_FMT_YUV420P10LE) {
        const auto& constants = matrix == SWS_CS_ITU709 ? (full ? libyuv::kYuvF709Constants : libyuv::kYuvH709Constants)
            : matrix == SWS_CS_BT2020 ? (full ? libyuv::kYuvV2020Constants : libyuv::kYuv2020Constants)
            : (full ? libyuv::kYuvJPEGConstants : libyuv::kYuvI601Constants);
        // P010 stores the significant bits high, planar 10-bit stores them
        // low. These libyuv paths take strides in samples for 16-bit inputs.
        if (frame->format == AV_PIX_FMT_P010LE)
            return !libyuv::P010ToARGBMatrix(reinterpret_cast<const uint16_t*>(frame->data[0]), frame->linesize[0] / 2,
                reinterpret_cast<const uint16_t*>(frame->data[1]), frame->linesize[1] / 2,
                output.data(), frame->width * 4, &constants, frame->width, frame->height);
        if (frame->format == AV_PIX_FMT_YUV420P10LE)
            return !libyuv::I010ToARGBMatrix(reinterpret_cast<const uint16_t*>(frame->data[0]), frame->linesize[0] / 2,
                reinterpret_cast<const uint16_t*>(frame->data[1]), frame->linesize[1] / 2,
                reinterpret_cast<const uint16_t*>(frame->data[2]), frame->linesize[2] / 2,
                output.data(), frame->width * 4, &constants, frame->width, frame->height);
        if (frame->format == AV_PIX_FMT_NV12)
            return !libyuv::NV12ToARGBMatrix(frame->data[0], frame->linesize[0], frame->data[1], frame->linesize[1],
                output.data(), frame->width * 4, &constants, frame->width, frame->height);
        return !libyuv::I420ToARGBMatrix(frame->data[0], frame->linesize[0], frame->data[1], frame->linesize[1],
            frame->data[2], frame->linesize[2], output.data(), frame->width * 4, &constants, frame->width, frame->height);
    }
    m_scale = sws_getCachedContext(m_scale, frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
        frame->width, frame->height, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_scale)
        return false;
    auto* coefficients = sws_getCoefficients(matrix);
    sws_setColorspaceDetails(m_scale, coefficients, full,
        coefficients, 1, 0, 1 << 16, 1 << 16);
    uint8_t* pixels[] = { output.data(), nullptr, nullptr, nullptr };
    int stride[] = { frame->width * 4, 0, 0, 0 };
    return sws_scale(m_scale, frame->data, frame->linesize, 0, frame->height, pixels, stride) == frame->height;
}

AudioConverter::~AudioConverter()
{
    swr_free(&m_resampler);
    av_channel_layout_uninit(&m_input);
}

bool AudioConverter::convert(const AVFrame* frame, int rate, int channels, std::vector<float>& output)
{
    output.clear();
    if (frame) {
        if (frame->sample_rate < 1000 || frame->sample_rate > 768000 || frame->ch_layout.nb_channels <= 0
            || frame->ch_layout.nb_channels > 32 || rate < 1000 || rate > 768000 || channels < 1 || channels > 32)
            return false;
        if (!m_resampler || frame->sample_rate != m_rate || frame->format != m_format
            || av_channel_layout_compare(&m_input, &frame->ch_layout)) {
            swr_free(&m_resampler);
            av_channel_layout_uninit(&m_input);
            if (av_channel_layout_copy(&m_input, &frame->ch_layout) < 0)
                return false;
            m_rate = frame->sample_rate;
            m_format = frame->format;
            AVChannelLayout target { };
            av_channel_layout_default(&target, channels);
            int result = swr_alloc_set_opts2(&m_resampler, &target, AV_SAMPLE_FMT_FLT, rate,
                &m_input, static_cast<AVSampleFormat>(m_format), m_rate, 0, nullptr);
            av_channel_layout_uninit(&target);
            if (result < 0 || swr_init(m_resampler) < 0)
                return false;
        }
    }
    if (!m_resampler)
        return true;
    int samples = frame ? frame->nb_samples : 0;
    int capacity = swr_get_out_samples(m_resampler, samples);
    if (capacity < 0 || channels < 1 || channels > 32 || capacity > 4 * 1024 * 1024 / channels)
        return false;
    if (!capacity)
        return true;
    output.resize(static_cast<size_t>(capacity) * channels);
    auto* data = reinterpret_cast<uint8_t*>(output.data());
    int written = swr_convert(m_resampler, &data, capacity, frame ? frame->extended_data : nullptr, samples);
    if (written < 0)
        return false;
    output.resize(static_cast<size_t>(written) * channels);
    return true;
}

MemoryInput::~MemoryInput()
{
    avformat_close_input(&m_input);
    if (m_io) {
        av_freep(&m_io->buffer);
        avio_context_free(&m_io);
    }
}

int MemoryInput::read(void* opaque, uint8_t* destination, int length)
{
    auto& input = *static_cast<MemoryInput*>(opaque);
    if (length <= 0 || input.m_position == input.m_data.size())
        return AVERROR_EOF;
    auto count = std::min<size_t>(length, input.m_data.size() - input.m_position);
    std::memcpy(destination, input.m_data.data() + input.m_position, count);
    input.m_position += count;
    return static_cast<int>(count);
}

int64_t MemoryInput::seek(void* opaque, int64_t offset, int whence)
{
    auto& input = *static_cast<MemoryInput*>(opaque);
    int64_t size = static_cast<int64_t>(input.m_data.size());
    int64_t base = 0;
    switch (whence & ~AVSEEK_FORCE) {
    case AVSEEK_SIZE: return size;
    case SEEK_SET: break;
    case SEEK_CUR: base = input.m_position; break;
    case SEEK_END: base = size; break;
    default: return AVERROR(EINVAL);
    }
    if (offset < -base || offset > size - base)
        return AVERROR(EINVAL);
    input.m_position = base + offset;
    return base + offset;
}

AVFormatContext* MemoryInput::open(std::span<const uint8_t> bytes)
{
    if (m_io || bytes.empty() || bytes.size() > INT64_MAX)
        return nullptr;
    m_data = bytes;
    constexpr int size = 32768;
    auto* buffer = static_cast<uint8_t*>(av_malloc(size));
    if (!buffer)
        return nullptr;
    m_io = avio_alloc_context(buffer, size, 0, this, read, nullptr, seek);
    if (!m_io) {
        av_free(buffer);
        return nullptr;
    }
    m_input = avformat_alloc_context();
    if (!m_input)
        return nullptr;
    m_input->pb = m_io;
    m_input->flags |= AVFMT_FLAG_CUSTOM_IO;
    m_input->max_streams = 32;
    if (avformat_open_input(&m_input, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(m_input, nullptr) < 0)
        return nullptr;
    return m_input;
}

} // namespace SummitMedia
