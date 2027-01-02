#!/bin/bash
# Builds Summit's Android APKs from a checkout, start to end, for CI (and by hand):
# the engine tree from the pinned WebKit revision and engine/patches, the cerbero
# dependencies, the engine for each ABI, the staged libraries, then the debug and
# release APKs.
#
#   tools/android/ci-build-apk.sh [OUT_DIR] [ABI...]        (ABIs: arm64 x86_64; default both)
#
# Needs the Android SDK and NDK as ~/android/README.md sets them up (. ~/android/env.sh),
# and room under SUMMIT_ANDROID_ROOT (cerbero's prefixes and the engine builds: ~100 GB).
# Everything is incremental: a first run takes hours (dependencies and engines), later
# ones minutes plus whatever the engine patch changed.
#
# Environment:
#   SUMMIT_ENGINE_SOURCE        an engine tree to build instead of materializing one
#                               (tools/prepare-webkit.py into $SUMMIT_ANDROID_ROOT/webkit-ci)
#   SUMMIT_ANDROID_PGO_PROFILE  a .profdata for the arm64 engine (docs/android.md, PGO)
#   SUMMIT_ANDROID_JOBS         parallel jobs (default: the build scripts' own)
#   SUMMIT_ANDROID_ROOT         where dependencies and engine builds go (tools/android/env.sh)
#   SUMMIT_ANDROID_SDK_DIR      the SDK directory to use when there is no ~/android/env.sh
#
# Output: OUT_DIR (default build/android-apk) gets summit-<abi>-debug.apk,
# summit-<abi>-release-unsigned.apk, summit-universal-release-unsigned.apk (every
# ABI, when more than one was built), summit-release-unsigned.aab (the app bundle the
# Play store takes, with every ABI staged) and build-info.txt (commit, engine patch
# hash). Separate jobs sign the Play bundle and the side-load APKs.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${1:-$ROOT/build/android-apk}"
shift || true
ABIS=("$@")
[ ${#ABIS[@]} -gt 0 ] || ABIS=(arm64 x86_64)
case "${ABIS[*]}" in
    arm64|x86_64|'arm64 x86_64'|'x86_64 arm64') ;;
    *) echo 'Specify arm64, x86_64 or both once each' >&2; exit 2 ;;
esac

# The SDK, NDK tools, JDK and Gradle: ~/android/env.sh, or SUMMIT_ANDROID_SDK_DIR
# (the same layout, ~/android/README.md) for a CI user without its own copy.
if [ -z "${ANDROID_HOME:-}" ]; then
    if [ -n "${SUMMIT_ANDROID_SDK_DIR:-}" ]; then
        export JAVA_HOME="$SUMMIT_ANDROID_SDK_DIR/jdk" ANDROID_HOME="$SUMMIT_ANDROID_SDK_DIR/sdk"
        export ANDROID_SDK_ROOT="$ANDROID_HOME"
        export PATH="$JAVA_HOME/bin:$ANDROID_HOME/platform-tools:$SUMMIT_ANDROID_SDK_DIR/gradle/bin:$PATH"
    else
        . ~/android/env.sh
    fi
fi
# Whether an engine tree was given (tools/android/env.sh defaults it to .cache/WebKit).
ENGINE_SOURCE_GIVEN="${SUMMIT_ENGINE_SOURCE:-}"
. "$ROOT/tools/android/env.sh"
mkdir -p "$OUT"

if [ -z "$ENGINE_SOURCE_GIVEN" ]; then
    export SUMMIT_ENGINE_SOURCE="$SUMMIT_ANDROID_ROOT/webkit-ci"
    echo "== engine source: $SUMMIT_ENGINE_SOURCE"
    # The tree is CI's own: when the engine patch (or the upstream pin) changed
    # since the last run, put it back to the pinned revision and apply the
    # current patch (or clone the new pin).
    if ! python3 "$ROOT/tools/prepare-webkit.py" --destination "$SUMMIT_ENGINE_SOURCE"; then
        pin="$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["upstream"]["commit"])' "$ROOT/engine/sources.lock.json")"
        if [ "$(git -C "$SUMMIT_ENGINE_SOURCE" rev-parse HEAD 2>/dev/null)" = "$pin" ]; then
            echo "== engine source: reapplying the engine patch"
            git -C "$SUMMIT_ENGINE_SOURCE" reset -q --hard
            git -C "$SUMMIT_ENGINE_SOURCE" clean -qfd
        else
            echo "== engine source: new upstream pin, cloning again and building the engines anew"
            # Headers generated from the other revision would stay in their
            # builds and be found beside this one's. ccache keeps the objects.
            rm -rf "$SUMMIT_ANDROID_ROOT/build/engine-arm64" "$SUMMIT_ANDROID_ROOT/build/engine-x86_64" \
                "$SUMMIT_ENGINE_SOURCE"
        fi
        python3 "$ROOT/tools/prepare-webkit.py" --destination "$SUMMIT_ENGINE_SOURCE"
    fi
fi

for abi in "${ABIS[@]}"; do
    echo "== $abi: dependencies"
    "$ROOT/tools/android/build-deps.sh" "$abi"
    echo "== $abi: engine"
    if [ "$abi" = arm64 ] && [ -n "${SUMMIT_ANDROID_PGO_PROFILE:-}" ]; then
        SUMMIT_ANDROID_PGO="use:$SUMMIT_ANDROID_PGO_PROFILE" "$ROOT/tools/android/build-engine.sh" "$abi" install
    else
        SUMMIT_ANDROID_PGO= "$ROOT/tools/android/build-engine.sh" "$abi" install
    fi
    echo "== $abi: staging"
    python3 "$ROOT/tools/android/stage-engine.py" "$abi"
    # Tor tabs' tor and lyrebird (#357), as lib*.so in the app's jniLibs.
    echo "== $abi: tor"
    "$ROOT/tools/android/build-tor.sh" "$abi"
    echo "== $abi: sync"
    "$ROOT/tools/android/build-sync.sh" "$abi"
done

echo "== the content blocker's compiled lists"
"$ROOT/tools/fetch-prepared-lists.sh" "$ROOT/build/prepared-lists"

echo "== APKs"
# The version, from the commit as the Haiku packages' (0.1.0.git20261204.1608):
# versionCode counts the commit's minutes, so every later build installs over
# an earlier one.
export SUMMIT_ANDROID_VERSION_NAME="0.1.0.git$(TZ=UTC git -C "$ROOT" log -1 --format=%cd --date=format-local:%Y%m%d.%H%M)"
export SUMMIT_ANDROID_VERSION_CODE="$(( $(git -C "$ROOT" log -1 --format=%ct) / 60 ))"
echo "== version $SUMMIT_ANDROID_VERSION_NAME ($SUMMIT_ANDROID_VERSION_CODE)"
# The app's unit tests first: they need the staged libraries' Java classes, so
# they run here and not in .github/workflows/unit-tests.yml.
(cd "$ROOT/android" && ./gradlew --no-daemon -q :app:testDebugUnitTest)
(cd "$ROOT/android" && ./gradlew --no-daemon -q -Psummit.universalApk=true \
    :app:assembleDebug :app:assembleSideload :app:bundleRelease)
cp "$ROOT/android/app/build/outputs/bundle/release/app-release.aab" "$OUT/summit-release-unsigned.aab"

for abi in "${ABIS[@]}"; do
    case "$abi" in arm64) apkabi=arm64-v8a ;; *) apkabi=$abi ;; esac
    cp "$ROOT/android/app/build/outputs/apk/debug/app-$apkabi-debug.apk" "$OUT/summit-$apkabi-debug.apk"
    cp "$ROOT/android/app/build/outputs/apk/sideload/app-$apkabi-sideload-unsigned.apk" "$OUT/summit-$apkabi-release-unsigned.apk"
    python3 "$ROOT/tools/android/check-hardening.py" "$OUT/summit-$apkabi-release-unsigned.apk" "$apkabi" \
        --play-bundle "$OUT/summit-release-unsigned.aab"
done
# Every ABI in one APK (the download page's): only when all of them were built.
if [ ${#ABIS[@]} -ge 2 ]; then
    cp "$ROOT/android/app/build/outputs/apk/sideload/app-universal-sideload-unsigned.apk" "$OUT/summit-universal-release-unsigned.apk"
fi
{
    echo "version $SUMMIT_ANDROID_VERSION_NAME ($SUMMIT_ANDROID_VERSION_CODE)"
    echo "commit $(git -C "$ROOT" rev-parse HEAD)"
    echo "engine patch $(sha256sum "$ROOT/engine/patches/0001-haiku-port.patch" | cut -d' ' -f1)"
    echo "pgo ${SUMMIT_ANDROID_PGO_PROFILE:-none}"
} > "$OUT/build-info.txt"
ls -la "$OUT"
