#!/usr/bin/env python3
"""Loopback TLS fixture for Summit on Linux (#486). Requires cryptography.

Use a disposable profile with bubblewrap on. Visit https://localhost:18445
first and accept only the temporary localhost server in this profile. The
cross-port frame must load anonymously without a prompt. On port 18443
cancel the certificate request and check for "No certificate". On 18444
choose the printed client.pem and check for "Client authenticated". The
server disables session tickets so each new handshake tests the chooser.
No system trust changes.
"""
import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import ssl
import tempfile
import threading

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID


def identity(directory, role, purpose):
    key = ec.generate_private_key(ec.SECP256R1())
    now = datetime.datetime.now(datetime.timezone.utc)
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Summit fixture " + role)])
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name)
            .serial_number(x509.random_serial_number()).public_key(key.public_key())
            .not_valid_before(now - datetime.timedelta(minutes=1))
            .not_valid_after(now + datetime.timedelta(hours=1))
            .add_extension(x509.SubjectAlternativeName([x509.DNSName("localhost")]), critical=False)
            .add_extension(x509.ExtendedKeyUsage([purpose]), critical=False)
            .sign(key, hashes.SHA256()))
    pem = serialization.Encoding.PEM
    path = directory / (role + ".pem")
    path.write_bytes(cert.public_bytes(pem) + key.private_bytes(
        pem, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    path.chmod(0o600)
    return path, cert.public_bytes(pem).decode()


class Handler(BaseHTTPRequestHandler):
    def setup(self):
        self.request.settimeout(120)
        self.request = self.server.context.wrap_socket(self.request, server_side=True)
        super().setup()

    def do_GET(self):
        result = "Client authenticated" if self.connection.getpeercert() else "No certificate"
        print(self.server.server_port, self.path, result, flush=True)
        page = f'<title>{result}</title><link rel="icon" href="data:,"><h1>{result}</h1>'
        if self.server.server_port == 18445:
            page += '<iframe src="https://localhost:18443/embedded"></iframe>'
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(page.encode())))
        self.end_headers()
        self.wfile.write(page.encode())


def main():
    with tempfile.TemporaryDirectory() as scratch:
        directory = Path(scratch)
        server, _ = identity(directory, "server", ExtendedKeyUsageOID.SERVER_AUTH)
        client, cert = identity(directory, "client", ExtendedKeyUsageOID.CLIENT_AUTH)
        for port, mode in [(18443, ssl.CERT_OPTIONAL), (18444, ssl.CERT_REQUIRED), (18445, ssl.CERT_NONE)]:
            http = ThreadingHTTPServer(("127.0.0.1", port), Handler)
            http.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            http.context.minimum_version = ssl.TLSVersion.TLSv1_3
            http.context.num_tickets = 0
            http.context.load_cert_chain(server)
            http.context.load_verify_locations(cadata=cert)
            http.context.verify_mode = mode
            threading.Thread(target=http.serve_forever, daemon=True).start()
        print("Temporary client certificate", client, flush=True)
        threading.Event().wait()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
