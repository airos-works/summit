#!/bin/bash
# The Mac launcher supplies Summit WebKit. iOS uses its system engine.
set -euo pipefail
cd "$(dirname "$0")"
if [[ -d Summit.app ]]; then
    sdk=$(cat SDK)
    app="$PWD/Summit.app"
    if [[ $sdk == macosx ]]; then
        exec "$app/Contents/MacOS/Summit" "$@"
    fi
else
    cd ../..
    sdk=${1:-macosx}
    if [[ $# -gt 0 ]]; then shift; fi
    suffix=""
    if [[ "$sdk" != macosx ]]; then suffix="-$sdk"; fi
    app="$PWD/build-apple/$sdk-arm64/apple/${CONFIGURATION:-Debug}$suffix/Summit.app"
fi
if [[ $sdk == macosx ]]; then
    products=$(tools/apple/engine.sh macosx --products)
    for framework in WebKit WebCore JavaScriptCore; do
        if [[ ! -f "$products/$framework.framework/$framework" ]]; then
            echo "Missing $framework. Run tools/apple/engine.sh macosx first." >&2
            exit 1
        fi
    done
    export DYLD_FRAMEWORK_PATH="$products" DYLD_LIBRARY_PATH="$products"
    export __XPC_DYLD_FRAMEWORK_PATH="$products" __XPC_DYLD_LIBRARY_PATH="$products"
    export WEBKIT_UNSET_DYLD_FRAMEWORK_PATH=YES
    exec "$app/Contents/MacOS/Summit" "$@"
fi
if [[ $sdk != iphonesimulator ]]; then
    echo "Use macosx or iphonesimulator. Device builds require signing." >&2
    exit 1
fi
device=${DEVICE:-booted}
# CI measures cold installation separately from the running browser. Keep
# the same app path and environment for both phases and for ordinary runs.
case "${SUMMIT_SIMULATOR_PHASE:-both}" in
    install) exec xcrun simctl install "$device" "$app" ;;
    launch) ;;
    both) xcrun simctl install "$device" "$app" ;;
    *) echo "Unknown simulator phase" >&2; exit 2 ;;
esac
exec xcrun simctl launch --terminate-running-process --console "$device" works.airos.summit "$@"
