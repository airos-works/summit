"""Loopback WebSocket and proxy fixture for #1001. Never forwards traffic.

Visit http://127.0.0.1:18971/ in each case. First with no proxy, then
with 127.0.0.1:18972 as the HTTP proxy, :18973 (Basic, test/test),
:18975 (Basic only on CONNECT), :18974 as SOCKS5, and finally :18972
with 127.0.0.1 in the bypass list. Clear the bypass list for the four
proxied runs. Expect PASS and the corresponding direct, CONNECT or
SOCKS line. A bare GET /ws at any HTTP proxy fails. Cancelling sign-in
on :18975 should fail without retrying. Use a disposable profile.
"""
import base64
import hashlib
import socketserver
import threading

PAGE = b"""<!doctype html><title>Waiting for WebSocket</title>
<body style="font: 28px Segoe UI">Waiting for WebSocket
<script>
const socket = new WebSocket("ws://127.0.0.1:18971/ws");
function result(text) {document.title = document.body.textContent = text;}
socket.onmessage = e => result(e.data);
socket.onerror = () => result("FAIL");
</script>"""


class Fixture(socketserver.StreamRequestHandler):
    def handle(self):
        self.request.settimeout(10)
        port = self.server.server_address[1]
        route = 'direct'
        if port == 18974:
            if self.rfile.read(1) != b'\x05':
                return
            self.rfile.read(self.rfile.read(1)[0])
            self.wfile.write(b'\x05\x00')
            if self.rfile.read(4) != b'\x05\x01\x00\x01':
                return
            destination = self.rfile.read(6)
            if destination != b'\x7f\0\0\1' + (18971).to_bytes(2, 'big'):
                return
            route = 'SOCKS'
            self.wfile.write(b'\x05\x00\x00\x01' + destination)
        while True:
            parts = self.rfile.readline(4096).split()
            if len(parts) != 3:
                return
            method, path, _ = parts
            headers = {}
            while (line := self.rfile.readline(8192).strip()):
                key, _, value = line.partition(b':')
                headers[key.lower()] = value.strip()
            if path.startswith(b'http://127.0.0.1:18971/'):
                path = path.removeprefix(b'http://127.0.0.1:18971')
            if path not in (b'/', b'/ws', b'127.0.0.1:18971'):
                self.wfile.write(b'HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n')
                return
            protected = port == 18973 or (port == 18975 and method == b'CONNECT')
            if protected and route == 'direct' and headers.get(b'proxy-authorization') != b'Basic dGVzdDp0ZXN0':
                print('407', method, flush=True)
                self.wfile.write(b'HTTP/1.1 407 Proxy Authentication Required\r\nProxy-Authenticate: Basic realm="Socket test"\r\nContent-Length: 0\r\nConnection: close\r\n\r\n')
                return
            if method == b'CONNECT' and path == b'127.0.0.1:18971':
                route = 'CONNECT' if port == 18972 else 'authenticated CONNECT'
                self.wfile.write(b'HTTP/1.1 200 Connection established\r\n\r\n')
                continue
            if path == b'/':
                self.wfile.write(b'HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n' + PAGE)
                return
            if path != b'/ws' or b'sec-websocket-key' not in headers:
                return
            if port in (18972, 18973, 18975) and (route == 'direct' or b'proxy-authorization' in headers):
                print('FAIL: untunnelled GET or leaked proxy authorization', flush=True)
                return
            print(route, 'GET /ws', flush=True)
            key = headers[b'sec-websocket-key'] + b'258EAFA5-E914-47DA-95CA-C5AB0DC85B11'
            accept = base64.b64encode(hashlib.sha1(key).digest())
            self.wfile.write(b'HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: ' + accept + b'\r\n\r\n')
            data = ('PASS ' + route).encode()
            self.wfile.write(bytes([0x81, len(data)]) + data + b'\x88\x00')
            return


if __name__ == '__main__':
    servers = [socketserver.ThreadingTCPServer(('127.0.0.1', port), Fixture) for port in range(18971, 18976)]
    for server in servers:
        threading.Thread(target=server.serve_forever, daemon=True).start()
    print('http://127.0.0.1:18971/', flush=True)
    threading.Event().wait()
