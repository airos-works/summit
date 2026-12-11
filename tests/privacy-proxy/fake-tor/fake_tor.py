"""A stand-in for Summit's tor in Tor-window leak tests (#473).

Summit runs it as tor when SUMMIT_TOR_DIR names this folder. It reads the torrc
Summit wrote (ControlPortWriteToFile, CookieAuthFile), opens a control port that
answers Summit's commands (AUTHENTICATE, TAKEOWNERSHIP, SETEVENTS, GETINFO
net/listeners/socks and status/bootstrap-phase: done at once) and a SOCKS port on
127.0.0.1 that relays every connection, byte for byte, to the fixture's SOCKS5
proxy named by PROBE_TOR_UPSTREAM (host:port; the fixture logs each target and
the isolation user name). It quits when Summit's control connection closes, as
tor does with TAKEOWNERSHIP. Nothing here connects to the Tor network.
"""
import os, select, socket, sys, threading


def option(torrc, name):
    for line in open(torrc):
        parts = line.strip().split(None, 1)
        if len(parts) == 2 and parts[0] == name:
            return parts[1].strip().strip('"')
    return None


def pipe(a, b):
    try:
        while True:
            ready, _, _ = select.select([a, b], [], [], 300)
            if not ready:
                break
            for s in ready:
                data = s.recv(65536)
                if not data:
                    return
                (b if s is a else a).sendall(data)
    except OSError:
        pass
    finally:
        a.close()
        b.close()


def listener():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    s.listen(64)
    return s


def main():
    torrc = sys.argv[sys.argv.index('-f') + 1]
    upstream = os.environ.get('PROBE_TOR_UPSTREAM', '')
    host, _, port = upstream.rpartition(':')
    log = open(os.path.join(os.path.dirname(torrc), 'tor.log'), 'a')
    socks, control = listener(), listener()
    cookie_file = option(torrc, 'CookieAuthFile')
    cookie = os.urandom(32)
    with open(cookie_file, 'wb') as out:
        out.write(cookie)
    with open(option(torrc, 'ControlPortWriteToFile'), 'w') as out:
        out.write('PORT=127.0.0.1:%d\n' % control.getsockname()[1])
    print('fake tor: socks 127.0.0.1:%d -> %s' % (socks.getsockname()[1], upstream), file=log, flush=True)

    def relay():
        while True:
            client, _ = socks.accept()
            try:
                far = socket.create_connection((host, int(port)), 15)
            except (OSError, ValueError):
                client.close()
                continue
            threading.Thread(target=pipe, args=(client, far), daemon=True).start()
    threading.Thread(target=relay, daemon=True).start()
    connection, _ = control.accept()
    buffer = b''
    while True:
        data = connection.recv(4096)
        if not data:
            break
        buffer += data
        while b'\r\n' in buffer:
            line, buffer = buffer.split(b'\r\n', 1)
            command = line.decode('latin-1')
            print('fake tor: control', command.split(' ')[0], file=log, flush=True)
            if command.startswith('AUTHENTICATE'):
                reply = '250 OK' if command.split(' ', 1)[-1].lower() == cookie.hex() else '515 Authentication failed'
            elif command == 'GETINFO net/listeners/socks':
                reply = '250-net/listeners/socks="127.0.0.1:%d"\r\n250 OK' % socks.getsockname()[1]
            elif command == 'GETINFO status/bootstrap-phase':
                reply = '250-status/bootstrap-phase=NOTICE BOOTSTRAP PROGRESS=100 TAG=done SUMMARY="Done"\r\n250 OK'
            else:
                reply = '250 OK'
            connection.sendall((reply + '\r\n').encode())
    print('fake tor: control connection closed, quitting', file=log, flush=True)


if __name__ == '__main__':
    main()
