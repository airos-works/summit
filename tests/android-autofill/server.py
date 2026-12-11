#!/usr/bin/env python3
"""Serves the autofill test pages and prints the /log requests they make: server.py PORT"""
import http.server, sys, os, urllib.parse
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pages'))
class Handler(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith('/log?'):
            q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
            print('LOG', self.headers.get('Host'), {k: v[0] for k, v in q.items()}, flush=True)
            self.send_response(204); self.end_headers(); return
        return super().do_GET()
    def log_message(self, *args):
        pass
http.server.ThreadingHTTPServer(('0.0.0.0', int(sys.argv[1])), Handler).serve_forever()
