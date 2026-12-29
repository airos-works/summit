/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include "VideoSurface.h"
#include <optional>
#include <wtf/Function.h>
#include <wtf/TZoneMalloc.h>
#include <wtf/Vector.h>

// WebKit sees WebCore's headers under their framework name only.
#if __has_include("TextureMapperPlatformLayer.h")
#include "TextureMapperPlatformLayer.h"
#else
#include <WebCore/TextureMapperPlatformLayer.h>
#endif

struct ID3D11Device;

namespace WebCore {

// A video's pictures on their way to the compositor. The player owns one in
// the web process and gives it to the video's GraphicsLayer, which sends the
// newest picture with its next update.
class VideoLayerWin final : public TextureMapperPlatformLayer {
    WTF_MAKE_TZONE_ALLOCATED(VideoLayerWin);
public:
    using Source = Function<std::optional<SummitMedia::SharedPicture>()>;

    explicit VideoLayerWin(Source&&);
    ~VideoLayerWin();

    std::optional<SummitMedia::SharedPicture> take() { return m_source(); }
    void pictureChanged();
    void attach(Client& client) { setClient(&client); }
    void detach(Client& client)
    {
        // The video may have moved to another layer already.
        if (this->client() == &client)
            setClient(nullptr);
    }

    bool isVideoLayerWin() const final { return true; }
    void paintToTextureMapper(TextureMapper&, const FloatRect&, const TransformationMatrix&, float) final { }

private:
    Source m_source;
};

// The same pictures in the GPU process, on the compositor's thread and with
// its GL context current.
class SharedVideoLayerWin final : public TextureMapperPlatformLayer {
    WTF_MAKE_TZONE_ALLOCATED_EXPORT(SharedVideoLayerWin, WEBCORE_EXPORT);
public:
    WEBCORE_EXPORT SharedVideoLayerWin();
    WEBCORE_EXPORT ~SharedVideoLayerWin();

    // False if the picture can't be opened here. The last one stays.
    WEBCORE_EXPORT bool setPicture(const SummitMedia::SharedPicture&);

    // A picture hides what is under it, which then need not be drawn.
    bool coversTargetOpaquelyHaiku() override { return !m_textures.isEmpty(); }
    WEBCORE_EXPORT void paintToTextureMapper(TextureMapper&, const FloatRect&, const TransformationMatrix&, float) final;

private:
    struct Texture;
    static std::unique_ptr<Texture> open(const SummitMedia::SharedPicture&);

    // Newest last.
    Vector<std::unique_ptr<Texture>, 3> m_textures;
};

// The device ANGLE draws with, or null.
ID3D11Device* compositorDeviceWin();

// Gives back what the compositor no longer uses. On the compositor's thread.
WEBCORE_EXPORT void releaseCompositorMemoryWin();

} // namespace WebCore
