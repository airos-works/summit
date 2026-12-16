#!/usr/bin/env python3
"""Exercise frame painting and input on a disposable Weston X11 desktop.

Requires Pillow, ImageMagick, xdotool and a running WPEWebDriver in the
same test environment, with an empty HOME and SUMMIT_HTTPS_FIRST=0.
Pass the absolute path to summit-gnome or summit-kde. See docs/linux.md.
"""
import argparse
import contextlib
import http.client
import http.server
import io
import json
from pathlib import Path
import statistics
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
        elif self.path == "/memory":
            body = b"""<!doctype html><body>Main page
<script>
    window.received = new Set();
    onmessage = e => { if (e.data === "ready") received.add(e.source); };
</script>"""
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
        try:
            if check():
                return True
        except RuntimeError as error:
            # With pageLoadStrategy=none the first script can race the
            # unload of about:blank or the previous page.
            if "before the unload event" not in str(error):
                raise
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

    if not wait_for(lambda: js(f"return location.href === '{url}' && window.received?.includes('ready')")):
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


def memory_sample():
    """Sum proportional set size in a test container with one browser."""
    sizes = []
    for comm in Path("/proc").glob("[0-9]*/comm"):
        try:
            if comm.read_text().strip() != "WPEWebProcess":
                continue
            lines = (comm.parent / "smaps_rollup").read_text().splitlines()
            sizes.append(next(int(s.split()[1]) for s in lines if s.startswith("Pss:")))
        except (FileNotFoundError, ProcessLookupError):
            continue  # Process exited between reads.
    if not sizes:
        raise RuntimeError("No WPEWebProcess in this container")
    return len(sizes), sum(sizes) / 1024


def serve(stack, address):
    server = stack.enter_context(http.server.ThreadingHTTPServer((address, 0), Fixture))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    stack.callback(server.shutdown)
    return f"http://{address}:{server.server_port}"


def measure_frames(session, origin, mode):
    def js(script, *args):
        return request("POST", session + "/execute/sync", {"script": script, "args": args})

    # Use a fresh process set for each mode. All origins stay on loopback.
    with contextlib.ExitStack() as stack:
        request("POST", session + "/url", {"url": origin + "/memory"})
        if not wait_for(lambda: js("return location.pathname === '/memory' && !!window.received")):
            raise RuntimeError("Main frame did not load")
        print("frames,web_processes,pss_MiB", flush=True)
        added = 0
        for count in (0, 1, 2, 4, 8):
            while added < count:
                child = origin if mode == "same" else serve(stack, f"127.0.0.{added + 2}")
                js("""const frame = document.createElement('iframe');
                      frame.width = 180; frame.height = 118; frame.src = arguments[0];
                      document.body.appendChild(frame);""", child + "/child")
                added += 1
            if not wait_for(lambda: js("return received.size") == count):
                raise RuntimeError(f"Did not hear from all {count} children")
            time.sleep(2.5 if count else 6)
            samples = []
            for _ in range(7):
                samples.append(memory_sample())
                time.sleep(0.25)
            processes, pss = map(statistics.median, zip(*samples))
            print(f"{count},{processes},{pss:.1f}", flush=True)
    return True


def run(origin, binary, memory):
    options = {"binary": binary, "args": ["--testing", "--automation", "--profile", "wpt"]}
    caps = {"wpe:browserOptions": options, "pageLoadStrategy": "none"}
    session = "/session/" + request("POST", "/session", {"capabilities": {"alwaysMatch": caps}})["sessionId"]
    try:
        if memory:
            return measure_frames(session, origin, memory)
        results = []
        for path, marker in MARKER.items():
            subprocess.run(["xdotool", "mousemove", "0", "0"], check=True)
            results.append(check_frame(session, origin + path, marker))
        return all(results)
    finally:
        request("DELETE", session)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary")
    parser.add_argument("--memory", choices=("same", "cross"), help="measure web process count and PSS")
    args = parser.parse_args()
    with contextlib.ExitStack() as stack:
        sys.exit(0 if run(serve(stack, "127.0.0.1"), args.binary, args.memory) else 1)
