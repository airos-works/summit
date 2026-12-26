#!/usr/bin/env python3
"""Check a cross-site form submitted to an HSTS host (#1333).

Run with a certificate trusted by a disposable Summit profile for localhost
and its key. Disable Secure connections first (HTTPS) in that profile. Open
https://localhost:18874/seed and expect PASS. For an Android emulator run
adb reverse tcp:18873 tcp:18873 and adb reverse tcp:18874 tcp:18874 first.
"""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import ssl
import threading


class Handler(BaseHTTPRequestHandler):
    def page(self, content, hsts=None):
        self.send_response(200)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Type", "text/html; charset=utf-8")
        if hsts is not None:
            self.send_header("Strict-Transport-Security", f"max-age={hsts}")
        self.end_headers()
        self.wfile.write(("<!doctype html>" + content).encode())

    def do_GET(self):
        if self.path == "/seed" and self.server.server_port == 18874:
            self.page('''<title>Setting HSTS</title>
                <script>onload = () => location.href = "http://127.0.0.1:18873/start"</script>''', 120)
        elif self.path == "/start" and self.server.server_port == 18873:
            self.page('''<title>Sending the form</title>
                <form action="http://localhost:18874/posted" method="post">
                  <input name="field" value="one two">
                </form>
                <script>onload = () => document.forms[0].submit()</script>''')
        elif self.path == "/posted":
            self.page("<title>FAIL GET</title>FAIL — received GET instead of POST", 0)
        else:
            self.send_error(404)

    def do_POST(self):
        if self.path != "/posted" or self.server.server_port != 18874:
            self.send_error(404)
            return
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if body == b"field=one+two" and self.headers.get_content_type() == "application/x-www-form-urlencoded":
            self.page("<title>PASS</title>PASS — POST with form body and content type", 0)
        else:
            self.page("<title>FAIL body</title>FAIL — missing or incorrect form data", 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("certificate")
    parser.add_argument("key")
    args = parser.parse_args()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.certificate, args.key)
    with ThreadingHTTPServer(("127.0.0.1", 18873), Handler) as plain, \
            ThreadingHTTPServer(("127.0.0.1", 18874), Handler) as secure:
        secure.socket = context.wrap_socket(secure.socket, server_side=True)
        threading.Thread(target=plain.serve_forever, daemon=True).start()
        try:
            secure.serve_forever()
        finally:
            plain.shutdown()
