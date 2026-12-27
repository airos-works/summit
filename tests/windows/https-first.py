"""Loopback fixture for HTTPS-First (#1170), including the redirect cases.

In a test environment resolve silent.test to 127.0.0.1 and slow.test to
127.0.0.2. Supply a certificate and key for slow.test trusted by the test
profile. Run with ports 80 and 443 free. Leave HTTPS-Only off.

Open http://silent.test/ twice. Expect Plain after about three seconds
both times. Open http://slow.test/slow. Expect Secure after ten seconds.
Repeat via https://slow.test/to-silent and https://slow.test/to-slow.
Finally open https://silent.test/explicit and check for a timeout error
with no Plain request for /explicit in the log.
"""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from socketserver import BaseRequestHandler, ThreadingTCPServer
import ssl
from threading import Thread
import time


class Silent(BaseRequestHandler):
    def handle(self):
        self.request.settimeout(60)
        while self.request.recv(4096):
            pass


class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        scheme = "Secure" if isinstance(self.connection, ssl.SSLSocket) else "Plain"
        print(time.monotonic(), scheme, self.headers.get("Host"), self.path, flush=True)
        if self.path in ("/to-silent", "/to-slow"):
            host = args.silent if self.path == "/to-silent" else args.slow
            self.send_response(302)
            self.send_header("Location", f"http://{host}/slow")
            self.end_headers()
            return
        if scheme == "Secure" and self.path == "/slow":
            time.sleep(10)
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        self.wfile.write(f"<title>{scheme}</title>{scheme}".encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cert")
    parser.add_argument("key")
    parser.add_argument("--slow", default="slow.test")
    parser.add_argument("--silent", default="silent.test")
    args = parser.parse_args()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.cert, args.key)
    tls = ThreadingHTTPServer(("127.0.0.2", 443), Page)
    tls.socket = context.wrap_socket(tls.socket, server_side=True)
    silent = ThreadingTCPServer(("127.0.0.1", 443), Silent)
    silent.daemon_threads = True
    for server in (tls, silent, ThreadingHTTPServer(("127.0.0.1", 80), Page)):
        Thread(target=server.serve_forever, daemon=True).start()
    ThreadingHTTPServer(("127.0.0.2", 80), Page).serve_forever()
