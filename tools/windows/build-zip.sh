#!/bin/bash
# The same libzip release as Summit on Linux. Only deflate is needed
# for extension packages. WebKit verifies CRX and XPI signatures.
set -euo pipefail
. "$(dirname "$0")/env.sh"
package=libzip-1.11.4
sha=8a247f57d1e3e6f6d11413b12a6f28a9d388de110adc0ec608d893180ed7097b
mkdir -p "$root/zip"
cd "$root/zip"
inputs=$(sha256sum "$repo/tools/windows/"{build-zip.sh,toolchain.cmake} "$deps/lib/zlib.lib" "$deps/include/zlib.h" | sha256sum | cut -d' ' -f1)
if [[ -e $inputs.done && -f prefix/lib/zip.lib && -f prefix/include/zip.h && -f prefix/LICENSE ]]; then
    exit 0
fi
if ! echo "$sha  $package.tar.xz" | sha256sum -c --status; then
    curl -fsSL --retry 4 -o "$package.tar.xz.part" "https://libzip.org/download/$package.tar.xz"
    echo "$sha  $package.tar.xz.part" | sha256sum -c -
    mv "$package.tar.xz.part" "$package.tar.xz"
fi
rm -rf "$package" build prefix
rm -f ./*.done
tar xf "$package.tar.xz"
cmake -G Ninja -S "$package" -B build -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$repo/tools/windows/toolchain.cmake" -DCMAKE_INSTALL_PREFIX="$PWD/prefix" \
    -DZLIB_INCLUDE_DIR="$deps/include" -DZLIB_LIBRARY="$deps/lib/zlib.lib" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_TOOLS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_REGRESS=OFF \
    -DBUILD_OSSFUZZ=OFF -DBUILD_DOC=OFF -DENABLE_GNUTLS=OFF -DENABLE_MBEDTLS=OFF -DENABLE_OPENSSL=OFF \
    -DENABLE_COMMONCRYPTO=OFF -DENABLE_WINDOWS_CRYPTO=OFF -DENABLE_LZMA=OFF -DENABLE_BZIP2=OFF -DENABLE_ZSTD=OFF
cmake --build build --target install -j "$jobs"
cp "$package/LICENSE" prefix/
test -s prefix/lib/zip.lib
touch "$inputs.done"
