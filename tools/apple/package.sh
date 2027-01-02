#!/bin/bash
# Development bundle, with the same paths the smoke test used. Xcode frameworks
# contain symlinks, so put them in a tar archive before uploading to Actions.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdk=${1:-macosx}
case "$sdk" in
    macosx|iphonesimulator|iphoneos) ;;
    *) echo "Development archives support macosx, iphonesimulator and iphoneos." >&2; exit 1 ;;
esac
suffix=""
if [[ "$sdk" != macosx ]]; then suffix="-$sdk"; fi
app="build-apple/$sdk-arm64/apple/${CONFIGURATION:-Debug}$suffix/Summit.app"
if [[ $# -gt 1 ]]; then
    [[ $sdk == iphoneos && $2 == *.xcarchive ]] || exit 2
    [[ $# == 2 || ( $# == 3 && $3 == --verify-only ) ]] || exit 2
    archive=$2
    app="$archive/Products/Applications/Summit.app"
    path=$(plutil -extract ApplicationProperties.ApplicationPath raw "$archive/Info.plist")
    [[ $path == Applications/Summit.app && -x "$app/Summit" ]]
    symbols="$archive/dSYMs/Summit.app.dSYM/Contents/Resources/DWARF/Summit"
    uuid=$(xcrun dwarfdump --uuid "$app/Summit" | awk '/arm64/ { print $2 }')
    debug_uuid=$(xcrun dwarfdump --uuid "$symbols" | awk '/arm64/ { print $2 }')
    if [[ -z $uuid || $debug_uuid != "$uuid" ]]; then
        echo "Missing or mismatched Summit archive debug symbols" >&2
        exit 1
    fi
fi
name="Summit-$sdk-arm64"
work=$(mktemp -d "$PWD/build-apple/package.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
bundle="$work/$name"
mkdir -p "$bundle"
ditto "$app" "$bundle/Summit.app"
echo "$sdk" > "$bundle/SDK"
if [[ $sdk != iphoneos ]]; then cp tools/apple/run.sh "$bundle/"; fi
if [[ $sdk == macosx ]]; then
    products=$(tools/apple/engine.sh macosx --products)
    contents="$bundle/Summit.app/Contents"
    test -x "$contents/Helpers/summit-rclone"
    test -s "$contents/Resources/summit-rclone.notices.txt"
    frameworks="$contents/Frameworks"
    plist="$contents/Info.plist"
    mv "$contents/MacOS/Summit" "$contents/MacOS/SummitBrowser"
    codesign --force --sign - "$contents/MacOS/SummitBrowser"
    xcrun --sdk macosx clang -arch arm64 -mmacosx-version-min=14.0 -Os -Wall -Wextra -Werror \
        tools/apple/launcher.c -o "$contents/MacOS/Summit"
    ln -s run.sh "$bundle/Summit.command"
    mkdir -p "$frameworks"
    shopt -s nullglob
    for item in "$products"/*.{framework,xpc,appex,dylib}; do
        ditto "$item" "$frameworks/$(basename "$item")"
    done
    test -f "$frameworks/WebKit.framework/WebKit"
    test -s "$frameworks/WebInspectorUI.framework/Resources/Main.html"
    # On a clean build Xcode can finish these frameworks before installing
    # jsc, libWebKitSwift and the XPC services. Verify the helpers and seal
    # only the staged development frameworks, leaving service entitlements
    # and the engine cache untouched. Verify XPC symlinks in the outer app.
    for helper in "$frameworks"/JavaScriptCore.framework/Versions/Current/Helpers/* \
                  "$frameworks"/WebKit.framework/Versions/Current/Frameworks/*.dylib \
                  "$frameworks"/*.xpc; do
        codesign --verify --strict "$helper"
    done
    for framework in JavaScriptCore WebKit; do
        codesign --force --sign - "$frameworks/$framework.framework"
    done
    # Xcode's application minimum alone can be older than the engine's.
    minimum=$(xcrun vtool -show-build "$frameworks/WebKit.framework/WebKit" | awk '$1 == "minos" { print $2 }')
    test -n "$minimum"
    plutil -replace LSMinimumSystemVersion -string "$minimum" "$plist"
    codesign --force --sign - "$bundle/Summit.app"
    codesign --verify --deep --strict "$bundle/Summit.app"
else
    executable="$bundle/Summit.app/Summit"
    test -s "$bundle/Summit.app/libsummit-sync.a.notices.txt"
    python3 - "$bundle/Summit.app/Info.plist" "$bundle/Summit.app/PrivacyInfo.xcprivacy" <<'VERIFY'
import plistlib
import sys

with open(sys.argv[1], 'rb') as file:
    info = plistlib.load(file)
with open(sys.argv[2], 'rb') as file:
    manifest = plistlib.load(file)
with open('apple/PrivacyInfo.xcprivacy', 'rb') as file:
    if manifest != plistlib.load(file) or not manifest.get('NSPrivacyAccessedAPITypes'):
        raise SystemExit('Missing or unexpected Summit privacy manifest')
if info.get('CFBundleIdentifier') != 'works.airos.summit':
    raise SystemExit('Unexpected Summit bundle ID')
if set(info['UIDeviceFamily']) != {1, 2} or info['MinimumOSVersion'] != '17.0':
    raise SystemExit('Expected an iOS 17.0 build for both iPhone and iPad')
VERIFY
    xcrun lipo "$executable" -verify_arch arm64
    dependencies=$(xcrun otool -L "$executable")
    grep -Fq '/System/Library/Frameworks/WebKit.framework/WebKit ' <<< "$dependencies"
    if [[ -e "$bundle/Summit.app/Frameworks/WebKit.framework" ]] ||
        grep -Eq 'PrivateFrameworks|@rpath/WebKit.framework' <<< "$dependencies" ||
        strings "$executable" | grep -E 'summitApplyPreferences|summitExcludeRuleLists|summitEngineIdentity|^(_webView:getContextMenuFromProposedMenu:forElement:userInfo:completionHandler:|_inspector|_mainFrame|_setDeveloperExtrasEnabled:|showMainResourceForFrame:|_setAllowsPictureInPictureMediaPlayback:|_mediaMutedState|_setPageMuted:|_webProcessIdentifier|_isPlayingAudio|_isPictureInPictureActive|_displayCaptureState|_systemAudioCaptureState)$'; then
        echo "Unexpected private dependency in $sdk" >&2
        exit 1
    fi
fi
if [[ ${3:-} == --verify-only ]]; then exit 0; fi
tar -C "$work" -czf "$work/$name.tar.gz" "$name"
mv "$work/$name.tar.gz" "build-apple/$name.tar.gz"
