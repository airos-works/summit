#!/bin/bash
# Builds Summit's Linux packages from a checkout, start to end, for CI (and by
# hand): the engine tree from the pinned WebKit revision and engine/patches,
# the libraries built from source, then for each architecture the engine, the
# GNOME and KDE interfaces, the .deb and .rpm packages (tools/linux/package.sh)
# and the AppImage for other distributions (tools/linux/appimage.sh).
#
#   tools/linux/ci-build.sh OUT_DIR [ARCH...]        (ARCH: x86_64 arm64; default both)
#
# Runs on a machine with Docker (the build container, tools/linux/Dockerfile,
# is built on first use) and room under SUMMIT_LINUX_ROOT (~150 GB: engine
# builds, compiler cache). Everything is incremental: a first run takes hours,
# later ones minutes plus whatever the engine patch changed. Big engine builds
# wait for the build server's lock (env.sh SUMMIT_BUILD_LOCK).
#
# Environment:
#   SUMMIT_LINUX_ROOT      where dependencies and builds go (env.sh)
#   SUMMIT_ENGINE_SOURCE   an engine tree to build instead of materializing one
#                          (tools/prepare-webkit.py into $SUMMIT_LINUX_ROOT/webkit-ci)
#   SUMMIT_LINUX_JOBS      parallel jobs
#   SUMMIT_LINUX_MEMORY    the build container's memory limit (run.sh)
#   (the engines' PGO profiles: engine/pgo.json, kept in $SUMMIT_LINUX_ROOT/profiles)
#
# Output: OUT_DIR gets the packages, the AppImages (with their .zsync files),
# the debug information archives and build-info.txt (commit, engine patch hash).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$(realpath -m "${1:?usage: tools/linux/ci-build.sh OUT_DIR [ARCH...]}")"
shift
ARCHES=("$@")
[ ${#ARCHES[@]} -gt 0 ] || ARCHES=(x86_64 arm64)
ENGINE_SOURCE_GIVEN="${SUMMIT_ENGINE_SOURCE:-}"
. "$ROOT/tools/linux/env.sh"
cd "$ROOT"
rm -rf "$OUT"
mkdir -p "$OUT"

if [ -z "$ENGINE_SOURCE_GIVEN" ]; then
    SUMMIT_ENGINE_SOURCE="$SUMMIT_LINUX_ROOT/webkit-ci"
    echo "== engine source: $SUMMIT_ENGINE_SOURCE"
    # The tree is CI's own: when the engine patch (or the upstream pin) changed
    # since the last run, put it back to the pinned revision and apply the
    # current patch (or clone the new pin).
    if ! python3 tools/prepare-webkit.py --destination "$SUMMIT_ENGINE_SOURCE"; then
        pin="$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["upstream"]["commit"])' engine/sources.lock.json)"
        if [ "$(git -C "$SUMMIT_ENGINE_SOURCE" rev-parse HEAD 2>/dev/null)" = "$pin" ]; then
            echo "== engine source: reapplying the engine patch"
            git -C "$SUMMIT_ENGINE_SOURCE" reset -q --hard
            git -C "$SUMMIT_ENGINE_SOURCE" clean -qfd
        else
            echo "== engine source: new upstream pin, cloning again"
            rm -rf "$SUMMIT_ENGINE_SOURCE"
        fi
        python3 tools/prepare-webkit.py --destination "$SUMMIT_ENGINE_SOURCE"
    fi
fi
export SUMMIT_ENGINE_SOURCE SUMMIT_LINUX_ROOT

# The container sees only SUMMIT_LINUX_ROOT and the checkout (run.sh), not
# OUT_DIR (CI's is in the runner's temporary folder): the packages are made
# here and moved to OUT_DIR at the end.
PACKAGES="$SUMMIT_LINUX_ROOT/ci-packages"
rm -rf "$PACKAGES"
mkdir -p "$PACKAGES"

# x86_64's libraries first in any case: arm64's ICU runs x86_64's ICU tools.
echo "== x86_64: libraries"
tools/linux/run.sh tools/linux/build-deps.sh x86_64
for arch in "${ARCHES[@]}"; do
    if [ "$arch" != x86_64 ]; then
        echo "== $arch: libraries"
        tools/linux/run.sh tools/linux/build-deps.sh "$arch"
    fi
    echo "== $arch: engine"
    # The profile engine/pgo.json pins for this architecture, fetched by its
    # SHA-256 (none: an engine without PGO), and what it covers (docs/pgo.md).
    profile="$(python3 tools/pgo/fetch-profile.py "linux-$arch" "$SUMMIT_LINUX_ROOT/profiles")"
    echo "PGO profile: ${profile:-none}"
    [ -z "$profile" ] || tools/linux/run.sh python3 tools/pgo/check-capture.py clang "$profile" --merged ||
        echo "warning: the pinned profile does not pass its check (above)"
    SUMMIT_LINUX_PGO="${profile:+use:$profile}" tools/linux/run.sh tools/linux/build-engine.sh "$arch"
    echo "== $arch: interfaces"
    tools/linux/run.sh tools/linux/build-app.sh "$arch"
    # Both interfaces start and bring a tab back (needs a build that runs here).
    if [ "$arch" = x86_64 ]; then
        echo "== starting both interfaces"
        SUMMIT_LINUX_NETWORK=none tools/linux/run.sh tools/linux/start-test.sh
    fi
    tools/linux/build-sync.sh "$arch"
    # The content blocker's lists, compiled (#747): for both architectures'
    # packages, and the archive for the other platforms' (needs a build that
    # runs here).
    if [ "$arch" = x86_64 ]; then
        echo "== the content blocker's compiled lists"
        tools/linux/run.sh tools/linux/prepare-lists.sh "$PACKAGES/summit-content-blocker-lists.tar.xz"
    fi
    echo "== $arch: packages"
    tools/linux/run.sh tools/linux/package.sh "$arch" "$PACKAGES"
    # With the system's GTK and Qt, and an input method (#972).
    if [ "$arch" = x86_64 ]; then
        echo "== starting the installed packages' interfaces on a newer system"
        tools/linux/packages-start-test.sh "$PACKAGES"
    fi
    echo "== $arch: AppImage"
    tools/linux/run.sh tools/linux/appimage.sh "$arch" "$PACKAGES"
    # What the AppImage leaves to the system is newer there than here (#926).
    if [ "$arch" = x86_64 ]; then
        echo "== starting the AppImage's interfaces on a newer system"
        tools/linux/appimage-start-test.sh "$PACKAGES"/Summit-*-x86_64.AppImage
    fi
done
mv "$PACKAGES"/* "$OUT"/
rmdir "$PACKAGES"

{
    echo "commit: $(git rev-parse HEAD)"
    echo "engine patch: $(sha256sum engine/patches/*.patch | cut -c1-16 | tr '\n' ' ')"
    echo "architectures: ${ARCHES[*]}"
} > "$OUT/build-info.txt"
ls -l "$OUT"
