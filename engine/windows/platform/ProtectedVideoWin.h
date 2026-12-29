/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <memory>
#include <optional>
#include <wtf/TZoneMalloc.h>
#include <wtf/win/Win32Handle.h>

// WebKit sees WebCore's headers under their framework name only.
#if __has_include("TextureMapperPlatformLayer.h")
#include "FloatRect.h"
#include "IntSize.h"
#include "TextureMapperPlatformLayer.h"
#else
#include <WebCore/FloatRect.h>
#include <WebCore/IntSize.h>
#include <WebCore/TextureMapperPlatformLayer.h>
#endif

// Protected video (#1059). Windows shows its pictures only through a surface
// that the desktop's compositor reads: no texture and no copy of them exists
// that a page could be drawn with. So while a page has such a video, the page
// is drawn into a surface of its own with a hole for the video, and the
// browser's window shows the video's surface under the page's.
namespace WebCore {

// In the web process, on its main thread: the surfaces of its videos.
class ProtectedVideosWin {
public:
    static uint64_t add(Win32Handle&&, const IntSize&);
    static void remove(uint64_t);
    // A copy of the handle, to send to the browser.
    WEBCORE_EXPORT static std::optional<Win32Handle> surface(uint64_t);
};

// In the GPU process, on the compositor's thread: the hole.
class ProtectedVideoLayerWin final : public TextureMapperPlatformLayer {
    WTF_MAKE_TZONE_ALLOCATED_EXPORT(ProtectedVideoLayerWin, WEBCORE_EXPORT);
public:
    WEBCORE_EXPORT ProtectedVideoLayerWin(uint64_t id, const IntSize&);
    WEBCORE_EXPORT ~ProtectedVideoLayerWin();

    uint64_t id() const { return m_id; }
    const IntSize& size() const { return m_size; }

    // Before a frame: whether it goes to a surface with the video under it.
    // Elsewhere, as in a picture of the page, the video is black.
    void prepare(bool showsVideo)
    {
        m_showsVideo = showsVideo;
        m_rect = std::nullopt;
    }
    // After it: where the video is, if it was drawn at all.
    const std::optional<FloatRect>& rect() const { return m_rect; }

    bool coversTargetOpaquelyHaiku() override { return true; }
    WEBCORE_EXPORT void paintToTextureMapper(TextureMapper&, const FloatRect&, const TransformationMatrix&, float) final;

private:
    const uint64_t m_id;
    const IntSize m_size;
    bool m_showsVideo { false };
    std::optional<FloatRect> m_rect;
};

// In the GPU process, with the compositor's GL context current: the page's
// own surface.
class PageSurfaceWin {
    WTF_MAKE_TZONE_ALLOCATED_EXPORT(PageSurfaceWin, WEBCORE_EXPORT);
public:
    WEBCORE_EXPORT static std::unique_ptr<PageSurfaceWin> create();
    WEBCORE_EXPORT ~PageSurfaceWin();

    // Makes it GL's framebuffer. Its first row is the page's top.
    WEBCORE_EXPORT bool begin(const IntSize&);
    WEBCORE_EXPORT bool present();
    // A copy of the handle, the first time it is asked for.
    WEBCORE_EXPORT std::optional<Win32Handle> takeSurface();

private:
    struct State;
    explicit PageSurfaceWin(std::unique_ptr<State>&&);
    std::unique_ptr<State> m_state;
};

} // namespace WebCore
