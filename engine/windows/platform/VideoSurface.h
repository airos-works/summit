/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

struct AVFrame;

namespace SummitMedia {

// A picture the GPU process can open. The id names one texture for as long
// as this process lives; the handle's value may be used again.
struct SharedPicture {
    uint64_t id { 0 };
    uint64_t handle { 0 };
    int width { 0 };
    int height { 0 };
    // Protected video: the id is one of ProtectedVideosWin's, with no handle.
    bool isProtected { false };
};

// Pictures that never leave the GPU. The video processor converts a D3D11VA
// frame to BGRA in one of three shared textures, and the compositor draws
// that texture. Without this each frame is read back, converted, painted into
// the page and uploaded again, which takes most of a small CPU at 1080p60.
//
// convert() and publish() run on the decoder's thread, take() and read() on
// any. Decoder surfaces are never kept.
class VideoSurface {
public:
    VideoSurface();
    ~VideoSurface();
    VideoSurface(const VideoSurface&) = delete;
    VideoSurface& operator=(const VideoSurface&) = delete;

    // False when this frame or adapter can't: read the frame back instead.
    bool convert(const AVFrame&);
    // The converted picture is the one to show now.
    void publish();
    // The picture to show, for the compositor.
    std::optional<SharedPicture> take();
    // The UI reads the shown picture. The worker can read the next one
    // between convert() and publish(), using the same BGRA conversion.
    enum class Picture { Shown, Pending };
    bool read(Picture, std::span<uint8_t>, int width, int height);
    // Keeps only the picture to show.
    void trim();

    // The GPU process could not open pictures, for example because it runs
    // on another adapter. After a few in a row no more are made.
    static void compositorResult(bool opened);
    static bool available();

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace SummitMedia
