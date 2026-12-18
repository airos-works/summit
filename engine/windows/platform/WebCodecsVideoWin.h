/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#if ENABLE(WEB_CODECS)

#include "VideoDecoder.h"
#include "VideoEncoder.h"

namespace WebCore {

// WebCodecs video on Windows (#607). Decoding uses the media player's FFmpeg
// decoders (H.264, HEVC, VP8, VP9, AV1 through dav1d), with D3D11VA or NVDEC
// where the page does not prefer software. Encoding uses Windows' H.264
// encoder (a Media Foundation transform). Codecs neither has fail to be
// created, which isConfigSupported() reports.
void createWebCodecsVideoDecoderWin(const String& codecName, const VideoDecoder::Config&, VideoDecoder::CreateCallback&&, VideoDecoder::OutputCallback&&);
void createWebCodecsVideoEncoderWin(const String& codecName, const VideoEncoder::Config&, VideoEncoder::CreateCallback&&, VideoEncoder::DescriptionCallback&&, VideoEncoder::OutputCallback&&);

} // namespace WebCore

#endif // ENABLE(WEB_CODECS)
