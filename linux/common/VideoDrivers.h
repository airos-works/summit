// Summit for Linux: video and painting settings for the GPU the interface
// draws with.
//
// Pages' video goes through GStreamer in the web process, which takes these
// settings from the environment it inherits: they are set before the first
// web process starts.
//
// With NVIDIA's own driver, pages are painted on the CPU: on a Tesla P4,
// MotionMark scored higher painting on the CPU in 8 of 9 paired runs (medians
// 1729 against 1429; Suits about 2.5 times, Multiply 1.3 times) and scrolling
// was the same (#687). Compositing stays on the GPU. Mesa's drivers keep GPU
// painting.
//
// Without a GPU, OpenGL is Mesa's software renderer. Painting pages through it
// needs a GL context and shaders of its own in every web process, which
// painting them with Skia on the CPU does without (#753).
#pragma once

#include "core/VideoCodecHelp.h"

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

// Fedora's (and openSUSE's) libopenh264 is by default noopenh264, a stand-in
// that decodes nothing: every decoder it is asked for fails. GStreamer still
// lists openh264dec, so the engine told sites that it plays H.264, and their
// videos ran with sound over a black picture (reddit.com).
// ConfigureVideoForDisplay takes the elements out, so that sites which also
// have VP9 or AV1 send those; VideoCodecs offers the real library.
//
// Whether the system's library is the stand-in. It is asked for a decoder:
// both export the same functions and the same version. The AppImage carries
// a library of its own.
bool OpenH264IsStandIn();
// The formats GStreamer has a decoder for that Summit uses, the hardware's or
// a library's. Loads GStreamer and its plug-ins: for a process of its own
// (VideoCodecs.h).
summit::videocodecs::Codecs FindVideoDecoders();
// This program runs from an AppImage.
bool InAppImage();

} // namespace summit::desktop
