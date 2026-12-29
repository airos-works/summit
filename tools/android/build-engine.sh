#!/bin/bash
# Builds Summit's engine (the same WebKit tree air/OS builds: upstream pin plus
# engine/patches/0001-haiku-port.patch) as WPE WebKit for Android.
#
#   tools/android/build-engine.sh <arm64|x86_64> [--reconfigure] [ninja targets...]
#
# The source is SUMMIT_ENGINE_SOURCE (default .cache/WebKit, kept equal to the
# committed patch by tools/update-engine-patch.py). The build is out of tree in
# $SUMMIT_ANDROID_ROOT/build/engine-<arch> and incremental; "install" (the
# default target set ends with it) puts the libraries and processes into the
# cerbero dependency prefix, which tools/android/stage-engine.py copies into the
# app. Dependencies come from tools/android/build-deps.sh.
set -euo pipefail
. "$(dirname "$0")/env.sh"

[ $# -ge 1 ] || { sed -n 2,12p "$0"; exit 2; }
summit_android_arch "$1"; shift
RECONFIGURE=0
if [ "${1:-}" = "--reconfigure" ]; then RECONFIGURE=1; shift; fi
TARGETS=("$@")

NDK="$SUMMIT_CERBERO_HOME/android-ndk-29"
[ -d "$NDK" ] || { echo "no NDK at $NDK: run tools/android/build-deps.sh first" >&2; exit 1; }
[ -f "$SUMMIT_DIST/lib/libglib-2.0.so" ] || { echo "dependencies missing in $SUMMIT_DIST" >&2; exit 1; }

# The app's minSdk. Libraries built for it may use every API up to it.
API=33

# The LLInt's assembly entry points have no BTI landing pads. Sign returns
# without marking the engine as safe for BTI enforcement (#458).
BRANCH_FLAGS=
case "$SUMMIT_ARCH" in
    arm64) PROC=aarch64; BRANCH_FLAGS=-mbranch-protection=pac-ret ;;
    x86_64) PROC=x86_64 ;;
esac

# Profile-guided optimization (see the configure step below): the mode asked for, and a configure
# whenever it is not the build directory's (also when it is turned off again).
PGO_GENERATE=OFF
PGO_USE=
case "${SUMMIT_ANDROID_PGO:-}" in
    "") ;;
    generate) PGO_GENERATE=ON ;;
    use:*)
        PGO_USE="$(realpath "${SUMMIT_ANDROID_PGO#use:}")"
        [ -f "$PGO_USE" ] || { echo "no profile ${SUMMIT_ANDROID_PGO#use:}" >&2; exit 1; } ;;
    *) echo "SUMMIT_ANDROID_PGO: generate or use:FILE.profdata" >&2; exit 1 ;;
esac
# With a profile, Clang puts hot and never-run functions in .text.hot.* and .text.unlikely.*
# sections; kept apart, the hot code of libWPEWebKit is one 13 MB run instead of being spread
# through ~100 MB of code (Speedometer 3.1 10.67 against 10.50, five alternating rounds,
# summit#308). Android's own libraries link so.
LINK_RELEASE="-Wl,-z,keep-text-section-prefix"
# ThinLTO: the compiler writes bitcode and the linker optimizes across translation units (inlining
# small functions from other files, dropping unused code) before it generates the code, in
# parallel. Speedometer 3.1 11.12 against 10.54 with PGO, five alternating rounds, every ThinLTO
# run ahead (summit#308). libWPEWebKit's link takes ~6 minutes and ~30 GB from scratch; the cache
# keeps the code of unchanged modules, so after a one-file change it takes under 2. Not for
# instrumented builds: their profile only needs to match the source, and they build faster without.
# x86_64 (emulators) has not been measured with it.
# (One -Wl with commas: cerbero-uninstalled re-splits its arguments at spaces, values included.)
LTO_MODE=
if [ "$SUMMIT_ARCH" = arm64 ] && [ "$PGO_GENERATE" = OFF ]; then
    LTO_MODE=thin
    LINK_RELEASE+=",--thinlto-jobs=16,--thinlto-cache-dir=$SUMMIT_ENGINE_BUILD/thinlto-cache"
    LINK_RELEASE+=",--thinlto-cache-policy=prune_after=168h:cache_size_bytes=20g"
    # With a profile, the code generation also splits the never-run blocks of hot functions out
    # (.text.split): libWPEWebKit's hot code 20 -> 12 MB, Speedometer 11.39 against 11.05, five
    # alternating rounds (summit#308).
    # Identical code folding (--icf=safe) stalled Speedometer's TodoMVC-WebComponents.
    [ -z "$PGO_USE" ] || LINK_RELEASE+=",-mllvm,-split-machine-functions"
fi
if [ -f "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ] &&
    { ! grep -qx "ENABLE_WEB_AUTHN:BOOL=ON" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -qx "ENABLE_GPU_PROCESS:BOOL=ON" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -qx "ENABLE_ENCRYPTED_MEDIA:BOOL=ON" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -qx "ENABLE_MEDIA_SESSION:BOOL=ON" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -qx "ENABLE_MEDIA_CAPTURE:BOOL=ON" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -qx "SUMMIT_ANDROID_PGO_GENERATE:BOOL=$PGO_GENERATE" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -qx "SUMMIT_ANDROID_PGO_USE:FILEPATH=$PGO_USE" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      [ "$(sed -n 's/^LTO_MODE:[A-Z]*=//p' "$SUMMIT_ENGINE_BUILD/CMakeCache.txt")" != "$LTO_MODE" ] ||
      ! grep -Fqx "CMAKE_C_FLAGS_RELEASE:STRING=$BRANCH_FLAGS" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -Fqx "CMAKE_CXX_FLAGS_RELEASE:STRING=$BRANCH_FLAGS" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -Fqx "CMAKE_ASM_FLAGS_RELEASE:STRING=$BRANCH_FLAGS" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt" ||
      ! grep -qx "CMAKE_SHARED_LINKER_FLAGS_RELEASE:STRING=$LINK_RELEASE" "$SUMMIT_ENGINE_BUILD/CMakeCache.txt"; }; then
    RECONFIGURE=1
fi

if [ $RECONFIGURE = 1 ] || [ ! -f "$SUMMIT_ENGINE_BUILD/build.ninja" ]; then
    mkdir -p "$SUMMIT_ENGINE_BUILD"
    OPTIONS=(
        -G Ninja
        -S "$SUMMIT_ENGINE_SOURCE" -B "$SUMMIT_ENGINE_BUILD"
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake"
        -DANDROID_ABI="$ANDROID_ABI"
        -DANDROID_PLATFORM="$API"
        -DANDROID_STL=c++_shared
        # Google Play requires 16 KB page support for apps targeting API 35+.
        -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON
        -DANDROID=1
        -DCMAKE_SYSTEM_PROCESSOR="$PROC"
        -DCMAKE_FIND_ROOT_PATH="$SUMMIT_DIST"
        -DCMAKE_INSTALL_PREFIX="$SUMMIT_DIST"
        -DCMAKE_INSTALL_LIBDIR=lib
        -DCMAKE_SHARED_LINKER_FLAGS="-L$SUMMIT_DIST/lib"
        -DCMAKE_SHARED_LINKER_FLAGS_RELEASE="$LINK_RELEASE"
        -DCMAKE_C_COMPILER_LAUNCHER=ccache
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_C_FLAGS_RELEASE:STRING="$BRANCH_FLAGS"
        -DCMAKE_CXX_FLAGS_RELEASE:STRING="$BRANCH_FLAGS"
        -DCMAKE_ASM_FLAGS_RELEASE:STRING="$BRANCH_FLAGS"
        # Chained precompiled headers break the NDK cross build (cerbero's
        # wpewebkit recipe has the same workaround).
        -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON
        -DPORT=WPE
        -DUSE_GSTREAMER_GL=ON
        # air/OS uses OpenSSL as the crypto backend too.
        -DUSE_OPENSSL=ON
        -DUSE_WOFF2=ON
        -DENABLE_DOCUMENTATION=OFF
        -DENABLE_INTROSPECTION=OFF
        -DENABLE_JOURNALD_LOG=OFF
        -DENABLE_BUBBLEWRAP_SANDBOX=OFF
        -DENABLE_SPEECH_SYNTHESIS=OFF
        -DENABLE_SPELLCHECK=OFF
        -DENABLE_WEBXR=OFF
        # Use Summit’s WPE authenticator for Summit-managed passkeys.
        -DENABLE_WEB_AUTHN=ON
        # The Android services need GPUProcessMain even when the user
        # leaves WebGL in the renderer. Older caches disabled it with GBM.
        -DENABLE_GPU_PROCESS=ON
        # Widevine through Android's MediaDrm (docs/android-widevine.md).
        -DENABLE_ENCRYPTED_MEDIA=ON
        # Pass the capture attribute of file inputs through the open panel request (#1005).
        -DENABLE_MEDIA_SESSION=ON
        -DENABLE_MEDIA_CAPTURE=ON
        -DUSE_ATK=OFF
        -DUSE_LCMS=ON
        -DUSE_AVIF=ON
        -DUSE_GBM=OFF
        -DUSE_LIBHYPHEN=OFF
        -DUSE_LIBDRM=OFF
        -DUSE_JPEGXL=OFF
        -DUSE_LIBBACKTRACE=OFF
        -DUSE_SKIA_OPENTYPE_SVG=OFF
        -DUSE_SYSPROF_CAPTURE=OFF
        -DENABLE_WEBDRIVER=ON
        # As air/OS (OptionsHaiku.cmake): pointerrawupdate events.
        -DENABLE_POINTER_RAW_UPDATE=ON
        -DENABLE_WPE_LEGACY_API=OFF
        -DENABLE_WPE_PLATFORM_DRM=OFF
        -DENABLE_WPE_PLATFORM_WAYLAND=OFF
        -DENABLE_WPE_PLATFORM_HEADLESS=ON
        -DENABLE_BACK_FORWARD_LIST_SWIFT=OFF
        # Summit's WebExtensions implementation, shared with air/OS
        # (Source/WebKit/SummitExtensions.cmake).
        -DENABLE_WK_WEB_EXTENSIONS=ON
        -DICU_ROOT="$SUMMIT_DIST"
        -DZLIB_ROOT="$SUMMIT_DIST"
        -DFREETYPE_LIBRARY="$SUMMIT_DIST/lib/libfreetype.so"
        -DFREETYPE_INCLUDE_DIR_ft2build="$SUMMIT_DIST/include/freetype2"
        -DFREETYPE_INCLUDE_DIR_freetype2="$SUMMIT_DIST/include/freetype2"
        -DGLIB_COMPILE_RESOURCES_EXECUTABLE="$SUMMIT_CERBERO_HOME/build-tools/bin/glib-compile-resources"
        -DJPEG_LIBRARY="$SUMMIT_DIST/lib/libjpeg.so"
        -DJPEG_INCLUDE_DIR="$SUMMIT_DIST/include"
        -DPNG_LIBRARY="$SUMMIT_DIST/lib/libpng.so"
        -DPNG_INCLUDE_DIR="$SUMMIT_DIST/include"
    )
    # Profile-guided optimization (Clang), as Chrome's Android builds and air/OS's engine (GCC) have:
    # SUMMIT_ANDROID_PGO=generate builds an instrumented engine whose processes write their counters
    # to the app's files/pgo every 10 seconds (WTF::initialize); SUMMIT_ANDROID_PGO=use:FILE.profdata
    # optimizes with the counters merged by `llvm-profdata merge`.
    OPTIONS+=(-DSUMMIT_ANDROID_PGO_GENERATE="$PGO_GENERATE" -DSUMMIT_ANDROID_PGO_USE="$PGO_USE")
    OPTIONS+=(-DLTO_MODE="$LTO_MODE")
    # Extra options for experiments, e.g. SUMMIT_ENGINE_CMAKE_EXTRA="-DENABLE_WK_WEB_EXTENSIONS=ON".
    # shellcheck disable=SC2206
    OPTIONS+=(${SUMMIT_ENGINE_CMAKE_EXTRA:-})
    summit_cerbero run cmake "${OPTIONS[@]}"
fi

if [ ${#TARGETS[@]} -eq 0 ]; then TARGETS=(install); fi
# One big engine build at a time on the build server: airos-ci's engine builds
# take this lock (each uses about all of the memory), and an Android build with
# its ThinLTO link (~30 GB) beside an air/OS one ran the server out of memory
# twice on 3 Dec 2026. Held until this script ends. SUMMIT_BUILD_LOCK= (empty)
# builds without it.
BUILD_LOCK="${SUMMIT_BUILD_LOCK-/data2/airos/locks/webkit-build.lock}"
if [ -n "$BUILD_LOCK" ] && [ -e "$BUILD_LOCK" ]; then
    exec 9<"$BUILD_LOCK"
    flock -n 9 || { echo "waiting for another engine build ($BUILD_LOCK)"; flock 9; }
fi
CCACHE_DIR="${CCACHE_DIR:-$SUMMIT_ANDROID_ROOT/ccache}" CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-60G}" \
    summit_cerbero run ninja -C "$SUMMIT_ENGINE_BUILD" -j "$SUMMIT_ANDROID_JOBS" "${TARGETS[@]}"
