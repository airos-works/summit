/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// WebRTC's video codecs on Windows (#606): libwebrtc's own (VP8, VP9), as
// air/OS has them without its system's FFmpeg and OpenH264.
#include "config.h"
#include "LibWebRTCH264DecoderHaiku.h"

#if USE(LIBWEBRTC) && PLATFORM(WIN)

#include "LibWebRTCMacros.h"

WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_BEGIN
#include <webrtc/api/video_codecs/builtin_video_decoder_factory.h>
#include <webrtc/api/video_codecs/builtin_video_encoder_factory.h>
#include <webrtc/api/video_codecs/video_decoder_factory.h>
#include <webrtc/api/video_codecs/video_encoder_factory.h>
WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_END

namespace WebCore {

std::unique_ptr<webrtc::VideoDecoderFactory> createVideoDecoderFactoryHaiku()
{
    return webrtc::CreateBuiltinVideoDecoderFactory();
}

std::unique_ptr<webrtc::VideoEncoderFactory> createVideoEncoderFactoryHaiku()
{
    return webrtc::CreateBuiltinVideoEncoderFactory();
}

} // namespace WebCore

#endif // USE(LIBWEBRTC) && PLATFORM(WIN)
