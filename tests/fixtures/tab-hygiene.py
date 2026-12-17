#!/usr/bin/env python3
"""Pages for checking pinned tabs, unread badges, duplicates and Shift+click previews (#632, #633, #645).

Every request is printed, so a preview kept as a tab or split can be checked
for a second request. Usage: tab-hygiene.py [PORT] (default 18590).
"""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse
import sys
import time

PAGE = """<!doctype html>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{title}</title>
<style>body {{font:18px sans-serif; margin:16px}} a {{display:block; margin:10px 0}}</style>
<h1>{heading}</h1>
<p>Loaded at <span id=stamp></span></p>
<a id=same href="/article?from={path}">Same site article</a>
<a id=blank href="/article?blank=1" target="_blank">Same site article in a new page (target=_blank)</a>
<a id=other href="{other}">Another site</a>
<a id=inbox href="/inbox?n=3">Inbox with 3 unread</a>
<a id=dated href="/title?t=2026%20Report%20(2025)">A dated title</a>
<p><button onclick="document.title = '(' + (++count) + ') Inbox'">One more unread</button>
<button onclick="document.title = 'Inbox'">All read</button></p>
<script>
let count = {count}
document.getElementById('stamp').textContent = new Date().toISOString()
</script>"""


class Handler(BaseHTTPRequestHandler):
    other = "http://example.com/"

    def log_message(self, format, *args):
        sys.stdout.write("%s %s\n" % (time.strftime("%H:%M:%S"), format % args))
        sys.stdout.flush()

    def do_GET(self):
        url = urlparse(self.path)
        query = parse_qs(url.query)
        if url.path == "/favicon.ico":
            self.send_error(404)
            return
        count = int(query.get("n", ["0"])[0] or 0)
        if url.path == "/inbox":
            title = "(%d) Inbox" % count
        elif url.path == "/title":
            title = query.get("t", ["Title"])[0]
        elif url.path == "/article":
            title = "Article"
        else:
            title = "Tab hygiene"
        body = PAGE.format(title=title, heading=title, path=url.path, other=self.other, count=count).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except ConnectionError:
            pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18590
    if len(sys.argv) > 2:
        Handler.other = sys.argv[2]
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
