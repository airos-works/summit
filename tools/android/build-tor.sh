#!/bin/bash
# Builds what Summit's Tor tabs run on Android (#357): tor and lyrebird, the
# same forks and revisions as air/OS's summit_tor package (airos-ci
# summit/build-tor.sh, forks.lock.json), for the NDK.
#
#   tools/android/build-tor.sh <arm64|x86_64>
#
#   tor        airos-works/tor (the 0.4.9 release tarball), client only, with
#              libevent (airos-works/libevent) and cerbero's OpenSSL linked in
#              statically: it needs nothing but the system's libc, libm, libdl
#              and libz
#   lyrebird   every pluggable transport Tor Browser uses (obfs4, meek,
#              WebTunnel, Snowflake), upstream's code built for android/<arch>
#              with cgo (the fork's airos/ directory is only for Haiku)
#
# Android runs programs from an app only from its native library directory, so
# they are staged as android/app/src/main/jniLibs/<abi>/libtor.so and
# liblyrebird.so (not in git); the app runs them from nativeLibraryDir.
# Needs tools/android/build-deps.sh (OpenSSL and the NDK) and Go (SUMMIT_ANDROID_GO,
# else go on PATH, else air/OS's toolchain in /data1/airos/toolchain/go-haiku).
# Nothing is rebuilt while the revisions, the OpenSSL and this script stay the same.
set -euo pipefail
. "$(dirname "$0")/env.sh"

[ $# -eq 1 ] || { sed -n 2,21p "$0"; exit 2; }
summit_android_arch "$1"

# The revisions air/OS's summit_tor is built from (airos-ci forks/forks.lock.json).
TOR_URL=https://github.com/airos-works/tor.git
TOR_REV=17e464ab0c993533fe8dd5822da171cb9e28e1cd          # airos-0.4.9.18
LIBEVENT_URL=https://github.com/airos-works/libevent.git
LIBEVENT_REV=61539e45873e4753839a86e3ff3b7990e4cb86d8     # airos-2.1.13
LYREBIRD_URL=https://github.com/airos-works/lyrebird.git
LYREBIRD_REV=b1cc265c2989d95f4cf6623345e318e3c5b3cd83     # airos (upstream 0332f937 + the Haiku port)

# The app's minSdk.
API=33
NDK="${SUMMIT_ANDROID_NDK:-$SUMMIT_CERBERO_HOME/android-ndk-29}"
TC="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
BRANCH_FLAGS=
case $SUMMIT_ARCH in
    arm64) BRANCH_FLAGS=-mbranch-protection=standard; TRIPLE=aarch64-linux-android GOARCH=arm64 MACHINE="ARM aarch64" ;;
    x86_64) TRIPLE=x86_64-linux-android GOARCH=amd64 MACHINE="x86-64" ;;
esac
GO="${SUMMIT_ANDROID_GO:-$(command -v go || echo /data1/airos/toolchain/go-haiku/bin/go)}"
[ -x "$TC/bin/clang" ] || { echo "no NDK at $NDK (tools/android/build-deps.sh $SUMMIT_ARCH)" >&2; exit 1; }
[ -f "$SUMMIT_DIST/lib/libssl.a" ] || { echo "no OpenSSL in $SUMMIT_DIST (tools/android/build-deps.sh $SUMMIT_ARCH)" >&2; exit 1; }
[ -x "$GO" ] || { echo "no Go toolchain (set SUMMIT_ANDROID_GO)" >&2; exit 1; }

W="$SUMMIT_ANDROID_ROOT/tor-$SUMMIT_ARCH"
OUT="$SUMMIT_REPO/android/app/src/main/jniLibs/$ANDROID_ABI"
mkdir -p "$W" "$OUT"
JOBS="${SUMMIT_ANDROID_JOBS:-16}"

STAMP="$TOR_REV $LIBEVENT_REV $LYREBIRD_REV $API $("$GO" version | cut -d' ' -f3)"
STAMP+=" $(cat "$0" "$SUMMIT_DIST/lib/pkgconfig/openssl.pc" | sha256sum | cut -c1-16)"
if [ "${FORCE:-0}" != 1 ] && [ -f "$W/stamp" ] && [ "$(cat "$W/stamp")" = "$STAMP" ] \
        && [ -f "$W/libtor.so" ] && [ -f "$W/liblyrebird.so" ]; then
    echo "tor and lyrebird for $ANDROID_ABI are up to date"
else
    rm -f "$W/stamp"

    # checkout NAME URL REV: $W/NAME becomes a clean tree of REV.
    checkout() {
        local dest="$W/$1"
        [ -d "$dest/.git" ] || git clone -q "$2" "$dest"
        git -C "$dest" cat-file -e "$3^{commit}" 2>/dev/null || git -C "$dest" fetch -q origin
        git -C "$dest" checkout -q --detach "$3"
        git -C "$dest" clean -qfdx
        git -C "$dest" reset -q --hard
    }
    checkout libevent "$LIBEVENT_URL" "$LIBEVENT_REV"
    checkout tor "$TOR_URL" "$TOR_REV"
    checkout lyrebird "$LYREBIRD_URL" "$LYREBIRD_REV"
    # A checkout gives every file the same time, and make would then run the
    # autotools again: the generated files are made newer than their inputs, in
    # the order the autotools make them (as airos-ci's build-tor.sh does).
    for tree in "$W/libevent" "$W/tor"; do
        now=$(date +%s)
        find "$tree" -path "$tree/.git" -prune -o -type f -exec touch -d "@$((now - 100))" {} +
        find "$tree" -path "$tree/.git" -prune -o -name aclocal.m4 -exec touch -d "@$((now - 80))" {} +
        find "$tree" -path "$tree/.git" -prune -o \( -name configure -o -name '*.h.in' \) -exec touch -d "@$((now - 60))" {} +
        find "$tree" -path "$tree/.git" -prune -o -name Makefile.in -exec touch -d "@$((now - 40))" {} +
    done

    export CC="$TC/bin/$TRIPLE$API-clang" AR="$TC/bin/llvm-ar" RANLIB="$TC/bin/llvm-ranlib"
    export NM="$TC/bin/llvm-nm" STRIP="$TC/bin/llvm-strip"
    export PKG_CONFIG_LIBDIR= PKG_CONFIG_PATH=
    BUILD_TRIPLET="$(uname -m)-pc-linux-gnu"

    # libevent: static, without its OpenSSL layer (tor does its own TLS).
    ev="$W/libevent-prefix"
    rm -rf "$ev"
    mkdir -p "$W/libevent/_b"
    (
        cd "$W/libevent/_b"
        CFLAGS="-O2 -fPIC -D_FORTIFY_SOURCE=2 $BRANCH_FLAGS" ../configure --host="$TRIPLE" --build="$BUILD_TRIPLET" --prefix="$ev" \
            --disable-shared --enable-static --disable-openssl --disable-mbedtls --disable-samples \
            --disable-libevent-regress --disable-debug-mode
        make -j"$JOBS"
        make install
    ) > "$W/libevent.log" 2>&1 || { tail -40 "$W/libevent.log"; echo "libevent: the build failed (log: $W/libevent.log)" >&2; exit 1; }

    # tor, client only, OpenSSL and libevent static; no compression libraries
    # beyond the system's zlib, no seccomp or systemd.
    mkdir -p "$W/tor/_b"
    (
        cd "$W/tor/_b"
        CFLAGS="-O2 $BRANCH_FLAGS" ../configure --host="$TRIPLE" --build="$BUILD_TRIPLET" --prefix=/ \
            --enable-android --disable-asciidoc --disable-manpage --disable-html-manual \
            --disable-dependency-tracking --disable-lzma --disable-zstd --disable-unittests \
            --disable-module-relay --disable-module-dirauth --disable-tool-name-check \
            --disable-systemd --disable-seccomp --disable-libscrypt \
            --enable-static-libevent --with-libevent-dir="$ev" \
            --enable-static-openssl --with-openssl-dir="$SUMMIT_DIST"
        make -j"$JOBS" src/app/tor
    ) > "$W/tor.log" 2>&1 || { tail -40 "$W/tor.log"; echo "tor: the build failed (log: $W/tor.log)" >&2; exit 1; }

    # lyrebird: modules are downloaded into $W/gopath once (go.sum pins them).
    # wlynxg/anet (Snowflake's interface list on Android, where net.Interfaces
    # is refused) links to net's zone cache, which Go 1.23+ only allows with
    # -checklinkname=0.
    (
        cd "$W/lyrebird"
        version="$(git describe --tags --abbrev=0 --match '[0-9]*' 2>/dev/null || echo devel)"
        env GOOS=android GOARCH="$GOARCH" CGO_ENABLED=1 CC="$CC" GOTOOLCHAIN=local GOFLAGS=-mod=mod \
            GOPATH="$W/gopath" GOCACHE="$W/go-build" GOMODCACHE="$W/gopath/pkg/mod" \
            "$GO" build -trimpath -ldflags "-s -w -checklinkname=0 -X main.lyrebirdVersion=${version#lyrebird-}-summit" \
            -o "$W/lyrebird.bin" ./cmd/lyrebird
    ) > "$W/lyrebird.log" 2>&1 || { tail -40 "$W/lyrebird.log"; echo "lyrebird: the build failed (log: $W/lyrebird.log)" >&2; exit 1; }

    "$STRIP" -o "$W/libtor.so" "$W/tor/_b/src/app/tor"
    cp "$W/lyrebird.bin" "$W/liblyrebird.so"
    for program in "$W/libtor.so" "$W/liblyrebird.so"; do
        description="$(file -b "$program")"
        [[ $description == *"$MACHINE"* && $description == *"pie executable"* ]] \
            || { echo "$program is not an $ANDROID_ABI program: $description" >&2; exit 1; }
    done
    # Only what every Android system has.
    for lib in $("$TC/bin/llvm-readelf" -d "$W/libtor.so" | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p'); do
        case $lib in
            libc.so|libm.so|libdl.so|libz.so|liblog.so) ;;
            *) echo "tor needs $lib, which Android does not have" >&2; exit 1 ;;
        esac
    done
    echo "$STAMP" > "$W/stamp"
fi

cp "$W/libtor.so" "$W/liblyrebird.so" "$OUT/"
sed -n 's/^#define VERSION "\(.*\)"$/tor \1/p' "$W/tor/_b/orconfig.h"
ls -la "$OUT/libtor.so" "$OUT/liblyrebird.so"
