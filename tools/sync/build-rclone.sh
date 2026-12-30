#!/usr/bin/env bash
# Cross-build the private transport next to Summit. Only this pinned tree
# supplies the rclone module, go.sum, Proton fixes and Haiku shims.
set -euo pipefail
if [[ $# != 3 ]]; then
    echo "usage: $0 linux|haiku|android|windows|darwin|iphoneos|iphonesimulator x86_64|arm64 OUTPUT" >&2
    exit 2
fi
root=$(cd "$(dirname "$0")/../.." && pwd)
rev=91f986410172c439059ee64a320467651c95ba6d
cache=${SUMMIT_RCLONE_CACHE:-"$root/.cache/rclone"}
mkdir -p "$cache" "$(dirname "$3")"
cache=$(cd "$cache" && pwd)
output=$(cd "$(dirname "$3")" && pwd)/$(basename "$3")
go=${SUMMIT_GO:-$(command -v go || echo /data1/airos/toolchain/go-haiku/bin/go)}
[[ -x "$go" ]] || { echo "Set SUMMIT_GO to the Go 1.26+ toolchain (air/OS Go for Haiku)" >&2; exit 1; }
go=$(readlink -f "$go")
unset GOROOT
export GOROOT
GOROOT=$(GOTOOLCHAIN=local "$go" env GOROOT)
export GOTOOLCHAIN=local GOWORK=off
unset GOFLAGS GOEXPERIMENT
cd "$cache"
(
    if command -v flock >/dev/null; then
        flock 9
    else
        # macOS has flock(2) but no flock command. The shell retains fd 9.
        python3 -c 'import fcntl; fcntl.flock(9, fcntl.LOCK_EX)'
    fi
    if [[ ! -e $rev/.ready ]]; then
        src=${SUMMIT_RCLONE_SOURCE:-"$cache/source"}
        if [[ ! -d "$src" ]]; then
            git init --quiet "$src"
        fi
        if ! git -C "$src" cat-file -e "$rev^{commit}" 2>/dev/null; then
            git -C "$src" fetch --depth=1 https://github.com/airos-works/rclone.git "$rev"
        fi
        work=$(mktemp -d "$cache/tmp.XXXXXXXX")
        trap 'rm -rf "$work"' EXIT
        git -C "$src" archive "$rev" | tar -x -C "$work"
        cd "$work"
        "$go" mod vendor
        # Same vendoring as airos/build.sh. The Proton changes also apply
        # to Linux, Android and Windows.
        (cd airos/shims && tar --exclude=go.mod -cf - .) | tar -x -C vendor
        for p in airos/patches/*.patch; do
            patch -s -d vendor -p1 -N -F 0 < "$p"
        done
        touch .ready
        mv "$work" "$cache/$rev"
    fi
) 9>"$cache/vendor.lock"
cd "$rev"
if [[ ${SUMMIT_SYNC_TESTS:-0} == 1 ]]; then
    "$go" test -mod=vendor -trimpath "$root"/src/rclone/{main,network,main_test,network_test}.go
fi
mode=()
sources=("$root/src/rclone/main.go" "$root/src/rclone/network.go")
flags="-s -w -X github.com/rclone/rclone/fs.Version=$(cat VERSION)-airos"
if [[ $1 == haiku ]]; then
    sources+=("$root/src/rclone/channel_haiku.go")
    # Keep the application hardening checks in force for the helper.
    # The air/OS toolchain currently omits Haiku from Go's PIE target list.
    pie=$(mktemp -d "$cache/pie.XXXXXXXX")
    trap 'rm -rf "$pie"' EXIT
    (
        cd "$GOROOT/src"
        python3 "$root/tools/sync/haiku-pie.py" "$pie"
        CGO_ENABLED=0 "$go" build -overlay "$pie/overlay.json" -o "$pie/" cmd/go cmd/link
    )
    cat > "$pie/tool" <<'TOOL'
#!/bin/sh
case "$1" in
    */link) shift; exec "$(dirname "$0")/link" "$@" ;;
    *) exec "$@" ;;
esac
TOOL
    chmod 755 "$pie/tool"
    go="$pie/go"
    mode+=(-toolexec "'$pie/tool'")
fi
case "$2" in
    x86_64|amd64) export GOARCH=amd64; triple=x86_64-linux-android ;;
    arm64|aarch64) export GOARCH=arm64; triple=aarch64-linux-android ;;
    *) exit 2 ;;
esac
export GOOS=$1 CGO_ENABLED=0
case "$GOOS" in
    haiku|linux) mode+=(-buildmode=pie); flags+=" -bindnow" ;;
    windows) ;;
    darwin) mode+=(-buildmode=pie) ;;
    iphoneos|iphonesimulator)
        suffix=""
        if [[ $1 == iphonesimulator ]]; then suffix=-simulator; fi
        sdk=$(xcrun --sdk "$1" --show-sdk-path)
        export GOOS=ios CGO_ENABLED=1
        export CC="clang -target arm64-apple-ios17.0$suffix -isysroot \"$sdk\""
        sources+=("$root/src/rclone/channel_ios.go")
        mode+=(-buildmode=c-archive)
        ;;
    android)
        ndk=${SUMMIT_ANDROID_NDK:-${ANDROID_NDK_HOME:?Set SUMMIT_ANDROID_NDK}}
        export CGO_ENABLED=1 CC="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/${triple}33-clang"
        export CGO_LDFLAGS="-Wl,-z,max-page-size=16384"
        ;;
    *) exit 2 ;;
esac
"$go" build -mod=vendor -trimpath -tags noselfupdate \
    "${mode[@]}" -ldflags "$flags" \
    -o "$output" "${sources[@]}"
notices=${SUMMIT_SYNC_NOTICES:-$output.notices.txt}
if [[ $GOOS == ios ]]; then
    # Archives have no Go executable build header. Read the same dependency
    # graph used by go build for this specific SDK instead.
    python3 "$root/tools/sync/notices.py" "$go" "$output" "$notices" "$rev" "${sources[@]}"
else
    python3 "$root/tools/sync/notices.py" "$go" "$output" "$notices" "$rev"
fi
if [[ ${SUMMIT_SYNC_TESTS:-0} == 1 ]]; then
    suffix=
    if [[ $GOOS == windows ]]; then suffix=.exe; fi
    "$go" build -mod=vendor -trimpath -o "$(dirname "$output")/sync-webdav$suffix" "$root/tests/sync/webdav.go"
fi
