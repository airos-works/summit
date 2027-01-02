#!/bin/bash
set -euo pipefail
. "$(dirname "$0")/env.sh"
# The outer Windows lock keeps this cache stable. A shell-only update can
# skip the shared build queue if the last full configuration still matches
# AND Ninja would do absolutely nothing. Never run CMake or a real build
# using this shortcut, even when the dry run shows only one generator.
if [[ $# == 0 ]]; then set -- WebKit WebProcess NetworkProcess GPUProcess WebCore_CopyQuirkTable; fi
# Profile-guided and link-time optimization (#611, docs/pgo.md):
# SUMMIT_WINDOWS_PGO is empty, `generate` for an engine that records a profile,
# or the .profdata to optimize with. SUMMIT_WINDOWS_LTO=thin links with ThinLTO,
# with at most 8 code generation threads: each holds a slice of WebKit2.dll.
pgo=${SUMMIT_WINDOWS_PGO:-} lto=${SUMMIT_WINDOWS_LTO:-} profile_runtime=
case $pgo in
'') ;;
generate)
    # Ubuntu's Clang has only the Linux runtimes; bootstrap.sh keeps the
    # Windows release it takes the builtins library from.
    profile_runtime=$win/clang_rt.profile-x86_64.lib
    if [[ ! -s $profile_runtime ]]; then
        tar -xJf "$win/llvm.tar.xz" -C "$win" --strip-components=6 \
            clang+llvm-20.1.0-x86_64-pc-windows-msvc/lib/clang/20/lib/windows/clang_rt.profile-x86_64.lib
    fi ;;
*)
    pgo=$(realpath -e "$pgo") ;;
esac
stamp="$root/windows-engine.inputs"
inputs=$(
    cd "$repo"
    export LC_ALL=C
    {
        sha256sum engine/sources.lock.json engine/patches/*.patch engine/windows/*.patch \
            engine/windows/platform/* tools/windows/{bootstrap,build-engine,build-media,build-zip,env,prepare}.sh \
            tools/windows/{sdk*.json,sdk-cache.py,toolchain.cmake,engine-options.cmake} tools/windows/ports/*/*
        clang-cl-20 --version
        cmake --version
        echo "lto=$lto pgo=$pgo"
        if [[ -f $pgo ]]; then sha256sum <"$pgo"; fi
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
cmake -G Ninja -S "$src" -B "$out" -C "$repo/tools/windows/engine-options.cmake" \
    -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE="$repo/tools/windows/toolchain.cmake" \
    -DVCPKG_TARGET_TRIPLET="$triplet" -DVCPKG_INSTALLED_DIR="$root/deps" \
    -DVCPKG_MANIFEST_INSTALL=OFF -DVCPKG_APPLOCAL_DEPS=OFF \
    -DSUMMIT_WINDOWS_PORT="$root/port" -DSUMMIT_DEPS="$deps" -DSUMMIT_ZIP_ROOT="$root/zip/prefix" -DSUMMIT_MEDIA_ROOT="$root/media/prefix" \
    -DSUMMIT_WINDOWS_PGO="$pgo" -DSUMMIT_WINDOWS_PROFILE_RUNTIME="$profile_runtime" \
    -DLTO_MODE="$lto" -DSUMMIT_LTO_JOBS="$((jobs < 8 ? jobs : 8))" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
# A feature macro can change without affecting the preprocessed PCH stub.
# Ninja passes /showIncludes, so use the included files to validate hits and
# skip ccache's preprocessed fallback. Isolate earlier, incomplete entries.
export CCACHE_DEPEND=1 CCACHE_NAMESPACE=summit-windows-engine-depend
nice -n 10 ninja -C "$out" -j "$jobs" "$@"
printf '%s\n' "$inputs" >"$stamp"
