#!/bin/bash
# Starts both interfaces of the x86_64 build once, without a screen, with a
# profile whose session has a tab on a site with a long name:
#
#   SUMMIT_LINUX_NETWORK=none tools/linux/run.sh tools/linux/start-test.sh
#
# With an AppImage it starts that one's two interfaces instead, unpacked, as a
# distribution without Summit's packages has them; appimage-start-test.sh runs
# this in a system newer than the build's.
#
# Each must bring its window and the tab back (the test's server is asked for
# the tab's page), still run some seconds later, and end by itself when asked.
# The limits are long: a busy build server took 17 seconds. A crash ends the wait.
# GNOME draws with GTK's broadway, from an AppImage on X11. KDE needs an X
# server: Qt 6.4's offscreen platform cannot show the pages' OpenGL widget. The
# image needs xvfb for it (SUMMIT_LINUX_IMAGE names another image than env.sh's).
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
summit_linux_arch x86_64
APPIMAGE="${1:+$(realpath "$1")}"
WORK="$(mktemp -d)"
SERVER= DISPLAY_PID=
command -v Xvfb >/dev/null || { echo "start-test.sh: this image has no Xvfb, which KDE's interface needs here" >&2; exit 2; }
trap 'kill $SERVER $DISPLAY_PID 2>/dev/null || true; rm -rf "$WORK"' EXIT
HOST=a-site-with-a-rather-long-name-in-front-of-it.localhost
cat > "$WORK/server.py" <<'P'
import http.server, sys
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(sys.argv[1] + '/asked', 'a') as asked: asked.write(self.headers.get('Host', '') + self.path + '\n')
        body = b'<!DOCTYPE html><title>Came back</title><p>The tab came back.'
        self.send_response(200); self.send_header('Content-Type', 'text/html'); self.send_header('Content-Length', str(len(body)))
        self.end_headers(); self.wfile.write(body)
    def log_message(self, *arguments): pass
server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
with open(sys.argv[1] + '/port', 'w') as port: port.write(str(server.server_port))
server.serve_forever()
P
python3 -I "$WORK/server.py" "$WORK" & SERVER=$!
for _ in $(seq 50); do [ -s "$WORK/port" ] && break; sleep 0.1; done
PORT="$(cat "$WORK/port")"

export LC_ALL=C.UTF-8 LIBGL_ALWAYS_SOFTWARE=1 GSETTINGS_BACKEND=memory
if [ -n "$APPIMAGE" ]; then
    install -m 755 "$APPIMAGE" "$WORK/Summit.AppImage"
    (cd "$WORK" && ./Summit.AppImage --appimage-extract >/dev/null)
else
    export LD_LIBRARY_PATH="$SUMMIT_PREFIX/lib:$SUMMIT_DEPS_PREFIX/lib"
fi
export GTK_A11Y=none NO_AT_BRIDGE=1
unset DISPLAY WAYLAND_DISPLAY
# The build container gives no namespaces for the web process's sandbox; what it
# loads here is this script's own page.
export WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1
failed=0
for shell in gnome kde; do
    export HOME="$WORK/$shell" XDG_RUNTIME_DIR="$WORK/$shell/run"
    export XDG_CONFIG_HOME="$HOME/.config" XDG_DATA_HOME="$HOME/.local/share" XDG_CACHE_HOME="$HOME/.cache"
    mkdir -p "$XDG_CONFIG_HOME/summit" "$XDG_RUNTIME_DIR"
    chmod 700 "$XDG_RUNTIME_DIR"
    cat > "$XDG_CONFIG_HOME/summit/profile.json" <<J
{"version": 1, "bookmarks": [], "history": [], "tabs": [], "windows": [{"selected": 0, "tabs": [{"title": "Came back", "url": "http://$HOST:$PORT/$shell"}]}]}
J
    program="$SUMMIT_APP_BUILD/summit-$shell"
    [ -z "$APPIMAGE" ] || { program="$WORK/squashfs-root/AppRun"; export SUMMIT_SHELL=$shell; }
    if [ $shell = gnome ] && [ -z "$APPIMAGE" ]; then
        export GDK_BACKEND=broadway BROADWAY_DISPLAY=:7
        gtk4-broadwayd :7 >"$WORK/broadway.log" 2>&1 & DISPLAY_PID=$!
        sleep 1
    else
        export GDK_BACKEND=x11 QT_QPA_PLATFORM=xcb DISPLAY=:7
        Xvfb :7 -screen 0 1280x800x24 -nolisten tcp >"$WORK/xvfb.log" 2>&1 & DISPLAY_PID=$!
        sleep 1
    fi
    status=0
    dbus-run-session -- bash -c '
        "$0" --testing --no-first-run & pid=$!
        for ((i = 0; i < 240; i++)); do
            kill -0 $pid 2>/dev/null || { wait $pid; echo "ended by itself: status $?"; exit 1; }
            grep -qs "/$2$" "$1/asked" && break
            sleep 0.5
        done
        [ $i -lt 240 ] || { echo "the tab did not come back in 120 seconds"; kill -9 $pid; exit 1; }
        echo "the tab came back after $((i / 2)) s"
        sleep 3
        kill -TERM $pid 2>/dev/null || { wait $pid; echo "ended after the tab came back: status $?"; exit 1; }
        for ((i = 0; i < 120; i++)); do kill -0 $pid 2>/dev/null || break; sleep 0.5; done
        kill -0 $pid 2>/dev/null && { echo "does not end"; kill -9 $pid; exit 1; }
        wait $pid || { echo "ended with status $?"; exit 1; }
    ' "$program" "$WORK" $shell >"$WORK/$shell.log" 2>&1 || status=$?
    # With NVIDIA's driver Summit starts once more after a crash (StartGuard.cpp).
    if grep -q "crashed while starting" "$WORK/$shell.log"; then status=1; fi
    if [ $status = 0 ]; then
        echo "summit-$shell: starts, brings its tab back and ends ($(grep "came back after" "$WORK/$shell.log"))"
    else
        echo "summit-$shell: FAILED"
        tail -40 "$WORK/$shell.log"
        failed=1
    fi
    if [ -n "$DISPLAY_PID" ]; then kill $DISPLAY_PID 2>/dev/null || true; DISPLAY_PID=; fi
done
exit $failed
