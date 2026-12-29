#!/usr/bin/env python3
"""Serve a late MP4 to exercise offscreen player suspension on Android (#1251)."""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import time


PAGE = b"""<!doctype html>
<meta name="viewport" content="width=device-width">
<title>Decoder startup during offscreen suspension</title>
<style>video {display:block; margin-top:250vh; width:300px}</style>
<output></output><video muted playsinline preload="auto" autoplay></video>
<script>
const player = document.querySelector('video')
const start = performance.now()
let previous = start, longest = 0
const timer = setInterval(() => {
    const now = performance.now()
    longest = Math.max(longest, now - previous)
    previous = now
    let status = Math.round(now - start) + ' ms elapsed'
    if (now - start > 20000) {
        clearInterval(timer)
        status = longest >= 1000 ? 'FAIL' : 'PASS'
    }
    document.querySelector('output').textContent =
        status + ', longest heartbeat interval ' + Math.round(longest) + ' ms'
}, 250)
player.src = '/seek.mp4'
</script>
"""


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/":
            data, mime = PAGE, "text/html"
        elif self.path == "/seek.mp4":
            # Let the ten-second suspend timer expire during decoder setup.
            time.sleep(8.9)
            data, mime = self.server.clip, "video/mp4"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clip", type=Path, help="seek.mp4 from the Android video seek test")
    parser.add_argument("--port", type=int, default=18415)
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", args.port), Handler) as server:
        server.clip = args.clip.read_bytes()
        server.serve_forever()
