#!/usr/bin/env python3
# Answers for the extension in this folder on every loopback address, port 8095. Install the folder with developer mode
# on: its page opens and its title says RIGHT, or what is wrong. Open http://127.0.0.5:8095/page for the content script,
# press "Grant", then "Take it back": each press checks again.
import http.server


class Handler(http.server.BaseHTTPRequestHandler):
    def answer(self):
        self.rfile.read(int(self.headers.get('Content-Length', 0)))
        page = self.path == '/page'
        body = b'<!DOCTYPE html><title>page</title>' if page else b'ok'
        self.send_response(200)
        self.send_header('Content-Type', 'text/html' if page else 'text/plain')
        self.send_header('Content-Length', str(len(body)))
        if self.path == '/cors':
            self.send_header('Access-Control-Allow-Origin', '*')
        self.end_headers()
        self.wfile.write(body)

    do_GET = do_POST = answer


http.server.ThreadingHTTPServer(('0.0.0.0', 8095), Handler).serve_forever()
