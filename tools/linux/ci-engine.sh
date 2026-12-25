#!/bin/bash
# Prepare and install the Linux SDKs (engine and libraries) in SUMMIT_LINUX_ROOT.
# CI has an incremental tree of its own. Keep the build locks in build-deps.sh
# and build-engine.sh even when building just one architecture.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ARCHES=("$@")
[ ${#ARCHES[@]} -gt 0 ] || ARCHES=(x86_64 arm64)
ENGINE_SOURCE_GIVEN="${SUMMIT_ENGINE_SOURCE:-}"
. "$ROOT/tools/linux/env.sh"
cd "$ROOT"
# Once a local tree is modified it no longer represents a downloaded SDK.
rm -f "$SUMMIT_LINUX_ROOT/sdk-id"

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

# x86_64's libraries first in any case: arm64's ICU runs x86_64's ICU tools.
echo "== x86_64: libraries"
tools/linux/run.sh tools/linux/build-deps.sh x86_64
for arch in "${ARCHES[@]}"; do
    if [ "$arch" != x86_64 ]; then
        echo "== $arch: libraries"
        tools/linux/run.sh tools/linux/build-deps.sh "$arch"
    fi
    echo "== $arch: GStreamer for the AppImage"
    tools/linux/run.sh tools/linux/build-media.sh "$arch"
    echo "== $arch: engine"
    # The profile engine/pgo.json pins for this architecture, fetched by its
    # SHA-256 (none: an engine without PGO), and what it covers (docs/pgo.md).
    profile="$(python3 tools/pgo/fetch-profile.py "linux-$arch" "$SUMMIT_LINUX_ROOT/profiles")"
    echo "PGO profile: ${profile:-none}"
    [ -z "$profile" ] || tools/linux/run.sh python3 tools/pgo/check-capture.py clang "$profile" --merged ||
        echo "warning: the pinned profile does not pass its check (above)"
    SUMMIT_LINUX_PGO="${profile:+use:$profile}" tools/linux/run.sh tools/linux/build-engine.sh "$arch"
done
