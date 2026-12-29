#!/usr/bin/env python3
"""Stop during a cross-site redirect (#928).

Open http://127.0.0.1:18884/old in a fresh profile. On an Android emulator,
run adb reverse tcp:18884 tcp:18884 first. Tap the link, then Stop as soon
as it appears. Repeat by entering http://127.0.0.1:18884/go in the same tab.
In both cases the old green page and its address should remain, the progress
bar should go away and Reload should return. Wait at least five seconds to
check that the pink page never appears. Without Stop the pink page should
load and Back and Forward should work. Jump stays in the original document.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import time


OLD = """<title>OLD</title><body bgcolor="#bbffaa">
<a style="padding:25px;display:block;font-size:25px" href="/go">Go to other site</a>
<a style="padding:25px;display:block;font-size:25px" href="#jump">Jump</a>
<p style="height:1600px">OLD</p><h1 id="jump">JUMPED</h1>"""
TARGET = '<title>NEW</title><body bgcolor="#ffaabb"><h1>REDIRECTED</h1>'


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/go":
            self.send_response(302)
            self.send_header("Location", "http://localhost:18884/target")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            return
        if self.path == "/target":
            time.sleep(5)
            page = TARGET
        elif self.path in ("/", "/old"):
            page = OLD
        else:
            self.send_error(404)
            return

        data = ('<!doctype html><meta name="viewport" content="width=device-width">' + page).encode()
        try:
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Content-Type", "text/html")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            pass  # Stop cancels the pending request.


if __name__ == "__main__":
    ThreadingHTTPServer(("127.0.0.1", 18884), Handler).serve_forever()
