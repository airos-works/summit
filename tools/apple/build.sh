#!/bin/bash
# Generate a per-SDK Xcode project, then build Summit without an account.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdk=${1:-macosx}
arch=${ARCH:-arm64}
case "$sdk" in
    macosx) system=Darwin; minimum=15.0 ;;
    iphoneos|iphonesimulator) system=iOS; minimum=17.0 ;;
    *) echo "Unknown SDK $sdk" >&2; exit 1 ;;
esac
build="build-apple/$sdk-$arch"
crypto=$(tools/apple/crypto.sh "$sdk" "$arch")
cmake -S . -B "$build" -G Xcode -DSUMMIT_APPLE_APP=ON \
    -DCMAKE_SYSTEM_NAME="$system" -DCMAKE_OSX_SYSROOT="$sdk" \
    -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET="$minimum" \
    -DOPENSSL_INCLUDE_DIR="$crypto/include" -DOPENSSL_CRYPTO_LIBRARY="$crypto/lib/libcrypto.a"
if [[ ${2:-} == --generate ]]; then exit 0; fi
configuration=${CONFIGURATION:-Debug}
suffix=""
if [[ $sdk != macosx ]]; then suffix="-$sdk"; fi
app="$build/apple/$configuration$suffix/Summit.app"
# Xcode Archive can leave a link to its temporary installation directory
# where a later regular device build needs to create a real app bundle.
if [[ $sdk == iphoneos && -L $app && ! -e $app ]]; then
    case "$(readlink "$app")" in
        */ArchiveIntermediates/SummitBrowser/InstallationBuildProductsLocation/Applications/Summit.app)
            unlink "$app" ;;
    esac
fi
settings=(CODE_SIGNING_ALLOWED=NO ONLY_ACTIVE_ARCH=NO ARCHS="$arch" CURRENT_PROJECT_VERSION="${BUILD_NUMBER:-1}")
if [[ $sdk == macosx && $configuration == Release && ${SUMMIT_TEST_PROFILE:-0} == 1 ]]; then
    settings+=(SWIFT_ACTIVE_COMPILATION_CONDITIONS=SUMMIT_TEST_PROFILE)
fi
xcodebuild -quiet -project "$build/Summit.xcodeproj" -target SummitBrowser \
    -sdk "$sdk" -configuration "$configuration" -jobs "${JOBS:-6}" \
    "${settings[@]}"
if [[ $sdk == macosx || $sdk == *simulator ]]; then
    codesign --force --sign - "$app"
fi
echo "$app"
