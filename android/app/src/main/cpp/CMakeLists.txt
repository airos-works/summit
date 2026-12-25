# libsummit: Summit's shared core (src/core, every file, as the air/OS Makefile
# builds it) and its JNI bridge for the Android app.
cmake_minimum_required(VERSION 3.22)
project(summit_android LANGUAGES C CXX)

# Summit: sign returns and provide BTI landing pads for the arm64 libraries.
if(ANDROID_ABI STREQUAL "arm64-v8a")
    add_compile_options(-mbranch-protection=standard)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(SUMMIT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
set(SUMMIT_IMPORTED "${SUMMIT_ROOT}/android/wpeview/src/main/cpp/imported")

file(STRINGS "${SUMMIT_ROOT}/vendor/cld2/sources.list" SUMMIT_CLD2_SOURCES)
list(TRANSFORM SUMMIT_CLD2_SOURCES PREPEND "${SUMMIT_ROOT}/vendor/cld2/")
add_library(summit_cld2 STATIC ${SUMMIT_CLD2_SOURCES})
# CLD2 is C++98-era code: GCC (air/OS) only warns about its narrowing initializers, Clang refuses them.
target_compile_options(summit_cld2 PRIVATE -w -Wno-c++11-narrowing)

file(GLOB SUMMIT_CORE_SOURCES CONFIGURE_DEPENDS "${SUMMIT_ROOT}/src/core/*.cpp")
# air/OS's page scripts (plain text): the click-to-load placeholders (#469).
list(APPEND SUMMIT_CORE_SOURCES "${SUMMIT_ROOT}/src/ui/PageScripts.cpp")
add_library(summit_core STATIC ${SUMMIT_CORE_SOURCES})
target_include_directories(summit_core PUBLIC "${SUMMIT_ROOT}/src" "${SUMMIT_ROOT}/vendor" "${SUMMIT_IMPORTED}/include")
target_compile_options(summit_core PRIVATE -Wall -Wno-unused-parameter)
target_link_libraries(summit_core PRIVATE summit_cld2)

# The engine's OpenSSL (staged by tools/android/stage-engine.py).
file(GLOB SUMMIT_CRYPTO "${SUMMIT_IMPORTED}/lib/${ANDROID_ABI}/libcrypto*.so")
if (NOT SUMMIT_CRYPTO)
    message(FATAL_ERROR "no libcrypto in ${SUMMIT_IMPORTED}: run tools/android/stage-engine.py")
endif ()
add_library(summit_crypto SHARED IMPORTED)
set_target_properties(summit_crypto PROPERTIES IMPORTED_LOCATION "${SUMMIT_CRYPTO}")

# libcurl, for the extension stores (core/ExtensionStoreDownload), as on air/OS.
set(SUMMIT_CURL "${SUMMIT_IMPORTED}/lib/${ANDROID_ABI}/libcurl.so")
if (NOT EXISTS "${SUMMIT_CURL}")
    message(FATAL_ERROR "no libcurl in ${SUMMIT_IMPORTED}: run tools/android/stage-engine.py")
endif ()
add_library(summit_curl SHARED IMPORTED)
set_target_properties(summit_curl PROPERTIES IMPORTED_LOCATION "${SUMMIT_CURL}")

# The known-fingerprinting-scripts list (resources/fingerprinting), built in as air/OS's Summit.rdef has it:
# FingerprintingJni.cpp includes it as a string literal.
set(SUMMIT_FP_SITES_FILE "${SUMMIT_ROOT}/resources/fingerprinting/script-sites.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SUMMIT_FP_SITES_FILE}")
file(READ "${SUMMIT_FP_SITES_FILE}" SUMMIT_FP_SITES)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/FingerprintingScriptSites.inc" "R\"summit(${SUMMIT_FP_SITES})summit\"\n")

add_library(summit SHARED SummitCoreJni.cpp SinceLastVisitJni.cpp AppNetwork.cpp SyncJni.cpp SignInsJni.cpp SummitExtensionsJni.cpp ScreenProjectionJni.cpp FingerprintingJni.cpp ContentBlockerJni.cpp TorJni.cpp PrivacyJni.cpp
    PermissionsJni.cpp PrivacyReportJni.cpp OffTheRecordJni.cpp TabsJni.cpp EnergyJni.cpp DownloadsJni.cpp RoutingJni.cpp CaptureJni.cpp AddressJni.cpp PagesJni.cpp SignInQuestionJni.cpp ExternalLinksJni.cpp ShareJni.cpp BookmarkFilesJni.cpp BookmarkEditJni.cpp CrashJni.cpp PageHistoryJni.cpp CertificatesJni.cpp WebAppsJni.cpp PrintJni.cpp PageKeysJni.cpp PullToReloadJni.cpp)
target_include_directories(summit PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# android: AAssetManager, for the content blocker's built-in lists.
target_link_libraries(summit PRIVATE summit_core summit_crypto summit_curl log android)
target_link_options(summit PRIVATE "-Wl,-z,max-page-size=16384")

# The WPE authenticator uses the engine's GVariant record format.
add_library(summit_glib SHARED IMPORTED)
set_target_properties(summit_glib PROPERTIES
    IMPORTED_LOCATION "${SUMMIT_IMPORTED}/lib/${ANDROID_ABI}/libglib-2.0.so"
    INTERFACE_INCLUDE_DIRECTORIES "${SUMMIT_IMPORTED}/include/glib-2.0;${SUMMIT_IMPORTED}/lib/${ANDROID_ABI}/glib-2.0/include")
target_link_libraries(summit PRIVATE summit_glib)
