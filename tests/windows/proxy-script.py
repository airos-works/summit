"""Serve a local PAC for AutoProxyTests.exe. No Windows settings are changed."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SCRIPT = b"""function FindProxyForURL(url, host) {
    if (host === 'through.example') return 'PROXY 127.0.0.1:3128';
    if (host === 'second.example') return 'PROXY 127.0.0.1:3129';
    return 'DIRECT';
}"""


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != "/proxy.pac":
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/x-ns-proxy-autoconfig")
        self.send_header("Content-Length", str(len(SCRIPT)))
        self.end_headers()
        self.wfile.write(SCRIPT)


if __name__ == "__main__":
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        print(f"http://127.0.0.1:{server.server_port}/proxy.pac", flush=True)
        server.serve_forever()
