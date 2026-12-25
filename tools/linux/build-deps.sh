#!/bin/bash
# Builds the libraries Summit's Linux engine needs at versions Ubuntu 24.04
# does not have, into $SUMMIT_LINUX_ROOT/deps/<arch> (/opt/summit-deps in the
# container, in arm64's sysroot for arm64: env.sh):
#
#   ICU 78.3        air/OS's and Android's version (engine/icu.lock.json): the
#                   same Unicode data, IDNA, Intl and text breaking. Shipped in
#                   /opt/summit/lib (sonames are versioned, so the system's ICU
#                   can be loaded beside it).
#   OpenSSL 3.5     static, hidden inside the engine: WebCrypto and the QUIC
#                   TLS interface WebTransport needs (3.5 and later only).
#   ngtcp2, nghttp3 static: WebTransport over HTTP/3, as on air/OS and Android.
#   libzip 1.11     extension archives (the engine needs 1.11; Ubuntu 24.04 has
#                   1.7). Shipped in /opt/summit/lib.
#   libsoup 3.6.6  the same fixes as on Android, including cancelling a
#                   local request before its HTTP/2 headers are sent (#544).
#   libcurl 8       static, HTTPS only, for the shared core's extension store
#                   downloads (src/core/ExtensionStoreDownload): distributions'
#                   libcurl.so.4 differ in symbol versions.
#   libjxl          shared, shipped: Fedora and Debian have other sonames.
#   libjpeg-turbo   static, hidden inside the engine (its version script
#   libxml2 2.13    exports only the API): their sonames differ between the
#   libxslt 1.1.45  distributions (libjpeg .so.8 on Ubuntu, .so.62 on Debian and
#                   Fedora; libxml2 .so.16 from 2.14), and a shared copy shipped
#                   with Summit would take the place of the system's in the
#                   libraries that load it beside the engine (GdkPixbuf, ...).
#
#   tools/linux/run.sh tools/linux/build-deps.sh <x86_64|arm64>
#
# arm64's ICU needs the x86_64 ICU build (its tools generate the data), so
# build x86_64 first. Each library is skipped when its stamp says it is built.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
[ $# -eq 1 ] || { sed -n 2,25p "$0"; exit 2; }
summit_linux_arch "$1"

SOURCES="$SUMMIT_LINUX_ROOT/sources"
WORK="$SUMMIT_LINUX_ROOT/deps/build-$SUMMIT_ARCH"
mkdir -p "$SOURCES" "$WORK"
[ -d "$SUMMIT_DEPS" ] || { echo "$SUMMIT_DEPS is not mounted: start this with tools/linux/run.sh" >&2; exit 1; }
# Configured for /opt/summit-deps, installed where arm64's sysroot has it.
PREFIX="$SUMMIT_DEPS_PREFIX"
export DESTDIR="$SUMMIT_SYSROOT"
export CC="$SUMMIT_CC" CXX="$SUMMIT_CXX" AR=llvm-ar RANLIB=llvm-ranlib NM=llvm-nm
export CFLAGS="-O2 -fPIC $SUMMIT_HARDEN_CFLAGS $SUMMIT_HARDEN_ZERO_CFLAGS $SUMMIT_HARDEN_ARCH_CFLAGS" LDFLAGS="-fuse-ld=lld $SUMMIT_HARDEN_LDFLAGS"
export CXXFLAGS="$CFLAGS"
HOST_ARGS=()
[ "$SUMMIT_ARCH" = arm64 ] && HOST_ARGS=(--host=aarch64-linux-gnu)

fetch() { # URL SHA256 -> path of the tarball
    local file="$SOURCES/$(basename "$1")"
    if [ ! -f "$file" ]; then
        curl -fL --retry 3 -o "$file.part" "$1"
        mv "$file.part" "$file"
    fi
    echo "$2  $file" | sha256sum -c --quiet - >&2 || { echo "checksum mismatch: $file" >&2; rm -f "$file"; exit 1; }
    echo "$file"
}
unpack() { # TARBALL DIR
    rm -rf "$2"; mkdir -p "$2"
    tar -xf "$1" -C "$2" --strip-components=1
}
# Keep the version in the stamp on persistent builders, so a source update
# rebuilds the static archives even when the compiler flags haven't changed.
OPENSSL_VERSION=3.5.10
CURL_VERSION=8.24.0
LIBXSLT_VERSION=1.1.45
HIGHWAY_VERSION=1.3.0
LIBJXL_VERSION=0.13.0
# A new SDK key must also invalidate the installed library on an incremental
# builder, even when the patch filename and compiler flags stayed the same.
SOUP_INPUTS=$(cd "$SUMMIT_REPO" && sha256sum tools/android/cerbero-recipes/libsoup/00[0-9][0-9]-*.patch | sha256sum)
ICU_INPUTS=$(sha256sum < "$SUMMIT_REPO/engine/icu.lock.json")
stamp() {
    local value="$CFLAGS | $LDFLAGS"
    case "$1" in
        libsoup) value+=" | $SOUP_INPUTS" ;;
        icu) value+=" | $ICU_INPUTS" ;;
        openssl) value+=" | $OPENSSL_VERSION" ;;
        curl) value+=" | $CURL_VERSION | $OPENSSL_VERSION" ;;
        libxslt) value+=" | $LIBXSLT_VERSION" ;;
        libjxl) value+=" | $LIBJXL_VERSION | $HIGHWAY_VERSION" ;;
    esac
    echo "$value"
}
built() { [ "$(cat "$SUMMIT_DEPS/.stamp-$1" 2>/dev/null)" = "$(stamp "$1")" ]; }
done_() { stamp "$1" > "$SUMMIT_DEPS/.stamp-$1"; echo "== $1 built for $SUMMIT_ARCH"; }
cmake_lib() { # SRC BUILD options...
    local src=$1 build=$2; shift 2
    cmake -G Ninja -S "$src" -B "$build" -DCMAKE_TOOLCHAIN_FILE="$SUMMIT_TOOLCHAIN" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_PREFIX_PATH="$PREFIX" "$@"
    ninja -C "$build" -j "$SUMMIT_LINUX_JOBS" install
}

# Building the libraries (the first run, or after a version change) waits for
# the build servers' lock as big engine builds do (build-engine.sh): ICU and
# OpenSSL at every job beside an engine build of air/OS's once left the server
# without memory. With every library built, nothing waits.
if [ -z "${SUMMIT_DEPS_LOCKED:-}" ] && [ -n "$SUMMIT_BUILD_LOCK" ] && [ -d "$(dirname "$SUMMIT_BUILD_LOCK")" ]; then
    for lib in icu openssl nghttp3 ngtcp2 curl libjpeg libxml2 libxslt libjxl libzip libsoup; do
        if ! built "$lib"; then
            echo "waiting for $SUMMIT_BUILD_LOCK (another engine build)" >&2
            SUMMIT_DEPS_LOCKED=1 exec flock "$SUMMIT_BUILD_LOCK" "$0" "$@"
        fi
    done
fi

# SoupMessage::starting must be able to stop even a reused HTTP/2 connection
# before any headers go out. Use the Android patches for that (#544) and cookie dates (#541).
if ! built libsoup; then
    tarball=$(fetch https://download.gnome.org/sources/libsoup/3.6/libsoup-3.6.6.tar.xz \
        51ed0ae06f9d5a40f401ff459e2e5f652f9a510b7730e1359ee66d14d4872740)
    unpack "$tarball" "$WORK/soup-src"
    for fix in "$SUMMIT_REPO"/tools/android/cerbero-recipes/libsoup/00[0-9][0-9]-*.patch; do
        patch -d "$WORK/soup-src" -p1 < "$fix"
    done
    rm -rf "$WORK/soup"
    CROSS=()
    if [ "$SUMMIT_ARCH" = arm64 ]; then
        cat > "$WORK/soup-arm64.ini" <<CROSSFILE
[binaries]
c = ['clang', '--target=aarch64-linux-gnu', '--sysroot=$SUMMIT_SYSROOT']
ar = 'llvm-ar'
strip = 'llvm-strip'
pkg-config = 'pkg-config'
[properties]
sys_root = '$SUMMIT_SYSROOT'
pkg_config_libdir = '$PKG_CONFIG_LIBDIR'
[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
CROSSFILE
        CROSS=(--cross-file "$WORK/soup-arm64.ini")
    fi
    meson setup "$WORK/soup" "$WORK/soup-src" "${CROSS[@]}" --prefix "$PREFIX" --libdir lib \
        --buildtype release --wrap-mode=nofallback -Dtests=false -Dtls_check=false \
        -Dintrospection=disabled -Dvapi=disabled -Ddocs=disabled
    ninja -C "$WORK/soup" -j "$SUMMIT_LINUX_JOBS" install
    done_ libsoup
fi

# ICU
if ! built icu; then
    ICU_VERSION=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$SUMMIT_REPO/engine/icu.lock.json")
    ICU_URL=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["url"])' "$SUMMIT_REPO/engine/icu.lock.json")
    ICU_SHA=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["sha256"])' "$SUMMIT_REPO/engine/icu.lock.json")
    tarball=$(fetch "$ICU_URL" "$ICU_SHA")
    unpack "$tarball" "$WORK/icu-src"
    rm -rf "$WORK/icu"; mkdir -p "$WORK/icu"
    CROSS=()
    if [ "$SUMMIT_ARCH" = arm64 ]; then
        NATIVE="$SUMMIT_LINUX_ROOT/deps/build-x86_64/icu"
        [ -x "$NATIVE/bin/icupkg" ] || { echo "build x86_64 deps first (ICU's tools)" >&2; exit 1; }
        CROSS=(--with-cross-build="$NATIVE")
    fi
    (cd "$WORK/icu" && "$WORK/icu-src/source/configure" --prefix="$PREFIX" --libdir="$PREFIX/lib" \
        "${HOST_ARGS[@]}" "${CROSS[@]}" --disable-tests --disable-samples --disable-static --enable-shared \
        --with-data-packaging=library && make -j "$SUMMIT_LINUX_JOBS" && make install DESTDIR="$DESTDIR")
    done_ icu
fi

# OpenSSL (static, position independent: linked into libWPEWebKit with its symbols hidden)
if ! built openssl; then
    tarball=$(fetch "https://github.com/openssl/openssl/releases/download/openssl-$OPENSSL_VERSION/openssl-$OPENSSL_VERSION.tar.gz" \
        809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03)
    unpack "$tarball" "$WORK/openssl"
    TARGET=linux-x86_64; [ "$SUMMIT_ARCH" = arm64 ] && TARGET=linux-aarch64
    # The system's certificate store (/etc/ssl/certs on Debian, Ubuntu and Fedora).
    (cd "$WORK/openssl" && ./Configure "$TARGET" no-shared no-tests no-docs no-apps -fPIC \
        --prefix="$PREFIX" --libdir=lib --openssldir=/etc/ssl &&
        make -j "$SUMMIT_LINUX_JOBS" build_libs && make install_dev DESTDIR="$DESTDIR")
    done_ openssl
fi

# nghttp3 and ngtcp2 (static)
if ! built nghttp3; then
    tarball=$(fetch https://github.com/ngtcp2/nghttp3/releases/download/v1.18.0/nghttp3-1.18.0.tar.xz \
        aad782c23d3f01bd4bb52c8bac7a553b631ef8115fd1612703df6183449fef19)
    unpack "$tarball" "$WORK/nghttp3"
    cmake_lib "$WORK/nghttp3" "$WORK/nghttp3/b" -DENABLE_LIB_ONLY=ON -DENABLE_STATIC_LIB=ON -DENABLE_SHARED_LIB=OFF -DBUILD_TESTING=OFF
    done_ nghttp3
fi
if ! built ngtcp2; then
    tarball=$(fetch https://github.com/ngtcp2/ngtcp2/releases/download/v1.25.0/ngtcp2-1.25.0.tar.xz \
        2a34d2484ba17847a5d11965704e9dd0fac4c6d8efc75ffe1ec7de66d8c6b6fb)
    unpack "$tarball" "$WORK/ngtcp2"
    cmake_lib "$WORK/ngtcp2" "$WORK/ngtcp2/b" -DENABLE_LIB_ONLY=ON -DENABLE_STATIC_LIB=ON -DENABLE_SHARED_LIB=OFF \
        -DENABLE_OPENSSL=ON -DENABLE_GNUTLS=OFF -DENABLE_BORINGSSL=OFF -DENABLE_WOLFSSL=OFF -DENABLE_PICOTLS=OFF \
        -DBUILD_TESTING=OFF -DOPENSSL_ROOT_DIR="$PREFIX" -DOPENSSL_USE_STATIC_LIBS=TRUE
    done_ ngtcp2
fi

# libzip (shared, shipped)
if ! built libzip; then
    tarball=$(fetch https://libzip.org/download/libzip-1.11.4.tar.xz \
        8a247f57d1e3e6f6d11413b12a6f28a9d388de110adc0ec608d893180ed7097b)
    unpack "$tarball" "$WORK/libzip"
    cmake_lib "$WORK/libzip" "$WORK/libzip/b" -DBUILD_SHARED_LIBS=ON -DBUILD_TOOLS=OFF -DBUILD_REGRESS=OFF \
        -DBUILD_OSSFUZZ=OFF -DBUILD_EXAMPLES=OFF -DBUILD_DOC=OFF -DENABLE_GNUTLS=OFF -DENABLE_MBEDTLS=OFF \
        -DENABLE_OPENSSL=OFF -DENABLE_COMMONCRYPTO=OFF -DENABLE_WINDOWS_CRYPTO=OFF -DENABLE_LZMA=OFF -DENABLE_ZSTD=OFF
    done_ libzip
fi

# libcurl (static, with the OpenSSL above; the trusted roots are the system's,
# chosen at run time: core/ExtensionStoreDownload)
if ! built curl; then
    tarball=$(fetch https://curl.se/download/curl-$CURL_VERSION.tar.xz \
        fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174)
    unpack "$tarball" "$WORK/curl"
    cmake_lib "$WORK/curl" "$WORK/curl/b" -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF \
        -DBUILD_TESTING=OFF -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF \
        -DCURL_USE_OPENSSL=ON -DOPENSSL_ROOT_DIR="$PREFIX" -DOPENSSL_USE_STATIC_LIBS=TRUE \
        -DHTTP_ONLY=ON -DCURL_DISABLE_ALTSVC=ON -DCURL_DISABLE_HSTS=OFF -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF \
        -DUSE_LIBIDN2=OFF -DUSE_NGHTTP2=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DCURL_ZLIB=ON -DENABLE_ARES=OFF \
        -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none -DCURL_CA_FALLBACK=OFF -DUSE_LIBRTMP=OFF -DCURL_USE_GSSAPI=OFF
    done_ curl
fi

# libjpeg-turbo, libxml2, libxslt (static; see above)
if ! built libjpeg; then
    tarball=$(fetch https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.1/libjpeg-turbo-3.2.1.tar.gz \
        c27ad72a68da151177929aa969ae773a2da5ac2af9ce946079314fdac8cece7f)
    unpack "$tarball" "$WORK/libjpeg"
    cmake_lib "$WORK/libjpeg" "$WORK/libjpeg/b" -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TURBOJPEG=OFF \
        -DWITH_TOOLS=OFF -DWITH_TESTS=OFF -DREQUIRE_SIMD=OFF
    done_ libjpeg
fi
if ! built libxml2; then
    tarball=$(fetch https://download.gnome.org/sources/libxml2/2.13/libxml2-2.13.9.tar.xz \
        a2c9ae7b770da34860050c309f903221c67830c86e4a7e760692b803df95143a)
    unpack "$tarball" "$WORK/libxml2"
    cmake_lib "$WORK/libxml2" "$WORK/libxml2/b" -DBUILD_SHARED_LIBS=OFF -DLIBXML2_WITH_ICU=OFF -DLIBXML2_WITH_LZMA=OFF \
        -DLIBXML2_WITH_ZLIB=OFF -DLIBXML2_WITH_PYTHON=OFF -DLIBXML2_WITH_PROGRAMS=OFF -DLIBXML2_WITH_TESTS=OFF \
        -DLIBXML2_WITH_HTTP=OFF -DLIBXML2_WITH_MODULES=OFF -DLIBXML2_WITH_ICONV=ON -DLIBXML2_WITH_THREADS=ON
    done_ libxml2
fi
if ! built libxslt; then
    tarball=$(fetch https://download.gnome.org/sources/libxslt/1.1/libxslt-$LIBXSLT_VERSION.tar.xz \
        9acfe68419c4d06a45c550321b3212762d92f41465062ca4ea19e632ee5d216e)
    unpack "$tarball" "$WORK/libxslt"
    cmake_lib "$WORK/libxslt" "$WORK/libxslt/b" -DBUILD_SHARED_LIBS=OFF -DLIBXSLT_WITH_PYTHON=OFF \
        -DLIBXSLT_WITH_PROGRAMS=OFF -DLIBXSLT_WITH_TESTS=OFF -DLIBXSLT_WITH_CRYPTO=OFF -DLIBXSLT_WITH_MODULES=OFF
    done_ libxslt
fi

# libjxl (shared, shipped) with Highway (static, inside it); brotli and Little CMS are the system's
if ! built libjxl; then
    tarball=$(fetch "https://github.com/google/highway/releases/download/$HIGHWAY_VERSION/highway-$HIGHWAY_VERSION.tar.gz" \
        e8d696900b45f4123be8a9d6866f4e7b6831bf599f4b9c178964d968e6a58a69)
    unpack "$tarball" "$WORK/highway"
    cmake_lib "$WORK/highway" "$WORK/highway/b" -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF \
        -DHWY_ENABLE_TESTS=OFF -DHWY_ENABLE_EXAMPLES=OFF -DHWY_ENABLE_CONTRIB=OFF
    tarball=$(fetch "https://github.com/libjxl/libjxl/archive/refs/tags/v$LIBJXL_VERSION.tar.gz" \
        24d18c9af2d1f5a17730b3f8d3f70a5c16e5ac303f5d9d5fe9dc00cf7ca82af2)
    unpack "$tarball" "$WORK/libjxl"
    cmake_lib "$WORK/libjxl" "$WORK/libjxl/b" -DBUILD_SHARED_LIBS=ON -DBUILD_TESTING=OFF \
        -DJPEGXL_FORCE_SYSTEM_HWY=ON -DJPEGXL_FORCE_SYSTEM_BROTLI=ON -DJPEGXL_FORCE_SYSTEM_LCMS2=ON \
        -DJPEGXL_ENABLE_SKCMS=OFF -DJPEGXL_BUNDLE_LIBPNG=OFF -DJPEGXL_ENABLE_TOOLS=OFF -DJPEGXL_ENABLE_DOXYGEN=OFF \
        -DJPEGXL_ENABLE_MANPAGES=OFF -DJPEGXL_ENABLE_BENCHMARK=OFF -DJPEGXL_ENABLE_EXAMPLES=OFF -DJPEGXL_ENABLE_JNI=OFF \
        -DJPEGXL_ENABLE_SJPEG=OFF -DJPEGXL_ENABLE_OPENEXR=OFF -DJPEGXL_ENABLE_PLUGINS=OFF
    done_ libjxl
fi

echo "dependencies for $SUMMIT_ARCH in $SUMMIT_DEPS"
