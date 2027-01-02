#!/usr/bin/env python3
"""Check taps, pull to reload, viewport restoration and video calls in an installed Summit on a disposable emulator."""
import argparse
import http.server
import json
import os
import queue
import re
import subprocess
import threading
import time
from pathlib import Path


FIXTURES = Path(__file__).resolve().parents[2] / "tests/fixtures"
PAGE = b"""<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1">
<style>body {margin:0} main {height:100vh} div {height:300vh;background:linear-gradient(#acf,#fea)}</style>
<main><div></div></main>
<script>
const mode = location.pathname.slice(1);
const area = document.querySelector('main');
if (mode === 'draft') {
    area.innerHTML = '<form><input style="width:95%;height:20vh"></form>';
    area.querySelector('input').oninput = () => report('edited');
}
if (mode === 'map') {
    area.style.touchAction = 'pan-x';
    area.onpointermove = e => area.firstChild.style.transform = 'translateY(' + e.clientY + 'px)';
}
if (mode === 'draw') {
    const canvas = document.createElement('canvas');
    canvas.style.cssText = 'width:100%;height:100%;touch-action:none';
    canvas.onpointermove = e => canvas.getContext('2d').fillRect(e.offsetX / 4, e.offsetY / 8, 2, 2);
    area.replaceChildren(canvas);
}
if (mode === 'custom') area.addEventListener('touchmove', e => {
    e.preventDefault();
    area.firstChild.style.background = '#cfa';
}, {passive:false});
if (mode === 'touch') area.style.touchAction = 'none';
if (mode === 'prevent') area.addEventListener('touchmove', e => e.preventDefault(), {passive:false});
if (mode === 'contain') document.documentElement.style.overscrollBehaviorY = 'contain';
if (mode.startsWith('inner')) area.style.overflow = 'auto';
if (mode.endsWith('scrolled')) (mode === 'scrolled' ? document.scrollingElement : area).scrollTop = 100;
if (mode === 'inner-none') area.style.overscrollBehaviorY = 'none';
function report(event) { fetch('/report', {method:'POST', body:mode + ':' + event}); }
area.addEventListener('touchend', () => report('up'));
requestAnimationFrame(() => report('load'));
</script>"""


FORM = b"""<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1">
<style>form[method=POST] {margin:1500px 0}</style>
<form method="%s" action="http://localhost:%d/result">
<button style="width:95vw;height:80vh">Submit</button></form>
<script>
if (document.forms[0].method === "post") document.forms[0].scrollIntoView();
addEventListener('pageshow', event => requestAnimationFrame(() => {
    const state = {cached:event.persisted, width:innerWidth, scale:visualViewport.scale, scrollY};
    fetch('/report', {method:'POST', body:JSON.stringify(state)});
}));
</script>"""
RESULT = b"""<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1">
<p>Submitted</p>
<script>onpageshow = () => fetch('/report', {method:'POST', body:'submitted'});</script>"""


# A checkbox in another site's frame, as the "Verify you are human" boxes are.
TAP = b"""<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1">
<style>body {margin:0} iframe {width:100vw;height:80vh;border:0}</style>
<iframe src="http://localhost:%d/box"></iframe>"""
BOX = b"""<!doctype html><style>body {margin:0} input {width:100vw;height:80vh;margin:0}</style>
<input type="checkbox">
<script>
const seen = [];
for (const type of ['pointerdown', 'pointermove', 'pointerup', 'mousedown', 'click'])
    addEventListener(type, e => seen.push([type, e.pointerType, e.pointerId, e.isTrusted]), true);
document.querySelector('input').onchange = () => setTimeout(() => fetch('/report', {method:'POST',
    body:JSON.stringify({touchPoints:navigator.maxTouchPoints, seen})}));
requestAnimationFrame(() => fetch('/report', {method:'POST', body:'box'}));
</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path in ("/GET", "/POST"):
            self.send_page(FORM % (self.path[1:].encode(), self.server.server_port))
            return
        if self.path.split("?")[0] == "/result":
            self.send_page(RESULT)
            return
        if self.path in ("/tap", "/box"):
            self.send_page(TAP % self.server.server_port if self.path == "/tap" else BOX, cache=False)
            return
        page = (FIXTURES / "android-video-call.html").read_bytes() if self.path == "/call?report" else PAGE
        self.send_page(page, cache=False)

    def send_page(self, page, cache=True):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(page)))
        if not cache:
            self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(page)

    def do_POST(self):
        if self.path == "/result":
            self.send_page(RESULT)
            return
        self.server.events.put(self.rfile.read(int(self.headers["Content-Length"])).decode())
        self.send_response(204)
        self.end_headers()

    def log_message(self, *args):
        pass


def adb(*args):
    return subprocess.check_output(["adb", *args], text=True, timeout=30).strip()


def check(server, package, test):
    def visit(path):
        url = f"http://127.0.0.1:{server.server_port}/{path}"
        adb("shell", "am", "start", "-a", "android.intent.action.VIEW", "-d", url, package)

    if test in ("back", "pull", "tap", "all"):
        width, height = map(int, re.findall(r"(\d+)x(\d+)", adb("shell", "wm", "size"))[-1])

    if test in ("tap", "all"):
        # The click belongs to the finger that pressed. As a mouse's, it was a click without a press: what a script makes.
        visit("tap")
        if server.events.get(timeout=35) != "box":
            raise RuntimeError("the frame did not load")
        time.sleep(1)
        adb("shell", "input", "tap", str(width // 2), str(height // 2))
        result = json.loads(server.events.get(timeout=10))
        print("tap", result, flush=True)
        pointers = [event for event in result["seen"] if event[0] != "mousedown"]
        kinds = [event[0] for event in result["seen"]]
        if kinds != ["pointerdown", "pointerup", "mousedown", "click"] or not all(event[3] for event in result["seen"]):
            raise RuntimeError("unexpected events for a tap")
        if {tuple(event[1:3]) for event in pointers} != {("touch", pointers[0][2])}:
            raise RuntimeError("a tap's click is not its finger's")
        if result["touchPoints"] < 1:
            raise RuntimeError("no touch points on a touch screen")

    if test in ("back", "all"):
        # Tap a real submit button across sites (127.0.0.1 to localhost).
        # A scripted submit or a plain link misses the regression (#1379).
        for method in ("GET", "POST"):
            visit(method)
            before = json.loads(server.events.get(timeout=35))
            if before.pop("cached") or (method == "POST" and not before["scrollY"]):
                raise RuntimeError(f"Unexpected initial {method} viewport: {before}")
            time.sleep(1)
            adb("shell", "input", "tap", str(width // 2), str(height // 2))
            if server.events.get(timeout=35) != "submitted":
                raise RuntimeError(f"{method} did not submit")
            time.sleep(1)
            adb("shell", "input", "keyevent", "BACK")
            after = json.loads(server.events.get(timeout=35))
            cached = after.pop("cached")
            print(method, "before", before, "after", after, "cached", cached, flush=True)
            if not cached or after != before:
                raise RuntimeError(f"{method} did not restore the cached viewport")

    if test in ("pull", "all"):
        for mode in ("short", "map", "draw", "custom", "touch", "prevent", "contain", "scrolled", "inner-scrolled",
                     "inner-none", "inner", "ordinary"):
            visit(mode)
            if server.events.get(timeout=35) != mode + ":load":
                raise RuntimeError(f"{mode} did not load")
            time.sleep(1)
            x, y = str(width // 2), height * 3 // 10
            end = y + (50 if mode == "short" else height * 4 // 10)
            adb("shell", "input", "swipe", x, str(y), x, str(end), "650")
            events = []
            deadline = time.monotonic() + 4
            while time.monotonic() < deadline:
                try:
                    events.append(server.events.get(timeout=0.25))
                except queue.Empty:
                    pass
            print(mode, events, flush=True)
            if mode + ":up" not in events or events.count(mode + ":load") != int(mode in ("inner", "ordinary")):
                raise RuntimeError(f"incorrect pull handling for {mode}")

        # A form without its own beforeunload handler must still get a question.
        visit("draft")
        if server.events.get(timeout=35) != "draft:load":
            raise RuntimeError("draft did not load")
        time.sleep(1)
        adb("shell", "input", "tap", x, str(height // 6))
        time.sleep(1)
        adb("shell", "input", "text", "a")
        if [server.events.get(timeout=10) for _ in range(2)] != ["draft:up", "draft:edited"]:
            raise RuntimeError("failed to edit the form")
        if "mInputShown=true" in adb("shell", "dumpsys", "input_method"):
            adb("shell", "input", "keyevent", "BACK")
        time.sleep(1)
        adb("shell", "input", "swipe", x, str(y), x, str(end), "650")
        time.sleep(2)
        hierarchy = adb("exec-out", "uiautomator", "dump", "/dev/tty")
        if "Reload this page?" not in hierarchy:
            raise RuntimeError("missing prompt before losing a draft")
        adb("shell", "input", "keyevent", "BACK")
        time.sleep(1)
        if server.events.get(timeout=5) != "draft:up" or not server.events.empty():
            raise RuntimeError("reloaded a draft after cancellation")
        print("draft retained", flush=True)

    if test in ("call", "all"):
        visit("call?report")
        while True:
            message = server.events.get(timeout=45)
            print(message, flush=True)
            if message == "FAIL":
                raise RuntimeError("video call failed")
            if message == "PASS":
                break


if __name__ == "__main__":
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--package", default="works.airos.summit")
    args.add_argument("--test", default="all", choices=("back", "call", "pull", "tap", "all"))
    options = args.parse_args()
    if not re.fullmatch(r"emulator-\d+", os.environ.get("ANDROID_SERIAL", "")):
        args.error("Set ANDROID_SERIAL to the disposable emulator")
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server.events = queue.Queue()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        port = f"tcp:{server.server_port}"
        adb("reverse", "--no-rebind", port, port)
        try:
            check(server, options.package, options.test)
        finally:
            adb("reverse", "--remove", port)
            server.shutdown()
