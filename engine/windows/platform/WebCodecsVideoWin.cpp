/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"
#include "WebCodecsVideoWin.h"

#if ENABLE(WEB_CODECS)

#include "SharedBuffer.h"
#include "SummitDecoder.h"
#include "VideoEncoderActiveConfiguration.h"
#include "VideoFrameHaiku.h"
#include <algorithm>
#include <mutex>
#include <thread>
#include <wtf/HashMap.h>
#include <wtf/HexNumber.h>
#include <wtf/MediaTime.h>
#include <wtf/NativePromise.h>
#include <wtf/StdLibExtras.h>
#include <wtf/WorkQueue.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringToIntegerConversion.h>

extern "C" {
#include <libavutil/imgutils.h>
}

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>

#include <aom/aom_encoder.h>
#include <aom/aomcx.h>

namespace WebCore {

// Pictures converted from RGB (canvas frames) to the encoder's NV12 are
// BT.601, as libyuv converts them (VideoFrameHaiku::convertedTo).
static PlatformVideoColorSpace rec601ColorSpace()
{
    return { PlatformVideoColorPrimaries::Smpte170m, PlatformVideoTransferCharacteristics::Smpte170m, PlatformVideoMatrixCoefficients::Smpte170m, false };
}

static bool isAVCCodec(const String& codec)
{
    // avc1.PPCCLL: profile, constraints and level, in hexadecimal.
    return (codec.startsWith("avc1."_s) || codec.startsWith("avc3."_s)) && codec.length() == 11
        && parseInteger<uint32_t>(StringView(codec).substring(5), 16);
}

static AVCodecID codecIdForDecoding(const String& codec)
{
    if (codec == "vp8"_s)
        return AV_CODEC_ID_VP8;
    if (codec.startsWith("vp09."_s))
        return AV_CODEC_ID_VP9;
    if (codec.startsWith("av01."_s))
        return AV_CODEC_ID_AV1;
    if (isAVCCodec(codec))
        return AV_CODEC_ID_H264;
    if (codec.startsWith("hev1."_s) || codec.startsWith("hvc1."_s))
        return AV_CODEC_ID_HEVC;
    return AV_CODEC_ID_NONE;
}

// Decoding.

namespace {

// A decoded picture's planes, kept by the frames made from it.
class AVFramePixels final : public VideoFrameHaikuPixels {
public:
    static Ref<AVFramePixels> create(AVFrame* frame) { return adoptRef(*new AVFramePixels(frame)); }
    ~AVFramePixels() { av_frame_free(&m_frame); }

private:
    explicit AVFramePixels(AVFrame* frame)
        : m_frame(frame)
    {
    }

    AVFrame* m_frame;
};

static PlatformVideoColorSpace colorSpaceOf(const AVFrame& frame)
{
    PlatformVideoColorSpace colorSpace;
    switch (frame.color_primaries) {
    case AVCOL_PRI_BT709: colorSpace.primaries = PlatformVideoColorPrimaries::Bt709; break;
    case AVCOL_PRI_BT470BG: colorSpace.primaries = PlatformVideoColorPrimaries::Bt470bg; break;
    case AVCOL_PRI_SMPTE170M: colorSpace.primaries = PlatformVideoColorPrimaries::Smpte170m; break;
    case AVCOL_PRI_BT2020: colorSpace.primaries = PlatformVideoColorPrimaries::Bt2020; break;
    default: break;
    }
    switch (frame.color_trc) {
    case AVCOL_TRC_BT709: colorSpace.transfer = PlatformVideoTransferCharacteristics::Bt709; break;
    case AVCOL_TRC_SMPTE170M: colorSpace.transfer = PlatformVideoTransferCharacteristics::Smpte170m; break;
    case AVCOL_TRC_IEC61966_2_1: colorSpace.transfer = PlatformVideoTransferCharacteristics::Iec6196621; break;
    case AVCOL_TRC_SMPTE2084: colorSpace.transfer = PlatformVideoTransferCharacteristics::SmpteSt2084; break;
    case AVCOL_TRC_ARIB_STD_B67: colorSpace.transfer = PlatformVideoTransferCharacteristics::AribStdB67Hlg; break;
    default: break;
    }
    switch (frame.colorspace) {
    case AVCOL_SPC_RGB: colorSpace.matrix = PlatformVideoMatrixCoefficients::Rgb; break;
    case AVCOL_SPC_BT709: colorSpace.matrix = PlatformVideoMatrixCoefficients::Bt709; break;
    case AVCOL_SPC_BT470BG: colorSpace.matrix = PlatformVideoMatrixCoefficients::Bt470bg; break;
    case AVCOL_SPC_SMPTE170M: colorSpace.matrix = PlatformVideoMatrixCoefficients::Smpte170m; break;
    case AVCOL_SPC_BT2020_NCL: colorSpace.matrix = PlatformVideoMatrixCoefficients::Bt2020NonconstantLuminance; break;
    default: break;
    }
    if (frame.color_range != AVCOL_RANGE_UNSPECIFIED || frame.format == AV_PIX_FMT_YUVJ420P)
        colorSpace.fullRange = frame.color_range == AVCOL_RANGE_JPEG || frame.format == AV_PIX_FMT_YUVJ420P;
    return colorSpace;
}

class InternalDecoderWin final : public ThreadSafeRefCounted<InternalDecoderWin> {
public:
    static RefPtr<InternalDecoderWin> create(const String& codecName, const VideoDecoder::Config& config, VideoDecoder::OutputCallback&& outputCallback)
    {
        auto codecId = codecIdForDecoding(codecName);
        if (codecId == AV_CODEC_ID_NONE || config.width > 16384 || config.height > 16384 || config.description.size() > 1 << 20)
            return nullptr;
        Ref decoder = adoptRef(*new InternalDecoderWin(config, WTF::move(outputCallback)));
        auto* parameters = avcodec_parameters_alloc();
        if (!parameters)
            return nullptr;
        parameters->codec_type = AVMEDIA_TYPE_VIDEO;
        parameters->codec_id = codecId;
        parameters->width = config.width;
        parameters->height = config.height;
        // avcC, hvcC or av1C: FFmpeg's decoders read the records and then
        // length-prefixed units; without one, units are Annex B.
        if (!config.description.isEmpty()) {
            parameters->extradata = static_cast<uint8_t*>(av_mallocz(config.description.size() + AV_INPUT_BUFFER_PADDING_SIZE));
            if (!parameters->extradata) {
                avcodec_parameters_free(&parameters);
                return nullptr;
            }
            memcpySpan(unsafeMakeSpan(parameters->extradata, config.description.size()), config.description.span());
            parameters->extradata_size = config.description.size();
        }
        // Hardware unless the page prefers software, for pictures of HD
        // size and up: opening a device costs more than decoding small ones.
        bool hardware = config.decoding == VideoDecoder::HardwareAcceleration::Yes && config.width * config.height >= 1280 * 720;
        int result = decoder->m_decoder.open(*parameters, { 1, 1000000 }, hardware ? &decoder->m_device : nullptr);
        avcodec_parameters_free(&parameters);
        if (result < 0)
            return nullptr;
        return decoder;
    }

    ~InternalDecoderWin()
    {
        sws_freeContext(m_scale);
    }

    // Decodes the chunk on the decoder's queue; the error if it failed.
    std::optional<String> decode(VideoEncodedData&& chunk)
    {
        assertIsCurrent(m_queue.get());
        if (m_isClosed)
            return "The decoder is closed"_s;
        if (m_drained) {
            m_decoder.flushBuffers();
            m_drained = false;
        }
        auto data = chunk.data->span();
        auto* packet = av_packet_alloc();
        if (!packet || av_new_packet(packet, data.size()) < 0) {
            av_packet_free(&packet);
            return "Out of memory"_s;
        }
        memcpySpan(unsafeMakeSpan(packet->data, data.size()), data);
        packet->pts = chunk.timestamp;
        packet->dts = AV_NOPTS_VALUE;
        packet->duration = chunk.duration.value_or(0);
        if (chunk.isKeyFrame)
            packet->flags |= AV_PKT_FLAG_KEY;
        m_durations.set(chunk.timestamp, chunk.duration);
        if (m_durations.size() > 256)
            m_durations.clear();
        int result = m_decoder.send(packet);
        while (result == AVERROR(EAGAIN)) {
            if (auto error = receiveAll())
                return error;
            result = m_decoder.send(packet);
        }
        av_packet_free(&packet);
        if (result < 0)
            return makeString("Decoding failed with error "_s, result);
        return receiveAll();
    }

    // Pictures the decoder holds back (reordering, frame threads) come out now.
    std::optional<String> drain()
    {
        assertIsCurrent(m_queue.get());
        if (m_isClosed || m_drained)
            return std::nullopt;
        m_drained = true;
        int result = m_decoder.send(nullptr);
        if (result < 0 && result != AVERROR_EOF)
            return makeString("Decoding failed with error "_s, result);
        return receiveAll();
    }

    void close() { m_isClosed = true; }
    WorkQueue& queue() { return m_queue.get(); }

private:
    InternalDecoderWin(const VideoDecoder::Config& config, VideoDecoder::OutputCallback&& outputCallback)
        : m_outputCallback(WTF::move(outputCallback))
        , m_colorSpace(config.colorSpace)
        , m_rotation(config.rotation)
        , m_isMirrored(config.isMirrored)
        , m_queue(WorkQueue::create("WebCodecs video decoder"_s))
    {
    }

    std::optional<String> receiveAll()
    {
        for (;;) {
            int result = m_decoder.receive();
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
                return std::nullopt;
            if (result < 0)
                return makeString("Decoding failed with error "_s, result);
            if (!deliver(m_decoder.frame()))
                return "The decoded picture could not be read"_s;
        }
    }

    // The picture in memory as I420 or NV12 with 8 bits, as VideoFrameHaiku holds them.
    AVFrame* readable(const AVFrame& decoded)
    {
        AVFrame* frame = av_frame_alloc();
        if (!frame)
            return nullptr;
        if (decoded.hw_frames_ctx) {
            if (av_hwframe_transfer_data(frame, &decoded, 0) < 0 || av_frame_copy_props(frame, &decoded) < 0) {
                av_frame_free(&frame);
                return nullptr;
            }
        } else if (av_frame_ref(frame, &decoded) < 0) {
            av_frame_free(&frame);
            return nullptr;
        }
        if (frame->format == AV_PIX_FMT_YUV420P || frame->format == AV_PIX_FMT_YUVJ420P || frame->format == AV_PIX_FMT_NV12)
            return frame;
        // 10-bit, 4:2:2 and 4:4:4 pictures become 8-bit 4:2:0.
        m_scale = sws_getCachedContext(m_scale, frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
            frame->width, frame->height, AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr, nullptr, nullptr);
        AVFrame* converted = av_frame_alloc();
        if (!m_scale || !converted) {
            av_frame_free(&converted);
            av_frame_free(&frame);
            return nullptr;
        }
        converted->format = AV_PIX_FMT_YUV420P;
        converted->width = frame->width;
        converted->height = frame->height;
        if (av_frame_get_buffer(converted, 32) < 0 || av_frame_copy_props(converted, frame) < 0
            || sws_scale(m_scale, frame->data, frame->linesize, 0, frame->height, converted->data, converted->linesize) != frame->height) {
            av_frame_free(&converted);
            av_frame_free(&frame);
            return nullptr;
        }
        av_frame_free(&frame);
        return converted;
    }

    bool deliver(const AVFrame& decoded)
    {
        if (m_isClosed)
            return true;
        AVFrame* frame = readable(decoded);
        if (!frame)
            return false;
        if (frame->width <= 0 || frame->height <= 0 || frame->linesize[0] <= 0 || frame->linesize[1] <= 0) {
            av_frame_free(&frame);
            return false;
        }
        int64_t timestamp = frame->pts != AV_NOPTS_VALUE ? frame->pts : frame->best_effort_timestamp;
        if (timestamp == AV_NOPTS_VALUE)
            timestamp = m_lastTimestamp;
        m_lastTimestamp = timestamp;
        std::optional<uint64_t> duration = m_durations.take(timestamp);
        if (!duration && frame->duration > 0)
            duration = frame->duration;
        // The page's colour space first, then the stream's.
        PlatformVideoColorSpace colorSpace = m_colorSpace.value_or(colorSpaceOf(*frame));
        bool nv12 = frame->format == AV_PIX_FMT_NV12;
        std::array<VideoFrameHaiku::Plane, 3> planes { {
            { frame->data[0], static_cast<size_t>(frame->linesize[0]) },
            { frame->data[1], static_cast<size_t>(frame->linesize[1]) },
            { nv12 ? nullptr : frame->data[2], nv12 ? 0 : static_cast<size_t>(std::max(frame->linesize[2], 0)) },
        } };
        IntSize size(frame->width, frame->height);
        Ref videoFrame = VideoFrameHaiku::create(nv12 ? VideoFrameHaiku::Format::NV12 : VideoFrameHaiku::Format::I420, size, planes,
            AVFramePixels::create(frame), MediaTime(timestamp, 1000000), m_isMirrored, m_rotation, WTF::move(colorSpace));
        m_outputCallback(VideoDecoder::DecodedFrame { WTF::move(videoFrame), timestamp, duration });
        return true;
    }

    SummitMedia::VideoDevice m_device;
    SummitMedia::Decoder m_decoder;
    VideoDecoder::OutputCallback m_outputCallback;
    const std::optional<PlatformVideoColorSpace> m_colorSpace;
    const VideoFrame::Rotation m_rotation;
    const bool m_isMirrored;
    const Ref<WorkQueue> m_queue;
    SwsContext* m_scale { nullptr };
    HashMap<int64_t, std::optional<uint64_t>, WTF::IntHash<int64_t>, WTF::SignedWithZeroKeyHashTraits<int64_t>> m_durations;
    int64_t m_lastTimestamp { 0 };
    bool m_drained { false };
    std::atomic<bool> m_isClosed { false };
};

class VideoDecoderWin final : public VideoDecoder {
public:
    static Ref<VideoDecoderWin> create(Ref<InternalDecoderWin>&& decoder) { return adoptRef(*new VideoDecoderWin(WTF::move(decoder))); }
    ~VideoDecoderWin() { m_decoder->close(); }

private:
    explicit VideoDecoderWin(Ref<InternalDecoderWin>&& decoder)
        : m_decoder(WTF::move(decoder))
    {
    }

    Ref<DecodePromise> decode(VideoEncodedData&& chunk) final
    {
        return invokeAsync(m_decoder->queue(), [chunk = WTF::move(chunk).isolatedCopy(), decoder = m_decoder] mutable {
            if (auto error = decoder->decode(WTF::move(chunk)))
                return DecodePromise::createAndReject(WTF::move(*error));
            return DecodePromise::createAndResolve();
        });
    }

    Ref<GenericPromise> flush() final
    {
        return invokeAsync(m_decoder->queue(), [decoder = m_decoder] {
            decoder->drain();
            return GenericPromise::createAndResolve();
        });
    }

    void reset() final { m_decoder->close(); }
    void close() final { m_decoder->close(); }

    const Ref<InternalDecoderWin> m_decoder;
};

} // namespace

void createWebCodecsVideoDecoderWin(const String& codecName, const VideoDecoder::Config& config, VideoDecoder::CreateCallback&& callback, VideoDecoder::OutputCallback&& outputCallback)
{
    RefPtr decoder = InternalDecoderWin::create(codecName, config, WTF::move(outputCallback));
    if (!decoder) {
        callback(makeUnexpected("Not supported"_s));
        return;
    }
    callback(Ref<VideoDecoder> { VideoDecoderWin::create(decoder.releaseNonNull()) });
}

// Encoding: H.264 through Windows' own encoder (Media Foundation), software,
// in every Windows 10 and 11 edition with the Media Feature Pack; AV1 through
// libaom, which Summit already carries for AVIF.

namespace {

template<typename T> class ComRef {
public:
    ComRef() = default;
    ComRef(const ComRef&) = delete;
    ComRef& operator=(const ComRef&) = delete;
    ~ComRef() { reset(); }
    T* get() const { return m_pointer; }
    T* operator->() const { return m_pointer; }
    explicit operator bool() const { return m_pointer; }
    T** put()
    {
        reset();
        return &m_pointer;
    }
    void reset()
    {
        if (m_pointer)
            m_pointer->Release();
        m_pointer = nullptr;
    }

private:
    T* m_pointer { nullptr };
};

static bool startMediaFoundation()
{
    static bool started = false;
    static std::once_flag once;
    std::call_once(once, [] {
        started = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    });
    return started;
}

// The encoder's queue is one thread; COM stays initialized on it.
static void initializeCOM()
{
    static thread_local bool initialized;
    if (!initialized)
        initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
}

// The NAL units of an Annex B stream.
static Vector<std::span<const uint8_t>> annexBUnits(std::span<const uint8_t> data)
{
    Vector<std::span<const uint8_t>> units;
    size_t start = std::numeric_limits<size_t>::max();
    for (size_t i = 0; i + 2 < data.size(); ++i) {
        if (data[i] || data[i + 1] || data[i + 2] != 1)
            continue;
        if (start != std::numeric_limits<size_t>::max()) {
            size_t end = i;
            if (end > start && !data[end - 1])
                --end;
            units.append(data.subspan(start, end - start));
        }
        start = i + 3;
        i += 2;
    }
    if (start < data.size())
        units.append(data.subspan(start));
    return units;
}

static constexpr double defaultFrameRate = 30;

class InternalEncoderWin final : public ThreadSafeRefCounted<InternalEncoderWin> {
public:
    static Ref<InternalEncoderWin> create(const String& codecName, const VideoEncoder::Config& config, VideoEncoder::DescriptionCallback&& descriptionCallback, VideoEncoder::OutputCallback&& outputCallback)
    {
        return adoptRef(*new InternalEncoderWin(codecName, config, WTF::move(descriptionCallback), WTF::move(outputCallback)));
    }

    // On the queue: the transform, set up; false when Windows has no encoder
    // for this configuration.
    bool start()
    {
        assertIsCurrent(m_queue.get());
        // H.264 4:2:0 needs even sizes; the encoder goes up to level 5.2.
        if (!isAVCCodec(m_codecName) || !m_config.width || !m_config.height || (m_config.width % 2) || (m_config.height % 2)
            || m_config.width > 4096 || m_config.height > 4096 || m_config.scalabilityMode != VideoEncoder::ScalabilityMode::L1T1)
            return false;
        auto profileLevel = parseInteger<uint32_t>(StringView(m_codecName).substring(5), 16).value_or(0);
        unsigned profile = profileLevel >> 16;
        unsigned level = profileLevel & 0xff;
        eAVEncH264VProfile mfProfile;
        switch (profile) {
        case 66: mfProfile = eAVEncH264VProfile_Base; break;
        case 77: mfProfile = eAVEncH264VProfile_Main; break;
        case 100: mfProfile = eAVEncH264VProfile_High; break;
        default: return false;
        }
        initializeCOM();
        if (!startMediaFoundation())
            return false;
        MFT_REGISTER_TYPE_INFO input { MFMediaType_Video, MFVideoFormat_NV12 };
        MFT_REGISTER_TYPE_INFO output { MFMediaType_Video, MFVideoFormat_H264 };
        IMFActivate** activates = nullptr;
        UINT32 count = 0;
        if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER,
            &input, &output, &activates, &count)))
            return false;
        for (UINT32 i = 0; i < count; ++i) {
            if (!m_transform)
                activates[i]->ActivateObject(IID_PPV_ARGS(m_transform.put()));
            activates[i]->Release();
        }
        CoTaskMemFree(activates);
        if (!m_transform)
            return false;
        m_transform->QueryInterface(IID_PPV_ARGS(m_codecAPI.put()));

        double frameRate = m_config.frameRate > 0 ? m_config.frameRate : defaultFrameRate;
        UINT32 rateNumerator = static_cast<UINT32>(std::clamp(frameRate, 1.0, 240.0) * 1000);
        ComRef<IMFMediaType> outputType;
        if (FAILED(MFCreateMediaType(outputType.put())))
            return false;
        outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outputType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(std::min<uint64_t>(bitRate(), 100'000'000)));
        MFSetAttributeSize(outputType.get(), MF_MT_FRAME_SIZE, m_config.width, m_config.height);
        MFSetAttributeRatio(outputType.get(), MF_MT_FRAME_RATE, rateNumerator, 1000);
        MFSetAttributeRatio(outputType.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        outputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        outputType->SetUINT32(MF_MT_MPEG2_PROFILE, mfProfile);
        if (level)
            outputType->SetUINT32(MF_MT_MPEG2_LEVEL, level);
        if (FAILED(m_transform->SetOutputType(0, outputType.get(), 0))) {
            // The level may be too low for the size: let the encoder pick.
            outputType->DeleteItem(MF_MT_MPEG2_LEVEL);
            if (FAILED(m_transform->SetOutputType(0, outputType.get(), 0)))
                return false;
        }
        ComRef<IMFMediaType> inputType;
        if (FAILED(MFCreateMediaType(inputType.put())))
            return false;
        inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        MFSetAttributeSize(inputType.get(), MF_MT_FRAME_SIZE, m_config.width, m_config.height);
        MFSetAttributeRatio(inputType.get(), MF_MT_FRAME_RATE, rateNumerator, 1000);
        MFSetAttributeRatio(inputType.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        inputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (FAILED(m_transform->SetInputType(0, inputType.get(), 0)))
            return false;
        if (m_codecAPI) {
            // Pictures come out in the order they go in, one for one.
            setCodecValue(CODECAPI_AVEncMPVDefaultBPictureCount, 0u);
            VARIANT lowLatency { };
            lowLatency.vt = VT_BOOL;
            lowLatency.boolVal = m_config.isRealtime ? VARIANT_TRUE : VARIANT_FALSE;
            m_codecAPI->SetValue(&CODECAPI_AVLowLatencyMode, &lowLatency);
            setCodecValue(CODECAPI_AVEncCommonRateControlMode, static_cast<UINT32>(eAVEncCommonRateControlMode_CBR));
            setCodecValue(CODECAPI_AVEncCommonMeanBitRate, static_cast<UINT32>(std::min<uint64_t>(bitRate(), 100'000'000)));
        }
        if (FAILED(m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0))
            || FAILED(m_transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0)))
            return false;
        return true;
    }

    Ref<VideoEncoder::EncodePromise> encode(VideoEncoder::RawFrame&& rawFrame, bool shouldGenerateKeyFrame)
    {
        assertIsCurrent(m_queue.get());
        if (m_isClosed)
            return VideoEncoder::EncodePromise::createAndReject("The encoder is closed"_s);
        initializeCOM();
        RefPtr frame = dynamicDowncast<VideoFrameHaiku>(rawFrame.frame.get());
        IntSize size(m_config.width, m_config.height);
        if (frame && frame->size() != size)
            frame = frame->resizedTo(size);
        if (frame && frame->format() != VideoFrameHaiku::Format::NV12)
            frame = frame->convertedTo(VideoFrameHaiku::Format::NV12);
        if (!frame)
            return VideoEncoder::EncodePromise::createAndReject("The frame cannot be encoded"_s);

        // NV12, rows packed.
        size_t width = m_config.width, height = m_config.height;
        ComRef<IMFMediaBuffer> buffer;
        if (FAILED(MFCreateMemoryBuffer(width * height * 3 / 2, buffer.put())))
            return VideoEncoder::EncodePromise::createAndReject("Out of memory"_s);
        BYTE* bytes = nullptr;
        if (FAILED(buffer->Lock(&bytes, nullptr, nullptr)))
            return VideoEncoder::EncodePromise::createAndReject("Out of memory"_s);
        for (size_t y = 0; y < height; ++y)
            std::memcpy(bytes + y * width, frame->plane(0).data + y * frame->plane(0).stride, width);
        for (size_t y = 0; y < height / 2; ++y)
            std::memcpy(bytes + width * height + y * width, frame->plane(1).data + y * frame->plane(1).stride, width);
        buffer->Unlock();
        buffer->SetCurrentLength(width * height * 3 / 2);

        ComRef<IMFSample> sample;
        if (FAILED(MFCreateSample(sample.put())) || FAILED(sample->AddBuffer(buffer.get())))
            return VideoEncoder::EncodePromise::createAndReject("Out of memory"_s);
        // Media Foundation counts 100 ns from a positive start.
        if (rawFrame.timestamp + m_timestampOffset < 0)
            m_timestampOffset = -rawFrame.timestamp;
        double frameRate = m_config.frameRate > 0 ? m_config.frameRate : defaultFrameRate;
        sample->SetSampleTime((rawFrame.timestamp + m_timestampOffset) * 10);
        sample->SetSampleDuration(rawFrame.duration ? *rawFrame.duration * 10 : static_cast<LONGLONG>(10'000'000 / frameRate));
        m_durations.set(rawFrame.timestamp, rawFrame.duration);
        if (m_durations.size() > 256)
            m_durations.clear();
        if ((shouldGenerateKeyFrame || !m_hasEncoded) && m_codecAPI)
            setCodecValue(CODECAPI_AVEncVideoForceKeyFrame, 1u);
        m_hasEncoded = true;

        HRESULT result = m_transform->ProcessInput(0, sample.get(), 0);
        if (result == MF_E_NOTACCEPTING) {
            if (auto error = pullOutput())
                return VideoEncoder::EncodePromise::createAndReject(WTF::move(*error));
            result = m_transform->ProcessInput(0, sample.get(), 0);
        }
        if (FAILED(result))
            return VideoEncoder::EncodePromise::createAndReject(makeString("Encoding failed with error 0x"_s, hex(static_cast<uint32_t>(result))));
        if (auto error = pullOutput())
            return VideoEncoder::EncodePromise::createAndReject(WTF::move(*error));
        return VideoEncoder::EncodePromise::createAndResolve();
    }

    void flush()
    {
        assertIsCurrent(m_queue.get());
        if (m_isClosed || !m_hasEncoded)
            return;
        initializeCOM();
        if (SUCCEEDED(m_transform->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0)))
            pullOutput();
    }

    void setRates(uint64_t bitRate, double frameRate)
    {
        assertIsCurrent(m_queue.get());
        if (frameRate > 0)
            m_config.frameRate = frameRate;
        if (!bitRate || !m_codecAPI)
            return;
        initializeCOM();
        m_config.bitRate = bitRate;
        setCodecValue(CODECAPI_AVEncCommonMeanBitRate, static_cast<UINT32>(std::min<uint64_t>(bitRate, 100'000'000)));
    }

    void close() { m_isClosed = true; }
    WorkQueue& queue() { return m_queue.get(); }

private:
    InternalEncoderWin(const String& codecName, const VideoEncoder::Config& config, VideoEncoder::DescriptionCallback&& descriptionCallback, VideoEncoder::OutputCallback&& outputCallback)
        : m_codecName(codecName.isolatedCopy())
        , m_config(config)
        , m_descriptionCallback(WTF::move(descriptionCallback))
        , m_outputCallback(WTF::move(outputCallback))
        , m_queue(WorkQueue::create("WebCodecs video encoder"_s))
    {
    }

    uint64_t bitRate() const { return m_config.bitRate ? m_config.bitRate : 3 * m_config.width * m_config.height; }

    void setCodecValue(const GUID& property, UINT32 value)
    {
        VARIANT variant { };
        variant.vt = VT_UI4;
        variant.ulVal = value;
        m_codecAPI->SetValue(&property, &variant);
    }

    // Everything the encoder has ready; the error if it failed.
    std::optional<String> pullOutput()
    {
        MFT_OUTPUT_STREAM_INFO info { };
        if (FAILED(m_transform->GetOutputStreamInfo(0, &info)))
            return "Encoding failed"_s;
        bool providesSamples = info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
        for (;;) {
            ComRef<IMFSample> sample;
            if (!providesSamples) {
                ComRef<IMFMediaBuffer> buffer;
                DWORD size = std::max<DWORD>(info.cbSize, m_config.width * m_config.height * 3 / 2);
                if (FAILED(MFCreateSample(sample.put())) || FAILED(MFCreateMemoryBuffer(size, buffer.put())) || FAILED(sample->AddBuffer(buffer.get())))
                    return "Out of memory"_s;
            }
            MFT_OUTPUT_DATA_BUFFER output { };
            output.pSample = sample.get();
            DWORD status = 0;
            HRESULT result = m_transform->ProcessOutput(0, 1, &output, &status);
            if (output.pEvents)
                output.pEvents->Release();
            // A sample the encoder made is ours to release.
            ComRef<IMFSample> produced;
            if (providesSamples && output.pSample)
                *produced.put() = output.pSample;
            if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
                return std::nullopt;
            if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
                ComRef<IMFMediaType> type;
                if (FAILED(m_transform->GetOutputAvailableType(0, 0, type.put())) || FAILED(m_transform->SetOutputType(0, type.get(), 0)))
                    return "Encoding failed"_s;
                m_transform->GetOutputStreamInfo(0, &info);
                providesSamples = info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
                continue;
            }
            if (FAILED(result))
                return makeString("Encoding failed with error 0x"_s, hex(static_cast<uint32_t>(result)));
            deliver(providesSamples ? produced.get() : sample.get());
        }
    }

    // H.264 in WebCodecs' default "avc" format: length-prefixed NAL units,
    // with the parameter sets in an avcC description.
    Vector<uint8_t> avcFromAnnexB(std::span<const uint8_t> data, std::optional<Vector<uint8_t>>& description)
    {
        Vector<uint8_t> result;
        std::span<const uint8_t> sps, pps;
        for (auto unit : annexBUnits(data)) {
            if (unit.empty())
                continue;
            auto type = unit[0] & 0x1f;
            if (type == 7) {
                sps = unit;
                continue;
            }
            if (type == 8) {
                pps = unit;
                continue;
            }
            uint32_t length = unit.size();
            result.appendList({ static_cast<uint8_t>(length >> 24), static_cast<uint8_t>(length >> 16), static_cast<uint8_t>(length >> 8), static_cast<uint8_t>(length) });
            result.append(unit);
        }
        if (sps.size() >= 4 && !pps.empty()) {
            Vector<uint8_t> record { 1, sps[1], sps[2], sps[3], 0xff, 0xe1, static_cast<uint8_t>(sps.size() >> 8), static_cast<uint8_t>(sps.size()) };
            record.append(sps);
            record.appendList({ static_cast<uint8_t>(1), static_cast<uint8_t>(pps.size() >> 8), static_cast<uint8_t>(pps.size()) });
            record.append(pps);
            if (record != m_lastDescription) {
                m_lastDescription = record;
                description = WTF::move(record);
            }
        }
        return result;
    }

    void deliver(IMFSample* sample)
    {
        if (!sample || m_isClosed)
            return;
        ComRef<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(buffer.put())))
            return;
        BYTE* bytes = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&bytes, nullptr, &length)))
            return;
        auto data = unsafeMakeSpan(static_cast<const uint8_t*>(bytes), length);
        std::optional<Vector<uint8_t>> description;
        Vector<uint8_t> encoded = m_config.useAnnexB ? Vector<uint8_t> { data } : avcFromAnnexB(data, description);
        buffer->Unlock();
        LONGLONG time = 0;
        sample->GetSampleTime(&time);
        int64_t timestamp = time / 10 - m_timestampOffset;
        bool isKeyFrame = MFGetAttributeUINT32(sample, MFSampleExtension_CleanPoint, 0);
        if (m_needsDescription || description) {
            m_needsDescription = false;
            VideoEncoder::ActiveConfiguration configuration;
            configuration.codec = m_codecName;
            configuration.visibleWidth = m_config.width;
            configuration.visibleHeight = m_config.height;
            configuration.description = WTF::move(description);
            configuration.colorSpace = rec601ColorSpace();
            m_descriptionCallback(WTF::move(configuration));
        }
        auto duration = m_durations.take(timestamp);
        m_outputCallback({ WTF::move(encoded), isKeyFrame, timestamp, duration, std::nullopt });
    }

    const String m_codecName;
    VideoEncoder::Config m_config;
    VideoEncoder::DescriptionCallback m_descriptionCallback;
    VideoEncoder::OutputCallback m_outputCallback;
    const Ref<WorkQueue> m_queue;
    ComRef<IMFTransform> m_transform;
    ComRef<ICodecAPI> m_codecAPI;
    Vector<uint8_t> m_lastDescription;
    HashMap<int64_t, std::optional<uint64_t>, WTF::IntHash<int64_t>, WTF::SignedWithZeroKeyHashTraits<int64_t>> m_durations;
    int64_t m_timestampOffset { 0 };
    bool m_hasEncoded { false };
    bool m_needsDescription { true };
    std::atomic<bool> m_isClosed { false };
};

// AV1: libaom's encoder in its real-time mode, from I420 pictures.
class InternalAV1EncoderWin final : public ThreadSafeRefCounted<InternalAV1EncoderWin> {
public:
    static Ref<InternalAV1EncoderWin> create(const String& codecName, const VideoEncoder::Config& config, VideoEncoder::DescriptionCallback&& descriptionCallback, VideoEncoder::OutputCallback&& outputCallback)
    {
        return adoptRef(*new InternalAV1EncoderWin(codecName, config, WTF::move(descriptionCallback), WTF::move(outputCallback)));
    }

    ~InternalAV1EncoderWin()
    {
        if (m_isOpen)
            aom_codec_destroy(&m_codec);
    }

    static bool handles(const String& codecName) { return codecName.startsWith("av01."_s); }

    bool start()
    {
        assertIsCurrent(m_queue.get());
        // Main profile (0), 8 bits: av01.0.LLT.08.
        auto parts = m_codecName.split('.');
        if (parts.size() < 4 || parts[1] != "0"_s || parts[3] != "08"_s || !m_config.width || !m_config.height
            || m_config.width > 8192 || m_config.height > 8192 || m_config.scalabilityMode != VideoEncoder::ScalabilityMode::L1T1)
            return false;
        aom_codec_enc_cfg_t settings;
        if (aom_codec_enc_config_default(aom_codec_av1_cx(), &settings, AOM_USAGE_REALTIME) != AOM_CODEC_OK)
            return false;
        settings.g_w = m_config.width;
        settings.g_h = m_config.height;
        settings.g_timebase = { 1, 1000000 };
        settings.g_threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
        settings.g_lag_in_frames = 0;
        settings.rc_end_usage = AOM_CBR;
        settings.rc_target_bitrate = std::max<uint64_t>(bitRate() / 1000, 1);
        settings.kf_mode = AOM_KF_DISABLED;
        if (aom_codec_enc_init(&m_codec, aom_codec_av1_cx(), &settings, 0) != AOM_CODEC_OK)
            return false;
        m_isOpen = true;
        m_settings = settings;
        // Real-time speed 10, as browsers' WebRTC uses it; speed 9 gave
        // 29 fps at 720p on an 8-vCPU guest. Tiles let the threads share a picture.
        aom_codec_control(&m_codec, AOME_SET_CPUUSED, 10);
        aom_codec_control(&m_codec, AV1E_SET_ROW_MT, 1u);
        aom_codec_control(&m_codec, AV1E_SET_TILE_COLUMNS, m_config.width >= 1280 ? 2 : m_config.width >= 640 ? 1 : 0);
        aom_codec_control(&m_codec, AV1E_SET_AQ_MODE, 3u);
        aom_codec_control(&m_codec, AV1E_SET_CDF_UPDATE_MODE, 1u);
        return true;
    }

    Ref<VideoEncoder::EncodePromise> encode(VideoEncoder::RawFrame&& rawFrame, bool shouldGenerateKeyFrame)
    {
        assertIsCurrent(m_queue.get());
        if (m_isClosed)
            return VideoEncoder::EncodePromise::createAndReject("The encoder is closed"_s);
        RefPtr frame = dynamicDowncast<VideoFrameHaiku>(rawFrame.frame.get());
        IntSize size(m_config.width, m_config.height);
        if (frame && frame->size() != size)
            frame = frame->resizedTo(size);
        if (frame && frame->format() != VideoFrameHaiku::Format::I420)
            frame = frame->convertedTo(VideoFrameHaiku::Format::I420);
        if (!frame)
            return VideoEncoder::EncodePromise::createAndReject("The frame cannot be encoded"_s);
        aom_image_t image;
        if (!aom_img_wrap(&image, AOM_IMG_FMT_I420, m_config.width, m_config.height, 1, const_cast<uint8_t*>(frame->plane(0).data)))
            return VideoEncoder::EncodePromise::createAndReject("The frame cannot be encoded"_s);
        for (unsigned i = 0; i < 3; ++i) {
            image.planes[i] = const_cast<uint8_t*>(frame->plane(i).data);
            image.stride[i] = static_cast<int>(frame->plane(i).stride);
        }
        if (rawFrame.timestamp + m_timestampOffset < 0)
            m_timestampOffset = -rawFrame.timestamp;
        double frameRate = m_config.frameRate > 0 ? m_config.frameRate : defaultFrameRate;
        unsigned long duration = rawFrame.duration ? *rawFrame.duration : static_cast<unsigned long>(1000000 / frameRate);
        m_durations.set(rawFrame.timestamp, rawFrame.duration);
        if (m_durations.size() > 256)
            m_durations.clear();
        aom_enc_frame_flags_t flags = shouldGenerateKeyFrame || !m_hasEncoded ? AOM_EFLAG_FORCE_KF : 0;
        m_hasEncoded = true;
        if (aom_codec_encode(&m_codec, &image, rawFrame.timestamp + m_timestampOffset, duration, flags) != AOM_CODEC_OK)
            return VideoEncoder::EncodePromise::createAndReject(makeString("Encoding failed: "_s, String::fromLatin1(aom_codec_error(&m_codec))));
        deliver();
        return VideoEncoder::EncodePromise::createAndResolve();
    }

    void flush()
    {
        assertIsCurrent(m_queue.get());
        if (m_isClosed || !m_hasEncoded)
            return;
        if (aom_codec_encode(&m_codec, nullptr, 0, 0, 0) == AOM_CODEC_OK)
            deliver();
    }

    void setRates(uint64_t bitRate, double frameRate)
    {
        assertIsCurrent(m_queue.get());
        if (frameRate > 0)
            m_config.frameRate = frameRate;
        if (!bitRate || !m_isOpen)
            return;
        m_config.bitRate = bitRate;
        m_settings.rc_target_bitrate = std::max<uint64_t>(bitRate / 1000, 1);
        aom_codec_enc_config_set(&m_codec, &m_settings);
    }

    void close() { m_isClosed = true; }
    WorkQueue& queue() { return m_queue.get(); }

private:
    InternalAV1EncoderWin(const String& codecName, const VideoEncoder::Config& config, VideoEncoder::DescriptionCallback&& descriptionCallback, VideoEncoder::OutputCallback&& outputCallback)
        : m_codecName(codecName.isolatedCopy())
        , m_config(config)
        , m_descriptionCallback(WTF::move(descriptionCallback))
        , m_outputCallback(WTF::move(outputCallback))
        , m_queue(WorkQueue::create("WebCodecs AV1 encoder"_s))
    {
    }

    uint64_t bitRate() const { return m_config.bitRate ? m_config.bitRate : 2 * m_config.width * m_config.height; }

    void deliver()
    {
        aom_codec_iter_t iterator = nullptr;
        while (auto* packet = aom_codec_get_cx_data(&m_codec, &iterator)) {
            if (packet->kind != AOM_CODEC_CX_FRAME_PKT || m_isClosed)
                continue;
            if (m_needsDescription) {
                m_needsDescription = false;
                VideoEncoder::ActiveConfiguration configuration;
                configuration.codec = m_codecName;
                configuration.visibleWidth = m_config.width;
                configuration.visibleHeight = m_config.height;
                configuration.colorSpace = rec601ColorSpace();
                m_descriptionCallback(WTF::move(configuration));
            }
            int64_t timestamp = packet->data.frame.pts - m_timestampOffset;
            Vector<uint8_t> encoded { unsafeMakeSpan(static_cast<const uint8_t*>(packet->data.frame.buf), packet->data.frame.sz) };
            auto duration = m_durations.take(timestamp);
            m_outputCallback({ WTF::move(encoded), !!(packet->data.frame.flags & AOM_FRAME_IS_KEY), timestamp, duration, std::nullopt });
        }
    }

    const String m_codecName;
    VideoEncoder::Config m_config;
    VideoEncoder::DescriptionCallback m_descriptionCallback;
    VideoEncoder::OutputCallback m_outputCallback;
    const Ref<WorkQueue> m_queue;
    aom_codec_ctx_t m_codec { };
    aom_codec_enc_cfg_t m_settings { };
    HashMap<int64_t, std::optional<uint64_t>, WTF::IntHash<int64_t>, WTF::SignedWithZeroKeyHashTraits<int64_t>> m_durations;
    int64_t m_timestampOffset { 0 };
    bool m_isOpen { false };
    bool m_hasEncoded { false };
    bool m_needsDescription { true };
    std::atomic<bool> m_isClosed { false };
};

template<typename Internal>
class VideoEncoderWin final : public VideoEncoder {
public:
    static Ref<VideoEncoderWin> create(Ref<Internal>&& encoder) { return adoptRef(*new VideoEncoderWin(WTF::move(encoder))); }
    ~VideoEncoderWin() { m_encoder->close(); }

private:
    explicit VideoEncoderWin(Ref<Internal>&& encoder)
        : m_encoder(WTF::move(encoder))
    {
    }

    Ref<EncodePromise> encode(RawFrame&& frame, bool shouldGenerateKeyFrame) final
    {
        return invokeAsync(m_encoder->queue(), [frame = WTF::move(frame), shouldGenerateKeyFrame, encoder = m_encoder] mutable {
            return encoder->encode(WTF::move(frame), shouldGenerateKeyFrame);
        });
    }

    Ref<GenericPromise> setRates(uint64_t bitRate, double frameRate) final
    {
        return invokeAsync(m_encoder->queue(), [encoder = m_encoder, bitRate, frameRate] {
            encoder->setRates(bitRate, frameRate);
            return GenericPromise::createAndResolve();
        });
    }

    Ref<GenericPromise> flush() final
    {
        return invokeAsync(m_encoder->queue(), [encoder = m_encoder] {
            encoder->flush();
            return GenericPromise::createAndResolve();
        });
    }

    void reset() final { m_encoder->close(); }
    void close() final { m_encoder->close(); }

    const Ref<Internal> m_encoder;
};

// Set up on the encoder's own thread (where COM is initialized for Media Foundation).
template<typename Internal>
static void startEncoder(Ref<Internal>&& encoder, VideoEncoder::CreateCallback&& callback)
{
    Ref queue = encoder->queue();
    queue->dispatch([encoder = WTF::move(encoder), callback = WTF::move(callback)] mutable {
        if (!encoder->start()) {
            encoder->close();
            callback(makeUnexpected("Not supported"_s));
            return;
        }
        callback(Ref<VideoEncoder> { VideoEncoderWin<Internal>::create(WTF::move(encoder)) });
    });
}

} // namespace

void createWebCodecsVideoEncoderWin(const String& codecName, const VideoEncoder::Config& config, VideoEncoder::CreateCallback&& callback, VideoEncoder::DescriptionCallback&& descriptionCallback, VideoEncoder::OutputCallback&& outputCallback)
{
    if (InternalAV1EncoderWin::handles(codecName)) {
        startEncoder(InternalAV1EncoderWin::create(codecName, config, WTF::move(descriptionCallback), WTF::move(outputCallback)), WTF::move(callback));
        return;
    }
    startEncoder(InternalEncoderWin::create(codecName, config, WTF::move(descriptionCallback), WTF::move(outputCallback)), WTF::move(callback));
}

} // namespace WebCore

#endif // ENABLE(WEB_CODECS)
