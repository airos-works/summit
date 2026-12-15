#!/usr/bin/env python3
"""Loopback WebAuthn fixture for the two-device Summit Sync smoke test.

Use only synthetic profiles. Run on localhost on both devices (forward
the same server). Create, sync both devices, then sign on the second.
The only stored registration is an ephemeral public key and its ID.
"""
import base64
import hashlib
import json
import os
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

PAGE = Path(__file__).with_name("passkey.html").read_bytes()


def decode(data):
    return base64.b64decode(data, validate=True)


class TestServer(ThreadingHTTPServer):
    # An idle browser preconnection must not block another device.
    def __init__(self, port):
        super().__init__(("127.0.0.1", port), Fixture)
        self.lock = threading.Lock()
        self.pending = {}
        self.id = self.key = None


class Fixture(BaseHTTPRequestHandler):
    timeout = 10

    def reply(self, data, status=200, mime="application/json"):
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/":
            self.reply(PAGE, mime="text/html; charset=utf-8")
        elif self.path == "/challenge":
            # Another device can request a challenge while the first is
            # waiting for its OS keyring. Keep a bounded set of single-use
            # challenges so either prompt can be approved first.
            challenge = base64.urlsafe_b64encode(os.urandom(32)).decode().rstrip("=")
            with self.server.lock:
                pending = self.server.pending
                if len(pending) >= 32:
                    del pending[next(iter(pending))]
                pending[challenge] = time.monotonic() + 180
                credential = self.server.id
            self.reply(json.dumps({"challenge": challenge, "id": credential}).encode())
        else:
            self.reply(b"{}", 404)

    def do_POST(self):
        try:
            origin = f"http://localhost:{self.server.server_port}"
            if self.headers.get("Origin") != origin or self.path not in ("/create", "/sign"):
                raise ValueError()
            length = int(self.headers["Content-Length"])
            if not 0 < length < 32768:
                raise ValueError()
            body = json.loads(self.rfile.read(length))
            client = decode(body["client"])
            fields = json.loads(client)
            auth = decode(body["auth"])
            with self.server.lock:
                if fields["origin"] != origin or self.server.pending.pop(fields["challenge"], 0) <= time.monotonic():
                    raise ValueError()
                public_key, credential = self.server.key, self.server.id
            if auth[:32] != hashlib.sha256(b"localhost").digest() or not auth[32] & 1:
                raise ValueError()
            if self.path == "/create":
                if fields["type"] != "webauthn.create" or not auth[32] & 64 or len(auth) < 71:
                    raise ValueError()
                if decode(body["id"]) != auth[55:55 + int.from_bytes(auth[53:55], "big")]:
                    raise ValueError()
                key = serialization.load_der_public_key(decode(body["key"]))
                if not isinstance(key, ec.EllipticCurvePublicKey) or not isinstance(key.curve, ec.SECP256R1):
                    raise ValueError()
                with self.server.lock:
                    self.server.key, self.server.id = key, body["id"]
                result = "Registered"
            else:
                if fields["type"] != "webauthn.get" or body["id"] != credential:
                    raise ValueError()
                public_key.verify(decode(body["signature"]), auth + hashlib.sha256(client).digest(),
                                  ec.ECDSA(hashes.SHA256()))
                result = "Verified"
            self.reply(json.dumps({"result": f"{result} BE={int(bool(auth[32] & 8))} BS={int(bool(auth[32] & 16))}"}).encode())
        except Exception:
            self.reply(b'{"result": "Invalid registration or signature"}', 400)


if __name__ == "__main__":
    with TestServer(8809) as server:
        server.serve_forever()
