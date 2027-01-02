#!/bin/bash
# The parts of the engine that build without WebKit or Haiku, for
# tests/engine, and what those tests read:
#   tools/ci/engine-sources.sh OUT
# OUT/WebKit    those files, from the pinned WebKit and engine/patches
# OUT/packager  Shaka Packager, for encrypted media
# OUT/vectors   Chromium's encrypted media (tests/engine/vectors.sha256)
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"
out=$(cd "$1" && pwd)
url=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["upstream"]["url"])' "$root/engine/sources.lock.json")
commit=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["upstream"]["commit"])' "$root/engine/sources.lock.json")

rm -rf "$out/WebKit"
git init -q "$out/WebKit"
cd "$out/WebKit"
git remote add origin "$url"
git sparse-checkout set --no-cone \
    /Source/ThirdParty/libwebrtc/Source/third_party/libwebm/ \
    /Source/ThirdParty/libwebrtc/Source/third_party/opus/src/include/ \
    /Source/WTF/ \
    /Source/bmalloc/ \
    '/Source/JavaScriptCore/yarr/*.h' \
    /Source/JavaScriptCore/runtime/JSExportMacros.h \
    /Source/WebCore/contentextensions/ \
    /LayoutTests/imported/w3c/web-platform-tests/media-source/mp4/test.mp4
git fetch -q --depth 1 --filter=blob:none origin "$commit"
git checkout -q FETCH_HEAD
git apply --whitespace=nowarn \
    --include='Source/ThirdParty/libwebrtc/Source/third_party/libwebm/*' \
    --include='Source/JavaScriptCore/runtime/IntlLunisolar*.h' \
    --include='Source/WebCore/Modules/compression/SummitBrotliStream.h' \
    --include='Source/WebKit/UIProcess/haiku/usb/SerialSessionHaiku.h' \
    --include='Source/WebCore/Modules/speech/haiku/*' \
    --include='Source/WebCore/page/FingerprintingCapabilitiesSummit.h' \
    --include='Source/WebCore/html/CanvasNoisePixelsSummit.h' \
    --include='Source/WebCore/html/canvas/CanvasReadbacksSummit.h' \
    --include='Source/WebCore/html/parser/SimpleHTMLCommentSummit.h' \
    --include='Source/WebCore/platform/bluetooth/haiku/*' \
    --include='Source/WebCore/platform/graphics/CanvasDisplayPixelsSummit.h' \
    --include='Source/WebCore/platform/graphics/CanvasSnapshotDelaySummit.h' \
    --include='Source/WebCore/platform/graphics/haiku/CencCryptoHaiku.*' \
    --include='Source/WebCore/platform/graphics/haiku/Dash*Haiku.*' \
    --include='Source/WebCore/platform/graphics/haiku/FragmentedMP4ParserHaiku.*' \
    --include='Source/WebCore/platform/graphics/haiku/HLSPlaylistHaiku.*' \
    --include='Source/WebCore/platform/graphics/haiku/MPEG*ParserHaiku.*' \
    --include='Source/WebCore/platform/graphics/haiku/VideoSequenceHaiku.h' \
    --include='Source/WebCore/platform/graphics/haiku/WebMParserHaiku.*' \
    --include='Source/WebCore/platform/graphics/egl/TextureUploadSummit.h' \
    --include='Source/WebCore/platform/graphics/texmap/coordinated/TileUploadSummit.h' \
    --include='Source/WebCore/platform/graphics/texmap/coordinated/VideoColorMatrixSummit.h' \
    --include='Source/WTF/*' \
    --include='Source/bmalloc/*' \
    --include='Source/JavaScriptCore/yarr/*.h' \
    --include='Source/WebCore/contentextensions/*' \
    --include='Source/WebKit/GPUProcess/graphics/WorkerWebGLFrameBudgetSummit.h' \
    --include='Source/WebKit/Shared/WebGLFloatUniformSummit.h' \
    --include='Source/WebKit/Shared/CanvasDisplayBitmapsSummit.h' \
    --include='Source/WebKit/Shared/haiku/ReadbackRowsHaiku.h' \
    --include='Source/WebKit/UIProcess/Extensions/haiku/WebExtensionCRXHaiku.*' \
    --include='Source/WebKit/UIProcess/Extensions/haiku/WebExtensionDeclarativeNetRequestRulesHaiku.*' \
    --include='Source/WebKit/UIProcess/Extensions/haiku/WebExtensionDeclarativeNetRequestURLFilter.*' \
    "$root/engine/patches/0001-haiku-port.patch"

fetch() { # URL FILE
    [ -s "$2" ] || curl -fsSL --retry 8 --retry-all-errors --retry-max-time 600 -o "$2" "$1"
}
fetch https://github.com/shaka-project/shaka-packager/releases/download/v3.4.2/packager-linux-x64 "$out/packager"
echo "7bdefe5a25fe84535c6c1a425f4c3c6b65fa85c441c2aeba01254b3c0f4b1956  $out/packager" | sha256sum -c --quiet
chmod +x "$out/packager"
# The published extension that tools/test-engine-extension-crx-fixtures.py wants.
crx=b6be71ed3e3e85eaad8f02710b9071d06428e141d942c43d5f65d4526e82dc3e
packages=$root/.cache/extension-corpus/packages/$crx
mkdir -p "$packages" "$out/vectors"
fetch https://github.com/gorhill/uBlock/releases/download/1.74.0/uBlock0_1.74.0.chromium.crx "$packages/uBlock0_1.74.0.chromium.crx"
echo "$crx  $packages/uBlock0_1.74.0.chromium.crx" | sha256sum -c --quiet
cd "$out/vectors"
while read -r _ name; do
    fetch "https://raw.githubusercontent.com/chromium/chromium/670b6f192f4668d2ac2c06bd77ec3e4eeda7d648/media/test/data/$name" "$name"
done < "$root/tests/engine/vectors.sha256"
sha256sum -c --quiet "$root/tests/engine/vectors.sha256"
