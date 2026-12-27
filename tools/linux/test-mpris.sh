#!/bin/bash
# SUMMIT_LINUX_NETWORK=none tools/linux/run.sh tools/linux/test-mpris.sh
# Requires the x86-64 app build and the media plugins used by the AppImages.
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
summit_linux_arch x86_64
media="$SUMMIT_LINUX_ROOT/deps/x86_64/media"
test -f "$media/lib/gstreamer-1.0/libgstautodetect.so"
export LD_LIBRARY_PATH="$media/lib:$SUMMIT_PREFIX/lib:$SUMMIT_DEPS_PREFIX/lib"
export GST_PLUGIN_SYSTEM_PATH="$media/lib/gstreamer-1.0" GST_PLUGIN_SCANNER="$media/libexec/gstreamer-1.0/gst-plugin-scanner"
export LC_ALL=C.UTF-8 LIBGL_ALWAYS_SOFTWARE=1 GSETTINGS_BACKEND=memory
export GTK_A11Y=none NO_AT_BRIDGE=1 WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1
export GDK_BACKEND=x11 QT_QPA_PLATFORM=xcb DISPLAY=:9 SUMMIT_FREEZE_AFTER_S=60 SUMMIT_FREEZE_TRACE=1
Xvfb "$DISPLAY" -screen 0 1280x800x24 -nolisten tcp &
screen=$!
work=$(mktemp -d)
trap 'kill "$screen" || true; rm -rf "$work"' EXIT
sleep 1
kill -0 "$screen"
for desktop in gnome kde; do
    export HOME="$work/$desktop"
    export XDG_RUNTIME_DIR="$HOME/run" XDG_CONFIG_HOME="$HOME/.config" XDG_DATA_HOME="$HOME/.local/share" XDG_CACHE_HOME="$HOME/.cache"
    mkdir -m 700 -p "$XDG_CONFIG_HOME/summit" "$XDG_RUNTIME_DIR"
    dbus-run-session -- python3 -u "$SUMMIT_REPO/tests/linux/mpris.py" "$SUMMIT_APP_BUILD/summit-$desktop" "$@" 2>&1 | tee "$HOME/player.log"
    grep -Eq 'Summit: tab [0-9]+ frozen' "$HOME/player.log" || { echo "$desktop did not freeze the player" >&2; exit 1; }
done
