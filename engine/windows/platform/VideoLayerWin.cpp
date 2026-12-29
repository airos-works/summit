/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"
#include "VideoLayerWin.h"

#include "FloatRect.h"
#include "PlatformDisplay.h"
#include "TextureMapper.h"
#include "TextureMapperFlags.h"
#include "TextureMapperGLHeaders.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <d3d11_1.h>
#include <dxgi1_3.h>
#include <wrl/client.h>
#include <wtf/TZoneMallocInlines.h>

using Microsoft::WRL::ComPtr;

namespace WebCore {

WTF_MAKE_TZONE_ALLOCATED_IMPL(VideoLayerWin);
WTF_MAKE_TZONE_ALLOCATED_IMPL(SharedVideoLayerWin);

VideoLayerWin::VideoLayerWin(Source&& source)
    : m_source(WTF::move(source))
{
}

VideoLayerWin::~VideoLayerWin()
{
    if (client())
        client()->platformLayerWillBeDestroyed();
}

void VideoLayerWin::pictureChanged()
{
    if (client())
        client()->setPlatformLayerNeedsDisplay();
}

template<typename F> static F function(const char* name)
{
    return reinterpret_cast<F>(eglGetProcAddress(name));
}

struct SharedVideoLayerWin::Texture {
    WTF_DEPRECATED_MAKE_STRUCT_FAST_ALLOCATED(Texture);

    ~Texture()
    {
        if (name)
            glDeleteTextures(1, &name);
        if (image != EGL_NO_IMAGE_KHR) {
            static auto destroyImage = function<PFNEGLDESTROYIMAGEKHRPROC>("eglDestroyImageKHR");
            destroyImage(PlatformDisplay::sharedDisplay().eglDisplay(), image);
        }
    }

    SummitMedia::SharedPicture picture;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<IDXGIKeyedMutex> mutex;
    EGLImageKHR image { EGL_NO_IMAGE_KHR };
    GLuint name { 0 };
};

SharedVideoLayerWin::SharedVideoLayerWin() = default;

SharedVideoLayerWin::~SharedVideoLayerWin()
{
    if (client())
        client()->platformLayerWillBeDestroyed();
}

// The device ANGLE draws with, if it draws with Direct3D 11.
ID3D11Device* compositorDeviceWin()
{
    static ID3D11Device* device = []() -> ID3D11Device* {
        auto queryDisplay = function<PFNEGLQUERYDISPLAYATTRIBEXTPROC>("eglQueryDisplayAttribEXT");
        auto queryDevice = function<PFNEGLQUERYDEVICEATTRIBEXTPROC>("eglQueryDeviceAttribEXT");
        EGLAttrib eglDevice = 0, d3dDevice = 0;
        if (!queryDisplay || !queryDevice
            || !queryDisplay(PlatformDisplay::sharedDisplay().eglDisplay(), EGL_DEVICE_EXT, &eglDevice)
            || !queryDevice(reinterpret_cast<EGLDeviceEXT>(eglDevice), EGL_D3D11_DEVICE_ANGLE, &d3dDevice))
            return nullptr;
        return reinterpret_cast<ID3D11Device*>(d3dDevice);
    }();
    return device;
}

void releaseCompositorMemoryWin()
{
    auto* device = compositorDeviceWin();
    if (!device)
        return;
    // Direct3D destroys what was let go of at its next flush, which with
    // nothing to draw does not come: a closed or hidden tab's layers and
    // window surface kept their 50 MB or more.
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    context->Flush();
    ComPtr<IDXGIDevice3> dxgiDevice;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))))
        dxgiDevice->Trim();
}

std::unique_ptr<SharedVideoLayerWin::Texture> SharedVideoLayerWin::open(const SummitMedia::SharedPicture& picture)
{
    static auto createImage = function<PFNEGLCREATEIMAGEKHRPROC>("eglCreateImageKHR");
    static auto imageTarget = function<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>("glEGLImageTargetTexture2DOES");
    auto* device = compositorDeviceWin();
    if (!device || !createImage || !imageTarget)
        return nullptr;
    auto result = makeUnique<Texture>();
    result->picture = picture;
    // The handle comes from a web process: check what it names.
    if (FAILED(device->OpenSharedResource(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(picture.handle)), IID_PPV_ARGS(&result->texture)))
        || FAILED(result->texture.As(&result->mutex)))
        return nullptr;
    D3D11_TEXTURE2D_DESC desc;
    result->texture->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || desc.ArraySize != 1 || desc.SampleDesc.Count != 1
        || desc.Width != static_cast<UINT>(picture.width) || desc.Height != static_cast<UINT>(picture.height))
        return nullptr;
    const EGLint attributes[] = { EGL_NONE };
    result->image = createImage(PlatformDisplay::sharedDisplay().eglDisplay(), EGL_NO_CONTEXT, EGL_D3D11_TEXTURE_ANGLE,
        reinterpret_cast<EGLClientBuffer>(result->texture.Get()), attributes);
    if (result->image == EGL_NO_IMAGE_KHR)
        return nullptr;
    glGenTextures(1, &result->name);
    glBindTexture(GL_TEXTURE_2D, result->name);
    imageTarget(GL_TEXTURE_2D, result->image);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return result;
}

bool SharedVideoLayerWin::setPicture(const SummitMedia::SharedPicture& picture)
{
    std::unique_ptr<Texture> texture;
    auto index = m_textures.findIf([&](auto& other) { return other->picture.id == picture.id; });
    if (index != notFound) {
        texture = WTF::move(m_textures[index]);
        m_textures.removeAt(index);
    } else {
        texture = open(picture);
        if (!texture)
            return false;
        // The player replaces all its textures when the size changes.
        m_textures.removeAllMatching([&](auto& other) {
            return other->picture.width != picture.width || other->picture.height != picture.height;
        });
        if (m_textures.size() >= 3)
            m_textures.removeAt(0);
    }
    m_textures.append(WTF::move(texture));
    return true;
}

void SharedVideoLayerWin::paintToTextureMapper(TextureMapper& textureMapper, const FloatRect& target, const TransformationMatrix& matrix, float opacity)
{
    if (m_textures.isEmpty())
        return;
    auto& texture = *m_textures.last();
    // The web process holds it only while it issues one conversion. The GPU
    // then waits for that conversion, not this thread.
    auto result = texture.mutex->AcquireSync(0, 100);
    if (result != S_OK && result != static_cast<HRESULT>(WAIT_ABANDONED))
        return;
    textureMapper.drawTexture(texture.name, { }, target, matrix, opacity);
    texture.mutex->ReleaseSync(0);
}

} // namespace WebCore
