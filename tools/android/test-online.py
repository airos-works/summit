#!/usr/bin/env python3
"""Check navigator.onLine in an installed Summit on a disposable Android emulator.

Set ANDROID_SERIAL to an emulator with airplane mode off and Wi-Fi and mobile
data on. This test stops Summit and temporarily switches off Wi-Fi
and mobile data. The test page uses only adb reverse and the loopback interface.
"""
import http.server
import os
import queue
import re
import subprocess
import threading
import time
from urllib.parse import urlparse

PACKAGE = "works.airos.summit"
PAGE = b"""<!doctype html><title>Online state</title><script>
const events = [];
function report() {
    fetch('/state/' + location.search.slice(1) + '/' + navigator.onLine + '/' + events.join(','),
          {cache: 'no-store'}).catch(() => {});
}
for (const type of ['offline', 'online'])
    addEventListener(type, () => { events.push(type); report(); });
setInterval(report, 500);
report();
</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/state/"):
            self.server.states.put(urlparse(self.path).path)
            self.send_response(204)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *args):
        pass


def adb(*args):
    return subprocess.check_output(["adb", *args], text=True, timeout=30).strip()


def radios(online):
    action = "enable" if online else "disable"
    adb("shell", "cmd", "connectivity", "airplane-mode", "disable" if online else "enable")
    for radio in ("wifi", "data"):
        adb("shell", "svc", radio, action)
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        status = adb("shell", "dumpsys", "connectivity")
        if bool(re.search(r"Active default network: [0-9]+", status)) == online:
            return
        time.sleep(1)
    raise RuntimeError("Android did not reach the requested network state")


def expect(states, expected):
    last = None
    deadline = time.monotonic() + 35
    while time.monotonic() < deadline:
        try:
            last = states.get(timeout=1)
        except queue.Empty:
            continue
        if last == "/state/" + expected:
            print("PASS", expected, flush=True)
            return
    raise RuntimeError(f"Expected {expected}, last report was {last}")


def main():
    if not re.fullmatch(r"emulator-[0-9]+", os.environ.get("ANDROID_SERIAL", "")):
        raise SystemExit(__doc__)
    if [adb("shell", "settings", "get", "global", key) for key in
            ("airplane_mode_on", "wifi_on", "mobile_data")] != ["0", "1", "1"]:
        raise SystemExit(__doc__)
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server.states = queue.Queue()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        port = server.server_port
        endpoint = f"tcp:{port}"
        adb("reverse", "--no-rebind", endpoint, endpoint)
        try:
            def open_page(name):
                adb("shell", "am", "force-stop", PACKAGE)
                adb("shell", "am", "start", "-a", "android.intent.action.VIEW", "-d",
                    f"http://127.0.0.1:{port}/?{name}", PACKAGE)

            open_page("initial")
            expect(server.states, "initial/true/")
            radios(False)
            expect(server.states, "initial/false/offline")
            radios(True)
            expect(server.states, "initial/true/offline,online")
            radios(False)
            open_page("restart")
            expect(server.states, "restart/false/")
            radios(True)
            expect(server.states, "restart/true/online")
        finally:
            try:
                radios(True)
            finally:
                adb("reverse", "--remove", endpoint)
                server.shutdown()


if __name__ == "__main__":
    main()
