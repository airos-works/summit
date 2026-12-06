# Logging HTTP proxy (absolute-URI GET and CONNECT tunnels) for #352 tests.
import socket, threading, sys, time, select
PORT = int(sys.argv[1])
def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)
def pipe(a, b):
    try:
        while True:
            r, _, _ = select.select([a, b], [], [], 60)
            if not r: break
            for s in r:
                d = s.recv(65536)
                if not d: return
                (b if s is a else a).sendall(d)
    except Exception: pass
    finally:
        a.close(); b.close()
def handle(c):
    try:
        data = b""
        while b"\r\n\r\n" not in data:
            d = c.recv(65536)
            if not d: return
            data += d
        head, rest = data.split(b"\r\n\r\n", 1)
        line = head.split(b"\r\n")[0].decode("latin-1")
        log("REQ", line)
        method, target, _ = line.split(" ", 2)
        if method == "CONNECT":
            host, port = target.rsplit(":", 1)
            u = socket.create_connection((host, int(port)), 15)
            c.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
            if rest: u.sendall(rest)
            pipe(c, u); return
        from urllib.parse import urlsplit
        p = urlsplit(target)
        u = socket.create_connection((p.hostname, p.port or 80), 15)
        lines = head.split(b"\r\n")
        path = (p.path or "/") + ("?" + p.query if p.query else "")
        lines[0] = ("%s %s HTTP/1.1" % (method, path)).encode()
        lines = [l for l in lines if not l.lower().startswith(b"proxy-")]
        u.sendall(b"\r\n".join(lines) + b"\r\n\r\n" + rest)
        pipe(c, u)
    except Exception as e:
        log("ERR", e); c.close()
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("0.0.0.0", PORT)); s.listen(64); log("listening", PORT)
while True:
    c, a = s.accept(); threading.Thread(target=handle, args=(c,), daemon=True).start()
