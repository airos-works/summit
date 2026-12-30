#!/bin/bash
# Exercise the same scheme as Product > Archive without an Apple account.
set -euo pipefail
cd "$(dirname "$0")/../.."
build=build-apple/iphoneos-arm64
ARCH=arm64 tools/apple/build.sh iphoneos --generate
stage=$(mktemp -d "$PWD/build-apple/archive.XXXXXXXX")
archive="$stage/Summit.xcarchive"
xcodebuild -quiet -project "$build/Summit.xcodeproj" -scheme SummitBrowser \
    -configuration Release -destination 'generic/platform=iOS' -jobs "${JOBS:-6}" \
    -archivePath "$archive" CODE_SIGNING_ALLOWED=NO CURRENT_PROJECT_VERSION="${BUILD_NUMBER:-1}" archive
tools/apple/package.sh iphoneos "$archive"
echo "$archive"
