"""Loopback download tests for #1220.

In a disposable test environment, map summit.test and other.test to the
server in the hosts file and trust a test certificate for those names.
HTTPS-only exempts localhost and numeric addresses. Visit
https://other.test:43429/ and https://summit.test:43429/ to seed both sites.
With Always use HTTPS on, exercise the links in normal and private
windows. Use Download Linked File for the upgrade, cross-site and HTTP
fallback checks and Ctrl+S for the text document. Allow multiple files
when prompted and check the requests that resume after the decision.
Look for plain and lax in the log, plus strict only on same-site requests.
Use Try Again on the interrupted download. Check that its Range header
survives, and that private and ordinary cookie values stay separate.
"""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import ssl
from threading import Thread
from urllib.parse import urlsplit
from uuid import uuid4


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        path = urlsplit(self.path).path
        secure = isinstance(self.connection, ssl.SSLSocket)
        print("https" if secure else "http", self.headers["Host"], self.path,
              self.headers.get("Cookie", "-"), self.headers.get("Referer", "-"),
              self.headers.get("Range", "-"), flush=True)
        mime = "text/html"
        headers = []
        code = 200
        if path == "/":
            value = uuid4().hex[:8]
            for name, policy in (("plain", ""), ("lax", "; SameSite=Lax"), ("strict", "; SameSite=Strict")):
                headers.append(("Set-Cookie", f"{name}={value}; Path=/; Max-Age=3600{policy}"))
            body = f"""<!doctype html><title>Cookies {value}</title>
<style>body {{margin:0}} a, button {{display:block; padding:20px; font:22px system-ui}}</style>
<a href="/file-menu">Menu</a>
<a href="http://summit.test:43429/file-click" download>Upgrade</a>
<a href="https://other.test:43429/file-cross">Cross-site from summit.test</a>
<a href="/document.txt">Save Page</a>
<a href="http://summit.test:43430/file-http" download>Fall back to HTTP</a>
<a href="/file-broken" download>Interrupt</a>
<button onclick="many()">Multiple files</button>
<script>
function many() {{
    for (let i = 0; i < 4; i++) setTimeout(() => {{
        const a = document.createElement('a');
        a.href = '/file-many-' + i;
        a.download = '';
        document.body.append(a);
        a.click();
    }}, 400 * i);
}}
</script>""".encode()
        elif path in ("/page-keys.html", "/ime.html"):
            body = Path(__file__).with_name(path[1:]).read_bytes()
        elif path == "/document.txt":
            mime, body = "text/plain", b"Save this signed-in document"
        elif path.startswith("/file-"):
            mime, body = "application/octet-stream", b"download"
            headers.append(("Content-Disposition", "attachment"))
            if path == "/file-broken":
                headers.extend([("Accept-Ranges", "bytes"), ("ETag", '"v1"')])
                requested = self.headers.get("Range")
                if requested:
                    offset = int(requested.removeprefix("bytes=").rstrip("-"))
                    code = 206
                    headers.append(("Content-Range", f"bytes {offset}-3999999/4000000"))
                    body = b"x" * (4000000 - offset)
                else:
                    body = b"x" * 1500000
        else:
            self.send_error(404)
            return
        self.send_response(code)
        for key, value in headers:
            self.send_header(key, value)
        self.send_header("Content-Type", mime)
        self.send_header("Cache-Control", "no-store")
        length = 4000000 if path == "/file-broken" and code == 200 else len(body)
        self.send_header("Content-Length", str(length))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("certificate")
    parser.add_argument("key")
    args = parser.parse_args()
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(args.certificate, args.key)
    plain = ThreadingHTTPServer(("127.0.0.1", 43430), Handler)
    Thread(target=plain.serve_forever, daemon=True).start()
    with ThreadingHTTPServer(("127.0.0.1", 43429), Handler) as server:
        server.socket = tls.wrap_socket(server.socket, server_side=True)
        server.serve_forever()
