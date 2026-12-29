"""Loopback fixture for HTTPS-First (#1170), including the redirect cases.

In a test environment resolve silent.test to 127.0.0.1 and slow.test to
127.0.0.2. Supply a certificate and key for slow.test trusted by the test
profile. Run with ports 80 and 443 free. Leave HTTPS-Only off.

For #971, start with a fresh profile and open https://slow.test/reuse/1.
Three secure pages load in order. The third automatically opens
http://silent.test/after-reuse.
Check that the /reuse/ requests share a client port (one TLS connection),
then expect Plain /after-reuse about three seconds after "Silent TLS".
Without reuse or a TLS attempt the run is inconclusive.

Open http://silent.test/ twice. Expect Plain after about three seconds
both times. Open http://slow.test/slow. Expect Secure after ten seconds.
Repeat via https://slow.test/to-silent and https://slow.test/to-slow.
Finally open https://silent.test/explicit and check for a timeout error
with no Plain request for /explicit in the log.

For #1018 also point closed.test to 127.0.0.3 (nothing on its port 443).
Open https://slow.test/forms and submit each form, going back in between.
Expect exactly one POST with user=me and its URL-encoded content type per
click. Closed and Silent arrive by HTTP, Slow by HTTPS even though it takes
six seconds. Drop reads the HTTPS body and disconnects. Expect an error
page, with no second POST. Repeat Closed and Silent after a few visits to
the secure page to exercise the learned timeout.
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
        # A speculative TCP connection alone does not count as a TLS attempt.
        if self.request.recv(1) == b"\x16":
            print(time.monotonic(), "Silent TLS", self.client_address, flush=True)
        while self.request.recv(4096):
            pass


class Page(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def send_page(self, body, status=200):
        self.send_response(status)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        secure = isinstance(self.connection, ssl.SSLSocket)
        body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        mime = self.headers.get_content_type()
        print(time.monotonic(), "HTTPS" if secure else "HTTP", "POST",
              self.headers.get("Host"), self.path, mime, body, flush=True)
        if self.path == "/drop" and secure:
            self.close_connection = True
            return
        if self.path == "/wait" and secure:
            time.sleep(6)
        valid = body == b"user=me" and mime == "application/x-www-form-urlencoded"
        self.send_page(b"Delivered" if valid else b"Incorrect form data", 200 if valid else 400)

    def do_GET(self):
        scheme = "Secure" if isinstance(self.connection, ssl.SSLSocket) else "Plain"
        print(time.monotonic(), scheme, self.headers.get("Host"), self.path, self.client_address, flush=True)
        # Separate navigations over one connection exercise the learned handshake
        # timeout. With HTTP/1.0 every load would get a fresh TLS handshake.
        if scheme == "Secure" and self.path in ("/reuse/1", "/reuse/2", "/reuse/3"):
            step = int(self.path[-1])
            target = f"/reuse/{step + 1}" if step < 3 else f"http://{args.silent}/after-reuse"
            self.send_page(f'<meta http-equiv="refresh" content="0; url={target}">'.encode())
            return
        if self.path in ("/to-silent", "/to-slow"):
            host = args.silent if self.path == "/to-silent" else args.slow
            self.send_response(302)
            self.send_header("Location", f"http://{host}/slow")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if scheme == "Secure" and self.path == "/slow":
            time.sleep(10)
        if self.path == "/forms":
            forms = []
            for label, host, path in (("Closed", args.closed, "closed"), ("Silent", args.silent, "silent"),
                                      ("Slow", args.slow, "wait"), ("Drop", args.slow, "drop")):
                forms.append(f'<form method="post" action="http://{host}/{path}">'
                             f'<input type="hidden" name="user" value="me"><button>{label}</button></form>')
            self.send_page("".join(forms).encode())
            return
        self.send_page(f"<title>{scheme}</title>{scheme}".encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cert")
    parser.add_argument("key")
    parser.add_argument("--slow", default="slow.test")
    parser.add_argument("--silent", default="silent.test")
    parser.add_argument("--closed", default="closed.test")
    args = parser.parse_args()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.cert, args.key)
    tls = ThreadingHTTPServer(("127.0.0.2", 443), Page)
    tls.socket = context.wrap_socket(tls.socket, server_side=True)
    silent = ThreadingTCPServer(("127.0.0.1", 443), Silent)
    silent.daemon_threads = True
    for server in (tls, silent, ThreadingHTTPServer(("127.0.0.1", 80), Page), ThreadingHTTPServer(("127.0.0.3", 80), Page)):
        Thread(target=server.serve_forever, daemon=True).start()
    ThreadingHTTPServer(("127.0.0.2", 80), Page).serve_forever()
