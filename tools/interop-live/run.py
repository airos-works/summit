#!/usr/bin/env python3
"""Interop tests in a browser without WebDriver, straight from wpt.live.

  python run.py harness LIST.json OUT.json [--frames 4] [--windows] [--port 18997]
  python run.py ref LIST.json OUT.json

Serves a controller page on this computer; open the address it prints in the
browser under test and leave that tab in front. LIST.json has an array of
objects with "test" (the WPT path), "url" and, for ref, "refs" ([kind, url]).

harness: each test runs in a frame of its own; testharness.js posts its
results to the page around it. With --windows each has a window of its own, as
in WPT's own runs: tests of history and navigation need that, or they take the
controller page away. If pop-ups are blocked, the page needs a click for each;
on Windows the runner sends it. ref: the test and then its reference are shown
in one 800x600 frame and compared from pictures of the window (Windows only),
which must be larger than that and not minimized.

OUT.json is written as results arrive, and a run that is started again goes on
from it.

What this can't do: tests that need WebDriver input or permissions
(testdriver.js) time out or fail. Leave them out of comparisons.
"""
import argparse
import ctypes
import http.server
import json
import os
import re
import threading
import time
from ctypes import wintypes

PAGE = """<!doctype html><meta charset=utf-8><title>Interop runner</title>
<style>html,body{margin:0;background:#fff;overflow:hidden;font:13px system-ui}
#bar{height:20px}#mark{position:absolute;left:0;top:20px;width:8px;height:8px;background:#ff00fe}
#frames{position:absolute;left:8px;top:28px;display:flex;flex-wrap:wrap}iframe{width:800px;height:600px;border:0;background:#fff}</style>
<div id=bar>starting</div><div id=mark></div><div id=frames></div>
<script>
const mode = MODE, frames = FRAMES, windows = WINDOWS, bar = document.querySelector('#bar'), box = document.querySelector('#frames');
const post = (path, body) => fetch(path, { method: 'POST', body: JSON.stringify(body) }).then(r => r.json());
const sleep = ms => new Promise(r => setTimeout(r, ms));
const paint = () => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
const allow = 'fullscreen; autoplay; clipboard-read; clipboard-write; storage-access; camera; microphone';
function frame(url) { const f = document.createElement('iframe'); f.allow = allow; f.src = url; return f; }
async function harness(slot) {
    for (;;) {
        const t = await post('/next', {});
        if (!t.url) break;
        bar.textContent = t.left + ' left: ' + t.test;
        const f = windows ? null : frame(t.url);
        let opened = null;
        const result = await new Promise(resolve => {
            const timer = setTimeout(() => done({ status: 'TIMEOUT', subtests: [...partial.values()] }), t.long ? 65000 : 15000);
            const partial = new Map();
            const heard = e => {
                if (e.source !== (windows ? opened : f.contentWindow) || !e.data) return;
                if (e.data.type === 'result' && e.data.test) partial.set(e.data.test.name, { name: e.data.test.name, status: e.data.test.status, message: e.data.test.message });
                if (e.data.type === 'complete') done({ status: e.data.status.status, message: e.data.status.message,
                    subtests: e.data.tests.map(x => ({ name: x.name, status: x.status, message: x.message })) });
            };
            const done = r => { clearTimeout(timer); removeEventListener('message', heard); resolve(r); };
            addEventListener('message', heard);
            if (!windows) slot.replaceChildren(f);
            else if (!(opened = open(t.url, '_blank', 'width=800,height=600'))) {
                bar.textContent = 'Pop-ups are blocked: a click here opens the next test.';
                addEventListener('click', () => { opened = open(t.url, '_blank', 'width=800,height=600'); bar.textContent = t.test; }, { once: true });
                post('/click', {});
            }
        });
        if (opened) opened.close();
        slot.replaceChildren();
        await post('/result', { test: t.test, ...result });
    }
}
async function shot(url, wait) {
    const f = frame(url);
    const loaded = new Promise(r => { f.onload = r; setTimeout(r, 15000); });
    box.replaceChildren(f);
    await loaded; await paint(); await sleep(wait); await paint(); await sleep(60);
    const answer = await post('/shot', {});
    return answer.id;
}
async function ref() {
    for (;;) {
        const t = await post('/next', {});
        if (!t.url) break;
        bar.textContent = t.left + ' left';
        const wait = t.wait ? 1500 : 150, test = await shot(t.url, wait), refs = [];
        for (const [kind, url] of t.refs) refs.push([kind, await shot(url, wait)]);
        await post('/compare', { test: t.test, shot: test, refs });
    }
}
(async () => {
    if (mode === 'ref') await ref();
    else {
        // Browsers don't lay out frames outside the window: shrink the grid,
        // which the pages in the frames don't notice.
        const columns = Math.ceil(Math.sqrt(frames)), rows = Math.ceil(frames / columns);
        box.style.width = columns * 800 + 'px';
        box.style.transformOrigin = '0 0';
        box.style.transform = `scale(${Math.min(1, (innerWidth - 8) / (columns * 800), (innerHeight - 28) / (rows * 600))})`;
        await Promise.all(Array.from({ length: frames }, () => { const slot = document.createElement('div'); slot.style = 'width:800px;height:600px'; box.append(slot); return harness(slot); }));
    }
    box.replaceChildren(); bar.textContent = 'done'; document.title = 'Interop done';
    await post('/done', {});
})();
</script>"""


class Screen:
    """The 800x600 frame of the controller page, found by its marker."""

    def __init__(self):
        self.user, self.gdi = ctypes.windll.user32, ctypes.windll.gdi32
        self.user.SetProcessDPIAware()
        self.user.GetDC.restype = wintypes.HANDLE
        for name in ("CreateCompatibleDC", "CreateCompatibleBitmap", "SelectObject"):
            getattr(self.gdi, name).restype = wintypes.HANDLE
        self.user.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
        self.gdi.SelectObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        self.gdi.CreateCompatibleBitmap.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_int]
        self.gdi.CreateCompatibleDC.argtypes = [wintypes.HANDLE]
        self.gdi.DeleteObject.argtypes = self.gdi.DeleteDC.argtypes = [wintypes.HANDLE]
        self.user.ReleaseDC.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        self.gdi.GetDIBits.argtypes = [wintypes.HANDLE, wintypes.HANDLE, wintypes.UINT, wintypes.UINT, ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT]
        self.hwnd = self.origin = None

    def window(self):
        found = []
        kind = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

        def look(hwnd, _):
            text = ctypes.create_unicode_buffer(200)
            self.user.GetWindowTextW(hwnd, text, 200)
            if self.user.IsWindowVisible(hwnd) and text.value.startswith("Interop runner"):
                found.append(hwnd)
            return True
        self.user.EnumWindows(kind(look), 0)
        if not found:
            raise RuntimeError("no window shows the controller page")
        return found[0]

    def click(self):
        """A click near the top left of the page, for a pop-up."""
        rect = wintypes.RECT()
        self.user.GetClientRect.argtypes = [wintypes.HWND, ctypes.c_void_p]
        self.user.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
        largest = (0, None)
        kind = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

        def look(hwnd, _):
            nonlocal largest
            self.user.GetClientRect(hwnd, ctypes.byref(rect))
            if self.user.IsWindowVisible(hwnd):
                largest = max(largest, (rect.right * rect.bottom, hwnd), key=lambda item: item[0])
            return True
        self.user.EnumChildWindows(wintypes.HWND(self.window()), kind(look), 0)
        for message, keys in ((0x200, 0), (0x201, 1), (0x202, 0)):  # WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP
            self.user.PostMessageW(largest[1], message, keys, 60 | (10 << 16))

    def grab(self):
        """The whole window as (width, height, BGRA rows), also when it is covered."""
        rect = wintypes.RECT()
        self.user.GetWindowRect(self.hwnd, ctypes.byref(rect))
        w, h = rect.right - rect.left, rect.bottom - rect.top
        screen = self.user.GetDC(None)
        memory = self.gdi.CreateCompatibleDC(screen)
        bitmap = self.gdi.CreateCompatibleBitmap(screen, w, h)
        old = self.gdi.SelectObject(memory, bitmap)
        self.user.PrintWindow(self.hwnd, memory, 2)  # PW_RENDERFULLCONTENT
        header = (ctypes.c_uint32 * 10)(40, w, ctypes.c_uint32(-h).value, 1 | (32 << 16), 0, 0, 0, 0, 0, 0)
        pixels = ctypes.create_string_buffer(w * h * 4)
        self.gdi.SelectObject(memory, old)
        self.gdi.GetDIBits(memory, bitmap, 0, h, pixels, header, 0)
        self.gdi.DeleteObject(bitmap)
        self.gdi.DeleteDC(memory)
        self.user.ReleaseDC(None, screen)
        return w, h, pixels.raw

    def picture(self):
        if not self.hwnd or not self.user.IsWindow(self.hwnd):
            self.hwnd, self.origin = self.window(), None
        w, h, whole = self.grab()
        if not self.origin:
            for row in re.finditer(rb"(?:\xfe\x00\xff.){8}", whole, re.S):
                if row.start() % 4 == 0:
                    index = row.start() // 4
                    self.origin = (index % w + 8, index // w + 8)
                    break
            else:
                raise RuntimeError("the controller page is not in its window at 100 % zoom")
        x, y = self.origin
        return b"".join(whole[(line * w + x) * 4:(line * w + x + 800) * 4] for line in range(y, y + 600))


def differs(a, b):
    """(largest channel difference, differing pixels)"""
    if a == b:
        return 0, 0
    worst = pixels = 0
    for y in range(600):
        p, q = a[y * 3200:y * 3200 + 3200], b[y * 3200:y * 3200 + 3200]
        if p == q:
            continue
        for x in range(0, 3200, 4):
            if p[x:x + 3] != q[x:x + 3]:
                pixels += 1
                worst = max(worst, *(abs(p[x + c] - q[x + c]) for c in range(3)))
    return worst, pixels


def allowed(fuzzy):
    """WPT's fuzzy annotation as (channel difference, pixels), both upper bounds."""
    if not fuzzy:
        return 0, 0
    numbers = [max(map(int, re.findall(r"\d+", part))) for part in fuzzy.split(":")[-1].split(";") if re.search(r"\d", part)]
    return tuple(numbers[:2]) if len(numbers) >= 2 else (0, 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=["harness", "ref"])
    parser.add_argument("list")
    parser.add_argument("out")
    parser.add_argument("--frames", type=int, default=4)
    parser.add_argument("--windows", action="store_true", help="harness: a window for each test instead of a frame")
    parser.add_argument("--port", type=int, default=18997)
    args = parser.parse_args()
    tests = json.load(open(args.list, encoding="utf8"))
    results = json.load(open(args.out, encoding="utf8")) if os.path.exists(args.out) else {}
    pending = [t for t in tests if t["test"] not in results]
    by_name = {t["test"]: t for t in tests}
    lock, shots, finished = threading.Lock(), {}, threading.Event()
    screen = Screen() if os.name == "nt" and (args.mode == "ref" or args.windows) else None
    names = {0: "PASS", 1: "FAIL", 2: "TIMEOUT", 3: "NOTRUN", 4: "PRECONDITION_FAILED"}
    page = PAGE.replace("MODE", json.dumps(args.mode)).replace("FRAMES", str(args.frames)).replace("WINDOWS", json.dumps(args.windows)).encode()

    def record(name, value):
        results[name] = value
        if len(results) % 20 == 0 or not pending:
            with open(args.out + ".new", "w", encoding="utf8") as target:
                json.dump(results, target)
            os.replace(args.out + ".new", args.out)

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def answer(self, body, kind="application/json"):
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            self.answer(page if self.path == "/" else b"", "text/html; charset=utf-8")

        def do_POST(self):
            body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
            reply = {}
            with lock:
                if self.path == "/next":
                    if pending:
                        reply = dict(pending.pop(0), left=len(pending))
                elif self.path == "/result":
                    status = body.get("status")
                    record(body["test"], {"status": {0: "OK", 1: "ERROR", 2: "TIMEOUT", 3: "PRECONDITION_FAILED"}.get(status, status),
                        "message": body.get("message"), "subtests": [dict(s, status=names.get(s["status"], s["status"])) for s in body.get("subtests", [])]})
                elif self.path == "/click":
                    try:
                        screen and screen.click()
                    except RuntimeError as error:  # a tab a test left open is in front of the page
                        print(error, flush=True)
                elif self.path == "/shot":
                    reply["id"] = str(time.perf_counter_ns())
                    shots[reply["id"]] = screen.picture()
                elif self.path == "/compare":
                    test = shots[body["shot"]]
                    limit = allowed(by_name[body["test"]].get("fuzzy"))
                    details, ok = [], {"match": [], "mismatch": []}
                    for kind, shot in body["refs"]:
                        worst, pixels = differs(test, shots[shot])
                        same = worst <= limit[0] and pixels <= limit[1]
                        ok[kind].append(same if kind == "match" else not same)
                        details.append([kind, worst, pixels])
                    passed = (not ok["match"] or any(ok["match"])) and all(ok["mismatch"])
                    record(body["test"], {"status": "PASS" if passed else "FAIL", "refs": details, "subtests": []})
                    shots.clear()
                elif self.path == "/done":
                    finished.set()
            self.answer(json.dumps(reply).encode())

    # Windows would let two runs share the port.
    http.server.ThreadingHTTPServer.allow_reuse_address = False
    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print(f"open http://127.0.0.1:{args.port}/ ({len(pending)} of {len(tests)} tests)", flush=True)
    while not finished.wait(1):
        pass
    with open(args.out, "w", encoding="utf8") as target:
        json.dump(results, target)
    print("done", flush=True)


if __name__ == "__main__":
    main()
