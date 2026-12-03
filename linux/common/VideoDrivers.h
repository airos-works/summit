// Summit for Linux: video settings for the GPU the interface draws with.
//
// Pages' video goes through GStreamer in the web process, which takes these
// settings from the environment it inherits: they are set before the first
// web process starts.
#pragma once

#include <wpe/wpe-platform.h>

namespace summit::desktop {

// Mesa's nouveau (NVIDIA cards without NVIDIA's driver) shows software-decoded
// frames that GStreamer hands over as DMA-BUFs in system memory (udmabuf) as
// garbage, seconds late, and its VA-API decoders (Kepler and older, with
// NVIDIA's extracted firmware) crash the process that decodes (Mesa 26.0,
// Linux 7.0, GeForce GT 710). On nouveau, video is decoded on the CPU and
// uploaded through GL memory. SUMMIT_NOUVEAU_VIDEO=1 leaves GStreamer's
// defaults, to try a newer Mesa.
void ConfigureVideoForDisplay(WPEDisplay*);

} // namespace summit::desktop
