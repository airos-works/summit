#!/usr/bin/env python3
"""Local DNS-over-HTTPS, uncloaking and cookie fixture for Linux and Android.

In a disposable test environment run this script with a temporary server
certificate and its key. Trust only the fixture CA in that environment.
The certificate should cover 127.0.0.1 and the names in HOSTS. Set Secure
DNS to https://127.0.0.1:18443/dns-query and use standard blocking. After
the blocker is ready, visit https://alpha.test:18443/start. Use a fresh
profile for each run. With Android, reverse port 18443 to the emulator.

The final page reports HTTP and DNS results. To check persistence too, run
this script with --cookies and the profile's cookies.sqlite. Only the
fixture names resolve. No DNS or HTTP request is forwarded.
"""
import argparse
import json
import socket
import sqlite3
import ssl
import struct
import threading
from collections import Counter
from email.utils import parsedate_to_datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

PORT = 18443
FUTURE = "Wed, 09 Jun 2038 10:18:14 GMT"
ALIASES = {
    "edge.alpha.test": ["first.alpha.test", "edge.delivery.test"],
    "local.alpha.test": ["first.alpha.test"],
    "count.alpha.test": ["first.alpha.test", "example.2o7.net"],
}
HOSTS = ["alpha.test", "bravo.test", "shared.other.test", *ALIASES]
QUERIES = Counter()
REQUESTS = Counter()
HANDSHAKES = Counter()
LOCK = threading.Lock()


def dns_name(name):
    return b"".join(bytes([len(part)]) + part.encode("ascii") for part in name.split(".")) + b"\0"


def observe_handshake(connection, name, context):
    if name in HOSTS:
        with LOCK:
            HANDSHAKES[name] += 1


def answer(query):
    labels = []
    offset = 12
    while query[offset]:
        size = query[offset]
        if size > 63:
            raise ValueError("invalid label")
        offset += 1
        labels.append(query[offset:offset + size].decode("ascii"))
        offset += size
    host = ".".join(labels).lower()
    kind, cls = struct.unpack_from("!HH", query, offset + 1)
    question = query[12:offset + 5]
    records = []
    owner = b"\xc0\x0c"
    known = host in HOSTS and cls == 1
    if known and kind == 1:
        with LOCK:
            QUERIES[host] += 1
        for alias in ALIASES.get(host, []):
            target = dns_name(alias)
            records.append(owner + struct.pack("!HHIH", 5, 1, 1800, len(target)) + target)
            owner = target
        records.append(owner + struct.pack("!HHIH", 1, 1, 1800, 4) + socket.inet_aton("127.0.0.1"))
        print("DNS", host, flush=True)
    flags = 0x8180 if known else 0x8183
    return query[:2] + struct.pack("!HHHHH", flags, 1, len(records), 0, 0) + question + b"".join(records)


PAGE = """<!doctype html><title>Testing DNS</title><pre></pre>
<script>
async function load(host, path) {
    const response = await fetch("https://" + host + ":18443/" + path, {
        credentials: "include", cache: "no-store"
    });
    if (!response.ok) throw new Error(host);
    return response.text();
}
async function test() {
    await load("shared.other.test", "resource");
    await load("shared.other.test", "again");
    if (location.pathname === "/start") {
        await load("edge.alpha.test", "set");
        const echo = await load("edge.alpha.test", "echo");
        if (!echo.includes("session=ok") || echo.includes("removed="))
            throw new Error("session cookie or deletion");
        await load("local.alpha.test", "set");
        await Promise.all(["blocked", "parallel"].map(path =>
            load("count.alpha.test", path).catch(() => {})));
        await load("count.alpha.test", "cached").catch(() => {});
        location.replace("https://bravo.test:18443/next");
    } else if (location.pathname === "/next")
        location.replace("https://alpha.test:18443/done");
    else {
        const result = JSON.parse(await load("alpha.test", "result"));
        document.title = result.ok ? "PASS" : "FAIL";
        document.querySelector("pre").textContent = JSON.stringify(result, null, 2);
    }
}
test().catch(error => { document.title = "FAIL " + error; });
</script>"""


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def respond(self, content, mime="text/plain", cookies=()):
        body = content if isinstance(content, bytes) else content.encode()
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        origin = self.headers.get("Origin")
        if origin in ("https://alpha.test:18443", "https://bravo.test:18443"):
            self.send_header("Access-Control-Allow-Origin", origin)
            self.send_header("Access-Control-Allow-Credentials", "true")
        for cookie in cookies:
            self.send_header("Set-Cookie", cookie)
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if self.path != "/dns-query":
            return self.send_error(404)
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 12 <= size <= 65535:
                raise ValueError("invalid question length")
            data = answer(self.rfile.read(size))
        except (ValueError, IndexError, struct.error):
            return self.send_error(400)
        self.respond(data, "application/dns-message")

    def do_GET(self):
        host = self.headers.get("Host", "").split(":")[0]
        if host not in HOSTS:
            return self.send_error(404)
        with LOCK:
            REQUESTS[host] += 1
        print("HTTPS", host, self.path, flush=True)
        if self.path in ("/start", "/next", "/done"):
            self.respond(PAGE, "text/html")
        elif self.path == "/set":
            self.respond("set", cookies=[
                "long=ok; Max-Age=2592000; Secure; HttpOnly; SameSite=Lax",
                f"date=ok; Expires={FUTURE}; Secure",
                "short=ok; Max-Age=3600; Secure",
                "session=ok; Secure",
                "removed=old; Max-Age=86400; Secure",
                "removed=; Max-Age=0; Secure",
            ])
        elif self.path == "/echo":
            self.respond(self.headers.get("Cookie", ""))
        elif self.path == "/result":
            with LOCK:
                ok = (QUERIES["shared.other.test"] == 2 and REQUESTS["shared.other.test"] == 6
                      and QUERIES["count.alpha.test"] == 1 and not REQUESTS["count.alpha.test"]
                      and HANDSHAKES["edge.alpha.test"] and not HANDSHAKES["count.alpha.test"])
                data = json.dumps(dict(ok=bool(ok), queries=QUERIES, requests=REQUESTS, tls=HANDSHAKES))
            print(data, flush=True)
            self.respond(data, "application/json")
        else:
            self.respond("ok")


def check_cookies(path):
    with sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True) as db:
        for host in ("edge.alpha.test", "local.alpha.test"):
            rows = list(db.execute("SELECT name,expiry,lastAccessed,isSecure,isHttpOnly "
                                   "FROM moz_cookies WHERE host=?", (host,)))
            ages = {name: expiry - written // 1_000_000 for name, expiry, written, _, _ in rows}
            print(host, ages)
            if len(rows) != 3 or set(ages) != {"long", "date", "short"} or abs(ages["short"] - 3600) > 1:
                raise SystemExit("Unexpected session, deletion or short-lived cookie")
            if any(not secure or http_only != (name == "long") for name, _, _, secure, http_only in rows):
                raise SystemExit("Cookie flags changed")
            if host == "edge.alpha.test":
                if any(abs(ages[name] - 604800) > 1 for name in ("long", "date")):
                    raise SystemExit("Missing seven-day cap")
            elif abs(ages["long"] - 2592000) > 1 or not any(
                    name == "date" and expiry == parsedate_to_datetime(FUTURE).timestamp()
                    for name, expiry, *_ in rows):
                raise SystemExit("Unexpected same-site expiry")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cert")
    parser.add_argument("--key")
    parser.add_argument("--cookies", type=Path)
    args = parser.parse_args()
    if args.cookies:
        return check_cookies(args.cookies)
    if not args.cert or not args.key:
        parser.error("pass --cert and --key or --cookies")
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.cert, args.key)
    context.sni_callback = observe_handshake
    with ThreadingHTTPServer(("127.0.0.1", PORT), Handler) as server:
        server.socket = context.wrap_socket(server.socket, server_side=True)
        print("Ready", flush=True)
        server.serve_forever()


if __name__ == "__main__":
    main()
