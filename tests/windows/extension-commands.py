#!/usr/bin/env python3
"""Local Windows extension test server. Use a disposable profile with commands.zip.

Open /private in a private window and /commands in an ordinary one.
Click the extension in the ordinary window. The report must show all
checks passing, with no cookie or previous local storage value.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from time import sleep
from urllib.parse import unquote, urlsplit
from html import escape


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        url = urlsplit(self.path)
        if url.path == '/slow':
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Length', str(1024 * 300))
            self.end_headers()
            try:
                for _ in range(300):
                    self.wfile.write(b'x' * 1024)
                    sleep(.1)
            except ConnectionError:
                pass
            return
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.end_headers()
        if url.path == '/commands':
            self.wfile.write(b'<title>Run checks</title><script>document.cookie="test=set";localStorage.test="set"</script>Ready')
        elif url.path == '/report':
            self.wfile.write(('<title>Report</title>' + escape(unquote(url.query))).encode())
            self.wfile.write(b'<script>document.body.append(" storage="+localStorage.test+" cookie="+document.cookie)</script>')
        else:
            self.wfile.write(b'<title>Fixture</title>Fixture')


if __name__ == '__main__':
    ThreadingHTTPServer(('127.0.0.1', 18989), Handler).serve_forever()
