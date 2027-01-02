#!/bin/bash
# The desktop uses the normal child process. iOS links the transport into
# the app and keeps the same socket protocol, one session per transfer.
set -euo pipefail
cd "$(dirname "$0")/../.."
sdk=${1:?specify an Apple SDK}
arch=${2:-arm64}
case "$sdk" in
    macosx) target=darwin; name=summit-rclone ;;
    iphoneos|iphonesimulator) target=$sdk; name=libsummit-sync.a ;;
    *) exit 1 ;;
esac
go=${SUMMIT_GO:-$(command -v go || true)}
if [[ -z "$go" && -x .cache/apple/go/bin/go ]]; then
    go="$PWD/.cache/apple/go/bin/go"
    export GOCACHE="$PWD/.cache/apple/go-build" GOPATH="$PWD/.cache/apple/gopath"
fi
export SUMMIT_GO="$go"
if [[ ! -x "$go" ]]; then echo 'Install Go 1.26 or set SUMMIT_GO to its executable.' >&2; exit 1; fi
key=$({ "$go" version; xcrun --sdk "$sdk" --show-sdk-version
    cat src/rclone/*.go tools/sync/{notices.py,build-rclone.sh} tools/apple/sync.sh
} | shasum -a 256 | cut -d' ' -f1)
root="$PWD/.cache/apple/sync-$sdk-$arch-$key"
if [[ ! -e "$root/$name.notices.txt" ]]; then
    mkdir -p "$PWD/.cache/apple"
    work=$(mktemp -d "$PWD/.cache/apple/sync.XXXXXXXX")
    trap 'rm -rf "$work"' EXIT
    tools/sync/build-rclone.sh "$target" "$arch" "$work/$name" >&2
    if [[ $sdk == macosx ]]; then codesign -f -s - "$work/$name" >&2; fi
    mv "$work" "$root"
fi
echo "$root/$name"
