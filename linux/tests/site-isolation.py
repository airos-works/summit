#!/usr/bin/env python3
"""Exercise frame painting and input on a disposable Weston X11 desktop.

Requires Pillow, ImageMagick, xdotool and a running WPEWebDriver in the
same test environment, with an empty HOME and SUMMIT_HTTPS_FIRST=0.
Pass the absolute path to summit-gnome or summit-kde. See docs/linux.md.
"""
import http.client
import http.server
import io
import json
import subprocess
import sys
import threading
import time

from PIL import Image

MARKER = {"/same": "#d0068f", "/cross": "#db0712"}

CHILD = b"""<!doctype html>
<style>html { background: #0a9b37 }</style>
<script>
    parent.postMessage("ready", "*");
    onclick = () => parent.postMessage("clicked", "*");
</script>"""


class Fixture(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/child":
            body = CHILD
        elif self.path in MARKER:
            host = "localhost" if self.path == "/cross" else "127.0.0.1"
            origin = f"http://{host}:{self.server.server_port}"
            body = f"""<!doctype html>
<style>
    body {{ background: #18186c; margin: 0; height: 2000px }}
    div {{ position: fixed; top: 20px; left: 40px; width: 20px; height: 20px;
           background: {MARKER[self.path]} }}
    iframe {{ position: absolute; top: 0; left: 0; width: 240px; height: 150px;
              border: 0; transform: translate(140px, 180px) }}
</style>
<div></div>
<script>
    window.received = [];
    onmessage = e => {{
        if (e.origin === "{origin}" && e.source === frames[0])
            received.push(e.data);
    }};
</script>
<iframe src="{origin}/child"></iframe>""".encode()
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def request(method, path, data=None):
    conn = http.client.HTTPConnection("127.0.0.1", 4444, timeout=60 if method == "DELETE" else 20)
    try:
        conn.request(method, path, json.dumps(data) if data is not None else None,
                     {"Content-Type": "application/json"})
        response = conn.getresponse()
        value = json.load(response)["value"]
        if response.status != 200:
            raise RuntimeError(value)
        return value
    finally:
        conn.close()


def wait_for(check):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        if check():
            return True
        time.sleep(0.1)
    return False


def desktop_frame(marker):
    # Wait for this page's marker to avoid measuring the previous frame.
    pixels = bytes.fromhex(marker[1:]) * 20
    point = None
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        raw = subprocess.check_output(["import", "-window", "root", "-depth", "8", "png:-"])
        screen = Image.open(io.BytesIO(raw)).convert("RGB")
        offset = screen.tobytes().find(pixels)
        if offset >= 0 and not offset % 3:
            y, x = divmod(offset // 3, screen.width)
            # The frame starts at (140, 100) after scrolling, marker at (40, 20).
            x, y = x + 100, y + 80
            point = x + 120, y + 75
            child = screen.crop((x, y, x + 240, y + 150))
            if child.getextrema() == ((10, 10), (155, 155), (55, 55)):
                return point, True
        time.sleep(0.2)
    if not point:
        raise RuntimeError("Cannot locate the marker. Use an unobscured 1x test display.")
    return point, False


def check_frame(session, url, marker):
    def js(script):
        return request("POST", session + "/execute/sync", {"script": script, "args": []})

    request("POST", session + "/url", {"url": url})

    def ready():
        # With pageLoadStrategy=none the first script can race the unload of
        # about:blank or the previous page.
        try:
            return js(f"return location.href === '{url}' && window.received?.includes('ready')")
        except RuntimeError as error:
            if "before the unload event" in str(error):
                return False
            raise

    if not wait_for(ready):
        print(url, "no ready message")
        return False
    # Check the native output. WebDriver's page snapshot may only see the
    # main process, and can hang waiting for a response from a remote frame.
    js("scrollTo(0, 80)")
    if not wait_for(lambda: js("return scrollY === 80")):
        print(url, "scroll failed")
        return False
    (x, y), painted = desktop_frame(marker)
    subprocess.run(["xdotool", "mousemove", str(x), str(y), "click", "1"], check=True)
    clicked = wait_for(lambda: js("return received.includes('clicked')"))
    print(url, "ready, painted", painted, "clicked", clicked, flush=True)
    return painted and clicked


def run(server, binary):
    options = {"binary": binary, "args": ["--testing", "--automation", "--profile", "wpt"]}
    caps = {"wpe:browserOptions": options, "pageLoadStrategy": "none"}
    session = "/session/" + request("POST", "/session", {"capabilities": {"alwaysMatch": caps}})["sessionId"]
    try:
        results = []
        for path, marker in MARKER.items():
            subprocess.run(["xdotool", "mousemove", "0", "0"], check=True)
            results.append(check_frame(session, f"http://127.0.0.1:{server.server_port}{path}", marker))
        return all(results)
    finally:
        request("DELETE", session)


if __name__ == "__main__":
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            sys.exit(0 if run(server, sys.argv[1]) else 1)
        finally:
            server.shutdown()
