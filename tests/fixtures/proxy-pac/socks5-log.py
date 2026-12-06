# Logging SOCKS5 proxy (no authentication) for #339 tests: prints whether the
# client sent a name (ATYP 3) or an address, then relays the connection.
import socket, struct, sys, threading, time, select
PORT = int(sys.argv[1])
def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)
def recv(c, n):
    data = b""
    while len(data) < n:
        d = c.recv(n - len(data))
        if not d: raise EOFError
        data += d
    return data
def pipe(a, b):
    try:
        while True:
            r, _, _ = select.select([a, b], [], [], 120)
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
        ver, n = recv(c, 2)
        recv(c, n)
        c.sendall(b"\x05\x00")
        ver, cmd, _, atyp = recv(c, 4)
        if atyp == 3:
            host = recv(c, recv(c, 1)[0]).decode(); kind = "name"
        elif atyp == 1:
            host = socket.inet_ntoa(recv(c, 4)); kind = "address"
        else:
            host = socket.inet_ntop(socket.AF_INET6, recv(c, 16)); kind = "address"
        port = struct.unpack("!H", recv(c, 2))[0]
        log("SOCKS5", kind, "%s:%d" % (host, port))
        u = socket.create_connection((host, port), 15)
        c.sendall(b"\x05\x00\x00\x01" + socket.inet_aton("0.0.0.0") + b"\x00\x00")
        pipe(c, u)
    except Exception as e:
        log("ERR", e); c.close()
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("0.0.0.0", PORT)); s.listen(64); log("listening", PORT)
while True:
    c, a = s.accept(); threading.Thread(target=handle, args=(c,), daemon=True).start()
