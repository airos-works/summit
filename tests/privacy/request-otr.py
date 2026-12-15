#!/usr/bin/env python3
"""Exercise the Request-OTR response and visit lifetime. See docs/off-the-record.md."""
import argparse
import itertools
import json
import re
import ssl
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


PAGE = """<!doctype html><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>Visit fixture</title>
<p><a href="/ask">Ask for a visit</a></p>
<p><a href="/" target="_blank">Open a sibling tab</a></p>
<p><a href="/">Check this session</a></p>
<pre id=out></pre>
<script>
(async () => {
  const previous = localStorage.getItem('otr-fixture');
  const current = previous || crypto.randomUUID();
  localStorage.setItem('otr-fixture', current);
  const cookies = await (await fetch('/check')).json();
  window.visitResult = {previous, current, cookies};
  document.querySelector('#out').textContent = JSON.stringify(visitResult, null, 2);
})();
</script>"""


class Handler(BaseHTTPRequestHandler):
    ids = itertools.count(1)

    def do_GET(self):
        if self.path not in ('/', '/ask', '/check'):
            return self.send_error(404)
        self.send_response(200)
        self.send_header('Cache-Control', 'no-store')
        if self.path == '/ask':
            # Each response has its own pair. An ignored response must leave neither behind.
            n = next(self.ids)
            self.send_header('Request-OTR', '1')
            self.send_header('Set-Cookie', f'otr_visible{n}=1; Secure; Path=/')
            self.send_header('Set-Cookie', f'otr_http{n}=1; Secure; HttpOnly; Path=/')
        if self.path == '/check':
            self.send_header('Content-Type', 'application/json')
            names = re.findall(r'(?:^|;\s*)(otr_(?:visible|http)\d+)=1\b', self.headers.get('Cookie', ''))
            body = json.dumps(sorted(names)).encode()
        else:
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            body = PAGE.encode()
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cert')
    parser.add_argument('key')
    parser.add_argument('--port', type=int, default=8931)
    args = parser.parse_args()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.cert, args.key)
    with ThreadingHTTPServer(('127.0.0.1', args.port), Handler) as server:
        server.socket = context.wrap_socket(server.socket, server_side=True)
        server.serve_forever()
