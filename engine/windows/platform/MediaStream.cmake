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

    # MediaRecorder (#878): air/OS's recorder with libvpx, Opus and libwebm
    # from libwebrtc's tree. H.264 and AAC for MP4 are Windows' own encoders.
    if (ENABLE_MEDIA_RECORDER)
        set(summit_libwebm "${THIRDPARTY_DIR}/libwebrtc/Source/third_party/libwebm")
        add_library(summit_webm STATIC
            "${summit_libwebm}/mkvmuxer/mkvmuxer.cc"
            "${summit_libwebm}/mkvmuxer/mkvmuxerutil.cc"
            "${summit_libwebm}/mkvmuxer/mkvwriter.cc"
        )
        target_include_directories(summit_webm PRIVATE "${summit_libwebm}")
        target_compile_options(summit_webm PRIVATE /W0)
        list(APPEND WebCore_LIBRARIES summit_webm)
        list(APPEND WebCore_SOURCES
            platform/mediarecorder/MediaRecorderPrivateHaiku.cpp
            "${SUMMIT_WINDOWS_PORT}/RecorderEncodersWin.cpp"
        )
        list(APPEND WebCore_SYSTEM_INCLUDE_DIRECTORIES
            "${summit_libwebm}"
            "${THIRDPARTY_DIR}/libwebrtc/Source/third_party/libvpx/source/libvpx"
            "${THIRDPARTY_DIR}/libwebrtc/Source/third_party/opus/src/include"
        )
        set_source_files_properties("${SUMMIT_WINDOWS_PORT}/RecorderEncodersWin.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    endif ()
endif ()
