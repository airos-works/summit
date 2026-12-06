# A pretend captive portal for #343. Map captive.apple.com and
# wifi-login.example to 127.0.0.1 in the hosts file, run this on port 80, and
# load an https page that fails (or any page while signed out): Summit's probe
# (http://captive.apple.com/hotspot-detect.html) is redirected to the sign-in
# page, which Summit opens in a tab of its own. "Sign in" lets the probe pass.
import http.server, sys, time
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 80
signed_in = False
SUCCESS = b"<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>"
class Handler(http.server.BaseHTTPRequestHandler):
    def send(self, status, body=b"", headers=()):
        self.send_response(status)
        for k, v in headers: self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def do_GET(self):
        host = (self.headers.get("Host") or "").split(":")[0]
        print(time.strftime("%H:%M:%S"), "GET", host, self.path, flush=True)
        if host == "wifi-login.example" and self.path.startswith("/login"):
            return self.send(200, b"<!DOCTYPE html><title>Hotel Wi-Fi</title><h1>Hotel Wi-Fi sign-in</h1>"
                b"<form method=post action=/accept><button id=accept>Sign in</button></form>", [("Content-Type", "text/html")])
        if signed_in and self.path == "/hotspot-detect.html":
            return self.send(200, SUCCESS, [("Content-Type", "text/html")])
        if signed_in:
            return self.send(200, b"<!DOCTYPE html><title>Online</title>You are online.", [("Content-Type", "text/html")])
        self.send(302, b"", [("Location", "http://wifi-login.example/login?from=" + host)])
    def do_POST(self):
        global signed_in
        print(time.strftime("%H:%M:%S"), "POST", self.path, flush=True)
        signed_in = True
        self.send(200, b"<!DOCTYPE html><title>Signed in</title><h1>Signed in</h1>", [("Content-Type", "text/html")])
    def log_message(self, *a): pass
http.server.ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
