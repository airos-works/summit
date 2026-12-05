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
// garbage, seconds late: on nouveau, frames reach the engine through GL
// memory (these cards decode only H.264, MPEG-2 and VC-1, so VP9 and AV1 are
// always decoded on the CPU). Their VA-API decoders (Kepler and older, with
// NVIDIA's extracted firmware) need fixes that no distribution has yet (Linux
// 7.4 for one of two kernel fixes, Mesa after 26.0: docs/linux.md); without
// them they fault the GPU and crash the process that decodes. So video is
// decoded on the CPU; SUMMIT_NOUVEAU_VIDEO=1 uses the VA-API decoders.
//
// GStreamer records what each plug-in offers in a registry that, by default,
// every GStreamer application of the user shares (~/.cache/gstreamer-1.0). A
// plug-in that asks the hardware when it loads registers nothing when that
// fails, and the registry keeps the result until the plug-in's file changes:
// NVIDIA's decoders (nvcodec) found no GPU in the web process sandbox until
// the engine gave it /dev/nvidia-uvm, which CUDA needs, and the registry
// written there left them out of every application. Summit keeps its own
// registry (~/.cache/summit/gstreamer-1.0; a set GST_REGISTRY wins).
void ConfigureVideoForDisplay(WPEDisplay*);

} // namespace summit::desktop
