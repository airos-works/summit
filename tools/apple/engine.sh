#!/bin/bash
# A private checkout per pin and patch set. Do not touch the shared Haiku tree.
set -euo pipefail
cd "$(dirname "$0")/../.."
repo=$PWD
sdk=${1:-macosx}
[[ $sdk == macosx ]] || { echo "Only macOS builds Summit WebKit" >&2; exit 1; }
patches=(engine/apple/*.patch)
root=${SUMMIT_APPLE_ROOT:-"$repo/.cache/apple"}
inputs=(engine/sources.lock.json "${patches[@]}" tools/apple/xcode-sources.py)
identity=$(cat "${inputs[@]}" | shasum -a 256 | cut -d' ' -f1)
source="$root/WebKit-$identity"
# Keep the reference build available for same-machine A/B comparisons.
# Both configurations use the identical patched sources and engine identity.
lto=${SUMMIT_APPLE_LTO:-thin}
case "$lto" in
    none) export WEBKIT_OUTPUTDIR="$root/objects-$sdk" ;;
    thin) export WEBKIT_OUTPUTDIR="$root/objects-$sdk-thin" ;;
    *) echo "SUMMIT_APPLE_LTO must be none or thin" >&2; exit 1 ;;
esac
case "${2:-}" in
    --identity) echo "$identity"; exit ;;
    --products) echo "$WEBKIT_OUTPUTDIR/Release"; exit ;;
esac
python3 - <<'VERIFY'
import hashlib, json, pathlib
patch = json.loads(pathlib.Path('engine/sources.lock.json').read_text())['patch']
if hashlib.sha256(pathlib.Path(patch['path']).read_bytes()).hexdigest() != patch['sha256']:
    raise SystemExit('Summit patch differs from engine/sources.lock.json')
VERIFY
mkdir -p "$root"
if [[ ! -e "$source" ]]; then
    stage=$(mktemp -d "$root/prepare.XXXXXXXX")
    trap 'rm -rf "$stage"' EXIT
    python3 tools/prepare-webkit.py --destination "$stage/src"
    git -C "$stage/src" sparse-checkout add WebKit.xcworkspace WebKitLibraries resources
    for patch in "${patches[@]}"; do
        sed "s/SUMMIT_ENGINE_ID/$identity/g" "$patch" | git -C "$stage/src" apply -
    done
    python3 tools/apple/xcode-sources.py "$stage/src"
    mv "$stage/src" "$source"
fi
cd -P "$source"
grep -q "$identity" Source/WebKit/UIProcess/API/Cocoa/WKWebView.mm
python3 "$repo/tools/apple/check-sources.py" "$PWD"
if [[ ${2:-} == --check ]]; then exit 0; fi
Tools/Scripts/build-webkit --sdk=macosx --release --only="Everything up to WebKit" --lto-mode="$lto" \
    -jobs "${JOBS:-5}" -quiet ARCHS=arm64 ONLY_ACTIVE_ARCH=YES \
    GCC_GENERATE_DEBUGGING_SYMBOLS=NO COMPILER_INDEX_STORE_ENABLE=NO
