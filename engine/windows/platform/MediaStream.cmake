# Camera, microphone and screen capture, WebRTC and the player for
# MediaStreams. The video frames, the libwebrtc glue, voice processing and
# the stream player are air/OS's (docs/webrtc.md). Devices, capture and
# sound output use Windows APIs (CaptureWin.cpp, AudioMediaStreamTrackRendererWin.cpp).
list(APPEND WebCore_SOURCES
    platform/graphics/haiku/MediaPlayerPrivateMediaStreamHaiku.cpp
    platform/graphics/haiku/VideoFrameHaiku.cpp
    platform/mediastream/haiku/MockRealtimeSourcesHaiku.cpp
    "${SUMMIT_WINDOWS_PORT}/AudioMediaStreamTrackRendererWin.cpp"
    "${SUMMIT_WINDOWS_PORT}/CaptureWin.cpp"
)
if (ENABLE_WEB_AUDIO)
    list(APPEND WebCore_SOURCES platform/mediastream/haiku/MediaStreamTrackAudioSourceProviderHaiku.cpp)
endif ()
list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBCORE_DIR}/platform/audio/haiku"
    "${WEBCORE_DIR}/platform/mediastream/haiku"
)
list(APPEND WebCore_LIBRARIES mf mfplat mfreadwrite mfuuid ole32 cfgmgr32 dwmapi)
set_source_files_properties("${SUMMIT_WINDOWS_PORT}/CaptureWin.cpp" "${SUMMIT_WINDOWS_PORT}/AudioMediaStreamTrackRendererWin.cpp"
    PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

if (USE_LIBWEBRTC)
    list(APPEND WebCore_SOURCES
        platform/mediastream/haiku/HaikuVoiceProcessing.cpp
        platform/mediastream/libwebrtc/haiku/LibWebRTCHaiku.cpp
        "${SUMMIT_WINDOWS_PORT}/LibWebRTCCodecsWin.cpp"
    )
    list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
        "${WEBCORE_DIR}/platform/mediastream/libwebrtc/haiku"
    )
    list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
        platform/mediastream/libwebrtc/haiku/LibWebRTCProviderHaiku.h
    )
    # libwebrtc is linked into WebKit with its own libyuv, Opus and PFFFT.
    # The engine uses those copies: the DLLs' import thunks would clash with
    # the same C symbols in the static library.
    list(REMOVE_ITEM WebCore_LIBRARIES "${SUMMIT_DEPS}/lib/libyuv.lib" "${SUMMIT_DEPS}/lib/opus.lib")
    list(REMOVE_ITEM WebCore_SOURCES "${summit_pffft}/pffft.c")
    add_definitions(-DLIBYUV_API=)
endif ()
