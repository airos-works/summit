/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitDecoder.h"
#include "SummitScale.h"
#include <libyuv/convert_argb.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#include <thread>
#include <tuple>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

extern "C" {
#include <libavutil/hwcontext_d3d11va.h>
}

namespace SummitMedia {

// SUMMIT_THREAD_QOS=0: playback's threads at normal priority, as the engine's
// (WTF's ThreadingWin.cpp) then are too.
static bool raisePlaybackThreads()
{
    static const bool raise = [] {
        auto* setting = std::getenv("SUMMIT_THREAD_QOS");
        return !setting || std::strcmp(setting, "0");
    }();
    return raise;
}

// FFmpeg's frame threads take their pictures' buffers here. Each is raised,
// once, to the priority of the playback worker waiting for its pictures, so
// that busy programs of normal priority do not make the decoder fall behind
// (#600). Hardware frames come from the same default allocator.
static int bufferForRaisedThread(AVCodecContext* context, AVFrame* frame, int flags)
{
    static thread_local bool raised;
    if (!raised) {
        raised = true;
        if (GetThreadPriority(GetCurrentThread()) < THREAD_PRIORITY_ABOVE_NORMAL)
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    }
    return avcodec_default_get_buffer2(context, frame, flags);
}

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

// A device type that failed once fails for the whole process: trying D3D11
// on an adapter without video decoding costs 0.2 to 0.8 s each time.
static std::atomic<bool> processNoD3D, processNoCUDA;

struct VideoDevice::Creation {
    std::mutex lock;
    std::condition_variable done;
    bool finished { false };
    AVBufferRef* device { nullptr };
    bool noD3D { false };
    bool noCUDA { false };
    ~Creation() { av_buffer_unref(&device); }
};

void VideoDevice::release()
{
    // The converted pictures (VideoSurface) keep the device too. Direct3D then
    // holds on to the closed decoder's surfaces, 40 to 70 MB of RAM for each
    // video on an integrated GPU, until something is drawn again.
    if (m_device && reinterpret_cast<AVHWDeviceContext*>(m_device->data)->type == AV_HWDEVICE_TYPE_D3D11VA) {
        auto* d3d = static_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(m_device->data)->hwctx);
        d3d->lock(d3d->lock_ctx);
        d3d->device_context->Flush();
        Microsoft::WRL::ComPtr<IDXGIDevice3> dxgi;
        if (SUCCEEDED(d3d->device->QueryInterface(IID_PPV_ARGS(&dxgi))))
            dxgi->Trim();
        d3d->unlock(d3d->lock_ctx);
    }
    av_buffer_unref(&m_device);
}

void VideoDevice::adopt()
{
    if (!m_creation)
        return;
    {
        std::lock_guard lock(m_creation->lock);
        if (!m_creation->finished)
            return;
        m_noD3D |= m_creation->noD3D;
        m_noCUDA |= m_creation->noCUDA;
        if (!m_device && m_creation->device)
            m_device = av_buffer_ref(m_creation->device);
    }
    m_creation = nullptr;
}

bool VideoDevice::settled()
{
    adopt();
    return !m_creation;
}

bool VideoDevice::prepare(std::span<const AVHWDeviceType> types, int waitMilliseconds)
{
    adopt();
    if (m_device)
        return true;
    std::vector<AVHWDeviceType> wanted;
    for (auto type : types) {
        bool cuda = type == AV_HWDEVICE_TYPE_CUDA;
        if (!(cuda ? m_noCUDA || processNoCUDA : m_noD3D || processNoD3D))
            wanted.push_back(type);
    }
    if (wanted.empty())
        return true;
    if (!m_creation) {
        auto creation = std::make_shared<Creation>();
        m_creation = creation;
        std::thread([creation, wanted = std::move(wanted)] {
            AVBufferRef* device = nullptr;
            bool noD3D = false, noCUDA = false;
            for (auto type : wanted) {
                if (av_hwdevice_ctx_create(&device, type, nullptr, nullptr, 0) >= 0)
                    break;
                device = nullptr;
                (type == AV_HWDEVICE_TYPE_CUDA ? noCUDA : noD3D) = true;
            }
            if (noD3D)
                processNoD3D = true;
            if (noCUDA)
                processNoCUDA = true;
            {
                std::lock_guard lock(creation->lock);
                creation->device = device;
                creation->noD3D = noD3D;
                creation->noCUDA = noCUDA;
                creation->finished = true;
            }
            creation->done.notify_all();
        }).detach();
    }
    {
        auto creation = m_creation;
        std::unique_lock lock(creation->lock);
        if (waitMilliseconds < 0)
            creation->done.wait(lock, [&] { return creation->finished; });
        else
            creation->done.wait_for(lock, std::chrono::milliseconds(waitMilliseconds), [&] { return creation->finished; });
    }
    return settled();
}

bool VideoDevice::attach(AVCodecContext& context, AVHWDeviceType type)
{
    adopt();
    for (int i = 0; auto* config = avcodec_get_hw_config(context.codec, i); ++i) {
        if (config->device_type != type || !(config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))
            continue;
        bool cuda = type == AV_HWDEVICE_TYPE_CUDA;
        auto& unavailable = cuda ? m_noCUDA : m_noD3D;
        if (unavailable || (cuda ? processNoCUDA : processNoD3D))
            return false;
        if (!m_device || reinterpret_cast<AVHWDeviceContext*>(m_device->data)->type != type) {
            AVBufferRef* device = nullptr;
            if (av_hwdevice_ctx_create(&device, type, nullptr, nullptr, 0) < 0) {
                unavailable = true;
                (cuda ? processNoCUDA : processNoD3D) = true;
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
        // The renderer can keep the last presented frame for canvas reads.
        if (type == AV_HWDEVICE_TYPE_D3D11VA)
            context.extra_hw_frames = 1;
        return true;
    }
    return false;
}

static bool decodes(ID3D11VideoDevice* device, AVCodecID codec, bool tenBit, int width, int height)
{
    // D3D11_DECODER_PROFILE_* for 4:2:0. They are defined in dxguid.lib only,
    // and older SDKs don't name the AV1 one.
    static constexpr GUID h264 { 0x1b81be68, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 } };
    static constexpr GUID hevc { 0x5b11d51b, 0x2f4c, 0x4452, { 0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0 } };
    static constexpr GUID hevc10 { 0x107af0e0, 0xef1a, 0x4d19, { 0xab, 0xa8, 0x67, 0xa1, 0x63, 0x07, 0x3d, 0x13 } };
    static constexpr GUID vp9 { 0x463707f8, 0xa1d0, 0x4585, { 0x87, 0x6d, 0x83, 0xaa, 0x6d, 0x60, 0xb8, 0x9e } };
    static constexpr GUID vp9ten { 0xa4c749ef, 0x6ecf, 0x48aa, { 0x84, 0x48, 0x50, 0xa7, 0xa1, 0x16, 0x5f, 0xf7 } };
    static constexpr GUID av1 { 0xb8be4ccb, 0xcf53, 0x46ba, { 0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a } };
    const GUID* profile = nullptr;
    switch (codec) {
    case AV_CODEC_ID_H264: profile = tenBit ? nullptr : &h264; break;
    case AV_CODEC_ID_HEVC: profile = tenBit ? &hevc10 : &hevc; break;
    case AV_CODEC_ID_VP9: profile = tenBit ? &vp9ten : &vp9; break;
    case AV_CODEC_ID_AV1: profile = &av1; break;
    default: break;
    }
    if (!device || !profile)
        return false;
    auto format = tenBit ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    BOOL supported = FALSE;
    if (FAILED(device->CheckVideoDecoderFormat(profile, format, &supported)) || !supported)
        return false;
    // An adaptive stream may have no dimensions until decoding.
    D3D11_VIDEO_DECODER_DESC desc { *profile, static_cast<UINT>(width > 0 ? width : 1920), static_cast<UINT>(height > 0 ? height : 1080), format };
    UINT count = 0;
    return SUCCEEDED(device->GetVideoDecoderConfigCount(&desc, &count)) && count;
}

bool VideoDevice::decodesAV1(const AVCodecParameters& parameters) const
{
    if (!m_device)
        return false;
    auto* context = reinterpret_cast<AVHWDeviceContext*>(m_device->data);
    // av1C: marker and version, profile and level, then the bit depth flags.
    if (context->type != AV_HWDEVICE_TYPE_D3D11VA || parameters.extradata_size < 4 || parameters.extradata[0] != 0x81
        || parameters.extradata[1] >> 5)
        return false;
    return decodes(static_cast<AVD3D11VADeviceContext*>(context->hwctx)->video_device, AV_CODEC_ID_AV1,
        parameters.extradata[2] & 0x40, parameters.width, parameters.height);
}

bool VideoDevice::adapterDecodes(AVCodecID codec, bool tenBit, int width, int height)
{
    auto* setting = std::getenv("SUMMIT_VIDEO_DECODER");
    if (setting && !std::strcmp(setting, "software"))
        return false;
    // One device for the few questions a page asks. A type that failed is
    // not tried again, and creating one here makes playback's faster.
    static constexpr AVHWDeviceType types[] { AV_HWDEVICE_TYPE_D3D11VA };
    static std::mutex lock;
    static std::vector<std::tuple<AVCodecID, bool, int, int, bool>> answers;
    std::lock_guard guard(lock);
    for (auto& [oldCodec, oldTenBit, oldWidth, oldHeight, answer] : answers) {
        if (oldCodec == codec && oldTenBit == tenBit && oldWidth == width && oldHeight == height)
            return answer;
    }
    VideoDevice device;
    bool answer = device.prepare(types, -1) && device.m_device
        && decodes(static_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(device.m_device->data)->hwctx)->video_device, codec, tenBit, width, height);
    if (answers.size() < 256)
        answers.emplace_back(codec, tenBit, width, height, answer);
    return answer;
}

int Decoder::open(const AVCodecParameters& parameters, AVRational timeBase, VideoDevice* hardware, Hardware when)
{
    if (m_codec || parameters.width < 0 || parameters.height < 0
        || int64_t(parameters.width) * parameters.height > maxPixels || parameters.ch_layout.nb_channels > 32)
        return AVERROR(EINVAL);
    auto* setting = std::getenv("SUMMIT_VIDEO_DECODER");
    std::string_view mode = setting ? setting : "auto";
    auto* codec = avcodec_find_decoder(parameters.codec_id);
    if (parameters.codec_id == AV_CODEC_ID_AV1) {
        // The native AV1 decoder in this FFmpeg build requires hardware.
        // dav1d also works on the many Windows GPUs without an AV1 video
        // unit, and until a device exists.
        codec = avcodec_find_decoder_by_name("libdav1d");
        static constexpr AVHWDeviceType types[] { AV_HWDEVICE_TYPE_D3D11VA };
        if (hardware && (mode == "auto" || mode == "d3d11va")) {
            if (!hardware->prepare(types, when == Hardware::Later ? 150 : -1))
                m_awaitingHardware = true;
            else if (hardware->decodesAV1(parameters)) {
                if (auto* native = avcodec_find_decoder_by_name("av1"))
                    codec = native;
            }
        }
    }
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
        auto pixels = int64_t(parameters.width) * parameters.height;
        // A single worker can play small H.264 previews without a pool
        // of frame buffers. Opening a GPU just for these pictures costs
        // more than decoding many of them. An adaptive stream may have
        // an active device already, or no dimensions until decoding.
        bool smallAVC = parameters.codec_id == AV_CODEC_ID_H264 && pixels && pixels <= 640 * 360;
        if (smallAVC)
            workers = 1;
        // Two frame threads on a four-core CPU can fall behind at 4K.
        // Allow up to four on smaller machines for HD H.264 and HEVC.
        // Keep the smaller pool for low resolutions to save frame buffers.
        // Attaching a hardware device below sets its own surface budget.
        if ((parameters.codec_id == AV_CODEC_ID_H264 || parameters.codec_id == AV_CODEC_ID_HEVC)
            && pixels >= 1920 * 1080)
            workers = std::max(workers, std::min(processors, 4u));
        // SUMMIT_VIDEO_THREADS: frame threads for software decoding (#600 measurements).
        if (auto* threads = std::getenv("SUMMIT_VIDEO_THREADS"); threads && std::atoi(threads) > 0)
            workers = static_cast<unsigned>(std::min(std::atoi(threads), 16));
        m_codec->thread_count = workers;
        if (workers > 1 && raisePlaybackThreads())
            m_codec->get_buffer2 = bufferForRaisedThread;
        if (hardware && !m_awaitingHardware && mode != "software"
            && (!smallAVC || hardware->active() || mode == "d3d11va" || mode == "nvdec")) {
            // The device types this decoder can use, in the order tried.
            auto supports = [&](AVHWDeviceType type) {
                for (int i = 0; auto* config = avcodec_get_hw_config(codec, i); ++i) {
                    if (config->device_type == type && (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))
                        return true;
                }
                return false;
            };
            AVHWDeviceType types[2];
            size_t count = 0;
            if (mode != "nvdec" && supports(AV_HWDEVICE_TYPE_D3D11VA))
                types[count++] = AV_HWDEVICE_TYPE_D3D11VA;
            if (mode != "d3d11va" && supports(AV_HWDEVICE_TYPE_CUDA))
                types[count++] = AV_HWDEVICE_TYPE_CUDA;
            // A device made earlier in this process takes tens of
            // milliseconds; wait that long rather than start in software.
            if (!hardware->prepare(std::span(types, count), when == Hardware::Later ? 150 : -1))
                m_awaitingHardware = true;
            else if (mode == "nvdec")
                hardware->attach(*m_codec, AV_HWDEVICE_TYPE_CUDA);
            else if (!hardware->attach(*m_codec, AV_HWDEVICE_TYPE_D3D11VA) && mode != "d3d11va")
                hardware->attach(*m_codec, AV_HWDEVICE_TYPE_CUDA);
        }
    }
    return avcodec_open2(m_codec, codec, nullptr);
}

Decoder::~Decoder()
{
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

static int colorMatrix(const AVFrame& input)
{
    return input.colorspace == AVCOL_SPC_BT709 ? SWS_CS_ITU709
        : input.colorspace == AVCOL_SPC_BT2020_NCL ? SWS_CS_BT2020
        : input.colorspace == AVCOL_SPC_UNSPECIFIED && input.height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
}

static const auto& yuvConstants(int matrix, bool full)
{
    return matrix == SWS_CS_ITU709 ? (full ? libyuv::kYuvF709Constants : libyuv::kYuvH709Constants)
        : matrix == SWS_CS_BT2020 ? (full ? libyuv::kYuvV2020Constants : libyuv::kYuv2020Constants)
        : (full ? libyuv::kYuvJPEGConstants : libyuv::kYuvI601Constants);
}

// Full-resolution paint and repeated canvas reads consume BGRA immediately.
// Convert straight from a read-only staging texture instead of copying both
// NV12 planes to a second allocation first. Never retain a decoder surface.
struct VideoPicture::Readback {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;

    bool copy(const AVFrame& input, std::span<uint8_t> output, Timing* timing)
    {
        using Clock = std::chrono::steady_clock;
        auto start = timing ? Clock::now() : Clock::time_point { };
        auto* frames = reinterpret_cast<AVHWFramesContext*>(input.hw_frames_ctx->data);
        auto* device = static_cast<AVD3D11VADeviceContext*>(frames->device_ctx->hwctx);
        auto* source = reinterpret_cast<ID3D11Texture2D*>(input.data[0]);
        D3D11_TEXTURE2D_DESC desc;
        source->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_NV12 || frames->sw_format != AV_PIX_FMT_NV12
            || desc.Width < static_cast<UINT>(input.width) || desc.Height < static_cast<UINT>(input.height))
            return false;
        if (staging) {
            D3D11_TEXTURE2D_DESC previous;
            staging->GetDesc(&previous);
            Microsoft::WRL::ComPtr<ID3D11Device> owner;
            staging->GetDevice(&owner);
            if (owner.Get() != device->device || previous.Width != desc.Width || previous.Height != desc.Height)
                staging.Reset();
        }
        if (!staging) {
            desc.ArraySize = 1;
            desc.BindFlags = desc.MiscFlags = 0;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(device->device->CreateTexture2D(&desc, nullptr, &staging)))
                return false;
        }
        auto* context = device->device_context;
        device->lock(device->lock_ctx);
        context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, source, static_cast<UINT>(reinterpret_cast<uintptr_t>(input.data[1])), nullptr);
        auto submitted = timing ? Clock::now() : Clock::time_point { };
        D3D11_MAPPED_SUBRESOURCE map;
        if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) {
            device->unlock(device->lock_ctx);
            return false;
        }
        device->unlock(device->lock_ctx);
        auto mapped = timing ? Clock::now() : Clock::time_point { };
        // The chroma plane follows the padded texture, not the visible crop.
        auto* data = static_cast<const uint8_t*>(map.pData);
        const auto& constants = yuvConstants(colorMatrix(input), input.color_range == AVCOL_RANGE_JPEG);
        int result = libyuv::NV12ToARGBMatrix(data, map.RowPitch, data + static_cast<size_t>(map.RowPitch) * desc.Height, map.RowPitch,
            output.data(), input.width * 4, &constants, input.width, input.height);
        auto converted = timing ? Clock::now() : Clock::time_point { };
        device->lock(device->lock_ctx);
        context->Unmap(staging.Get(), 0);
        device->unlock(device->lock_ctx);
        if (timing) {
            timing->submit += std::chrono::duration<double, std::milli>(submitted - start).count();
            timing->wait += std::chrono::duration<double, std::milli>(mapped - submitted).count();
            timing->convert += std::chrono::duration<double, std::milli>(converted - mapped).count();
            ++timing->frames;
        }
        return !result;
    }
};

VideoPicture::VideoPicture() = default;

VideoPicture::~VideoPicture()
{
    sws_freeContext(m_scale);
    av_frame_free(&m_pixels);
}

bool VideoPicture::readBGRA(const AVFrame& input, std::span<uint8_t> output, Timing* timing)
{
    if (input.width <= 0 || input.height <= 0 || input.width > 16384 || input.height > 16384
        || int64_t(input.width) * input.height > Decoder::maxPixels
        || output.size() < static_cast<size_t>(input.width) * input.height * 4)
        return false;
    if (input.format == AV_PIX_FMT_D3D11 && input.hw_frames_ctx && input.data[0]) {
        if (!m_staging)
            m_staging = std::make_unique<Readback>();
        if (m_staging->copy(input, output, timing)) {
            av_frame_free(&m_pixels);
            m_readback = false;
            return true;
        }
    }
    return read(input) && copyBGRA(output);
}

bool VideoPicture::read(const AVFrame& input)
{
    m_staging.reset();
    if (input.width <= 0 || input.height <= 0 || input.width > 16384 || input.height > 16384
        || int64_t(input.width) * input.height > Decoder::maxPixels)
        return false;
    if (!m_pixels)
        m_pixels = av_frame_alloc();
    if (!m_pixels)
        return false;
    if (input.hw_frames_ctx) {
        if (!m_readback || m_pixels->width != input.width || m_pixels->height != input.height
            || m_pixels->format != reinterpret_cast<AVHWFramesContext*>(input.hw_frames_ctx->data)->sw_format)
            av_frame_unref(m_pixels);
        m_readback = av_hwframe_transfer_data(m_pixels, &input, 0) >= 0;
        if (!m_readback)
            return false;
    } else {
        m_readback = false;
        av_frame_unref(m_pixels);
        if (av_frame_ref(m_pixels, &input) < 0)
            return false;
    }
    m_matrix = colorMatrix(input);
    m_full = input.color_range == AVCOL_RANGE_JPEG || m_pixels->format == AV_PIX_FMT_YUVJ420P;
    return true;
}

static bool is420(int format)
{
    return format == AV_PIX_FMT_NV12 || format == AV_PIX_FMT_P010LE
        || format == AV_PIX_FMT_YUV420P || format == AV_PIX_FMT_YUVJ420P || format == AV_PIX_FMT_YUV420P10LE;
}

bool VideoPicture::rows(uint8_t* output, int first, int count) const
{
    auto* frame = m_pixels;
    auto plane = [&](int i) {
        return frame->data[i] + static_cast<ptrdiff_t>(i ? first / 2 : first) * frame->linesize[i];
    };
    // Convert the common layouts directly into Skia's output allocation.
    // ARGB is packed as BGRA bytes on little-endian Windows. libyuv selects
    // SIMD kernels for the CPU at runtime and is already used by libavif.
    const auto& constants = yuvConstants(m_matrix, m_full);
    // P010 stores the significant bits high, planar 10-bit stores them
    // low. These libyuv paths take strides in samples for 16-bit inputs.
    if (frame->format == AV_PIX_FMT_P010LE)
        return !libyuv::P010ToARGBMatrix(reinterpret_cast<const uint16_t*>(plane(0)), frame->linesize[0] / 2,
            reinterpret_cast<const uint16_t*>(plane(1)), frame->linesize[1] / 2,
            output, frame->width * 4, &constants, frame->width, count);
    if (frame->format == AV_PIX_FMT_YUV420P10LE)
        return !libyuv::I010ToARGBMatrix(reinterpret_cast<const uint16_t*>(plane(0)), frame->linesize[0] / 2,
            reinterpret_cast<const uint16_t*>(plane(1)), frame->linesize[1] / 2,
            reinterpret_cast<const uint16_t*>(plane(2)), frame->linesize[2] / 2,
            output, frame->width * 4, &constants, frame->width, count);
    if (frame->format == AV_PIX_FMT_NV12)
        return !libyuv::NV12ToARGBMatrix(plane(0), frame->linesize[0], plane(1), frame->linesize[1],
            output, frame->width * 4, &constants, frame->width, count);
    return !libyuv::I420ToARGBMatrix(plane(0), frame->linesize[0], plane(1), frame->linesize[1],
        plane(2), frame->linesize[2], output, frame->width * 4, &constants, frame->width, count);
}

bool VideoPicture::downsample(std::span<uint8_t> output, int w, int h, std::vector<uint8_t>& scratch)
{
    if (!m_pixels || !is420(m_pixels->format))
        return false;
    int width = m_pixels->width;
    int height = m_pixels->height;
    int stride = width * 4;
    // For common 1/2 and 2/3 reductions, a block of twelve input rows
    // contains only whole groups of samples. Reuse overlapping rows and
    // keep the converted block hot for the scaler. At smaller sizes the
    // skipped rows can dominate, so only convert the requested pairs.
    bool blocks = h >= height / 2;
    scratch.resize(stride * (blocks ? 12 : 2));
    int first = 0, end = 0;
    return Scale::downsampleRows([&](int y, int count) -> const uint8_t* {
        if (y < first || y + count > end) {
            first = blocks ? (y & ~1) : y;
            end = blocks ? std::min(first + 12, height) : y + count;
            if ((first & 1) && count == 2) {
                // This pair straddles two chroma rows. Convert each row
                // separately to avoid converting an unused third line.
                if (!rows(scratch.data(), first, 1) || !rows(scratch.data() + stride, first + 1, 1))
                    return nullptr;
            } else if (!rows(scratch.data(), first, end - first))
                return nullptr;
        }
        return scratch.data() + (y - first) * stride;
    }, width, height, output, w, h);
}

bool VideoPicture::copyBGRA(std::span<uint8_t> output)
{
    auto* frame = m_pixels;
    if (!frame || output.size() < static_cast<size_t>(frame->width) * frame->height * 4)
        return false;
    if (is420(frame->format))
        return rows(output.data(), 0, frame->height);
    m_scale = sws_getCachedContext(m_scale, frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
        frame->width, frame->height, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (!m_scale)
        return false;
    auto* coefficients = sws_getCoefficients(m_matrix);
    sws_setColorspaceDetails(m_scale, coefficients, m_full,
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
