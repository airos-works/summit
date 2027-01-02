# The engine code that needs neither WebKit nor Haiku: the media parsers and
# players, encrypted media, Bluetooth and extension signatures; with WTF alone,
# extensions' blocking rules. Always with
# the sanitizers, and with assert, which these tests use.
#   tools/ci/engine-sources.sh .cache/engine-tests
#   cmake -S tests/engine -B build-engine -G Ninja && ninja -C build-engine
#   ctest --test-dir build-engine
# Needs FFmpeg 6 (as Haiku has; Ubuntu 24.04), libxml2, OpenSSL, libbrotli, libopus, ICU, Ruby and
# Python's cryptography. -DSUMMIT_FUZZ=ON (Clang) also builds engine_fuzz.
cmake_minimum_required(VERSION 3.25)
project(SummitEngineTests CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(SUMMIT_FUZZ "Build engine_fuzz with libFuzzer (Clang)" OFF)
get_filename_component(SUMMIT ${CMAKE_SOURCE_DIR}/../.. ABSOLUTE)
set(ENGINE_SOURCES ${SUMMIT}/.cache/engine-tests CACHE PATH "What tools/ci/engine-sources.sh wrote")
set(WEBKIT ${ENGINE_SOURCES}/WebKit)
set(MEDIA ${WEBKIT}/Source/WebCore/platform/graphics/haiku)
set(BLUETOOTH ${WEBKIT}/Source/WebCore/platform/bluetooth/haiku)
set(CRX ${WEBKIT}/Source/WebKit/UIProcess/Extensions/haiku)
set(THIRD_PARTY ${WEBKIT}/Source/ThirdParty/libwebrtc/Source/third_party)

find_package(OpenSSL REQUIRED)
find_package(LibXml2 REQUIRED)
find_package(Python3 REQUIRED)

add_compile_options(-O1 -g -UNDEBUG -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
add_link_options(-fsanitize=address,undefined)
if(SUMMIT_FUZZ)
    add_compile_options(-fsanitize=fuzzer-no-link)
endif()

file(GLOB LIBWEBM ${THIRD_PARTY}/libwebm/webm_parser/src/*.cc)
list(FILTER LIBWEBM EXCLUDE REGEX "_test\\.cc$")
add_library(engine_media STATIC
    ${MEDIA}/CencCryptoHaiku.cpp
    ${MEDIA}/DashManifestHaiku.cpp
    ${MEDIA}/DashPlaybackHaiku.cpp
    ${MEDIA}/FragmentedMP4ParserHaiku.cpp
    ${MEDIA}/HLSPlaylistHaiku.cpp
    ${MEDIA}/MPEGAudioParserHaiku.cpp
    ${MEDIA}/MPEGTSParserHaiku.cpp
    ${MEDIA}/WebMParserHaiku.cpp
    ${LIBWEBM})
target_compile_definitions(engine_media PUBLIC WEBRTC_WEBKIT_BUILD=1)
# As the engine ships libwebm. Its assertions do not hold for all input; it
# refuses such files right after.
set_source_files_properties(${LIBWEBM} PROPERTIES COMPILE_OPTIONS -DNDEBUG)
target_include_directories(engine_media PUBLIC ${MEDIA} ${SUMMIT}/vendor
    PRIVATE ${THIRD_PARTY}/libwebm/webm_parser ${THIRD_PARTY}/libwebm/webm_parser/include ${THIRD_PARTY}/opus/src/include)
target_link_libraries(engine_media PUBLIC OpenSSL::Crypto LibXml2::LibXml2 opus ${CMAKE_DL_LIBS})

add_library(engine_brotli INTERFACE)
target_include_directories(engine_brotli INTERFACE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/Modules/compression)
target_link_libraries(engine_brotli INTERFACE brotlienc brotlidec brotlicommon)

add_library(engine_bluetooth STATIC
    ${BLUETOOTH}/BluetoothATTClientHaiku.cpp
    ${BLUETOOTH}/BluetoothGATTHaiku.cpp
    ${BLUETOOTH}/BluetoothTypesHaiku.cpp)
target_include_directories(engine_bluetooth PUBLIC ${BLUETOOTH})

# WTF, for the translation of an extension's blocking rules. The rest of
# WebKit is not there. engine_fuzz doesn't use it.
if(NOT SUMMIT_FUZZ)
set(WTF ${WEBKIT}/Source/WTF)
set(CONTENT_EXTENSIONS ${WEBKIT}/Source/WebCore/contentextensions)
set(WTF_DERIVED ${CMAKE_BINARY_DIR}/wtf-derived)
find_program(RUBY ruby REQUIRED)
file(MAKE_DIRECTORY ${WTF_DERIVED}/wtf/text)
add_custom_command(OUTPUT ${WTF_DERIVED}/wtf/text/AtomStrings.h ${WTF_DERIVED}/AtomStringsData.h
    DEPENDS ${WTF}/wtf/text/AtomStrings.yaml ${WTF}/Scripts/GenerateAtomStrings.rb
    COMMAND ${RUBY} ${WTF}/Scripts/GenerateAtomStrings.rb --input ${WTF}/wtf/text/AtomStrings.yaml
        --header ${WTF_DERIVED}/wtf/text/AtomStrings.h --data ${WTF_DERIVED}/AtomStringsData.h)
file(GLOB WTF_SOURCES ${WTF}/wtf/*.cpp ${WTF}/wtf/dtoa/*.cc ${WTF}/wtf/text/*.cpp ${WTF}/wtf/text/icu/*.cpp ${WTF}/wtf/unicode/*.cpp ${WTF}/wtf/unicode/icu/*.cpp
    ${WTF}/wtf/threads/*.cpp)
file(GLOB BMALLOC_SOURCES ${WEBKIT}/Source/bmalloc/bmalloc/*.cpp)
set_source_files_properties(${BMALLOC_SOURCES} PROPERTIES INCLUDE_DIRECTORIES ${WEBKIT}/Source/bmalloc/bmalloc)
add_library(engine_wtf STATIC ${WTF_SOURCES} ${BMALLOC_SOURCES}
    ${WTF}/wtf/generic/MainThreadGeneric.cpp
    ${WTF}/wtf/generic/RunLoopGeneric.cpp
    ${WTF}/wtf/generic/WorkQueueGeneric.cpp
    ${WTF}/wtf/linux/HighPriorityThreads.cpp
    ${WTF}/wtf/posix/CPUTimePOSIX.cpp
    ${WTF}/wtf/posix/OSAllocatorPOSIX.cpp
    ${WTF}/wtf/posix/ThreadingPOSIX.cpp
    ${WTF}/wtf/text/unix/TextBreakIteratorInternalICUUnix.cpp
    ${WTF}/wtf/unix/LanguageUnix.cpp
    ${WTF_DERIVED}/wtf/text/AtomStrings.h)
target_include_directories(engine_wtf PUBLIC ${CMAKE_SOURCE_DIR}/wtf ${WTF_DERIVED} ${WTF} ${WEBKIT}/Source/bmalloc ${WEBKIT}/Source/bmalloc/libpas/src/libpas)
target_compile_definitions(engine_wtf PUBLIC BUILDING_JSCONLY__=1 BUILDING_WITH_CMAKE=1 HAVE_CONFIG_H=1 USE_SYSTEM_MALLOC=1 BENABLE_LIBPAS=0 PRIVATE BUILDING_WTF)
# As WebKit is built; the sanitizers' undefined behaviour checks are for the files under test. WTF copies
# nothing from null pointers in many places.
target_compile_options(engine_wtf PUBLIC -fno-strict-aliasing -fno-sanitize=nonnull-attribute PRIVATE -w -fno-sanitize=undefined)
target_link_libraries(engine_wtf PUBLIC icui18n icuuc icudata atomic pthread ${CMAKE_DL_LIBS})

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/webkit-headers)
file(CREATE_LINK ${CONTENT_EXTENSIONS} ${CMAKE_BINARY_DIR}/webkit-headers/WebCore SYMBOLIC)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/webkit-headers/JavaScriptCore)
file(GLOB YARR_HEADERS ${WEBKIT}/Source/JavaScriptCore/yarr/*.h)
foreach(header ${YARR_HEADERS} ${WEBKIT}/Source/JavaScriptCore/runtime/JSExportMacros.h)
    get_filename_component(name ${header} NAME)
    file(CREATE_LINK ${header} ${CMAKE_BINARY_DIR}/webkit-headers/JavaScriptCore/${name} SYMBOLIC)
endforeach()
add_library(engine_extension_rules STATIC
    ${CRX}/WebExtensionDeclarativeNetRequestRulesHaiku.cpp
    ${CRX}/WebExtensionDeclarativeNetRequestURLFilter.cpp
    ${CONTENT_EXTENSIONS}/CombinedFiltersAlphabet.cpp
    ${CONTENT_EXTENSIONS}/CombinedURLFilters.cpp
    ${CONTENT_EXTENSIONS}/NFA.cpp
    ${CONTENT_EXTENSIONS}/URLFilterParser.cpp
    wtf/YarrUnicodeProperties.cpp)
target_include_directories(engine_extension_rules PUBLIC ${CRX} ${CONTENT_EXTENSIONS} ${CMAKE_BINARY_DIR}/webkit-headers)
target_compile_definitions(engine_extension_rules PUBLIC WEBCORE_EXPORT=)
target_compile_options(engine_extension_rules PRIVATE -w)
target_link_libraries(engine_extension_rules PUBLIC engine_wtf)
endif()

add_library(engine_crx STATIC ${CRX}/WebExtensionCRXHaiku.cpp)
target_include_directories(engine_crx PUBLIC ${CRX} ${SUMMIT}/vendor PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(engine_crx PUBLIC OpenSSL::Crypto)

enable_testing()
set(FIXTURES ${CMAKE_BINARY_DIR}/fixtures)

# engine_test(NAME SOURCE LIBRARY [arguments...])
function(engine_test name source library)
    add_executable(engine_${name}_tests ${SUMMIT}/tests/${source}.cpp)
    target_link_libraries(engine_${name}_tests PRIVATE ${library})
    add_test(NAME engine_${name} COMMAND engine_${name}_tests ${ARGN})
endfunction()
# Media the tests read, made once by a script of this repository.
function(engine_fixture name script)
    add_test(NAME engine_fixture_${name} COMMAND ${Python3_EXECUTABLE} ${SUMMIT}/tools/${script} ${ARGN})
    set_tests_properties(engine_fixture_${name} PROPERTIES FIXTURES_SETUP ${name})
endfunction()

add_executable(engine_canvas_display_tests ${SUMMIT}/tests/EngineCanvasDisplayPixels.cpp)
target_include_directories(engine_canvas_display_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/platform/graphics)
add_test(NAME engine_canvas_display COMMAND engine_canvas_display_tests)

add_executable(engine_canvas_snapshot_tests ${SUMMIT}/tests/EngineCanvasSnapshots.cpp)
target_include_directories(engine_canvas_snapshot_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/platform/graphics)
add_test(NAME engine_canvas_snapshot COMMAND engine_canvas_snapshot_tests)

add_executable(engine_worker_webgl_tests ${SUMMIT}/tests/EngineWorkerWebGLFrames.cpp)
target_include_directories(engine_worker_webgl_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebKit/GPUProcess/graphics)
add_test(NAME engine_worker_webgl COMMAND engine_worker_webgl_tests)

add_executable(engine_webgl_uniform_tests ${SUMMIT}/tests/EngineWebGLFloatUniforms.cpp)
target_include_directories(engine_webgl_uniform_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebKit/Shared)
add_test(NAME engine_webgl_uniform COMMAND engine_webgl_uniform_tests)

add_executable(engine_canvas_bitmap_tests ${SUMMIT}/tests/EngineCanvasDisplayBitmaps.cpp)
target_include_directories(engine_canvas_bitmap_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebKit/Shared)
add_test(NAME engine_canvas_bitmap COMMAND engine_canvas_bitmap_tests)

add_executable(engine_fingerprinting_capabilities_tests ${SUMMIT}/tests/EngineFingerprintingCapabilities.cpp)
target_include_directories(engine_fingerprinting_capabilities_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/page)
add_test(NAME engine_fingerprinting_capabilities COMMAND engine_fingerprinting_capabilities_tests)

add_executable(engine_canvas_noise_tests ${SUMMIT}/tests/EngineCanvasNoisePixels.cpp)
target_include_directories(engine_canvas_noise_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/html)
add_test(NAME engine_canvas_noise COMMAND engine_canvas_noise_tests)

add_executable(engine_canvas_readbacks_tests ${SUMMIT}/tests/EngineCanvasReadbacks.cpp)
target_include_directories(engine_canvas_readbacks_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/html/canvas)
add_test(NAME engine_canvas_readbacks COMMAND engine_canvas_readbacks_tests)

add_executable(engine_readback_rows_tests ${SUMMIT}/tests/EngineReadbackRows.cpp)
target_include_directories(engine_readback_rows_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebKit/Shared/haiku)
add_test(NAME engine_readback_rows COMMAND engine_readback_rows_tests)

add_executable(engine_texture_upload_tests ${SUMMIT}/tests/EngineTextureUpload.cpp)
target_include_directories(engine_texture_upload_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/platform/graphics/egl)
add_test(NAME engine_texture_upload COMMAND engine_texture_upload_tests)

add_executable(engine_tile_upload_tests ${SUMMIT}/tests/EngineTileUpload.cpp)
target_include_directories(engine_tile_upload_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/platform/graphics/texmap/coordinated)
add_test(NAME engine_tile_upload COMMAND engine_tile_upload_tests)

add_executable(engine_video_color_matrix_tests ${SUMMIT}/tests/EngineVideoColorMatrix.cpp)
target_include_directories(engine_video_color_matrix_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/WebCore/platform/graphics/texmap/coordinated)
add_test(NAME engine_video_color_matrix COMMAND engine_video_color_matrix_tests)

add_executable(engine_video_sequence_tests ${SUMMIT}/tests/EngineVideoSequence.cpp)
target_include_directories(engine_video_sequence_tests PRIVATE ${CMAKE_SOURCE_DIR} ${MEDIA})
add_test(NAME engine_video_sequence COMMAND engine_video_sequence_tests ${CMAKE_SOURCE_DIR}/corpus/video-sequence)

add_executable(engine_playback_quality_tests ${SUMMIT}/tests/EnginePlaybackQuality.cpp)
add_test(NAME engine_playback_quality COMMAND engine_playback_quality_tests)

add_executable(engine_mdns_tests ${SUMMIT}/tests/EngineMDNS.cpp)
add_test(NAME engine_mdns COMMAND engine_mdns_tests)

add_executable(engine_footprint_tests ${SUMMIT}/tests/EngineFootprintPolicy.cpp)
target_include_directories(engine_footprint_tests PRIVATE ${WTF})
add_test(NAME engine_footprint COMMAND engine_footprint_tests)

# Windows' protected samples (PlayReady), a header without Windows types.
engine_test(protected_samples ProtectedSamplesTests engine_media)
target_include_directories(engine_protected_samples_tests PRIVATE ${SUMMIT}/engine/windows/platform)

engine_fixture(dash bench/dash-fixture.py --generate-only --directory ${FIXTURES}/dash)
engine_fixture(eme bench/eme-fixture.py --schemes --packager ${ENGINE_SOURCES}/packager
    --source ${FIXTURES}/dash --directory ${FIXTURES}/eme)
set_tests_properties(engine_fixture_eme PROPERTIES FIXTURES_REQUIRED dash)
engine_fixture(hls bench/native-streaming-fixture.py --generate-only --directory ${FIXTURES}/hls)
engine_fixture(crx test-engine-extension-crx-fixtures.py ${FIXTURES}/crx)

engine_test(bluetooth EngineBluetoothTests engine_bluetooth)
engine_test(brotli EngineBrotliTests engine_brotli)
add_executable(engine_lunisolar_tests ${SUMMIT}/tests/EngineLunisolarTests.cpp)
target_include_directories(engine_lunisolar_tests PRIVATE ${CMAKE_SOURCE_DIR} ${WEBKIT}/Source/JavaScriptCore/runtime)
add_test(NAME engine_lunisolar COMMAND engine_lunisolar_tests)

add_executable(engine_serial_tests ${SUMMIT}/tests/EngineSerialTests.cpp)
target_include_directories(engine_serial_tests PRIVATE ${WEBKIT}/Source/WebKit/UIProcess/haiku/usb)
add_test(NAME engine_serial COMMAND engine_serial_tests)

add_executable(engine_speech_endpoint_tests ${SUMMIT}/tests/EngineSpeechEndpointTests.cpp)
target_include_directories(engine_speech_endpoint_tests PRIVATE ${WEBKIT}/Source/WebCore/Modules/speech/haiku)
add_test(NAME engine_speech_endpoint COMMAND engine_speech_endpoint_tests)
engine_test(mp4_timeline EngineMP4TimelineTests engine_media
    ${WEBKIT}/LayoutTests/imported/w3c/web-platform-tests/media-source/mp4/test.mp4)
engine_test(dash_manifest EngineDASHManifestTests engine_media ${FIXTURES}/dash/manifest.mpd)
engine_test(dash_playback EngineDASHPlaybackTests engine_media ${FIXTURES}/dash)
engine_test(hls_playback EngineHLSPlaybackTests engine_media ${FIXTURES}/hls)
engine_test(cenc EngineCENCTests engine_media ${FIXTURES}/eme)
engine_test(cenc_schemes EngineCENCSchemeTests engine_media ${ENGINE_SOURCES}/vectors ${FIXTURES}/eme)
if(NOT SUMMIT_FUZZ)
    engine_test(extension_rules EngineExtensionRuleTranslationTests engine_extension_rules)
endif()
engine_test(extension_crx EngineExtensionCRXTests engine_crx ${FIXTURES}/crx)
set_tests_properties(engine_dash_manifest engine_dash_playback PROPERTIES FIXTURES_REQUIRED dash)
set_tests_properties(engine_hls_playback PROPERTIES FIXTURES_REQUIRED hls)
set_tests_properties(engine_cenc engine_cenc_schemes PROPERTIES FIXTURES_REQUIRED eme)
set_tests_properties(engine_extension_crx PROPERTIES FIXTURES_REQUIRED crx)

# The display tool must verify restrictions for the page, even when a
# spare web process has already passed. No device or graphics stack needed.
add_test(NAME engine_gpu_display_tool COMMAND ${Python3_EXECUTABLE} -B ${SUMMIT}/tests/test_gpu_display.py)

# These build their own probe, and compare it with ffprobe.
add_test(NAME engine_webm_parser COMMAND ${Python3_EXECUTABLE} ${SUMMIT}/tools/bench/test-webm-parser.py
    --engine ${WEBKIT} --output ${FIXTURES}/webm)
add_test(NAME engine_mpeg_audio_parser COMMAND ${Python3_EXECUTABLE} ${SUMMIT}/tools/bench/test-mpeg-audio-parser.py
    --engine ${WEBKIT} --output ${FIXTURES}/mpeg-audio)
add_test(NAME engine_mpegts_parser COMMAND ${Python3_EXECUTABLE} ${SUMMIT}/tools/bench/test-mpegts-parser.py
    --engine ${WEBKIT} --output ${FIXTURES}/mpegts --headers /usr)

add_executable(engine_fuzz_corpus_tests ${SUMMIT}/tests/fuzz/FuzzCorpusTests.cpp EngineFuzzTargets.cpp)
target_include_directories(engine_fuzz_corpus_tests PRIVATE ${SUMMIT}/tests/fuzz ${SUMMIT}/engine/windows/platform
    ${WEBKIT}/Source/WebCore/html/parser)
target_link_libraries(engine_fuzz_corpus_tests PRIVATE engine_media engine_bluetooth engine_brotli engine_crx)
add_test(NAME engine_fuzz_corpus COMMAND engine_fuzz_corpus_tests ${CMAKE_SOURCE_DIR}/corpus)
if(SUMMIT_FUZZ)
    add_executable(engine_fuzz ${SUMMIT}/tests/fuzz/LibFuzzer.cpp EngineFuzzTargets.cpp)
    target_include_directories(engine_fuzz PRIVATE ${SUMMIT}/tests/fuzz ${SUMMIT}/engine/windows/platform
        ${WEBKIT}/Source/WebCore/html/parser)
    target_link_libraries(engine_fuzz PRIVATE engine_media engine_bluetooth engine_brotli engine_crx)
    target_link_options(engine_fuzz PRIVATE -fsanitize=fuzzer)
endif()
