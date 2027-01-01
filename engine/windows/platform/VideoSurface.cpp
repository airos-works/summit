/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "VideoSurface.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

using Microsoft::WRL::ComPtr;

namespace SummitMedia {

static std::atomic<int> failures;
static constexpr int maxFailures = 3;

void VideoSurface::compositorResult(bool opened)
{
    if (opened)
        failures = 0;
    else
        ++failures;
}

bool VideoSurface::available()
{
    // SUMMIT_VIDEO_COMPOSITING=0: paint every frame into the page.
    static const bool enabled = [] {
        auto* setting = std::getenv("SUMMIT_VIDEO_COMPOSITING");
        return !setting || std::strcmp(setting, "0");
    }();
    return enabled && failures < maxFailures;
}

struct VideoSurface::State {
    // One is shown, one may be on its way to the compositor and one is
    // written. The compositor answers each update before it gets the next.
    struct Slot {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<IDXGIKeyedMutex> mutex;
        ComPtr<ID3D11VideoProcessorOutputView> view;
        SharedPicture picture;
    };

    // The decoder uses the same immediate context on its own thread.
    struct ContextLock {
        explicit ContextLock(AVBufferRef* device)
            : context(static_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(device->data)->hwctx))
        {
            context->lock(context->lock_ctx);
        }
        ~ContextLock() { context->unlock(context->lock_ctx); }
        AVD3D11VADeviceContext* context;
    };

    ~State() { release(); }

    void release()
    {
        slots = { };
        processor.Reset();
        enumerator.Reset();
        staging.Reset();
        videoContext.Reset();
        av_buffer_unref(&device);
        input = { };
        written = shown = sent = -1;
    }

    bool prepare(const AVFrame&, const D3D11_TEXTURE2D_DESC&, DXGI_COLOR_SPACE_TYPE);
    bool prepare(Slot&);

    std::mutex lock;
    AVBufferRef* device { nullptr };
    std::array<Slot, 3> slots;
    int written { -1 };
    int shown { -1 };
    int sent { -1 };

    struct Input {
        UINT width { 0 };
        UINT height { 0 };
        DXGI_FORMAT format { DXGI_FORMAT_UNKNOWN };
        int outputWidth { 0 };
        int outputHeight { 0 };
        DXGI_COLOR_SPACE_TYPE color { DXGI_COLOR_SPACE_RESERVED };
        bool operator==(const Input&) const = default;
    } input;
    bool usable { false };
    ComPtr<ID3D11VideoContext1> videoContext;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<ID3D11Texture2D> staging;
};

VideoSurface::VideoSurface()
    : m_state(std::make_unique<State>())
{
}

VideoSurface::~VideoSurface() = default;

static DXGI_COLOR_SPACE_TYPE colorSpace(const AVFrame& frame)
{
    // As VideoPicture::read chooses for pictures that are read back.
    bool full = frame.color_range == AVCOL_RANGE_JPEG;
    if (frame.colorspace == AVCOL_SPC_BT2020_NCL)
        return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020;
    if (frame.colorspace == AVCOL_SPC_BT709 || (frame.colorspace == AVCOL_SPC_UNSPECIFIED && frame.height >= 720))
        return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
    return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
}

// The processor for this kind of picture. A refusal is remembered.
bool VideoSurface::State::prepare(const AVFrame& frame, const D3D11_TEXTURE2D_DESC& texture, DXGI_COLOR_SPACE_TYPE color)
{
    auto* frameDevice = reinterpret_cast<AVHWFramesContext*>(frame.hw_frames_ctx->data)->device_ref;
    if (!device || device->data != frameDevice->data) {
        // The shown picture stays in the compositor until the next one.
        release();
        device = av_buffer_ref(frameDevice);
        if (!device)
            return false;
    }
    Input wanted { texture.Width, texture.Height, texture.Format, frame.width, frame.height, color };
    if (wanted == input)
        return usable;
    input = wanted;
    usable = false;
    processor.Reset();
    enumerator.Reset();
    for (auto& slot : slots)
        slot.view.Reset();

    auto* d3d = static_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(device->data)->hwctx);
    if (!videoContext && FAILED(d3d->video_context->QueryInterface(IID_PPV_ARGS(&videoContext))))
        return false;
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC content { };
    content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    content.InputFrameRate = content.OutputFrameRate = { 60, 1 };
    content.InputWidth = texture.Width;
    content.InputHeight = texture.Height;
    content.OutputWidth = frame.width;
    content.OutputHeight = frame.height;
    content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
    ComPtr<ID3D11VideoProcessorEnumerator1> conversions;
    BOOL supported = FALSE;
    if (FAILED(d3d->video_device->CreateVideoProcessorEnumerator(&content, &enumerator))
        || FAILED(enumerator.As(&conversions))
        || FAILED(conversions->CheckVideoProcessorFormatConversion(texture.Format, color,
            DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, &supported))
        || !supported
        || FAILED(d3d->video_device->CreateVideoProcessor(enumerator.Get(), 0, &processor)))
        return false;
    videoContext->VideoProcessorSetStreamColorSpace1(processor.Get(), 0, color);
    videoContext->VideoProcessorSetOutputColorSpace1(processor.Get(), DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    videoContext->VideoProcessorSetStreamFrameFormat(processor.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    // No noise reduction or sharpening that a driver adds by itself.
    videoContext->VideoProcessorSetStreamAutoProcessingMode(processor.Get(), 0, FALSE);
    usable = true;
    return true;
}

bool VideoSurface::State::prepare(Slot& slot)
{
    static std::atomic<uint64_t> nextID { 1 };
    auto* d3d = static_cast<AVD3D11VADeviceContext*>(reinterpret_cast<AVHWDeviceContext*>(device->data)->hwctx);
    if (!slot.texture || slot.picture.width != input.outputWidth || slot.picture.height != input.outputHeight) {
        slot = { };
        D3D11_TEXTURE2D_DESC desc { };
        desc.Width = input.outputWidth;
        desc.Height = input.outputHeight;
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        ComPtr<IDXGIResource> resource;
        HANDLE handle = nullptr;
        if (FAILED(d3d->device->CreateTexture2D(&desc, nullptr, &slot.texture))
            || FAILED(slot.texture.As(&slot.mutex)) || FAILED(slot.texture.As(&resource))
            || FAILED(resource->GetSharedHandle(&handle)) || !handle) {
            slot = { };
            return false;
        }
        slot.picture = { nextID++, reinterpret_cast<uintptr_t>(handle), input.outputWidth, input.outputHeight };
    }
    if (!slot.view) {
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC desc { };
        desc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (FAILED(d3d->video_device->CreateVideoProcessorOutputView(slot.texture.Get(), enumerator.Get(), &desc, &slot.view)))
            return false;
    }
    return true;
}

bool VideoSurface::convert(const AVFrame& frame)
{
    if (!available() || frame.format != AV_PIX_FMT_D3D11 || !frame.hw_frames_ctx || !frame.data[0])
        return false;
    auto* texture = reinterpret_cast<ID3D11Texture2D*>(frame.data[0]);
    D3D11_TEXTURE2D_DESC source;
    texture->GetDesc(&source);
    auto& state = *m_state;
    std::lock_guard guard(state.lock);
    state.written = -1;
    if (!state.prepare(frame, source, colorSpace(frame)))
        return false;
    int index = 0;
    while (index == state.shown || index == state.sent)
        ++index;
    auto& slot = state.slots[index];
    if (!state.prepare(slot))
        return false;

    State::ContextLock context(state.device);
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC desc { };
    desc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    desc.Texture2D.ArraySlice = static_cast<UINT>(reinterpret_cast<intptr_t>(frame.data[1]));
    ComPtr<ID3D11VideoProcessorInputView> input;
    if (FAILED(context.context->video_device->CreateVideoProcessorInputView(texture, state.enumerator.Get(), &desc, &input)))
        return false;
    // The GPU process holds it only while it issues one drawing command. If
    // it ended meanwhile, the mutex is abandoned: make a new texture.
    if (slot.mutex->AcquireSync(0, 100) != S_OK) {
        slot = { };
        return false;
    }
    RECT from { static_cast<LONG>(frame.crop_left), static_cast<LONG>(frame.crop_top),
        static_cast<LONG>(frame.crop_left) + frame.width, static_cast<LONG>(frame.crop_top) + frame.height };
    RECT to { 0, 0, frame.width, frame.height };
    auto* processor = state.processor.Get();
    state.videoContext->VideoProcessorSetStreamSourceRect(processor, 0, TRUE, &from);
    state.videoContext->VideoProcessorSetStreamDestRect(processor, 0, TRUE, &to);
    state.videoContext->VideoProcessorSetOutputTargetRect(processor, TRUE, &to);
    D3D11_VIDEO_PROCESSOR_STREAM stream { };
    stream.Enable = TRUE;
    stream.pInputSurface = input.Get();
    auto result = state.videoContext->VideoProcessorBlt(processor, slot.view.Get(), 0, 1, &stream);
    slot.mutex->ReleaseSync(0);
    context.context->device_context->Flush();
    if (FAILED(result))
        return false;
    state.written = index;
    return true;
}

void VideoSurface::publish()
{
    std::lock_guard guard(m_state->lock);
    if (m_state->written >= 0)
        m_state->shown = std::exchange(m_state->written, -1);
}

std::optional<SharedPicture> VideoSurface::take()
{
    std::lock_guard guard(m_state->lock);
    if (m_state->shown < 0)
        return std::nullopt;
    m_state->sent = m_state->shown;
    return m_state->slots[m_state->shown].picture;
}

bool VideoSurface::read(Picture picture, std::span<uint8_t> output, int width, int height)
{
    auto& state = *m_state;
    std::lock_guard guard(state.lock);
    int index = picture == Picture::Shown ? state.shown : state.written;
    if (index < 0 || width <= 0 || height <= 0 || output.size() < size_t(width) * height * 4)
        return false;
    auto& slot = state.slots[index];
    if (slot.picture.width != width || slot.picture.height != height)
        return false;
    State::ContextLock context(state.device);
    auto* d3d = context.context;
    D3D11_TEXTURE2D_DESC desc { };
    if (state.staging)
        state.staging->GetDesc(&desc);
    if (desc.Width != UINT(width) || desc.Height != UINT(height)) {
        slot.texture->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = desc.MiscFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        state.staging.Reset();
        if (FAILED(d3d->device->CreateTexture2D(&desc, nullptr, &state.staging)))
            return false;
    }
    if (slot.mutex->AcquireSync(0, 100) != S_OK)
        return false;
    d3d->device_context->CopyResource(state.staging.Get(), slot.texture.Get());
    slot.mutex->ReleaseSync(0);
    D3D11_MAPPED_SUBRESOURCE pixels;
    if (FAILED(d3d->device_context->Map(state.staging.Get(), 0, D3D11_MAP_READ, 0, &pixels)))
        return false;
    for (int y = 0; y < height; ++y)
        std::memcpy(output.data() + size_t(y) * width * 4, static_cast<uint8_t*>(pixels.pData) + size_t(y) * pixels.RowPitch, size_t(width) * 4);
    d3d->device_context->Unmap(state.staging.Get(), 0);
    return true;
}

void VideoSurface::trim()
{
    auto& state = *m_state;
    std::lock_guard guard(state.lock);
    state.staging.Reset();
    state.written = -1;
    for (int i = 0; i < int(state.slots.size()); ++i) {
        if (i != state.shown && i != state.sent)
            state.slots[i] = { };
    }
}

} // namespace SummitMedia
