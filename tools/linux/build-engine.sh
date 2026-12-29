#!/bin/bash
# Builds Summit's engine for Linux: the same WebKit tree air/OS and Android
# build (upstream pin plus engine/patches/0001-haiku-port.patch), as WPE WebKit
# with Summit's engine work (-DSUMMIT_LINUX=ON: USE(SUMMIT), Summit's
# WebExtensions, libwebrtc, WebTransport), for /opt/summit.
#
#   tools/linux/run.sh tools/linux/build-engine.sh <x86_64|arm64> [--reconfigure] [ninja targets...]
#
# The source is SUMMIT_ENGINE_SOURCE (default $SUMMIT_LINUX_ROOT/webkit-src).
# The build is out of tree in $SUMMIT_LINUX_ROOT/build/engine-<arch> and
# incremental; the default target installs into $SUMMIT_LINUX_ROOT/engine/<arch>
# (/opt/summit in the container: env.sh), which tools/linux/build-app.sh builds
# against and tools/linux/package.sh takes. Dependencies come from
# tools/linux/build-deps.sh.
#
# Profile-guided optimization and link-time optimization (docs/linux.md, #610):
#   SUMMIT_LINUX_PGO=use:/FILE.profdata  optimize with this profile (CI: the
#                       one engine/pgo.json names, tools/pgo/fetch-profile.py)
#   SUMMIT_LINUX_PGO=generate  an instrumented engine for training
#                       (tools/pgo/linux.sh); its processes write their
#                       counters to $HOME/pgo every 10 seconds (WTF::initialize)
#   SUMMIT_LINUX_LTO=thin|off  ThinLTO; the default is thin for x86_64 and
#                       off for arm64 (not measured there) and for instrumented
#                       builds
# Ninja does not track a profile's contents: a new profile needs a new file name.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"

[ $# -ge 1 ] || { sed -n 2,24p "$0"; exit 2; }

# One engine build at a time on the machine (each takes about all of its
# memory): the build servers' lock, which air/OS's CI engine builds take too
# (airos-ci summit/build-engine.sh), held from configuring to installing,
# however small the build. (It once depended on a dry run's step count, which
# a changed CMake file hides: thousands of steps then ran beside air/OS's CI
# and hung the server, 3 Dec 2026.) The lock file is the host's, mounted by
# run.sh, so the lock is the same inside and outside the container.
if [ -z "${SUMMIT_ENGINE_LOCKED:-}" ] && [ -n "$SUMMIT_BUILD_LOCK" ] && [ -d "$(dirname "$SUMMIT_BUILD_LOCK")" ]; then
    echo "waiting for $SUMMIT_BUILD_LOCK (another engine build)" >&2
    SUMMIT_ENGINE_LOCKED=1 exec flock "$SUMMIT_BUILD_LOCK" "$0" "$@"
fi

summit_linux_arch "$1"; shift
RECONFIGURE=0
if [ "${1:-}" = "--reconfigure" ]; then RECONFIGURE=1; shift; fi
TARGETS=("$@")

[ -f "$SUMMIT_DEPS/.stamp-icu" ] || { echo "dependencies missing in $SUMMIT_DEPS: run tools/linux/build-deps.sh $SUMMIT_ARCH" >&2; exit 1; }
[ -f "$SUMMIT_ENGINE_SOURCE/Source/cmake/OptionsWPE.cmake" ] || { echo "no engine tree at $SUMMIT_ENGINE_SOURCE" >&2; exit 1; }
grep -q SUMMIT_LINUX "$SUMMIT_ENGINE_SOURCE/Source/cmake/OptionsWPE.cmake" ||
    { echo "$SUMMIT_ENGINE_SOURCE has no SUMMIT_LINUX option (older engine patch?)" >&2; exit 1; }

# The hardening flags (env.sh): a build made with others is configured again,
# which rebuilds it.
CFLAGS_="$SUMMIT_HARDEN_CFLAGS $SUMMIT_HARDEN_ENGINE_ARCH_CFLAGS"
LDFLAGS_="-fuse-ld=lld $SUMMIT_HARDEN_LDFLAGS"

# The profile (OptionsWPE.cmake's options, named for Android, which had them
# first): instrumented builds as Android's, with indirect-call targets profiled.
PGO_GENERATE=OFF PGO_USE=
case "${SUMMIT_LINUX_PGO:-}" in
    "") ;;
    generate) PGO_GENERATE=ON ;;
    use:/*)
        PGO_USE="${SUMMIT_LINUX_PGO#use:}"
        [ -f "$PGO_USE" ] || { echo "no profile $PGO_USE" >&2; exit 1; } ;;
    *) echo "SUMMIT_LINUX_PGO: generate or use:/PATH.profdata" >&2; exit 1 ;;
esac
# ThinLTO, as the Android engine (docs/android.md): Clang writes bitcode and
# lld inlines and optimizes across WebKit's files before it generates the code,
# in parallel; the cache keeps unchanged modules' code. libWPEWebKit's link
# needs ~30 GB with 16 jobs from scratch: no more jobs than that. With a
# profile, hot and never-run functions go to .text.hot and .text.unlikely and
# lld keeps them together (keep-text-section-prefix), and the code generation
# moves never-run blocks of hot functions out of them (split-machine-functions:
# at the link with ThinLTO, else in the compiler).
# Identical code folding (--icf) stalled Speedometer on Android: not used.
LTO="${SUMMIT_LINUX_LTO:-}"
if [ -z "$LTO" ]; then
    LTO=off
    [ "$SUMMIT_ARCH" != x86_64 ] || [ "$PGO_GENERATE" = ON ] || LTO=thin
fi
case "$LTO" in
    thin)
        [ "$PGO_GENERATE" = OFF ] || { echo "instrumented builds are built without LTO" >&2; exit 1; }
        lto_jobs=$(( SUMMIT_LINUX_JOBS < 16 ? SUMMIT_LINUX_JOBS : 16 ))
        LDFLAGS_="$LDFLAGS_ -Wl,--thinlto-jobs=$lto_jobs,--thinlto-cache-dir=$SUMMIT_ENGINE_BUILD/thinlto-cache"
        LDFLAGS_="$LDFLAGS_ -Wl,--thinlto-cache-policy=prune_after=168h:cache_size_bytes=20g"
        [ -z "$PGO_USE" ] || LDFLAGS_="$LDFLAGS_ -Wl,-mllvm,-split-machine-functions" ;;
    off)
        LTO=
        [ -z "$PGO_USE" ] || CFLAGS_="$CFLAGS_ -fsplit-machine-functions" ;;
    *) echo "SUMMIT_LINUX_LTO: thin or off" >&2; exit 1 ;;
esac
[ -z "$PGO_USE" ] || LDFLAGS_="$LDFLAGS_ -Wl,-z,keep-text-section-prefix"
FLAGS_STAMP="$SUMMIT_ENGINE_BUILD/.summit-flags"
# OPTIONS_VERSION: raised when an option below changes that a build
# directory's cache would otherwise keep (CMake keeps a cached value over a
# new default): 2, Web Authentication on (passkeys, #111).
# 3: use Summit's libsoup for cookie write dates even on builders that
# previously found a system copy (#541).
# 4: libjxl from build-deps.sh; a kept folder remembers the image's.
OPTIONS_VERSION=4
FLAGS="$CFLAGS_ | $LDFLAGS_ | $OPTIONS_VERSION | pgo $PGO_GENERATE ${PGO_USE:-none} | lto ${LTO:-off}"
[ "$(cat "$FLAGS_STAMP" 2>/dev/null)" = "$FLAGS" ] || RECONFIGURE=1

if [ $RECONFIGURE = 1 ] || [ ! -f "$SUMMIT_ENGINE_BUILD/build.ninja" ]; then
    mkdir -p "$SUMMIT_ENGINE_BUILD"
    OPTIONS=(
        -G Ninja
        -S "$SUMMIT_ENGINE_SOURCE" -B "$SUMMIT_ENGINE_BUILD"
        -DCMAKE_TOOLCHAIN_FILE="$SUMMIT_TOOLCHAIN"
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_C_FLAGS="$CFLAGS_"
        -DCMAKE_CXX_FLAGS="$CFLAGS_"
        -DCMAKE_EXE_LINKER_FLAGS="$LDFLAGS_"
        -DCMAKE_SHARED_LINKER_FLAGS="$LDFLAGS_"
        -DCMAKE_MODULE_LINKER_FLAGS="$LDFLAGS_"
        -DCMAKE_C_COMPILER_LAUNCHER=ccache
        -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
        -DCMAKE_INSTALL_PREFIX="$SUMMIT_PREFIX"
        -DCMAKE_INSTALL_LIBDIR=lib
        -DCMAKE_INSTALL_LIBEXECDIR=libexec
        # Libraries built from source (ICU, OpenSSL, ngtcp2, nghttp3, libzip) first.
        -DCMAKE_PREFIX_PATH="$SUMMIT_DEPS_PREFIX"
        -DSoup3_INCLUDE_DIR="$SUMMIT_DEPS/include/libsoup-3.0"
        -DSoup3_LIBRARY="$SUMMIT_DEPS/lib/libsoup-3.0.so"
        -DICU_ROOT="$SUMMIT_DEPS_PREFIX"
        -DOPENSSL_ROOT_DIR="$SUMMIT_DEPS_PREFIX"
        -DOPENSSL_USE_STATIC_LIBS=TRUE
        # The installed engine finds its own libraries and the ones Summit ships next to it.
        "-DCMAKE_INSTALL_RPATH=\$ORIGIN;\$ORIGIN/../../lib"
        -DPORT=WPE
        -DSUMMIT_LINUX=ON
        -DENABLE_WPE_LEGACY_API=OFF
        # WPE Platform: the interfaces embed the engine through their own
        # platform (linux/common); Wayland and headless are for tests and WebDriver.
        -DENABLE_WPE_PLATFORM_DRM=OFF
        -DENABLE_WPE_PLATFORM_WAYLAND=ON
        -DENABLE_WPE_PLATFORM_HEADLESS=ON
        -DENABLE_WPE_QT_API=OFF
        # Zero-copy frames (DMA-BUF) between the web process, the GPU and the
        # interface, and hardware video decoding through GStreamer (VA-API,
        # V4L2 stateless and the rest of what the system's plugins provide).
        -DUSE_GBM=ON
        -DUSE_LIBDRM=ON
        -DUSE_GSTREAMER_GL=ON
        # air/OS and Android use OpenSSL as the crypto backend too.
        -DUSE_OPENSSL=ON
        -DUSE_WOFF2=ON
        -DUSE_LCMS=ON
        -DUSE_AVIF=ON
        -DUSE_JPEGXL=ON
        -DUSE_LIBHYPHEN=ON
        # Web processes run in bubblewrap's sandbox; the packages depend on
        # bubblewrap and xdg-dbus-proxy, which are here on every target system.
        -DENABLE_BUBBLEWRAP_SANDBOX=ON
        -DBWRAP_EXECUTABLE=/usr/bin/bwrap
        -DDBUS_PROXY_EXECUTABLE=/usr/bin/xdg-dbus-proxy
        -DENABLE_DOCUMENTATION=OFF
        -DENABLE_INTROSPECTION=OFF
        -DENABLE_JOURNALD_LOG=ON
        -DENABLE_MINIBROWSER=OFF
        -DENABLE_API_TESTS=OFF
        -DENABLE_LAYOUT_TESTS=OFF
        # speechSynthesis: eSpeak NG loaded at run time, as on air/OS
        # (USE_SUMMIT_ESPEAK, OptionsWPE.cmake).
        -DENABLE_SPEECH_SYNTHESIS=ON
        -DENABLE_WEBXR=OFF
        -DUSE_ATK=OFF
        -DUSE_LIBBACKTRACE=OFF
        -DUSE_SYSPROF_CAPTURE=OFF
        -DENABLE_WEBDRIVER=ON
        # As air/OS (OptionsHaiku.cmake): pointerrawupdate events.
        -DENABLE_POINTER_RAW_UPDATE=ON
        -DENABLE_BACK_FORWARD_LIST_SWIFT=OFF
        # Summit's WebExtensions implementation, shared with air/OS and Android.
        -DENABLE_WK_WEB_EXTENSIONS=ON
        # Passkeys and security keys, air/OS's authenticator (USE_SUMMIT_PASSKEYS).
        -DENABLE_WEB_AUTHN=ON
        -DSUMMIT_ANDROID_PGO_GENERATE="$PGO_GENERATE"
        -DSUMMIT_ANDROID_PGO_USE="$PGO_USE"
        -DLTO_MODE="$LTO"
    )
    # shellcheck disable=SC2206
    OPTIONS+=(${SUMMIT_ENGINE_CMAKE_EXTRA:-})
    # A kept folder has the decoder compiled with the image's older libjxl, which
    # ninja takes for up to date while those headers exist: it would crash.
    rm -f "$SUMMIT_ENGINE_BUILD/Source/WebCore/CMakeFiles/WebCore.dir/platform/image-decoders/jpegxl/JPEGXLImageDecoder.cpp.o"
    cmake -U 'JPEGXL_*' -U 'PC_JPEGXL_*' -U '__pkg_config_*_PC_JPEGXL' "${OPTIONS[@]}"
    echo "$FLAGS" > "$FLAGS_STAMP"
fi

build() {
    nice -n 10 ninja -C "$SUMMIT_ENGINE_BUILD" -j "$SUMMIT_LINUX_JOBS" "$@"
}

if [ ${#TARGETS[@]} -eq 0 ]; then
    build
    # A fresh installation (the folder itself is mounted: empty it).
    find "$SUMMIT_ENGINE_INSTALL" -mindepth 1 -delete
    # As many jobs as the build (install builds whatever is out of date first),
    # and its errors shown: only the list of installed files is left out.
    DESTDIR="$SUMMIT_SYSROOT" nice -n 10 ninja -C "$SUMMIT_ENGINE_BUILD" -j "$SUMMIT_LINUX_JOBS" install \
        | { grep -v -E '^-- (Installing|Up-to-date|Set )' || true; }
    echo "engine for $SUMMIT_ARCH installed into $SUMMIT_LINUX_ROOT/engine/$SUMMIT_ARCH ($SUMMIT_ENGINE_INSTALL)"
else
    build "${TARGETS[@]}"
fi
