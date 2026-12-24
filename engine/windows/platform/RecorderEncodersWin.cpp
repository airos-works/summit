/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "RecorderEncodersWin.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace WebCore {

// The recorder's work queue may run on any thread of a pool: keep the
// process's multithreaded apartment alive, which such threads then belong to.
static bool startMediaFoundation()
{
    static std::once_flag once;
    static bool started;
    std::call_once(once, [] {
        CO_MTA_USAGE_COOKIE cookie;
        started = SUCCEEDED(CoIncrementMTAUsage(&cookie)) && SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    });
    return started;
}

static ComPtr<IMFTransform> findEncoder(const GUID& category, const GUID& major, const GUID& inputFormat, const GUID& outputFormat)
{
    ComPtr<IMFTransform> transform;
    if (!startMediaFoundation())
        return transform;
    MFT_REGISTER_TYPE_INFO input { major, inputFormat };
    MFT_REGISTER_TYPE_INFO output { major, outputFormat };
    IMFActivate** activates = nullptr;
    UINT32 count = 0;
    // Synchronous ones only: Windows' software encoders. A graphics card's
    // are asynchronous and need a device.
    if (FAILED(MFTEnumEx(category, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER, &input, &output, &activates, &count)))
        return transform;
    for (UINT32 index = 0; index < count; ++index) {
        if (!transform)
            activates[index]->ActivateObject(IID_PPV_ARGS(&transform));
        activates[index]->Release();
    }
    CoTaskMemFree(activates);
    return transform;
}

static ComPtr<IMFSample> makeSample(std::span<const uint8_t> data, LONGLONG time, LONGLONG duration)
{
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFSample> sample;
    BYTE* bytes = nullptr;
    if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(data.size()), &buffer)) || FAILED(buffer->Lock(&bytes, nullptr, nullptr)))
        return nullptr;
    std::memcpy(bytes, data.data(), data.size());
    buffer->Unlock();
    buffer->SetCurrentLength(static_cast<DWORD>(data.size()));
    if (FAILED(MFCreateSample(&sample)) || FAILED(sample->AddBuffer(buffer.Get())))
        return nullptr;
    sample->SetSampleTime(time);
    sample->SetSampleDuration(duration);
    return sample;
}

// Gives each finished piece to `take`; false when the encoder failed.
template<typename Take> static bool pull(IMFTransform& transform, DWORD minimumSize, const Take& take)
{
    MFT_OUTPUT_STREAM_INFO info { };
    if (FAILED(transform.GetOutputStreamInfo(0, &info)))
        return false;
    for (;;) {
        const bool provides = info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
        ComPtr<IMFSample> sample;
        if (!provides) {
            ComPtr<IMFMediaBuffer> buffer;
            if (FAILED(MFCreateSample(&sample)) || FAILED(MFCreateMemoryBuffer(std::max(info.cbSize, minimumSize), &buffer)) || FAILED(sample->AddBuffer(buffer.Get())))
                return false;
        }
        MFT_OUTPUT_DATA_BUFFER output { };
        output.pSample = sample.Get();
        DWORD status = 0;
        const HRESULT result = transform.ProcessOutput(0, 1, &output, &status);
        if (output.pEvents)
            output.pEvents->Release();
        if (provides && output.pSample)
            sample.Attach(output.pSample);
        if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
            return true;
        if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
            ComPtr<IMFMediaType> type;
            if (FAILED(transform.GetOutputAvailableType(0, 0, &type)) || FAILED(transform.SetOutputType(0, type.Get(), 0)) || FAILED(transform.GetOutputStreamInfo(0, &info)))
                return false;
            continue;
        }
        if (FAILED(result))
            return false;
        ComPtr<IMFMediaBuffer> buffer;
        BYTE* bytes = nullptr;
        DWORD length = 0;
        if (!sample || FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&bytes, nullptr, &length)))
            return false;
        if (length)
            take(*sample.Get(), std::span<const uint8_t>(bytes, length));
        buffer->Unlock();
    }
}

template<typename Take> static bool push(IMFTransform& transform, IMFSample* sample, DWORD minimumSize, const Take& take)
{
    if (!sample)
        return false;
    HRESULT result = transform.ProcessInput(0, sample, 0);
    if (result == MF_E_NOTACCEPTING) {
        if (!pull(transform, minimumSize, take))
            return false;
        result = transform.ProcessInput(0, sample, 0);
    }
    return SUCCEEDED(result) && pull(transform, minimumSize, take);
}

static bool begin(IMFTransform& transform)
{
    return SUCCEEDED(transform.ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0))
        && SUCCEEDED(transform.ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

template<typename Take> static void drain(IMFTransform& transform, DWORD minimumSize, const Take& take)
{
    transform.ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    if (SUCCEEDED(transform.ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0)))
        pull(transform, minimumSize, take);
}

// H.264

struct H264RecorderEncoderWin::Transform {
    ComPtr<IMFTransform> transform;
};

static ComPtr<IMFTransform> findH264Encoder()
{
    return findEncoder(MFT_CATEGORY_VIDEO_ENCODER, MFMediaType_Video, MFVideoFormat_NV12, MFVideoFormat_H264);
}

bool H264RecorderEncoderWin::isAvailable()
{
    static const bool available = !!findH264Encoder();
    return available;
}

static ComPtr<IMFMediaType> videoType(const GUID& format, int width, int height, double frameRate)
{
    ComPtr<IMFMediaType> type;
    if (FAILED(MFCreateMediaType(&type)))
        return nullptr;
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, format);
    MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(std::lround(frameRate * 1000)), 1000);
    MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    return type;
}

std::unique_ptr<H264RecorderEncoderWin> H264RecorderEncoderWin::create(int width, int height, unsigned bitRate, double frameRate, unsigned profile)
{
    if (width <= 0 || height <= 0 || width % 2 || height % 2)
        return nullptr;
    auto transform = findH264Encoder();
    if (!transform)
        return nullptr;
    frameRate = std::clamp(frameRate, 1.0, 240.0);
    auto output = videoType(MFVideoFormat_H264, width, height, frameRate);
    auto input = videoType(MFVideoFormat_NV12, width, height, frameRate);
    if (!output || !input)
        return nullptr;
    bitRate = std::clamp(bitRate, 100'000u, 100'000'000u);
    output->SetUINT32(MF_MT_AVG_BITRATE, bitRate);
    output->SetUINT32(MF_MT_MPEG2_PROFILE, profile);

    ComPtr<ICodecAPI> codec;
    transform.As(&codec);
    auto set = [&](const GUID& property, UINT32 value) {
        VARIANT variant { };
        variant.vt = VT_UI4;
        variant.ulVal = value;
        if (codec)
            codec->SetValue(&property, &variant);
    };
    // A page's pictures come when they come: a fixed bit rate would fill
    // up a still picture's seconds, so let it vary around the mean.
    set(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_UnconstrainedVBR);
    set(CODECAPI_AVEncCommonMeanBitRate, bitRate);
    // A key frame every two seconds: fragments and seeking start there.
    set(CODECAPI_AVEncMPVGOPSize, static_cast<UINT32>(std::max(std::lround(frameRate * 2), 1l)));
    // No reordering: the file has no composition times.
    set(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    if (FAILED(transform->SetOutputType(0, output.Get(), 0)) || FAILED(transform->SetInputType(0, input.Get(), 0)))
        return nullptr;
    VARIANT lowLatency { };
    lowLatency.vt = VT_BOOL;
    lowLatency.boolVal = VARIANT_TRUE;
    if (codec)
        codec->SetValue(&CODECAPI_AVLowLatencyMode, &lowLatency);
    if (!begin(*transform.Get()))
        return nullptr;
    auto holder = std::make_unique<Transform>();
    holder->transform = std::move(transform);
    return std::unique_ptr<H264RecorderEncoderWin>(new H264RecorderEncoderWin(std::move(holder), width, height, frameRate));
}

H264RecorderEncoderWin::H264RecorderEncoderWin(std::unique_ptr<Transform>&& transform, int width, int height, double frameRate)
    : m_transform(std::move(transform))
    , m_width(width)
    , m_height(height)
    , m_frameRate(frameRate)
{
}

H264RecorderEncoderWin::~H264RecorderEncoderWin() = default;

static auto takePicture(const H264RecorderEncoderWin::Output& output)
{
    return [&output](IMFSample& sample, std::span<const uint8_t> data) {
        LONGLONG time = 0;
        sample.GetSampleTime(&time);
        output(data, (time + 5000) / 10000, !!MFGetAttributeUINT32(&sample, MFSampleExtension_CleanPoint, 0));
    };
}

bool H264RecorderEncoderWin::encode(const Plane (&planes)[3], int64_t milliseconds, const Output& output)
{
    const size_t width = m_width, height = m_height;
    std::vector<uint8_t> picture(width * height * 3 / 2);
    for (size_t row = 0; row < height; ++row)
        std::memcpy(picture.data() + row * width, planes[0].data + row * planes[0].stride, width);
    uint8_t* chroma = picture.data() + width * height;
    for (size_t row = 0; row < height / 2; ++row) {
        const uint8_t* u = planes[1].data + row * planes[1].stride;
        const uint8_t* v = planes[2].data + row * planes[2].stride;
        for (size_t column = 0; column < width / 2; ++column) {
            *chroma++ = u[column];
            *chroma++ = v[column];
        }
    }
    auto sample = makeSample(picture, milliseconds * 10000, static_cast<LONGLONG>(10'000'000 / m_frameRate));
    return push(*m_transform->transform.Get(), sample.Get(), static_cast<DWORD>(picture.size()), takePicture(output));
}

void H264RecorderEncoderWin::finish(const Output& output)
{
    drain(*m_transform->transform.Get(), static_cast<DWORD>(m_width * m_height * 3 / 2), takePicture(output));
}

// AAC

static constexpr unsigned aacRate = 48000;
static constexpr unsigned aacChannels = 2;

struct AACRecorderEncoderWin::Transform {
    ComPtr<IMFTransform> transform;
};

static ComPtr<IMFTransform> findAACEncoder()
{
    return findEncoder(MFT_CATEGORY_AUDIO_ENCODER, MFMediaType_Audio, MFAudioFormat_PCM, MFAudioFormat_AAC);
}

bool AACRecorderEncoderWin::isAvailable()
{
    static const bool available = !!findAACEncoder();
    return available;
}

std::unique_ptr<AACRecorderEncoderWin> AACRecorderEncoderWin::create(unsigned bitRate)
{
    auto transform = findAACEncoder();
    if (!transform)
        return nullptr;
    unsigned rate = 96'000;
    for (unsigned candidate : { 128'000u, 160'000u, 192'000u }) {
        if (bitRate >= candidate - 16'000)
            rate = candidate;
    }
    ComPtr<IMFMediaType> input, output;
    if (FAILED(MFCreateMediaType(&input)) || FAILED(MFCreateMediaType(&output)))
        return nullptr;
    input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    input->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    input->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    input->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, aacRate);
    input->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, aacChannels);
    input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, aacChannels * 2);
    input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, aacRate * aacChannels * 2);
    output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    output->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
    output->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, aacRate);
    output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, aacChannels);
    output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate / 8);
    output->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);
    output->SetUINT32(MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29);
    if (FAILED(transform->SetInputType(0, input.Get(), 0)) || FAILED(transform->SetOutputType(0, output.Get(), 0)))
        return nullptr;
    // MF_MT_USER_DATA is a HEAACWAVEINFO without its WAVEFORMATEX (12
    // bytes), then the AudioSpecificConfig.
    ComPtr<IMFMediaType> current;
    UINT32 size = 0;
    if (FAILED(transform->GetOutputCurrentType(0, &current)) || FAILED(current->GetBlobSize(MF_MT_USER_DATA, &size)) || size < 14)
        return nullptr;
    std::vector<uint8_t> data(size);
    if (FAILED(current->GetBlob(MF_MT_USER_DATA, data.data(), size, nullptr)) || !begin(*transform.Get()))
        return nullptr;
    data.erase(data.begin(), data.begin() + 12);
    auto holder = std::make_unique<Transform>();
    holder->transform = std::move(transform);
    return std::unique_ptr<AACRecorderEncoderWin>(new AACRecorderEncoderWin(std::move(holder), std::move(data), rate));
}

AACRecorderEncoderWin::AACRecorderEncoderWin(std::unique_ptr<Transform>&& transform, std::vector<uint8_t>&& configuration, unsigned bitRate)
    : m_transform(std::move(transform))
    , m_configuration(std::move(configuration))
    , m_bitRate(bitRate)
{
}

AACRecorderEncoderWin::~AACRecorderEncoderWin() = default;

bool AACRecorderEncoderWin::encode(std::span<const float> samples, const Output& output)
{
    if (samples.empty())
        return true;
    std::vector<int16_t> pcm(samples.size());
    for (size_t index = 0; index < samples.size(); ++index)
        pcm[index] = static_cast<int16_t>(std::lround(std::clamp(samples[index], -1.f, 1.f) * 32767));
    const uint64_t frames = samples.size() / aacChannels;
    auto time = [](uint64_t position) { return static_cast<LONGLONG>(position * 10'000'000 / aacRate); };
    auto sample = makeSample({ reinterpret_cast<const uint8_t*>(pcm.data()), pcm.size() * sizeof(int16_t) }, time(m_samples), time(m_samples + frames) - time(m_samples));
    m_samples += frames;
    return push(*m_transform->transform.Get(), sample.Get(), 8192, [&](IMFSample&, std::span<const uint8_t> data) { output(data); });
}

void AACRecorderEncoderWin::finish(const Output& output)
{
    drain(*m_transform->transform.Get(), 8192, [&](IMFSample&, std::span<const uint8_t> data) { output(data); });
}

} // namespace WebCore
