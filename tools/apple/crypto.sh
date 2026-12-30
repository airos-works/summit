#!/bin/bash
# Static libcrypto for the requested Apple SDK. Keep device and simulator
# libraries separate even when both use arm64.
set -euo pipefail
cd "$(dirname "$0")/../.."
version=3.5.10
sha=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
sdk=${1:?specify an SDK}
arch=${2:-arm64}
case "$sdk-$arch" in
    macosx-arm64|macosx-x86_64) target=darwin64-$arch-cc; triple=$arch-apple-macos14.0 ;;
    iphoneos-arm64) target=ios64-xcrun; triple=arm64-apple-ios17.0 ;;
    iphonesimulator-arm64) target=iossimulator-arm64-xcrun; triple=arm64-apple-ios17.0-simulator ;;
    *) echo "Unsupported SDK or architecture: $sdk $arch" >&2; exit 1 ;;
esac
root="$PWD/.cache/apple"
prefix="$root/crypto-$version-$sdk-$arch"
if [[ ! -e "$prefix/ready" ]]; then
    mkdir -p "$root"
    cd "$root"
    archive=openssl-$version.tar.gz
    if [[ ! -f $archive ]]; then
        curl --retry 3 -fsSL "https://github.com/openssl/openssl/releases/download/openssl-$version/$archive" -o "$archive.part"
        mv "$archive.part" "$archive"
    fi
    echo "$sha  $archive" | shasum -a 256 -c >&2
    work=$(mktemp -d "$root/openssl.XXXXXX")
    trap 'rm -rf "$work"' EXIT
    tar xzf "$archive" -C "$work"
    cd "$work/openssl-$version"
    ./Configure "$target" no-shared no-tests no-docs no-apps --prefix="$prefix" --libdir=lib "-target $triple" >&2
    make -j"${JOBS:-6}" build_libs > /dev/null
    make install_dev > /dev/null
    xcrun lipo "$prefix/lib/libcrypto.a" -verify_arch "$arch"
    touch "$prefix/ready"
fi
echo "$prefix"
