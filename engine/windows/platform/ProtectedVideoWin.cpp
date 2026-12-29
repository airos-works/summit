/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"
#include "ProtectedVideoWin.h"

#include "Color.h"
#include "PlatformDisplay.h"
#include "TextureMapper.h"
#include "TextureMapperGLHeaders.h"
#include "TransformationMatrix.h"
#include "VideoLayerWin.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <d3d11_1.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <wrl/client.h>
#include <wtf/HashMap.h>
#include <wtf/MainThread.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/TZoneMallocInlines.h>

using Microsoft::WRL::ComPtr;

namespace WebCore {

WTF_MAKE_TZONE_ALLOCATED_IMPL(ProtectedVideoLayerWin);
WTF_MAKE_TZONE_ALLOCATED_IMPL(PageSurfaceWin);

static HashMap<uint64_t, Win32Handle>& surfaces()
{
    ASSERT(isMainThread());
    static NeverDestroyed<HashMap<uint64_t, Win32Handle>> surfaces;
    return surfaces;
}

uint64_t ProtectedVideosWin::add(Win32Handle&& surface, const IntSize&)
{
    static uint64_t lastID;
    surfaces().add(++lastID, WTF::move(surface));
    return lastID;
}

void ProtectedVideosWin::remove(uint64_t id)
{
    if (id)
        surfaces().remove(id);
}

std::optional<Win32Handle> ProtectedVideosWin::surface(uint64_t id)
{
    if (!id)
        return std::nullopt;
    auto found = surfaces().find(id);
    if (found == surfaces().end())
        return std::nullopt;
    Win32Handle copy { found->value };
    if (!copy)
        return std::nullopt;
    return copy;
}

ProtectedVideoLayerWin::ProtectedVideoLayerWin(uint64_t id, const IntSize& size)
    : m_id(id)
    , m_size(size)
{
}

ProtectedVideoLayerWin::~ProtectedVideoLayerWin()
{
    if (client())
        client()->platformLayerWillBeDestroyed();
}

void ProtectedVideoLayerWin::paintToTextureMapper(TextureMapper& textureMapper, const FloatRect& target, const TransformationMatrix& matrix, float)
{
    // Without blending, a transparent colour takes away what was drawn.
    textureMapper.drawSolidColor(target, matrix, m_showsVideo ? Color::transparentBlack : Color::black, false);
    if (m_showsVideo)
        m_rect = matrix.mapRect(target);
}

template<typename F> static F eglFunction(const char* name)
{
    return reinterpret_cast<F>(eglGetProcAddress(name));
}

struct PageSurfaceWin::State {
    WTF_DEPRECATED_MAKE_STRUCT_FAST_ALLOCATED(State);

    ~State() { releaseTexture(); }

    void releaseTexture()
    {
        if (framebuffer)
            glDeleteFramebuffers(1, &framebuffer);
        if (stencil)
            glDeleteRenderbuffers(1, &stencil);
        if (name)
            glDeleteTextures(1, &name);
        framebuffer = stencil = name = 0;
        if (image != EGL_NO_IMAGE_KHR) {
            static auto destroyImage = eglFunction<PFNEGLDESTROYIMAGEKHRPROC>("eglDestroyImageKHR");
            destroyImage(PlatformDisplay::sharedDisplay().eglDisplay(), image);
            image = EGL_NO_IMAGE_KHR;
        }
        texture.Reset();
    }

    bool resize(const IntSize&);

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIFactoryMedia> factory;
    Win32Handle surface;
    bool surfaceTaken { false };
    ComPtr<IDXGISwapChain1> swapChain;
    IntSize size;
    // ANGLE draws into this. The swap chain's own buffers change with every
    // frame, and it can't draw into those.
    ComPtr<ID3D11Texture2D> texture;
    EGLImageKHR image { EGL_NO_IMAGE_KHR };
    GLuint name { 0 };
    GLuint framebuffer { 0 };
    GLuint stencil { 0 };
};

PageSurfaceWin::PageSurfaceWin(std::unique_ptr<State>&& state)
    : m_state(WTF::move(state))
{
}

PageSurfaceWin::~PageSurfaceWin() = default;

std::unique_ptr<PageSurfaceWin> PageSurfaceWin::create()
{
    using CreateSurfaceHandle = HRESULT(WINAPI*)(DWORD, SECURITY_ATTRIBUTES*, HANDLE*);
    static auto createSurfaceHandle = [] {
        auto library = LoadLibraryExW(L"dcomp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return library ? reinterpret_cast<CreateSurfaceHandle>(GetProcAddress(library, "DCompositionCreateSurfaceHandle")) : nullptr;
    }();
    auto* device = compositorDeviceWin();
    if (!device || !createSurfaceHandle)
        return nullptr;
    auto state = makeUnique<State>();
    state->device = device;
    device->GetImmediateContext(&state->context);
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(state->device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter))
        || FAILED(adapter->GetParent(IID_PPV_ARGS(&state->factory))))
        return nullptr;
    HANDLE handle = nullptr;
    if (FAILED(createSurfaceHandle(COMPOSITIONOBJECT_ALL_ACCESS, nullptr, &handle)) || !handle)
        return nullptr;
    state->surface = Win32Handle::adopt(handle);
    return std::unique_ptr<PageSurfaceWin>(new PageSurfaceWin(WTF::move(state)));
}

bool PageSurfaceWin::State::resize(const IntSize& newSize)
{
    static auto createImage = eglFunction<PFNEGLCREATEIMAGEKHRPROC>("eglCreateImageKHR");
    static auto imageTarget = eglFunction<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>("glEGLImageTargetTexture2DOES");
    if (newSize == size && framebuffer)
        return true;
    if (newSize.isEmpty() || !createImage || !imageTarget)
        return false;
    releaseTexture();
    size = { };

    if (swapChain) {
        if (FAILED(swapChain->ResizeBuffers(0, newSize.width(), newSize.height(), DXGI_FORMAT_UNKNOWN, 0)))
            return false;
    } else {
        DXGI_SWAP_CHAIN_DESC1 desc { };
        desc.Width = newSize.width();
        desc.Height = newSize.height();
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(factory->CreateSwapChainForCompositionSurfaceHandle(device.Get(), surface.get(), &desc, nullptr, &swapChain)))
            return false;
    }

    D3D11_TEXTURE2D_DESC desc { };
    desc.Width = newSize.width();
    desc.Height = newSize.height();
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, &texture)))
        return false;
    const EGLint attributes[] = { EGL_NONE };
    image = createImage(PlatformDisplay::sharedDisplay().eglDisplay(), EGL_NO_CONTEXT, EGL_D3D11_TEXTURE_ANGLE,
        reinterpret_cast<EGLClientBuffer>(texture.Get()), attributes);
    if (image == EGL_NO_IMAGE_KHR)
        return false;
    glGenTextures(1, &name);
    glBindTexture(GL_TEXTURE_2D, name);
    imageTarget(GL_TEXTURE_2D, image);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenRenderbuffers(1, &stencil);
    glBindRenderbuffer(GL_RENDERBUFFER, stencil);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, newSize.width(), newSize.height());
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, name, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, stencil);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, stencil);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        releaseTexture();
        return false;
    }
    size = newSize;
    return true;
}

bool PageSurfaceWin::begin(const IntSize& size)
{
    if (!m_state->resize(size))
        return false;
    glBindFramebuffer(GL_FRAMEBUFFER, m_state->framebuffer);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // Only the videos are seen through the page.
    glClearColor(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    return true;
}

bool PageSurfaceWin::present()
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glFlush();
    ComPtr<ID3D11Texture2D> buffer;
    if (FAILED(m_state->swapChain->GetBuffer(0, IID_PPV_ARGS(&buffer))))
        return false;
    m_state->context->CopyResource(buffer.Get(), m_state->texture.Get());
    return SUCCEEDED(m_state->swapChain->Present(0, 0));
}

std::optional<Win32Handle> PageSurfaceWin::takeSurface()
{
    if (std::exchange(m_state->surfaceTaken, true))
        return std::nullopt;
    return Win32Handle { m_state->surface };
}

} // namespace WebCore
