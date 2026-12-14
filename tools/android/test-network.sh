#!/usr/bin/env bash
# Run the patched Cerbero libraries on a running x86_64 emulator, no APK needed.
# After build-deps.sh x86_64, set ANDROID_SERIAL if more than one device is attached.
set -euo pipefail
source "$(dirname "$0")/env.sh"
summit_android_arch x86_64
SUMMIT_DIST=${SUMMIT_TEST_DIST:-$SUMMIT_DIST}
[[ $(adb shell getprop ro.product.cpu.abi) == x86_64 ]] || { echo "Need an x86_64 emulator" >&2; exit 1; }
work=$(mktemp -d)
remote=/data/local/tmp/summit-network-$$
servers=()
ports=()
cleanup() {
    for pid in "${servers[@]}"; do kill "$pid" 2>/dev/null || true; done
    for port in "${ports[@]}"; do adb reverse --remove tcp:"$port" || true; done
    adb shell rm -rf "$remote" || true
    rm -rf "$work"
}
trap cleanup EXIT

cd "$work"
bash "$SUMMIT_REPO/tests/fixtures/tls/make-certs.sh"
mkdir -p device/gio
cp ca.pem device/
llvm="$SUMMIT_CERBERO_HOME/android-ndk-29/toolchains/llvm/prebuilt/linux-x86_64"
export PKG_CONFIG_LIBDIR="$SUMMIT_DIST/lib/pkgconfig"
"$llvm/bin/x86_64-linux-android33-clang" -Wall -O2 -I"$SUMMIT_DIST/include" \
    "$SUMMIT_REPO/tests/AndroidNetworkTests.c" -o device/test-network \
    $(pkg-config --cflags --libs libsoup-3.0) -lssl -lcrypto -Wl,-rpath-link,"$SUMMIT_DIST/lib"
# Some Android checkouts build WebKit elsewhere. Exercise the headers
# shipped in the pinned patch if the source tree is unavailable.
soup="$SUMMIT_ENGINE_SOURCE/Source/WebKit/NetworkProcess/soup"
if [[ ! -f $soup/SummitCookieTimes.h || ! -f $soup/SummitResponseCookies.h ]]; then
    git apply --include='Source/WebKit/NetworkProcess/soup/SummitCookieTimes.h' \
        --include='Source/WebKit/NetworkProcess/soup/SummitResponseCookies.h' "$SUMMIT_REPO/engine/patches/0001-haiku-port.patch"
    soup="$work/Source/WebKit/NetworkProcess/soup"
fi
"$llvm/bin/x86_64-linux-android33-clang++" -std=c++20 -Wall -O2 -I"$SUMMIT_DIST/include" \
    -I"$soup" \
    "$SUMMIT_REPO/tests/SoupCookieTimesTests.cpp" -o device/test-times \
    $(pkg-config --cflags --libs libsoup-3.0) -lsqlite3 -Wl,-rpath-link,"$SUMMIT_DIST/lib"
cp -L "$llvm/sysroot/usr/lib/x86_64-linux-android/libc++_shared.so" device/
cp -L "$SUMMIT_DIST/lib/gio/modules/libgioopenssl.so" device/gio/
# Follow NEEDED so the test loads the prefix's libraries, including versioned sonames.
copy_deps() {
    local lib
    while read -r lib; do
        if [[ ! -e device/$lib && -e $SUMMIT_DIST/lib/$lib ]]; then
            cp -L "$SUMMIT_DIST/lib/$lib" device/
            copy_deps "device/$lib"
        fi
    done < <(LC_ALL=C readelf -d "$1" | sed -n 's/.*(NEEDED).*\[\(.*\)\].*/\1/p')
}
copy_deps device/test-network
copy_deps device/test-times
copy_deps device/gio/libgioopenssl.so
adb push device/. "$remote/"
adb shell "cd $remote && LD_LIBRARY_PATH=\$PWD ./test-times"

# A syntactically valid SCT with a dummy log id and signature. This tests
# delivery to WebCore's checker, which does its own log/signature verification.
cat >sct.ext <<'SCT'
-----BEGIN SERVERINFO FOR EXTENSION 18-----
ABIAOwA5ADcArQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGZyCzA
AAAABAMACDAGAgEBAgEB
-----END SERVERINFO FOR EXTENSION 18-----
SCT
serve() {
    local port=$1 cert=$2
    shift 2
    openssl s_server -accept "127.0.0.1:$port" -cert "$cert.pem" -key "$cert.key" -www -quiet "$@" &
    servers+=("$!")
}
serve 18922 good -status_file good.ocsp -tls1_3
serve 18923 revoked -status_file revoked.ocsp
serve 18924 staple
serve 18926 good -status_file good.ocsp -tls1_2
serve 18927 staple -status_file good.ocsp
serve 18928 good -serverinfo sct.ext -tls1_2
serve 18929 staple -status_file staple.ocsp
node <<'NODE' &
const fs = require('node:fs');
const server = require('node:http2').createSecureServer({
    key: fs.readFileSync('good.key'), cert: fs.readFileSync('good.pem')
});
let id = 0;
server.on('session', session => session.id = ++id);
server.on('stream', (stream, headers) => {
    if (headers[':path'] === '/blocked') fs.writeFileSync('unexpected-request', 'blocked request sent');
    stream.end(String(stream.session.id));
});
server.listen(18925, '127.0.0.1');
NODE
servers+=("$!")
for port in {18922..18929}; do
    adb reverse --no-rebind tcp:"$port" tcp:"$port"
    ports+=("$port")
done
for pid in "${servers[@]}"; do kill -0 "$pid"; done
timeout 90 adb shell "cd $remote && LD_LIBRARY_PATH=\$PWD GIO_EXTRA_MODULES=\$PWD/gio \
    GIO_USE_TLS=openssl GSETTINGS_BACKEND=memory ./test-network"
if [[ -e unexpected-request ]]; then echo "cancelled request reached the server" >&2; exit 1; fi
