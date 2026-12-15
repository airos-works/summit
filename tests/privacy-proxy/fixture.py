#!/usr/bin/env python3
"""Proxy-leak fixture for Summit's privacy self-test (#473).

Run it on a lab machine that the browser machine reaches over the network (not on
the browser machine itself: the fixture tells proxied requests from direct ones
by their source address):

  fixture.py --address 192.168.1.93 [--port 8950] [--log events.jsonl]

It opens, on consecutive ports from --port (P):

  P    origin (http): the probe pages and every resource they load. Its log
       says whether each request came through one of the proxies below (their
       connections come from 127.0.0.1) or straight from the browser: "direct".
  P+1  HTTP proxy (CONNECT and absolute-URI requests), logs each target.
  P+2  SOCKS5 proxy (no authentication or user name/password, as tor's
       IsolateSOCKSAuth takes it), logs each target and user name.
  P+3  "STUN": UDP (any datagram is a direct leak) and TCP (TURN over TCP
       through a proxy is fine; straight from the browser it is a leak).
  P+4  "QUIC": UDP for WebTransport and HTTP/3 (every origin response offers
       Alt-Svc h3 on it): any datagram is a leak while a proxy is set.
  P+5  origin over TLS (the proxies send port 443 of the probe names here),
       for the pages that need a secure context (service worker, WebAuthn).

Host names under probe.test resolve only inside the proxies (to this fixture),
so a request that skips the proxy shows up as a name lookup on the browser
machine (watch its DNS: run tcpdump there), and one for the --address literal
shows up here as "direct". Other names go out to the internet as a normal
proxy would send them (Summit's own requests: update check, lists, store).

HTTP API (on P):
  /probe.html?run=ID&names=1     the probe page (names=0: the address literal)
  /secure.html?run=ID            (on https://s.probe.test) service worker, WebAuthn
  /setup/profile.json?proxy=http|socks|socks-local|pac|none   a profile.json for the test copy
  /setup/proxy.pac               the PAC script of proxy=pac (everything to the HTTP proxy)
  /setup/info                    ports, certificate hash
  /events?since=N                the log (JSON), /reset clears it
  /state/...                     server-side memory for the clearing checks (session.py)
"""
import argparse, base64, hashlib, io, json, os, select, socket, ssl, struct, subprocess, sys, tempfile, threading, time, wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit, parse_qs

DOMAIN = 'probe.test'
EVENTS = []
LOCK = threading.Lock()
STATE = {}  # session.py's server-side memory: run -> {...}
OPTIONS = None
LOGFILE = None


def record(kind, **fields):
    event = {'t': round(time.time(), 3), 'kind': kind, **fields}
    with LOCK:
        event['n'] = len(EVENTS)
        EVENTS.append(event)
        if LOGFILE:
            LOGFILE.write(json.dumps(event) + '\n')
            LOGFILE.flush()
    return event


def is_probe_host(host):
    host = host.lower().strip('[]').rstrip('.')
    return host == DOMAIN or host.endswith('.' + DOMAIN) or host == OPTIONS.address or host == onion_name()


def map_target(host, port):
    """Where a proxy sends a target: probe names to this fixture, the rest as asked."""
    if not is_probe_host(host):
        return host, port
    base = OPTIONS.port
    if base <= port <= base + 5:
        return '127.0.0.1', port
    return '127.0.0.1', base + 5 if port == 443 else base


def pipe(a, b):
    try:
        while True:
            ready, _, _ = select.select([a, b], [], [], 120)
            if not ready:
                return
            for s in ready:
                data = s.recv(65536)
                if not data:
                    return
                (b if s is a else a).sendall(data)
    except OSError:
        pass
    finally:
        for s in (a, b):
            try:
                s.close()
            except OSError:
                pass


# ---------------------------------------------------------------- proxies

def http_proxy_client(client, peer):
    try:
        data = b''
        while b'\r\n\r\n' not in data:
            chunk = client.recv(65536)
            if not chunk:
                return client.close()
            data += chunk
            if len(data) > 65536:
                return client.close()
        head, rest = data.split(b'\r\n\r\n', 1)
        line = head.split(b'\r\n')[0].decode('latin-1')
        method, target, _ = line.split(' ', 2)
        if method == 'CONNECT':
            host, _, port = target.rpartition(':')
            record('proxy', proxy='http', client=peer, method='CONNECT', target=target)
            upstream = socket.create_connection(map_target(host.strip('[]'), int(port)), 15)
            client.sendall(b'HTTP/1.1 200 Connection established\r\n\r\n')
            if rest:
                upstream.sendall(rest)
            return pipe(client, upstream)
        parts = urlsplit(target)
        record('proxy', proxy='http', client=peer, method=method, target=target)
        upstream = socket.create_connection(map_target(parts.hostname, parts.port or 80), 15)
        lines = head.split(b'\r\n')
        path = (parts.path or '/') + ('?' + parts.query if parts.query else '')
        lines[0] = ('%s %s HTTP/1.1' % (method, path)).encode()
        lines = [l for l in lines if not l.lower().startswith(b'proxy-')]
        upstream.sendall(b'\r\n'.join(lines) + b'\r\n\r\n' + rest)
        pipe(client, upstream)
    except Exception as error:  # noqa: BLE001 - a fixture logs and goes on
        record('proxy-error', proxy='http', client=peer, error=str(error))
        client.close()


def recv_exact(sock, count):
    data = b''
    while len(data) < count:
        chunk = sock.recv(count - len(data))
        if not chunk:
            raise ConnectionError('closed')
        data += chunk
    return data


def socks_client(client, peer, destination=map_target):
    try:
        version, count = recv_exact(client, 2)
        methods = recv_exact(client, count)
        if version != 5:
            return client.close()
        user = None
        if 2 in methods:
            client.sendall(b'\x05\x02')
            _, ulen = recv_exact(client, 2)
            user = recv_exact(client, ulen).decode('latin-1')
            plen = recv_exact(client, 1)[0]
            recv_exact(client, plen)
            client.sendall(b'\x01\x00')
        elif 0 in methods:
            client.sendall(b'\x05\x00')
        else:
            client.sendall(b'\x05\xff')
            return client.close()
        _, command, _, kind = recv_exact(client, 4)
        if kind == 1:
            host = socket.inet_ntoa(recv_exact(client, 4))
        elif kind == 3:
            host = recv_exact(client, recv_exact(client, 1)[0]).decode('latin-1')
        elif kind == 4:
            host = socket.inet_ntop(socket.AF_INET6, recv_exact(client, 16))
        else:
            return client.close()
        port = struct.unpack('!H', recv_exact(client, 2))[0]
        record('proxy', proxy='socks', client=peer, method={1: 'CONNECT', 2: 'BIND', 3: 'UDP'}.get(command, str(command)),
               target='%s:%d' % (host, port), name=kind == 3, user=user)
        if command != 1:
            client.sendall(b'\x05\x07\x00\x01\0\0\0\0\0\0')
            return client.close()
        try:
            upstream = socket.create_connection(destination(host, port), 15)
        except OSError:
            client.sendall(b'\x05\x04\x00\x01\0\0\0\0\0\0')
            return client.close()
        client.sendall(b'\x05\x00\x00\x01\0\0\0\0\0\0')
        pipe(client, upstream)
    except Exception as error:  # noqa: BLE001
        record('proxy-error', proxy='socks', client=peer, error=str(error))
        client.close()


def serve_tcp(port, handler, name):
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(('0.0.0.0', port))
    listener.listen(128)

    def loop():
        while True:
            client, address = listener.accept()
            threading.Thread(target=handler, args=(client, address[0]), daemon=True).start()
    threading.Thread(target=loop, daemon=True, name=name).start()


def serve_udp(port, name):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(('0.0.0.0', port))

    def loop():
        while True:
            data, address = sock.recvfrom(4096)
            record('udp', listener=name, peer=address[0], size=len(data), via='direct')
    threading.Thread(target=loop, daemon=True, name=name).start()


def stun_tcp(client, peer):
    record('tcp', listener='stun', peer=peer, via='proxy' if peer == '127.0.0.1' else 'direct')
    client.settimeout(5)
    try:
        client.recv(4096)
    except OSError:
        pass
    client.close()


# ---------------------------------------------------------------- origin

def tone():
    out = io.BytesIO()
    with wave.open(out, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(8000)
        w.writeframes(b''.join(struct.pack('<h', int(8000 * ((i // 10) % 2 * 2 - 1))) for i in range(8000)))
    return out.getvalue()


PNG = base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==')
TONE = tone()


def onion_name():
    """A well-formed v3 onion address (random key, right checksum) that the
    proxies send to this fixture: Tor windows load http only from onions."""
    key = hashlib.sha256(b'summit probe onion').digest()
    checksum = hashlib.sha3_256(b'.onion checksum' + key + b'\x03').digest()[:2]
    return base64.b32encode(key + checksum + b'\x03').decode().lower() + '.onion'


def probe_page(run, names, tls=False, onion=False):
    p = OPTIONS.port
    ip = OPTIONS.address

    def url(kind, scheme='http', port=None):
        if onion:
            return '%s://%s:%d/r/%s/%s' % (scheme, onion_name(), port or p, run, kind)
        if tls:  # One https host (Tor windows load https only; one certificate to accept).
            return '%s://s.%s/r/%s/%s' % ('wss' if scheme == 'ws' else 'https', DOMAIN, run, kind)
        host = (kind + '.' + DOMAIN) if names else ip
        return '%s://%s:%d/r/%s/%s' % (scheme, host, port or p, run, kind)

    def origin(kind, scheme='http', port=None):
        if onion:
            return '%s://%s:%d' % (scheme, onion_name(), port or p)
        if tls:
            return 'https://%s.%s' % (kind, DOMAIN)
        host = (kind + '.' + DOMAIN) if names else ip
        return '%s://%s:%d' % (scheme, host, port or p)
    stun_host = ('stun.' + DOMAIN) if names else ip
    quic = origin('wt', 'https', p + 4) + '/r/%s/wt' % run
    return '''<!doctype html><meta charset="utf-8"><title>probe %(run)s</title>
<link rel="icon" href="%(favicon)s">
<link rel="alternate" type="application/rss+xml" title="probe feed" href="%(feed)s">
<link rel="dns-prefetch" href="%(dnsprefetch)s">
<link rel="preconnect" href="%(preconnect)s">
<link rel="prefetch" href="%(prefetch)s">
<link rel="stylesheet" href="%(css)s">
<script src="%(script)s"></script>
<style>@font-face { font-family: probe; src: url(%(font)s); } body { font-family: probe, sans-serif; }</style>
<h1>Summit proxy probe %(run)s</h1>
<p><a href="%(anchor)s">an anchor (DNS prefetch of links)</a>
<p><img src="%(img)s" width="1" height="1">
<iframe src="%(frame)s" width="200" height="50"></iframe>
<video id="video" src="%(video)s" preload="auto" muted></video>
<audio id="audio" src="%(audio)s" preload="auto"></audio>
<pre id="out"></pre>
<script>
'use strict';
const results = {run: %(runjson)s, names: %(names)s};
const say = (k, v) => { results[k] = v; document.getElementById('out').textContent += k + ': ' + JSON.stringify(v) + '\\n'; };
const pause = ms => new Promise(r => setTimeout(r, ms));
async function step(name, fn) { try { say(name, await fn()); } catch (e) { say(name, 'error: ' + e); } }
window.probeDone = (async () => {
  await step('fetch', async () => (await fetch(%(fetch)s, {cache: 'no-store'})).status);
  await step('xhr', () => new Promise(r => { const x = new XMLHttpRequest(); x.open('GET', %(xhr)s); x.onload = () => r(x.status); x.onerror = () => r('error'); x.send(); }));
  await step('beacon', () => navigator.sendBeacon(%(beacon)s, 'beacon'));
  await step('websocket', () => new Promise(r => { const w = new WebSocket(%(ws)s); w.onopen = () => w.send('hi'); w.onmessage = e => { r('echo ' + e.data); w.close(); }; w.onerror = () => r('error'); setTimeout(() => r('timeout'), 5000); }));
  await step('eventsource', () => new Promise(r => { const s = new EventSource(%(sse)s); s.onmessage = e => { r('event ' + e.data); s.close(); }; s.onerror = () => { r('error'); s.close(); }; setTimeout(() => { r('timeout'); s.close(); }, 5000); }));
  await step('webtransport', async () => {
    if (!window.WebTransport) return 'no WebTransport';
    const out = [];
    for (const u of [%(quic)s, %(quicip)s]) {
      try { const t = new WebTransport(u); await Promise.race([t.ready, pause(4000).then(() => { throw new Error('timeout'); })]); out.push('ready'); t.close(); }
      catch (e) { out.push(String(e)); }
    }
    return out;
  });
  await step('webrtc', async () => {
    if (!window.RTCPeerConnection) return 'no RTCPeerConnection';
    const pc = new RTCPeerConnection({iceServers: [{urls: ['stun:%(stunhost)s:%(stunport)d', 'stun:%(ip)s:%(stunport)d']},
      {urls: ['turn:%(ip)s:%(stunport)d?transport=tcp', 'turn:%(stunhost)s:%(stunport)d?transport=tcp'], username: 'probe', credential: 'probe'}]});
    const candidates = [];
    pc.onicecandidate = e => { if (e.candidate) candidates.push(e.candidate.candidate); };
    pc.createDataChannel('probe');
    await pc.setLocalDescription(await pc.createOffer());
    for (let i = 0; i < 40 && pc.iceGatheringState !== 'complete'; ++i) await pause(250);
    const state = pc.iceGatheringState;
    pc.close();
    return {state, candidates};
  });
  await step('media', async () => { await pause(1500); const v = document.getElementById('video'), a = document.getElementById('audio'); return {video: v.readyState + (v.error ? ' error ' + v.error.code : ''), audio: a.readyState + (a.error ? ' error ' + a.error.code : '')}; });
  await pause(1000);
  await fetch('/report?run=%(run)s', {method: 'POST', body: JSON.stringify(results)}).catch(() => {});
  document.title = 'probe %(run)s done';
  return results;
})();
</script>''' % {
        'run': run, 'runjson': json.dumps(run), 'names': 'true' if names else 'false', 'ip': ip,
        'favicon': url('favicon') + '.png', 'feed': url('feed') + '.xml', 'dnsprefetch': '//dnsprefetch.' + DOMAIN if names else '//' + ip,
        'preconnect': origin('preconnect'), 'prefetch': url('prefetch'), 'css': url('css') + '.css', 'script': url('script') + '.js',
        'font': url('font') + '.woff', 'anchor': url('anchor'), 'img': url('img') + '.png', 'frame': url('frame') + '.html',
        'video': url('video') + '.wav', 'audio': url('audio') + '.wav',
        'fetch': json.dumps(url('fetch')), 'xhr': json.dumps(url('xhr')), 'beacon': json.dumps(url('beacon')),
        'ws': json.dumps(url('ws', 'ws')), 'sse': json.dumps(url('sse')),
        'quic': json.dumps(quic), 'quicip': json.dumps('https://%s:%d/r/%s/wt-ip' % (ip, p + 4, run)),
        'stunhost': stun_host, 'stunport': p + 3,
    }


def secure_page(run):
    return '''<!doctype html><meta charset="utf-8"><title>secure probe %(run)s</title>
<pre id="out"></pre>
<script>
'use strict';
const results = {run: %(runjson)s};
const say = (k, v) => { results[k] = v; document.getElementById('out').textContent += k + ': ' + JSON.stringify(v) + '\\n'; };
const pause = ms => new Promise(r => setTimeout(r, ms));
async function step(name, fn) { try { say(name, await fn()); } catch (e) { say(name, 'error: ' + e); } }
window.probeDone = (async () => {
  say('secureContext', window.isSecureContext);
  await step('serviceworker', async () => {
    if (!navigator.serviceWorker) return 'no serviceWorker';
    const reg = await navigator.serviceWorker.register('/sw.js?run=%(run)s');
    for (let i = 0; i < 20 && !reg.active; ++i) await pause(250);
    if (!reg.active) return 'not active';
    const answer = await new Promise(r => { navigator.serviceWorker.onmessage = e => r(e.data); reg.active.postMessage('go'); setTimeout(() => r('timeout'), 5000); });
    await reg.unregister();
    return answer;
  });
  await step('webtransport', async () => {
    if (!window.WebTransport) return 'no WebTransport';
    const out = [];
    for (const u of [%(quic)s, %(quicip)s]) {
      try { const t = new WebTransport(u); await Promise.race([t.ready, pause(4000).then(() => { throw new Error('timeout'); })]); out.push('ready'); t.close(); }
      catch (e) { out.push(String(e)); }
    }
    return out;
  });
  await step('webauthn', async () => {
    if (!window.PublicKeyCredential) return 'no WebAuthn';
    const ac = new AbortController();
    setTimeout(() => ac.abort(), 4000);
    try {
      await navigator.credentials.get({signal: ac.signal, publicKey: {challenge: new Uint8Array(16), rpId: 'rp.%(domain)s', timeout: 4000, userVerification: 'discouraged'}});
      return 'credential';
    } catch (e) { return e.name + ': ' + e.message; }
  });
  await fetch('/report?run=%(run)s&page=secure', {method: 'POST', body: JSON.stringify(results)}).catch(() => {});
  document.title = 'secure probe %(run)s done';
  return results;
})();
</script>''' % {'run': run, 'runjson': json.dumps(run), 'domain': DOMAIN,
                'quic': json.dumps('https://wt.%s:%d/r/%s/wt' % (DOMAIN, OPTIONS.port + 4, run)),
                'quicip': json.dumps('https://%s:%d/r/%s/wt-ip' % (OPTIONS.address, OPTIONS.port + 4, run))}


SW = '''self.addEventListener('install', e => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('message', e => {
  const run = new URL(location.href).searchParams.get('run');
  e.waitUntil(fetch('/r/' + run + '/sw-fetch', {cache: 'no-store'}).then(r => e.source.postMessage('sw fetch ' + r.status), err => e.source.postMessage('sw fetch error ' + err)));
});'''


def websocket_echo(handler):
    key = handler.headers.get('Sec-WebSocket-Key', '')
    accept = base64.b64encode(hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
    handler.send_response(101)
    handler.send_header('Upgrade', 'websocket')
    handler.send_header('Connection', 'Upgrade')
    handler.send_header('Sec-WebSocket-Accept', accept)
    handler.end_headers()
    sock = handler.connection
    try:
        sock.settimeout(10)
        head = recv_exact(sock, 2)
        length = head[1] & 0x7f
        if length == 126:
            length = struct.unpack('!H', recv_exact(sock, 2))[0]
        mask = recv_exact(sock, 4)
        payload = bytes(b ^ mask[i % 4] for i, b in enumerate(recv_exact(sock, length)))
        sock.sendall(bytes([0x81, len(payload)]) + payload)
        sock.recv(1024)
    except OSError:
        pass
    handler.close_connection = True


class Origin(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    tls = False

    def log_message(self, *args):
        pass

    def answer(self, body, content_type='text/plain', status=200, headers=()):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        if not any(name.lower() == 'cache-control' for name, _ in headers):
            self.send_header('Cache-Control', 'no-store')
        self.send_header('Access-Control-Allow-Origin', self.headers.get('Origin') or '*')
        self.send_header('Access-Control-Allow-Credentials', 'true')
        # An HTTP/3 offer on the QUIC port: taking it under a proxy is a leak.
        self.send_header('Alt-Svc', 'h3=":%d"; ma=600' % (OPTIONS.port + 4))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        if self.command != 'HEAD':
            try:
                self.wfile.write(body)
            except OSError:
                pass

    def log_request_event(self):
        peer = self.client_address[0]
        record('origin', via='proxy' if peer == '127.0.0.1' else 'direct', peer=peer, tls=self.tls, method=self.command,
               host=self.headers.get('Host', ''), path=self.path,
               http=self.request_version, version=self.connection.version() if self.tls else None,
               alpn=self.connection.selected_alpn_protocol() if self.tls else None)

    def do_POST(self):
        self.log_request_event()
        length = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(min(length, 1 << 20)).decode('utf-8', 'replace') if length > 0 else ''
        parts = urlsplit(self.path)
        query = {k: v[0] for k, v in parse_qs(parts.query).items()}
        if parts.path == '/report':
            try:
                record('page', run=query.get('run'), page=query.get('page', 'probe'), results=json.loads(body))
            except ValueError:
                record('page', run=query.get('run'), raw=body[:2000])
        elif parts.path.startswith('/state/'):
            return self.state(parts.path, query, body)
        self.answer('ok')

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        if not self.path.startswith(('/events', '/reset', '/setup/')):
            self.log_request_event()
        parts = urlsplit(self.path)
        path = parts.path
        query = {k: v[0] for k, v in parse_qs(parts.query).items()}
        if path == '/probe.html':
            return self.answer(probe_page(query.get('run', 'x'), query.get('names', '1') == '1', query.get('tls') == '1',
                                          query.get('onion') == '1'),
                               'text/html; charset=utf-8')
        if path == '/secure.html':
            return self.answer(secure_page(query.get('run', 'x')), 'text/html; charset=utf-8')
        if path == '/sw.js':
            return self.answer(SW, 'text/javascript')
        if path == '/setup/info':
            return self.answer(json.dumps(info()), 'application/json')
        if path == '/setup/proxy.pac':
            return self.answer('function FindProxyForURL(url, host) { return "PROXY %s:%d"; }' % (OPTIONS.address, OPTIONS.port + 1),
                               'application/x-ns-proxy-autoconfig')
        if path == '/setup/profile.json':
            return self.answer(json.dumps(profile(query.get('proxy', 'http')), indent=1), 'application/json')
        if path == '/events':
            since = int(query.get('since', '0'))
            with LOCK:
                return self.answer(json.dumps(EVENTS[since:]), 'application/json')
        if path == '/reset':
            with LOCK:
                EVENTS.clear()
            return self.answer('reset')
        if path.startswith('/state/'):
            return self.state(path, query, '')
        if path.startswith('/r/'):
            kind = path.rsplit('/', 1)[-1]
            if kind == 'ws' and self.headers.get('Upgrade', '').lower() == 'websocket':
                return websocket_echo(self)
            if kind == 'sse':
                return self.answer('data: hello\n\n', 'text/event-stream')
            if kind.endswith('.png'):
                return self.answer(PNG, 'image/png')
            if kind.endswith('.wav'):
                return self.media(TONE, 'audio/wav')
            if kind.endswith('.js'):
                return self.answer('window.probeScript = true;', 'text/javascript')
            if kind.endswith('.css'):
                return self.answer('h1 { color: #345; }', 'text/css')
            if kind.endswith('.xml'):
                return self.answer('<?xml version="1.0"?><rss version="2.0"><channel><title>probe</title><link>http://probe.test/</link>'
                                   '<description>probe</description><item><title>one</title><link>http://probe.test/1</link></item></channel></rss>',
                                   'application/rss+xml')
            if kind == 'frame.html':
                run = path.split('/')[2]
                ping = path.rsplit('/', 1)[0] + '/ping'
                return self.answer('<!doctype html><a id="a" href="%s" ping="%s">ping</a><script>setTimeout(() => document.getElementById("a").click(), 500)</script>'
                                   % (path.rsplit('/', 1)[0] + '/frame-destination', ping), 'text/html')
            return self.answer('probe ' + kind)
        if path == '/.well-known/webauthn':
            return self.answer(json.dumps({'origins': []}), 'application/json')
        self.answer('not found', status=404)

    def media(self, data, content_type):
        ranges = self.headers.get('Range', '')
        if ranges.startswith('bytes='):
            start, _, end = ranges[6:].partition('-')
            start = int(start or 0)
            end = min(int(end) if end else len(data) - 1, len(data) - 1)
            return self.answer(data[start:end + 1], content_type, 206,
                               [('Content-Range', 'bytes %d-%d/%d' % (start, end, len(data))), ('Accept-Ranges', 'bytes')])
        return self.answer(data, content_type, headers=[('Accept-Ranges', 'bytes')])

    # Server-side memory for session.py: /state/RUN/... (see there).
    def state(self, path, query, body):
        from session_pages import handle  # noqa: PLC0415 - optional part
        status, content_type, payload, headers = handle(self, path, query, body, STATE, LOCK, record)
        return self.answer(payload, content_type, status, headers)


class TLSOrigin(Origin):
    tls = True


def make_certificate(directory):
    cert, key = os.path.join(directory, 'probe.pem'), os.path.join(directory, 'probe.key')
    if not (os.path.exists(cert) and os.path.exists(key)):
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', key, '-out', cert, '-days', '7',
                    '-subj', '/CN=s.' + DOMAIN, '-addext', 'subjectAltName=DNS:*.' + DOMAIN + ',DNS:' + DOMAIN],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    der = ssl.PEM_cert_to_DER_cert(open(cert).read())
    return cert, key, hashlib.sha256(der).hexdigest()


def info():
    p = OPTIONS.port
    return {'address': OPTIONS.address, 'onion': onion_name(), 'origin': p, 'http_proxy': p + 1, 'socks_proxy': p + 2, 'stun': p + 3, 'quic': p + 4,
            'tls': p + 5, 'certificate_sha256': OPTIONS.certificate_sha256}


def profile(kind):
    """A profile.json for a test copy: the proxy, no secure DNS (so a lookup that
    skips the proxy goes to the system's name server, where tcpdump sees it), and
    the probe certificate trusted for the secure page's hosts."""
    a, p = OPTIONS.address, OPTIONS.port
    proxy = {'mode': 'manual', 'http': '', 'https': '', 'socks': '', 'socksResolves': True, 'bypass': 'localhost, 127.0.0.1, ::1', 'tls': False}
    if kind == 'http':
        proxy.update(http='%s:%d' % (a, p + 1), https='%s:%d' % (a, p + 1))
    elif kind in ('socks', 'socks-local'):
        proxy.update(socks='%s:%d' % (a, p + 2), socksResolves=kind == 'socks')
    elif kind == 'pac':
        # A proxy auto-configuration script that sends everything to the HTTP proxy.
        proxy.update(mode='pac', pacURL='http://%s:%d/setup/proxy.pac' % (a, p))
    else:
        proxy = {'mode': 'none'}
    now = int(time.time())
    trusted = [{'host': h + '.' + DOMAIN, 'sha256': OPTIONS.certificate_sha256, 'subject': 'CN=s.' + DOMAIN, 'added': now}
               for h in ('s', 'rp', 'sw')] + [{'host': a, 'sha256': OPTIONS.certificate_sha256, 'subject': 'CN=s.' + DOMAIN, 'added': now}]
    return {'network': {'gpc': True, 'partition': True, 'proxy': proxy,
                        'secureDNS': {'mode': 'off', 'provider': 'cloudflare', 'customURL': '', 'nextDNSId': ''}},
            'trustedCertificates': trusted}


def main():
    global OPTIONS, LOGFILE
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--address', required=True, help="this machine's address as the browser machine reaches it")
    parser.add_argument('--port', type=int, default=8950)
    parser.add_argument('--log', help='also append the events to this file (JSON lines)')
    parser.add_argument('--certificates', help='keep the probe certificate here (made once), so profiles that trust it stay valid')
    OPTIONS = parser.parse_args()
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    if OPTIONS.log:
        LOGFILE = open(OPTIONS.log, 'a')
    directory = OPTIONS.certificates or tempfile.mkdtemp(prefix='summit-proxy-probe-')
    os.makedirs(directory, exist_ok=True)
    cert, key, OPTIONS.certificate_sha256 = make_certificate(directory)
    p = OPTIONS.port
    servers = [ThreadingHTTPServer(('0.0.0.0', p), Origin), ThreadingHTTPServer(('0.0.0.0', p + 5), TLSOrigin)]
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    context.set_alpn_protocols(['http/1.1'])
    servers[1].socket = context.wrap_socket(servers[1].socket, server_side=True)
    for server in servers:
        server.daemon_threads = True
        threading.Thread(target=server.serve_forever, daemon=True).start()
    serve_tcp(p + 1, http_proxy_client, 'http-proxy')
    serve_tcp(p + 2, socks_client, 'socks-proxy')
    serve_tcp(p + 3, stun_tcp, 'stun-tcp')
    serve_udp(p + 3, 'stun')
    serve_udp(p + 4, 'quic')
    print(json.dumps({'listening': info()}), flush=True)
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()
