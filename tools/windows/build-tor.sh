#!/bin/bash
# Builds what Summit's Tor windows run on Windows (#609): tor.exe and
# lyrebird.exe, from the same forks and revisions as air/OS's summit_tor
# package and Android's Tor tabs (tools/android/build-tor.sh), cross-built
# with MinGW-w64 on the Linux builder.
#
#   tor        airos-works/tor (the 0.4.9 release), client only, with libevent
#              (airos-works/libevent), OpenSSL and zlib linked in statically:
#              it needs nothing but Windows' own DLLs
#   lyrebird   the pluggable transports Tor Browser uses (obfs4, meek,
#              WebTunnel, Snowflake), upstream's code for windows/amd64
#
# Setup installs them in the version's Tor folder with Tor Browser's built-in
# bridges (android/app/src/main/assets/tor/bridges.json). Nothing is rebuilt
# while the revisions, the source archives and this script stay the same.
set -euo pipefail
. "$(dirname "$0")/env.sh"

# The revisions of air/OS's summit_tor (airos-ci forks/forks.lock.json).
TOR_URL=https://github.com/airos-works/tor.git
TOR_REV=17e464ab0c993533fe8dd5822da171cb9e28e1cd          # airos-0.4.9.18
LIBEVENT_URL=https://github.com/airos-works/libevent.git
LIBEVENT_REV=61539e45873e4753839a86e3ff3b7990e4cb86d8     # airos-2.1.13
LYREBIRD_URL=https://github.com/airos-works/lyrebird.git
LYREBIRD_REV=b1cc265c2989d95f4cf6623345e318e3c5b3cd83     # airos (upstream 0332f937 + the Haiku port)
# The OpenSSL release of the Windows engine (tools/windows/ports/openssl), and zlib.
OPENSSL_VERSION=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$repo/tools/windows/ports/openssl/vcpkg.json")
OPENSSL_SHA512=$(sed -n 's/^ *SHA512 \([0-9a-f]*\).*/\1/p' "$repo/tools/windows/ports/openssl/portfile.cmake")
ZLIB_VERSION=1.3.1
ZLIB_SHA256=9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23

HOST=x86_64-w64-mingw32
GO=${SUMMIT_GO:-$(command -v go || echo /data1/airos/toolchain/go-haiku/bin/go)}
command -v "$HOST-gcc" >/dev/null || { echo "Install gcc-mingw-w64-x86-64-win32 to build tor.exe" >&2; exit 1; }
[[ -x $GO ]] || { echo "Set SUMMIT_GO to a Go toolchain to build lyrebird.exe" >&2; exit 1; }
[[ $OPENSSL_SHA512 =~ ^[0-9a-f]{128}$ ]] || { echo "No OpenSSL digest in the Windows port" >&2; exit 1; }

w=$root/tor
mkdir -p "$w/downloads" "$w/out"
stamp="$TOR_REV $LIBEVENT_REV $LYREBIRD_REV $OPENSSL_VERSION $ZLIB_VERSION $("$GO" version | cut -d' ' -f3)"
stamp+=" $("$HOST-gcc" --version | head -1 | tr ' ' _) $(sha256sum "$0" | cut -c1-16)"
if [[ -f $w/stamp && $(cat "$w/stamp") == "$stamp" && -f $w/out/tor.exe && -f $w/out/lyrebird.exe ]]; then
    echo "tor.exe and lyrebird.exe are up to date"
    exit 0
fi
rm -f "$w/stamp"
jobs=${SUMMIT_WINDOWS_JOBS:-8}

# fetch FILE URL ALGORITHM DIGEST
fetch() {
    local file=$w/downloads/$1
    if [[ ! -f $file ]] || ! echo "$4  $file" | "${3}sum" -c --quiet - 2>/dev/null; then
        curl -fsSL --retry 3 -o "$file.part" "$2"
        echo "$4  $file.part" | "${3}sum" -c --quiet -
        mv "$file.part" "$file"
    fi
}
fetch "openssl-$OPENSSL_VERSION.tar.gz" \
    "https://github.com/openssl/openssl/releases/download/openssl-$OPENSSL_VERSION/openssl-$OPENSSL_VERSION.tar.gz" sha512 "$OPENSSL_SHA512"
fetch "zlib-$ZLIB_VERSION.tar.gz" "https://github.com/madler/zlib/releases/download/v$ZLIB_VERSION/zlib-$ZLIB_VERSION.tar.gz" sha256 "$ZLIB_SHA256"

# checkout NAME URL REV: $w/NAME becomes a clean tree of REV.
checkout() {
    local dest=$w/$1
    [[ -d $dest/.git ]] || git clone -q "$2" "$dest"
    git -C "$dest" cat-file -e "$3^{commit}" 2>/dev/null || git -C "$dest" fetch -q origin
    git -C "$dest" checkout -q --detach "$3"
    git -C "$dest" clean -qfdx
    git -C "$dest" reset -q --hard
}
checkout libevent "$LIBEVENT_URL" "$LIBEVENT_REV"
checkout tor "$TOR_URL" "$TOR_REV"
checkout lyrebird "$LYREBIRD_URL" "$LYREBIRD_REV"
# A checkout gives every file the same time, and make would then run the
# autotools again: order the generated files as the autotools make them.
for tree in "$w/libevent" "$w/tor"; do
    now=$(date +%s)
    find "$tree" -path "$tree/.git" -prune -o -type f -exec touch -d "@$((now - 100))" {} +
    find "$tree" -path "$tree/.git" -prune -o -name aclocal.m4 -exec touch -d "@$((now - 80))" {} +
    find "$tree" -path "$tree/.git" -prune -o \( -name configure -o -name '*.h.in' \) -exec touch -d "@$((now - 60))" {} +
    find "$tree" -path "$tree/.git" -prune -o -name Makefile.in -exec touch -d "@$((now - 40))" {} +
done

unset CC CXX AR RANLIB
export PKG_CONFIG_LIBDIR= PKG_CONFIG_PATH=
build=$(uname -m)-pc-linux-gnu
ssl=$w/openssl-prefix zlib=$w/zlib-prefix ev=$w/libevent-prefix
rm -rf "$ssl" "$zlib" "$ev" "$w/openssl-$OPENSSL_VERSION" "$w/zlib-$ZLIB_VERSION"

# OpenSSL: static, no engines or modules to load at run time.
tar -xzf "$w/downloads/openssl-$OPENSSL_VERSION.tar.gz" -C "$w"
(
    cd "$w/openssl-$OPENSSL_VERSION"
    ./Configure mingw64 --cross-compile-prefix="$HOST-" --prefix="$ssl" --libdir=lib \
        no-shared no-module no-engine no-tests no-docs no-apps
    make -j"$jobs" build_libs
    make install_dev
) > "$w/openssl.log" 2>&1 || { tail -40 "$w/openssl.log"; echo "OpenSSL for tor.exe failed ($w/openssl.log)" >&2; exit 1; }

tar -xzf "$w/downloads/zlib-$ZLIB_VERSION.tar.gz" -C "$w"
(
    cd "$w/zlib-$ZLIB_VERSION"
    make -f win32/Makefile.gcc PREFIX="$HOST-" libz.a -j"$jobs"
    mkdir -p "$zlib/lib" "$zlib/include"
    cp libz.a "$zlib/lib/"
    cp zlib.h zconf.h "$zlib/include/"
) > "$w/zlib.log" 2>&1 || { tail -40 "$w/zlib.log"; echo "zlib for tor.exe failed ($w/zlib.log)" >&2; exit 1; }

# libevent: static, without its OpenSSL layer (tor does its own TLS).
mkdir -p "$w/libevent/_b"
(
    cd "$w/libevent/_b"
    CFLAGS="-O2" ../configure --host="$HOST" --build="$build" --prefix="$ev" \
        --disable-shared --enable-static --disable-openssl --disable-mbedtls --disable-samples \
        --disable-libevent-regress --disable-debug-mode
    make -j"$jobs"
    make install
) > "$w/libevent.log" 2>&1 || { tail -40 "$w/libevent.log"; echo "libevent for tor.exe failed ($w/libevent.log)" >&2; exit 1; }

# tor, client only, everything static (MinGW's runtime too).
mkdir -p "$w/tor/_b"
(
    cd "$w/tor/_b"
    CFLAGS="-O2" LDFLAGS="-static" ../configure --host="$HOST" --build="$build" --prefix=/ \
        --disable-asciidoc --disable-manpage --disable-html-manual \
        --disable-dependency-tracking --disable-lzma --disable-zstd --disable-unittests \
        --disable-module-relay --disable-module-dirauth --disable-tool-name-check \
        --disable-systemd --disable-seccomp --disable-libscrypt \
        --enable-static-libevent --with-libevent-dir="$ev" \
        --enable-static-openssl --with-openssl-dir="$ssl" \
        --enable-static-zlib --with-zlib-dir="$zlib"
    make -j"$jobs" src/app/tor.exe
) > "$w/tor.log" 2>&1 || { tail -40 "$w/tor.log"; echo "tor.exe failed ($w/tor.log)" >&2; exit 1; }

# lyrebird: modules come into $w/gopath once (go.sum pins them).
(
    cd "$w/lyrebird"
    version=$(git describe --tags --abbrev=0 --match '[0-9]*' 2>/dev/null || echo devel)
    env GOOS=windows GOARCH=amd64 CGO_ENABLED=0 GOTOOLCHAIN=local GOFLAGS=-mod=mod \
        GOPATH="$w/gopath" GOCACHE="$w/go-build" GOMODCACHE="$w/gopath/pkg/mod" \
        "$GO" build -trimpath -ldflags "-s -w -X main.lyrebirdVersion=${version#lyrebird-}-summit" \
        -o "$w/lyrebird.exe" ./cmd/lyrebird
) > "$w/lyrebird.log" 2>&1 || { tail -40 "$w/lyrebird.log"; echo "lyrebird.exe failed ($w/lyrebird.log)" >&2; exit 1; }

"$HOST-strip" -o "$w/out/tor.exe" "$w/tor/_b/src/app/tor.exe"
cp "$w/lyrebird.exe" "$w/out/lyrebird.exe"
# Their licences go to the installer's Licenses folder.
cp "$w/tor/LICENSE" "$w/out/tor-LICENSE.txt"
cp "$w/libevent/LICENSE" "$w/out/libevent-LICENSE.txt"
cp "$w/lyrebird/LICENSE" "$w/out/lyrebird-LICENSE.txt"
cp "$w/openssl-$OPENSSL_VERSION/LICENSE.txt" "$w/out/OpenSSL-tor-LICENSE.txt"
sed -n '/Copyright/,/Mark Adler/p' "$w/zlib-$ZLIB_VERSION/README" > "$w/out/zlib-tor-LICENSE.txt"
echo "$stamp" > "$w/stamp"
sed -n 's/^#define VERSION "\(.*\)"$/tor \1/p' "$w/tor/_b/orconfig.h"
ls -la "$w/out"
