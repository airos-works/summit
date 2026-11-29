#!/usr/bin/env python3
"""receive.py PORT OUT.json: keeps the probe's POSTed surface (one request) in OUT.json."""
import http.server, sys

class Handler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        body = self.rfile.read(int(self.headers['Content-Length']))
        open(sys.argv[2], 'wb').write(body)
        self.send_response(200)
        self.send_header('Access-Control-Allow-Origin', '*')
        self.end_headers()

    def do_OPTIONS(self):
        self.send_response(200)
        self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('Access-Control-Allow-Headers', '*')
        self.end_headers()

http.server.HTTPServer(('127.0.0.1', int(sys.argv[1])), Handler).serve_forever()
