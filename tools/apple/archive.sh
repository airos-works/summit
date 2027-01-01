#!/bin/bash
# Product > Archive. CI and ordinary invocations never provision or sign.
set -euo pipefail
cd "$(dirname "$0")/../.."
build=build-apple/iphoneos-arm64
version=${BUILD_NUMBER:-1}
settings=(CODE_SIGNING_ALLOWED=NO)
if [[ $# -ne 0 ]]; then
    if [[ $# -ne 3 || $1 != --signed || ! $2 =~ ^[A-Z0-9]{10}$ || ! $3 =~ ^[1-9][0-9]*$ ]]; then
        echo "Usage: $0 [--signed TEAM_ID BUILD_NUMBER]" >&2
        exit 2
    fi
    team=$2
    version=$3
    settings=(-allowProvisioningUpdates CODE_SIGN_STYLE=Automatic DEVELOPMENT_TEAM="$team" CODE_SIGNING_ALLOWED=YES)
fi
ARCH=arm64 tools/apple/build.sh iphoneos --generate
stage=$(mktemp -d "$PWD/build-apple/archive.XXXXXXXX")
archive="$stage/Summit.xcarchive"
xcodebuild -quiet -project "$build/Summit.xcodeproj" -scheme SummitBrowser \
    -configuration Release -destination 'generic/platform=iOS' -jobs "${JOBS:-6}" \
    -archivePath "$archive" "${settings[@]}" CURRENT_PROJECT_VERSION="$version" archive
if [[ $(plutil -extract ApplicationProperties.CFBundleVersion raw "$archive/Info.plist") != "$version" ]]; then
    echo "Archive build number differs from the requested version" >&2
    exit 1
fi
if [[ $# == 0 ]]; then
    tools/apple/package.sh iphoneos "$archive"
else
    tools/apple/verify-signed.sh "$archive" "$team"
fi
echo "$archive"
