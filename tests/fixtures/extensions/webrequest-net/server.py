#!/usr/bin/env python3
# Test server for the webrequest-net fixtures (#366, #371, #372, #383).
# python3 server.py [PORT]; serves site/ and the endpoints below on 127.0.0.1.
import base64, hashlib, http.server, json, os, socketserver, struct, sys, time

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8903
SITE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'site')

class Handler(http.server.SimpleHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=SITE, **kwargs)

    def log_message(self, *args):
        pass

    def send_body(self, body, content_type='text/plain', status=200, headers=()):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        length = int(self.headers.get('Content-Length', 0))
        data = self.rfile.read(length)
        self.send_body(json.dumps({'bytes': len(data)}), 'application/json', headers=[('Cache-Control', 'no-store')])

    def do_GET(self):
        path = self.path.split('?')[0]
        if path == '/echo':
            # The request headers as the server got them.
            self.send_body(json.dumps(dict(self.headers.items())), 'application/json',
                           headers=[('Cache-Control', 'no-store'), ('Access-Control-Allow-Origin', '*')])
        elif path == '/set-cookie':
            self.send_body('ok', headers=[('Set-Cookie', 'jar=fromjar; Path=/'), ('Cache-Control', 'no-store')])
        elif path == '/cached.js':
            self.send_body('window.cachedLoaded = (window.cachedLoaded || 0) + 1;', 'text/javascript',
                           headers=[('Cache-Control', 'max-age=3600')])
        elif path in ('/redirect', '/restricted-port-redirect'):
            self.send_response(302)
            location = 'http://127.0.0.1:1/restricted-port/redirected' if path == '/restricted-port-redirect' else '/page.html?redirected=1'
            self.send_header('Location', location)
            self.send_header('Content-Length', '0')
            self.end_headers()
        elif path == '/resp-headers':
            self.send_body('resp', headers=[('X-Remove-Me', 'yes'), ('X-Keep', 'kept'), ('Cache-Control', 'no-store'),
                                            ('Access-Control-Allow-Origin', '*'),
                                            ('Access-Control-Expose-Headers', 'X-Remove-Me, X-Keep, X-DNR, X-Listener')])
        elif path == '/big.bin':
            size = 5 * 1024 * 1024
            self.send_response(200)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Length', str(size))
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            chunk = b'x' * 65536
            for _ in range(size // len(chunk)):
                self.wfile.write(chunk)
        elif path == '/auth':
            # Basic authentication user:pass (onAuthRequired, #372).
            if self.headers.get('Authorization') == 'Basic dXNlcjpwYXNz':
                self.send_body('authorized', headers=[('Cache-Control', 'no-store')])
            else:
                self.send_response(401)
                self.send_header('WWW-Authenticate', 'Basic realm="net-fixture"')
                self.send_header('X-Challenge-Marker', 'net-fixture')
                self.send_header('Content-Length', '0')
                self.send_header('Cache-Control', 'no-store')
                self.end_headers()
        elif path == '/ws':
            self.websocket()
        else:
            super().do_GET()

    def end_headers(self):
        if self.path.split('?')[0].endswith('.html'):
            self.send_header('Cache-Control', 'no-store')
        super().end_headers()

    def websocket(self):
        key = self.headers.get('Sec-WebSocket-Key', '')
        accept = base64.b64encode(hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
        self.send_response(101)
        self.send_header('Upgrade', 'websocket')
        self.send_header('Connection', 'Upgrade')
        self.send_header('Sec-WebSocket-Accept', accept)
        self.send_header('X-WS-Seen-Header', self.headers.get('X-From-Extension', 'none'))
        self.end_headers()
        self.wfile.flush()
        try:
            while True:
                header = self.rfile.read(2)
                if len(header) < 2:
                    return
                opcode = header[0] & 0x0f
                length = header[1] & 0x7f
                if length == 126:
                    length = struct.unpack('>H', self.rfile.read(2))[0]
                elif length == 127:
                    length = struct.unpack('>Q', self.rfile.read(8))[0]
                mask = self.rfile.read(4)
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(self.rfile.read(length)))
                if opcode == 8:
                    self.wfile.write(b'\x88\x00')
                    return
                reply = b'echo:' + payload
                self.wfile.write(bytes([0x81, len(reply)]) + reply)
                self.wfile.flush()
        except Exception:
            return

class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

Server(('127.0.0.1', PORT), Handler).serve_forever()
