#!/bin/bash
# Two trees under the runner's private cache. Only the first is a Git
# checkout. Keep the timestamps of unchanged C++ inputs in the second so
# a small change to a patch doesn't invalidate a full engine build.
set -euo pipefail
. "$(dirname "$0")/env.sh"
cd "$repo"
pin=$(python3 -c 'import json; print(json.load(open("engine/sources.lock.json"))["upstream"]["commit"])')
[[ "$pin" =~ ^[a-f0-9]{40}$ ]] || exit 1
windows="$repo/engine/windows/port.patch"
fingerprint=$(sha256sum engine/sources.lock.json engine/patches/*.patch engine/windows/*.patch \
    tools/windows/prepare.sh | sha256sum | cut -d' ' -f1)
# Never reset or synchronize over an existing developer's tree.
if [[ -L "$src" || ( -e "$src" && ! -f "$root/.summit-windows-source" ) ]]; then
    echo "Use a dedicated SUMMIT_WINDOWS_ROOT. $src already exists." >&2
    exit 1
fi
if [[ -e "$src/Source/cmake/OptionsWin.cmake" && -e "$root/source-$fingerprint.done" ]]; then exit 0; fi

checkout="$root/upstream-$pin"
if [[ ! -e "$checkout" && ! -L "$checkout" ]]; then
    # Don't leave a failed first fetch in the persistent cache.
    work=$(mktemp -d "$root/source.XXXXXXXX")
    trap 'rm -rf "$work"' EXIT
    python3 tools/prepare-webkit.py --destination "$work/checkout"
    touch "$work/checkout/.git/summit-windows-cache"
    mv -T "$work/checkout" "$checkout"
else
    # This is a disposable, pin-specific checkout created by the line above.
    if [[ -L "$checkout" || ! -f "$checkout/.git/summit-windows-cache" || $(git -C "$checkout" rev-parse HEAD) != "$pin" ]]; then
        echo "Refusing to reset an unmanaged WebKit checkout at $checkout." >&2
        exit 1
    fi
    git -C "$checkout" reset -q --hard "$pin"
    git -C "$checkout" clean -qfd
    python3 tools/prepare-webkit.py --destination "$checkout"
fi
git -C "$checkout" sparse-checkout add WebKitLibraries/toolchains WebKitLibraries/triplets
git -C "$checkout" apply --check "$windows"
git -C "$checkout" apply "$windows"
git -C "$checkout" apply "$repo/engine/windows/sync.patch"
git -C "$checkout" apply "$repo/engine/windows/extensions.patch"
git -C "$checkout" apply "$repo/engine/windows/tor.patch"
git -C "$checkout" apply "$repo/engine/windows/webrtc.patch"
git -C "$checkout" apply "$repo/engine/windows/gpu-recovery.patch"
git -C "$checkout" apply "$repo/engine/windows/page-tools.patch"
git -C "$checkout" apply "$repo/engine/windows/first-start.patch"
git -C "$checkout" apply "$repo/engine/windows/video.patch"
git -C "$checkout" apply "$repo/engine/windows/hidden-memory.patch"
git -C "$checkout" apply "$repo/engine/windows/compositor.patch"
git -C "$checkout" apply "$repo/engine/windows/fixes.patch"
git -C "$checkout" apply "$repo/engine/windows/share.patch"
git -C "$checkout" apply "$repo/engine/windows/site-data.patch"
git -C "$checkout" apply "$repo/engine/windows/profile-folders.patch"
git -C "$checkout" apply "$repo/engine/windows/session-connections.patch"
git -C "$checkout" apply "$repo/engine/windows/new-window.patch"
git -C "$checkout" apply "$repo/engine/windows/memory.patch"
git -C "$checkout" apply "$repo/engine/windows/graphics-end.patch"
git -C "$checkout" apply "$repo/engine/windows/print.patch"
git -C "$checkout" apply "$repo/engine/windows/hsts.patch"
git -C "$checkout" apply "$repo/engine/windows/tor-process.patch"
git -C "$checkout" apply "$repo/engine/windows/connections.patch"
git -C "$checkout" apply "$repo/engine/windows/picture-window.patch"
git -C "$checkout" apply "$repo/engine/windows/flip-present.patch"
git -C "$checkout" apply "$repo/engine/windows/socket-certificate.patch"
git -C "$checkout" apply "$repo/engine/windows/site-panel.patch"
git -C "$checkout" apply "$repo/engine/windows/download-resume.patch"
git -C "$checkout" apply "$repo/engine/windows/copy-image.patch"
git -C "$checkout" apply "$repo/engine/windows/extension-menus.patch"
git -C "$checkout" apply "$repo/engine/windows/https-first.patch"
git -C "$checkout" apply "$repo/engine/windows/request-otr.patch"
git -C "$checkout" apply "$repo/engine/windows/tor-circuits.patch"
git -C "$checkout" apply "$repo/engine/windows/low-power.patch"
git -C "$checkout" apply "$repo/engine/windows/native-messaging.patch"
git -C "$checkout" apply "$repo/engine/windows/socket-tunnel.patch"
git -C "$checkout" apply "$repo/engine/windows/spelling.patch"
git -C "$checkout" apply "$repo/engine/windows/tooltips.patch"
git -C "$checkout" apply "$repo/engine/windows/touch.patch"
git -C "$checkout" apply "$repo/engine/windows/web-audio-stream.patch"
git -C "$checkout" apply "$repo/engine/windows/element-sound.patch"
git -C "$checkout" apply "$repo/engine/windows/drag.patch"
git -C "$checkout" apply "$repo/engine/windows/site-range.patch"
git -C "$checkout" apply "$repo/engine/windows/local-network.patch"
git -C "$checkout" apply "$repo/engine/windows/fingerprinting.patch"
git -C "$checkout" apply "$repo/engine/windows/hardened.patch"
git -C "$checkout" apply "$repo/engine/windows/hardened-sites.patch"
git -C "$checkout" apply "$repo/engine/windows/recorder.patch"
git -C "$checkout" apply "$repo/engine/windows/extension-data.patch"
git -C "$checkout" apply "$repo/engine/windows/secure-dns.patch"
git -C "$checkout" apply "$repo/engine/windows/own-downloads.patch"
git -C "$checkout" apply "$repo/engine/windows/key-answers.patch"
git -C "$checkout" apply "$repo/engine/windows/input-method.patch"
git -C "$checkout" apply "$repo/engine/windows/screen-sound.patch"
git -C "$checkout" apply "$repo/engine/windows/auto-proxy.patch"
git -C "$checkout" apply "$repo/engine/windows/call-trust.patch"
git -C "$checkout" apply "$repo/engine/windows/touch-events.patch"
git -C "$checkout" apply "$repo/engine/windows/protected-video.patch"

# Headers generated from another WebKit revision would stay in the engine's
# build and be found beside this one's. ccache keeps the objects.
if [[ -e "$out" && $(cat "$root/engine-pin" 2>/dev/null) != "$pin" ]]; then
    echo "Another WebKit revision: building the engine anew."
    rm -rf -- "${out:?}"
fi
echo "$pin" > "$root/engine-pin"

mkdir -p "$src"
touch "$root/.summit-windows-source"
rm -f "$root"/source-*.done
rsync -rlp --checksum --delete --exclude=/.git --exclude=/WebKitLibraries/windows "$checkout/" "$src/"
touch "$root/source-$fingerprint.done"
