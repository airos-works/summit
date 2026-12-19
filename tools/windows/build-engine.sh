#!/bin/bash
set -euo pipefail
. "$(dirname "$0")/env.sh"
# The outer Windows lock keeps this cache stable. A shell-only update can
# skip the shared build queue if the last full configuration still matches
# AND Ninja would do absolutely nothing. Never run CMake or a real build
# using this shortcut, even when the dry run shows only one generator.
if [[ $# == 0 ]]; then set -- WebKit WebProcess NetworkProcess GPUProcess; fi
stamp="$root/windows-engine.inputs"
inputs=$(
    cd "$repo"
    export LC_ALL=C
    {
        sha256sum engine/sources.lock.json engine/patches/*.patch engine/windows/*.patch \
            engine/windows/platform/* tools/windows/{bootstrap,build-engine,build-media,build-zip,env,prepare}.sh \
            tools/windows/{sdk*.json,sdk-cache.py,toolchain.cmake} tools/windows/ports/*/*
        clang-cl-20 --version
        cmake --version
    } | sha256sum | cut -d' ' -f1
)
if [[ -f "$stamp" && $(cat "$stamp") == "$inputs" && -f "$out/build.ninja" ]] \
    && plan=$(cd "$out" && LC_ALL=C ninja -n "$@" 2>&1) && [[ $plan == "ninja: no work to do." ]]; then
    echo "Windows WebKit is current. Reusing the completed build."
    exit 0
fi
lock=${SUMMIT_BUILD_LOCK:-/data2/airos/locks/webkit-build.lock}
if [[ -d $(dirname "$lock") ]]; then
    echo "Waiting for the shared engine build lock ($lock)"
    exec 9>"$lock"
    flock 9
fi
rm -f "$stamp"
# Use the same paths across runner workspaces so only changed sources rebuild.
rsync -rlp --checksum --delete "$repo/engine/windows/platform/" "$root/port/"
cmake -G Ninja -S "$src" -B "$out" \
    -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE="$repo/tools/windows/toolchain.cmake" \
    -DVCPKG_TARGET_TRIPLET="$triplet" -DVCPKG_INSTALLED_DIR="$root/deps" \
    -DVCPKG_MANIFEST_INSTALL=OFF -DVCPKG_APPLOCAL_DEPS=OFF \
    -DPORT=Win -DCMAKE_BUILD_TYPE=Release \
    -DSUMMIT_WINDOWS_PORT="$root/port" -DSUMMIT_DEPS="$deps" -DSUMMIT_ZIP_ROOT="$root/zip/prefix" -DSUMMIT_MEDIA_ROOT="$root/media/prefix" \
    -DENABLE_MEDIA_SOURCE=ON -DENABLE_MEDIA_SOURCE_IN_WORKERS=ON -DENABLE_WEB_AUDIO=ON -DENABLE_WEB_CODECS=ON \
    -DENABLE_MEDIA_STREAM=ON -DENABLE_WEB_RTC=ON \
    -DENABLE_WK_WEB_EXTENSIONS=ON -DENABLE_WEB_AUTHN=ON -DENABLE_PDFJS=ON -DENABLE_CONTENT_EXTENSIONS=ON -DENABLE_OFFSCREEN_CANVAS=ON -DENABLE_OFFSCREEN_CANVAS_IN_WORKERS=ON \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DENABLE_API_TESTS=OFF -DENABLE_LAYOUT_TESTS=OFF -DENABLE_MINIBROWSER=OFF \
    -DENABLE_BACK_FORWARD_LIST_SWIFT=OFF -DENABLE_POINTER_RAW_UPDATE=ON \
    -DUSE_MIMALLOC=ON -DSUMMIT_MIMALLOC_SECURE=1 \
    -DUSE_AVIF=ON -DUSE_LCMS=ON -DUSE_JPEGXL=ON -DUSE_WOFF2=ON \
    -DENABLE_WEBGL=ON -DENABLE_VIDEO=ON -DENABLE_FTL_JIT=ON \
    -DENABLE_WEBDRIVER=ON -DENABLE_WEBASSEMBLY=ON \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
# A feature macro can change without affecting the preprocessed PCH stub.
# Ninja passes /showIncludes, so use the included files to validate hits and
# skip ccache's preprocessed fallback. Isolate earlier, incomplete entries.
export CCACHE_DEPEND=1 CCACHE_NAMESPACE=summit-windows-engine-depend
nice -n 10 ninja -C "$out" -j "$jobs" "$@"
printf '%s\n' "$inputs" >"$stamp"
