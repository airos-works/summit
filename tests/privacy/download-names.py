#!/usr/bin/env python3
"""Run locally and visit http://127.0.0.1:18875/ in a fresh profile (#1026).

Download each file to an empty folder. Compare the suggested names with
the links, allowing the platform to replace characters illegal in a path.
On a QEMU guest with user networking use 10.0.2.2 instead of 127.0.0.1.
"""
from html import escape
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


CASES = {
    "/first": ("filename*=UTF-8''w954.txt", "w954.txt"),
    "/second": ("filename=fallback.txt; filename*=UTF-8'ja'%E6%97%A5%E6%9C%AC.txt", "日本.txt"),
    "/third": ("filename*=UTF-8''a%20b.txt; filename=fallback.txt", "a b.txt"),
    "/fourth": ('filename="a;b.txt"', "a;b.txt"),
    "/fifth": (r'filename="a\"b.txt"', 'a"b.txt'),
    "/sixth": ("FILENAME=plain.txt; filename*=unknown''other.txt", "plain.txt"),
}


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/":
            links = "".join(f'<li><a href="{url}">{escape(name)}</a></li>'
                            for url, (_, name) in CASES.items())
            content = f"<!doctype html><title>Expected names</title><ol>{links}</ol>".encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
        elif self.path in CASES:
            header, name = CASES[self.path]
            content = (name + "\n").encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Disposition", "attachment; " + header)
        else:
            self.send_error(404)
            return
        self.send_header("Content-Length", str(len(content)))
        self.end_headers()
        self.wfile.write(content)


if __name__ == "__main__":
    ThreadingHTTPServer(("127.0.0.1", 18875), Handler).serve_forever()
