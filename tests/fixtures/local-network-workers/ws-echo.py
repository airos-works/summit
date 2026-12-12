#!/usr/bin/env python3
# A WebSocket echo server for the Local Network Access worker tests (#555), standard library only:
#   python3.12 ws-echo.py PORT [BIND]   (BIND defaults to 0.0.0.0)
# It answers the handshake and echoes text and binary messages (unfragmented, up to 64 KB).
import base64, hashlib, socketserver, struct, sys

GUID = b'258EAFA5-E914-47DA-95CA-C5AB0DC85B11'


class Handler(socketserver.BaseRequestHandler):
    def read(self, n):
        data = b''
        while len(data) < n:
            chunk = self.request.recv(n - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    def handle(self):
        request = b''
        while b'\r\n\r\n' not in request:
            chunk = self.request.recv(4096)
            if not chunk:
                return
            request += chunk
        headers = {}
        for line in request.split(b'\r\n')[1:]:
            if b':' in line:
                name, value = line.split(b':', 1)
                headers[name.strip().lower()] = value.strip()
        key = headers.get(b'sec-websocket-key')
        if not key:
            self.request.sendall(b'HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n')
            return
        accept = base64.b64encode(hashlib.sha1(key + GUID).digest())
        self.request.sendall(b'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                             b'Sec-WebSocket-Accept: ' + accept + b'\r\n\r\n')
        print('open', self.client_address[0], headers.get(b'origin', b'-').decode(), flush=True)
        try:
            while True:
                first, second = self.read(2)
                opcode, length = first & 0x0f, second & 0x7f
                if length == 126:
                    length = struct.unpack('>H', self.read(2))[0]
                elif length == 127:
                    length = struct.unpack('>Q', self.read(8))[0]
                mask = self.read(4) if second & 0x80 else b'\0\0\0\0'
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(self.read(length)))
                if opcode == 8:
                    self.request.sendall(b'\x88' + bytes([len(payload)]) + payload)
                    return
                if opcode == 9:
                    opcode = 10
                elif opcode not in (1, 2):
                    continue
                header = bytes([0x80 | opcode])
                header += bytes([len(payload)]) if len(payload) < 126 else b'\x7e' + struct.pack('>H', len(payload))
                self.request.sendall(header + payload)
        except ConnectionError:
            pass


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


if __name__ == '__main__':
    port = int(sys.argv[1])
    bind = sys.argv[2] if len(sys.argv) > 2 else '0.0.0.0'
    print(f'WebSocket echo on {bind}:{port}', flush=True)
    Server((bind, port), Handler).serve_forever()
