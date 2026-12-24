#!/bin/bash
# Run on the airos-summit Linux runner. Only WebKit's compilation takes the
# shared engine lock. The SDK, libraries and Ninja output persist across jobs.
set -euo pipefail
. "$(dirname "$0")/env.sh"
destination=$(realpath -m "${1:?Usage: ci-build.sh OUTPUT_DIRECTORY}")
commit=${GITHUB_SHA:-$(git -C "$repo" rev-parse HEAD)}
[[ "$commit" =~ ^[0-9a-f]{40}$ ]] || { echo 'Expected a full commit SHA.' >&2; exit 1; }
run=${GITHUB_RUN_NUMBER:-0}
attempt=${GITHUB_RUN_ATTEMPT:-1}
for part in "$run" "$attempt"; do
    [[ "$part" =~ ^(0|[1-9][0-9]{0,4})$ ]] && (( part <= 65535 )) || exit 1
done
version=0.1.$run.$attempt
exec 8>"$root/windows-build.lock"
flock 8

# A runner can move between workspaces. Invalidate only CMake's cached
# absolute paths in that case, leaving the stable engine and tools alone.
configure() {
    local source=$1 build=$2
    shift 2
    local -a reset=()
    if [[ -f "$build/CMakeCache.txt" ]] && ! grep -Fxq "CMAKE_HOME_DIRECTORY:INTERNAL=$source" "$build/CMakeCache.txt"; then
        reset=(--fresh)
    fi
    cmake "${reset[@]}" -G Ninja -S "$source" -B "$build" "$@"
}

# Exercise the same parser and signing code used by SummitUpdate.exe before
# spending time on the engine. The cross-built test programs can also be run
# with the installed DLLs in a Windows guest.
(
    unset PKG_CONFIG_LIBDIR VCPKG_ROOT
    configure "$repo" "$root/host-tests" -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
    cmake --build "$root/host-tests" -j 8 --target summit_update_tests summit_release_signature_tests summit_history_page_tests summit_extension_archive_install_tests
    ctest --test-dir "$root/host-tests" -R '^summit_(update|release_signature|history_page|extension_archive_install)$' --output-on-failure --no-tests=error
)
"$repo/tools/windows/prepare.sh"
"$repo/tools/windows/bootstrap.sh"
"$repo/tools/windows/build-media.sh"
"$repo/tools/windows/build-zip.sh"
"$repo/tools/windows/build-tor.sh"
# The profile engine/pgo.json pins for this engine, fetched by its SHA-256
# (none: an engine without PGO), and ThinLTO (docs/pgo.md, #611).
profile=$(python3 "$repo/tools/pgo/fetch-profile.py" windows-x86_64 "$root/profiles")
echo "PGO profile: ${profile:-none}"
[[ -z $profile ]] || python3 "$repo/tools/pgo/check-capture.py" clang "$profile" --merged --names msvc --llvm-profdata llvm-profdata-20 ||
    echo 'Warning: the pinned profile does not pass its check (above).'
SUMMIT_WINDOWS_PGO=$profile SUMMIT_WINDOWS_LTO=${SUMMIT_WINDOWS_LTO-thin} "$repo/tools/windows/build-engine.sh"

configure "$repo/windows" "$root/app" \
    -DCMAKE_TOOLCHAIN_FILE="$repo/tools/windows/toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DDEPS="$deps" -DENGINE="$out" -DHEADERS="$out/WebKit/Headers" \
    -DSUMMIT_VERSION="$version" -DSUMMIT_COMMIT="$commit"
ninja -C "$root/app" -j "$jobs"
SUMMIT_SYNC_TESTS=1 SUMMIT_RCLONE_CACHE="${SUMMIT_RCLONE_CACHE:-$root/rclone}" \
    "$repo/tools/sync/build-rclone.sh" windows x86_64 "$root/app/summit-rclone.exe"

work=$(mktemp -d "$root/package.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
python3 "$repo/tools/windows/stage.py" "$root" "$work/runtime" "$commit"
# The content blocker's lists as the Linux build compiled them (#802), signed.
# Without them Setup compiles them on the user's computer.
"$repo/tools/fetch-prepared-lists.sh" "$work/runtime/content-blocker/Prepared"
installer="Summit-$version-x64-Setup.exe"
makensis -V2 -DOUTPUT="$work/$installer" -DVERSION="$version" \
    -DPAYLOAD="$work/runtime" -DLAUNCHER="$root/app/Launcher.exe" -DCLI="$root/app/summit-cli.exe" "$repo/windows/Installer.nsi"
test -s "$work/$installer"
python3 "$repo/tools/windows/authenticode.py" --prepare "$work/$installer"
# The update client accepts exactly one canonical entry and verifies its
# minisign signature before trusting either the version or the URL.
(cd "$work" && sha256sum "$installer" > SHA256SUMS)
mkdir -p "$destination"
mv "$work/$installer" "$work/SHA256SUMS" "$destination/"
# Test these against the installed DLLs on the Windows job. Only the
# installer and source archives go to the release.
mkdir -p "$destination/Tests"
cp "$root/app/"{Profile,History,CommandLine,Update,Signature,ExtensionArchiveInstall,CompactHeap,Scale,MP4Audio,AudioTempo,PlaybackTimer,RunLoop}Tests.exe "$destination/Tests/"
cp "$root/app/ContextBench.exe" "$destination/Tests/"
cp "$root/app/"{SyncVault,SyncRecords,SyncPanel,SyncService,SavedDetails}Tests.exe "$root/app/sync-webdav.exe" "$destination/Tests/"
# Unmodified upstream tarballs and the configure command accompany the DLLs.
cp "$root/media/ffmpeg.tar.xz" "$destination/ffmpeg-9.1.tar.xz"
cp "$root/media/nv.tar.gz" "$destination/nv-codec-headers-13.0.19.1.tar.gz"
du -h "$destination/$installer"
