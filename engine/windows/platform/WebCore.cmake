# Keep Summit's buffering, segmented streaming, WebM, FFT and HRTF code in
# one place. Only the decoder, audio device and presentation are Windows APIs.
set(summit_graphics "${WEBCORE_DIR}/platform/graphics/haiku")
set(summit_audio "${WEBCORE_DIR}/platform/audio/haiku")
set(summit_thirdparty "${THIRDPARTY_DIR}/libwebrtc/Source/third_party")
set(summit_webm "${summit_thirdparty}/libwebm/webm_parser")
set(summit_pffft "${summit_thirdparty}/pffft/src")

list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${SUMMIT_WINDOWS_PORT}"
    "${summit_graphics}"
    "${SUMMIT_MEDIA_ROOT}/include"
)
list(APPEND WebCore_SOURCES "${SUMMIT_WINDOWS_PORT}/WindowsTrust.cpp")
set_source_files_properties("${SUMMIT_WINDOWS_PORT}/WindowsTrust.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
list(APPEND WebCore_LIBRARIES winhttp xaudio2 "${SUMMIT_DEPS}/lib/libyuv.lib")
foreach (library avcodec avfilter avformat avutil swresample swscale)
    list(APPEND WebCore_LIBRARIES "${SUMMIT_MEDIA_ROOT}/lib/${library}.lib")
endforeach ()

if (ENABLE_MEDIA_SOURCE)
    set_source_files_properties("${SUMMIT_WINDOWS_PORT}/SummitDecoder.cpp" "${SUMMIT_WINDOWS_PORT}/SummitTempo.cpp"
        "${SUMMIT_WINDOWS_PORT}/VideoSurface.cpp"
        "${SUMMIT_WINDOWS_PORT}/MediaCapabilitiesWin.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    set(summit_parsers
        platform/graphics/haiku/DashManifestHaiku.cpp
        platform/graphics/haiku/DashPlaybackHaiku.cpp
        platform/graphics/haiku/DashResourceLoaderHaiku.cpp
        platform/graphics/haiku/FragmentedMP4ParserHaiku.cpp
        platform/graphics/haiku/HLSPlaylistHaiku.cpp
        platform/graphics/haiku/MPEGAudioParserHaiku.cpp
        platform/graphics/haiku/MPEGTSParserHaiku.cpp
        platform/graphics/haiku/WebMParserHaiku.cpp
    )
    set_source_files_properties(${summit_parsers} PROPERTIES
        COMPILE_DEFINITIONS "SUMMIT_WINDOWS_MEDIA;WEBRTC_WEBKIT_BUILD=1"
        INCLUDE_DIRECTORIES "${summit_webm}/include;${SUMMIT_DEPS}/include/opus"
        SKIP_PRECOMPILE_HEADERS ON)
    set_property(SOURCE platform/graphics/haiku/DashManifestHaiku.cpp
        platform/graphics/haiku/HLSPlaylistHaiku.cpp APPEND PROPERTY COMPILE_DEFINITIONS timegm=_mkgmtime)
    # The bounded DASH parser handles its own validation exceptions.
    set_property(SOURCE platform/graphics/haiku/DashManifestHaiku.cpp APPEND PROPERTY COMPILE_OPTIONS /EHsc)
    file(GLOB webm_sources "${summit_webm}/src/*.cc")
    set_source_files_properties(${webm_sources} PROPERTIES
        COMPILE_DEFINITIONS "WEBRTC_WEBKIT_BUILD=1"
        INCLUDE_DIRECTORIES "${summit_webm};${summit_webm}/include"
        SKIP_PRECOMPILE_HEADERS ON)
    list(APPEND WebCore_SOURCES
        ${summit_parsers} ${webm_sources}
        platform/graphics/haiku/MediaPlayerPrivateHaikuMSE.cpp
        "${SUMMIT_WINDOWS_PORT}/SummitDecoder.cpp"
        "${SUMMIT_WINDOWS_PORT}/SummitTempo.cpp"
        "${SUMMIT_WINDOWS_PORT}/VideoSurface.cpp"
        "${SUMMIT_WINDOWS_PORT}/VideoLayerWin.cpp"
        "${SUMMIT_WINDOWS_PORT}/FilePlayerWin.cpp"
        "${SUMMIT_WINDOWS_PORT}/MediaCapabilitiesWin.cpp"
    )
    # Protected media with Windows' own PlayReady (docs/encrypted-media.md).
    if (ENABLE_ENCRYPTED_MEDIA)
        set_source_files_properties("${SUMMIT_WINDOWS_PORT}/PlayReadyWin.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
        list(APPEND WebCore_SOURCES
            platform/graphics/haiku/CDMProxyHaiku.cpp
            platform/graphics/haiku/CencCryptoHaiku.cpp
            "${SUMMIT_WINDOWS_PORT}/CDMPlayReadyWin.cpp"
            "${SUMMIT_WINDOWS_PORT}/PlayReadyWin.cpp"
            "${SUMMIT_WINDOWS_PORT}/ProtectedPlaybackWin.cpp"
            "${SUMMIT_WINDOWS_PORT}/ProtectedVideoWin.cpp"
        )
        list(APPEND WebCore_LIBRARIES d3d11 propsys runtimeobject)
    endif ()
    list(APPEND WebCore_LIBRARIES "${SUMMIT_DEPS}/lib/opus.lib")
endif ()

# Video frames in memory: air/OS's VideoFrameHaiku (I420, NV12 and RGB,
# converted with libyuv, drawn with Skia). The MediaStream build adds it too.
if (ENABLE_VIDEO AND NOT ENABLE_MEDIA_STREAM)
    list(APPEND WebCore_SOURCES platform/graphics/haiku/VideoFrameHaiku.cpp)
endif ()

# WebCodecs (#607): video over the media player's FFmpeg decoders, Windows'
# H.264 encoder transform and libaom's AV1 encoder (built for AVIF), audio
# as on air/OS (FFmpeg's decoders, libopus, PCM).
if (ENABLE_WEB_CODECS)
    list(APPEND WebCore_SOURCES
        platform/audio/haiku/WebCodecsAudioHaiku.cpp
        "${SUMMIT_WINDOWS_PORT}/WebCodecsVideoWin.cpp"
    )
    list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES "${WEBCORE_DIR}/platform/audio/haiku")
    set_source_files_properties(platform/audio/haiku/WebCodecsAudioHaiku.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${SUMMIT_DEPS}/include/opus"
        SKIP_PRECOMPILE_HEADERS ON)
    set_source_files_properties("${SUMMIT_WINDOWS_PORT}/WebCodecsVideoWin.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    list(APPEND WebCore_LIBRARIES mfplat mfuuid ole32 "${SUMMIT_DEPS}/lib/opus.lib" "${SUMMIT_DEPS}/lib/aom.lib")
endif ()

if (ENABLE_WEB_AUDIO)
    set(wav "${WEBCORE_DIR}/platform/audio/resources/Composite.wav")
    set(hrtf "${WebCore_DERIVED_SOURCES_DIR}/HaikuHRTFComposite.h")
    if (NOT EXISTS "${hrtf}" OR "${wav}" IS_NEWER_THAN "${hrtf}")
        file(READ "${wav}" samples HEX)
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," samples "${samples}")
        file(WRITE "${hrtf}" "static const unsigned char hrtfCompositeWav[] = {${samples}};\n")
        unset(samples)
    endif ()
    list(APPEND WebCore_SOURCES
        platform/audio/haiku/AudioBusHaiku.cpp
        platform/audio/haiku/FFTFrameHaiku.cpp
        "${summit_pffft}/pffft.c"
        "${SUMMIT_WINDOWS_PORT}/AudioWin.cpp"
    )
    set_source_files_properties(platform/audio/haiku/FFTFrameHaiku.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${summit_pffft}")
    set_source_files_properties("${summit_pffft}/pffft.c" PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_DEFINITIONS _USE_MATH_DEFINES)
endif ()

# Use the same embedded PDF.js application and restricted resource loader.
if (ENABLE_PDFJS)
    include(${THIRDPARTY_DIR}/pdfjs/PdfJSFiles.cmake)
    set(HaikuPDFJSExtras ${WEBCORE_DIR}/Modules/pdfjs-extras/haiku)
    set(HaikuPDFJSResources ${WebCore_DERIVED_SOURCES_DIR}/PDFJSResourcesHaiku.cpp)
    add_custom_command(OUTPUT ${HaikuPDFJSResources}
        COMMAND ${PYTHON_EXECUTABLE} ${TOOLS_DIR}/Scripts/generate-pdfjs-haiku-resources.py
            --pdfjs ${THIRDPARTY_DIR}/pdfjs --extras ${HaikuPDFJSExtras} --output ${HaikuPDFJSResources}
        DEPENDS ${TOOLS_DIR}/Scripts/generate-pdfjs-haiku-resources.py ${PdfJSFiles}
            ${THIRDPARTY_DIR}/pdfjs/PdfJSFiles.cmake
            ${HaikuPDFJSExtras}/configuration.js ${HaikuPDFJSExtras}/content-script.js ${HaikuPDFJSExtras}/style.css
        VERBATIM)
    list(APPEND WebCore_SOURCES loader/haiku/ResourceLoaderHaiku.cpp ${HaikuPDFJSResources})
    list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES ${WEBCORE_DIR}/loader/haiku)
endif ()

if (ENABLE_MEDIA_STREAM)
    include("${SUMMIT_WINDOWS_PORT}/MediaStream.cmake")
endif ()
