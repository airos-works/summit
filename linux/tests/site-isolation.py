#!/usr/bin/env python3
"""Exercise frame painting and input on a disposable Weston X11 desktop.

Requires Pillow, ImageMagick, xdotool and a running WPEWebDriver in the
same test environment, with an empty HOME and SUMMIT_HTTPS_FIRST=0.
Pass the absolute path to summit-gnome or summit-kde. See docs/linux.md.
It checks a same-site frame, a cross-site frame, two cross-site frames of one
site, and a cross-site frame filled by a frame of the main page's site and by
one of a third site, and that the main frame can go to another site and back.
SITE_SCREEN_DIR keeps the screen each check read.
"""
import argparse
import contextlib
import http.client
import http.server
import io
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import threading
import time
from urllib.parse import urlsplit


MARKER = {"/same": "#d0068f", "/cross": "#db0712", "/cross2": "#c8a00c",
          "/crossback": "#0cb8c8", "/crossthird": "#e06c10"}
# The third site: http://127.0.0.2 on a port of its own (run()).
THIRD_SITE = []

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
        elif self.path == "/child2":
            body = CHILD.replace(b"#0a9b37", b"#2a5bd7")
        elif self.path in ("/around/crossback", "/around/crossthird"):
            inner = f"http://127.0.0.1:{self.server.server_port}" if self.path.endswith("back") else THIRD_SITE[0]
            body = f"""<!doctype html>
<style>body {{ margin: 0; background: #ff0 }} iframe {{ display: block; border: 0; width: 240px; height: 150px }}</style>
<script>onmessage = e => parent.postMessage(e.data, "*");</script>
<iframe src="{inner}/child"></iframe>""".encode()
        elif self.path == "/widget":
            # A third-party embed: an ad or a social widget with a script.
            items = "".join(f"<li><a href='#{i}'>Item {i}</a> <span>{i * 7} views</span></li>" for i in range(300))
            body = f"""<!doctype html><style>body {{ margin: 0; font: 12px sans-serif }}</style>
<canvas width=300 height=250></canvas><ul>{items}</ul>
<script>
    const c = document.querySelector('canvas').getContext('2d');
    let n = 0;
    setInterval(() => {{ c.fillStyle = `hsl(${{n++ % 360}} 60% 50%)`; c.fillRect(0, 0, 300, 250); }}, 250);
    window.data = Array.from({{ length: 20000 }}, (_, i) => ({{ i, s: 'x' + i }}));
    parent.postMessage("ready", "*");
</script>""".encode()
        elif self.path.startswith("/busy"):
            # A busy page: a long article, scripts and third-party frames.
            hosts = self.path.split("?", 1)[1].split(",") if "?" in self.path else []
            paras = "".join(f"<section><h2>Story {i}</h2>" + f"<p>{'Lorem ipsum dolor sit amet. ' * 12}</p>" * 4 + "</section>" for i in range(250))
            frames = "".join(f"<iframe width=300 height=250 src='http://{h}/widget'></iframe>" for h in hosts)
            body = f"""<!doctype html><body>{frames}{paras}
<script>
    window.received = new Set();
    onmessage = e => {{ if (e.data === "ready") received.add(e.source); }};
    window.model = Array.from({{ length: 100000 }}, (_, i) => ({{ i, s: 'story' + i }}));
</script>""".encode()
        elif self.path == "/memory":
            body = b"""<!doctype html><body>Main page
<script>
    window.received = new Set();
    onmessage = e => { if (e.data === "ready") received.add(e.source); };
</script>"""
        elif self.path in MARKER:
            host = "localhost" if self.path.startswith("/cross") else self.server.server_address[0]
            origin = f"http://{host}:{self.server.server_port}"
            second = f'<iframe class=b src="{origin}/child2"></iframe>' if self.path == "/cross2" else ""
            child = "/around" + self.path if self.path in ("/crossback", "/crossthird") else "/child"
            body = f"""<!doctype html>
<style>
    body {{ background: #18186c; margin: 0; height: 2000px }}
    div {{ position: fixed; top: 20px; left: 40px; width: 20px; height: 20px;
           background: {MARKER[self.path]} }}
    iframe {{ position: absolute; top: 0; left: 0; width: 240px; height: 150px;
              border: 0; transform: translate(140px, 180px) }}
    iframe.b {{ transform: translate(400px, 180px) }}
</style>
<div></div>
<script>
    window.received = [];
    window.received1 = [];
    onmessage = e => {{
        if (e.origin === "{origin}" && e.source === frames[0])
            received.push(e.data);
        if (e.origin === "{origin}" && e.source === frames[1])
            received1.push(e.data);
    }};
</script>
<iframe src="{origin}{child}"></iframe>{second}""".encode()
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


def desktop_frame(marker, name):
    from PIL import Image
    # Wait for this page's marker to avoid measuring the previous frame.
    pixels = bytes.fromhex(marker[1:]) * 20
    point, painted = None, False
    deadline = time.monotonic() + 5
    while not painted and time.monotonic() < deadline:
        raw = subprocess.check_output(["import", "-window", "root", "-depth", "8", "png:-"])
        screen = Image.open(io.BytesIO(raw)).convert("RGB")
        offset = screen.tobytes().find(pixels)
        if offset >= 0 and not offset % 3:
            y, x = divmod(offset // 3, screen.width)
            # The frame starts at (140, 100) after scrolling, marker at (40, 20).
            x, y = x + 100, y + 80
            point = x + 120, y + 75
            child = screen.crop((x, y, x + 240, y + 150))
            painted = child.getextrema() == ((10, 10), (155, 155), (55, 55))
            if marker == MARKER["/cross2"]:
                # The second frame, 260 pixels to the right, in its own colour.
                second = screen.crop((x + 260, y, x + 500, y + 150))
                painted = painted and second.getextrema() == ((42, 42), (91, 91), (215, 215))
        if not painted:
            time.sleep(0.2)
    if os.environ.get("SITE_SCREEN_DIR"):
        screen.save(os.path.join(os.environ["SITE_SCREEN_DIR"], f"{name}.png"))
    if not point:
        raise RuntimeError("Cannot locate the marker. Use an unobscured 1x test display.")
    return point, painted


def check_frame(session, url, marker, name):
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
    if marker == MARKER["/cross2"] and not wait_for(lambda: js("return received1.includes('ready')")):
        print(url, "no ready message from the second frame")
        return False
    (x, y), painted = desktop_frame(marker, name)
    subprocess.run(["xdotool", "mousemove", str(x), str(y), "click", "1"], check=True)
    clicked = wait_for(lambda: js("return received.includes('clicked')"))
    if marker == MARKER["/cross2"]:
        subprocess.run(["xdotool", "mousemove", str(x + 260), str(y), "click", "1"], check=True)
        clicked = clicked and wait_for(lambda: js("return received1.includes('clicked') && !received.slice(received.indexOf('clicked') + 1).includes('clicked')"))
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


def measure_page(session, origin, memory, stack):
    def js(script, *args):
        return request("POST", session + "/execute/sync", {"script": script, "args": args})

    if memory == "sites":
        # Numeric loopback addresses never go into WebKit's shared frame
        # process. Use real site keys, but serve every request locally.
        import socket
        names = [f"frame{i}.test" for i in range(8)]
        for name in names:
            if socket.gethostbyname(name) != "127.0.0.1":
                raise RuntimeError(f"Map {name} to 127.0.0.1 in the test container")
        hosts = [f"{name}:{urlsplit(origin).port}" for name in names]
        url, count = origin + "/busy?" + ",".join(hosts), len(hosts)
    elif memory == "busy":
        hosts = [serve(stack, f"127.0.0.{i + 2}")[len("http://"):] for i in range(8)]
        url, count = origin + "/busy?" + ",".join(hosts), len(hosts)
    else:
        url, count = memory, None
    request("POST", session + "/url", {"url": url})
    deadline = time.monotonic() + 40
    while time.monotonic() < deadline:
        try:
            if js("return document.readyState") == "complete" and (count is None or js("return window.received?.size") == count):
                break
        except RuntimeError:
            pass
        time.sleep(0.5)
    else:
        print("page did not finish loading in 40 s", flush=True)
        if memory == "sites":
            return False
    time.sleep(12)
    samples = []
    for _ in range(7):
        samples.append(memory_sample())
        time.sleep(0.5)
    processes, pss = map(statistics.median, zip(*samples))
    try:
        frames = js("return frames.length")
    except RuntimeError:
        frames = "?"
    print("page,frames,web_processes,pss_MiB", flush=True)
    print(f"{'busy' if count else url},{frames},{processes},{pss:.1f}", flush=True)
    if memory == "sites" and os.environ.get("SUMMIT_SITE_ISOLATION") == "1":
        # The main site and each distinct frame site need a process.
        return frames == count and processes >= count + 1
    return True


def run(origin, binary, memory, stack):
    options = {"binary": binary, "args": ["--testing", "--automation", "--profile", "wpt"]}
    caps = {"wpe:browserOptions": options, "pageLoadStrategy": "none"}
    session = "/session/" + request("POST", "/session", {"capabilities": {"alwaysMatch": caps}})["sessionId"]
    try:
        if memory in ("same", "cross"):
            return measure_frames(session, origin, memory)
        if memory:
            return measure_page(session, origin, memory, stack)
        THIRD_SITE.append(serve(stack, "127.0.0.2"))
        results = []
        pages = [origin + path for path in MARKER]
        # The main frame goes to another site and back again.
        pages += [THIRD_SITE[0] + "/same", origin + "/cross"]
        for number, url in enumerate(pages):
            subprocess.run(["xdotool", "mousemove", "0", "0"], check=True)
            results.append(check_frame(session, url, MARKER["/" + url.rsplit("/", 1)[1]], f"{number}-{urlsplit(url).hostname}-{urlsplit(url).path[1:]}"))
        return all(results)
    finally:
        request("DELETE", session)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary")
    parser.add_argument("--memory", help="measure web process count and PSS: same, cross (frames added one by one), busy (a local busy page), sites (eight .test hosts on loopback) or a URL")
    args = parser.parse_args()
    with contextlib.ExitStack() as stack:
        sys.exit(0 if run(serve(stack, "127.0.0.1"), args.binary, args.memory, stack) else 1)
