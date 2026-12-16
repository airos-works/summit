"""Optional transport checks for test-extension-handshake.py --transport (#473).

Only for the stock VM's disposable overlay. All listeners bind to host loopback.
The guest sees the host as 10.0.2.2 on QEMU's user network.
"""
import asyncio
from contextlib import contextmanager, ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import queue
import re
import runpy
import secrets
import socket
import socketserver
import ssl
import threading
import time
from types import SimpleNamespace

from aioquic.asyncio import serve, QuicConnectionProtocol
from aioquic.h3.connection import H3_ALPN, H3Connection
from aioquic.h3.events import HeadersReceived
from aioquic.quic.configuration import QuicConfiguration

import fixture
import vm_identity


LOOPBACK = '127.0.0.1'
HOST = '10.0.2.2'
NAMES = ['first.test', 'second.test', 'hsts.test', 'alt.test', 'third.test', 'upgrade.test']


def hosts(guest, names):
    entries = ''.join(f'{HOST} {name}\n' for name in sorted(names))
    guest('cat >> /boot/system/settings/network/hosts', input=entries.encode(), check=True)


def prepare(guest, work):
    vm_identity.generate(work, NAMES)
    hosts(guest, NAMES)
    guest('cat > /Data/logs.cnf', input=(work / 'logs.cnf').read_bytes(), check=True)
    guest('cat > /Data/root.pem', input=(work / 'ca.pem').read_bytes(), check=True)
    # The system bundle is a read-only package. Add the temporary constrained
    # root in the snapshot, without accepting any certificate exceptions.
    guest(r'''set -eu
mkdir /Data/roots
cd /Data/roots
package extract /boot/system/packages/ca_root_certificates-*.hpkg
sed -i -E 's/^(version[[:space:]]+[^-]+)-[0-9]+$/\1-999/' .PackageInfo
chmod u+w data/ssl/CARootCertificates.pem
echo >> data/ssl/CARootCertificates.pem
cat /Data/root.pem >> data/ssl/CARootCertificates.pem
package create /Data/testroots.hpkg
pkgman install -y -R /Data/testroots.hpkg
cmp data/ssl/CARootCertificates.pem /boot/system/data/ssl/CARootCertificates.pem''', check=True)


@contextmanager
def browser(guest, url, name, https_first=False):
    token = secrets.token_hex(32)
    rpc = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'tools/privacy-selftest.py'))['call']

    def call(tool, arguments=None):
        return rpc(url, token, tool, arguments or {}, 30)

    result = guest('read -r SUMMIT_MCP_TOKEN && export SUMMIT_MCP_TOKEN || exit 1\n'
                   'SUMMIT_MCP=1 SUMMIT_MCP_LOCAL=1 SUMMIT_MCP_PRIVATE=1 SUMMIT_MCP_PORT=7828 '
                   'SUMMIT_CT_LOG_LIST=/Data/logs.cnf WEBKIT_TLS_CAFILE_PEM=/Data/root.pem SUMMIT_CT_TRACE=1 '
                   f'SUMMIT_HTTPS_FIRST={int(https_first)} /boot/system/apps/Summit --testing '
                   f'--profile /Data/{name} about:blank </dev/null >/Data/{name}.log 2>&1 & echo $!',
                   input=(token + '\n').encode(), capture_output=True, check=True)
    pid = int(result.stdout.strip())
    try:
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            try:
                if call('tabs')['windows']:
                    break
            except OSError:
                pass
            time.sleep(0.5)
        else:
            raise RuntimeError('Summit did not start')
        yield call
    except Exception:
        guest(f'tail -35 /Data/{name}.log')
        raise
    finally:
        guest(f'kill -TERM {pid} || exit 1\n'
              'for i in {1..30}; do if ! ps | grep -q "^/boot/system/apps/Summit"; then exit 0; fi; sleep 1; done; exit 1',
              check=True)


def window(call, private=False):
    if private:
        call('open_window', {'kind': 'private'})
    for _ in range(30):
        for item in call('tabs')['windows']:
            if item['private'] == private:
                return item['key']
        time.sleep(0.5)
    raise RuntimeError('No matching window')


@contextmanager
def tab(call, target, url):
    key = call('open_tab', {'window': target, 'url': url})['opened']
    try:
        yield
    finally:
        call('tab_control', {'action': 'close', 'tab': key})


class Site:
    def __init__(self):
        self.pages = {}
        self.visits = queue.Queue()

    def reply(self, path, protocol):
        headers, body = self.pages.get(path, ({}, b''))
        if path in self.pages:
            self.visits.put((path, protocol))
        return {'Content-Type': 'text/html', 'Cache-Control': 'no-store',
                'Content-Length': str(len(body)), **headers}, body

    def visit(self, call, target, host, step, scheme, expected, headers=None, frame=None):
        path = '/' + step
        # Wait for this page to ask for its marker. The browser has then
        # received the response headers before we navigate or clear data.
        marker = path + '/ready'
        self.pages[path] = (headers or {}, f'<!doctype html><img src="{marker}">'.encode())
        self.pages[marker] = ({}, b'')
        url = f'{scheme}://{host}.test:{self.port}{path}'
        if frame:
            outer = '/embed-' + step
            self.pages[outer] = ({}, f'<!doctype html><iframe src="{url}"></iframe>'.encode())
            url = f'{scheme}://{frame}.test:{self.port}{outer}'
        with tab(call, target, url):
            deadline = time.monotonic() + 30
            actual = []
            while True:
                try:
                    seen, protocol = self.visits.get(timeout=max(0, deadline - time.monotonic()))
                except queue.Empty as error:
                    raise RuntimeError(f'{step} did not finish, observed {actual}') from error
                if seen == path:
                    actual.append(protocol)
                if seen == marker:
                    break
            if actual != [expected]:
                raise RuntimeError(f'{step} used {actual}, expected {expected}')
            if expected == 'h3':
                time.sleep(0.5)  # let the server close the connection
            print(f'PASS {step} ({expected})', flush=True)


class HTTP(BaseHTTPRequestHandler):
    def handle(self):
        try:
            super().handle()
        except (BrokenPipeError, ConnectionResetError):
            # An unused TLS preconnection can close before the first GET.
            if hasattr(self, 'raw_requestline'):
                raise

    def setup(self):
        self.request.settimeout(10)
        # Serve both protocols on a single port to observe internal upgrades.
        if self.request.recv(1, socket.MSG_PEEK) == b'\x16':
            self.request = self.server.context.wrap_socket(self.request, server_side=True)
        super().setup()

    def do_GET(self):
        protocol = 'https' if isinstance(self.request, ssl.SSLSocket) else 'http'
        headers, body = self.server.site.reply(self.path, protocol)
        self.send_response(200)
        for key, value in headers.items():
            self.send_header(key, value)
        self.send_header('Connection', 'close')
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class H3(QuicConnectionProtocol):
    def __init__(self, *args, site, **kwargs):
        super().__init__(*args, **kwargs)
        self.http = H3Connection(self._quic)
        self.site = site

    def quic_event_received(self, event):
        for item in self.http.handle_event(event):
            if isinstance(item, HeadersReceived):
                path = dict(item.headers)[b':path'].decode()
                headers, body = self.site.reply(path, 'h3')
                fields = [(key.lower().encode(), val.encode()) for key, val in headers.items()]
                self.http.send_headers(item.stream_id, [(b':status', b'200')] + fields)
                self.http.send_data(item.stream_id, body, end_stream=True)
                self.transmit()
                # Do not let a live connection stand in for a saved preference.
                asyncio.get_running_loop().call_later(0.2, self.close)


def exercise(guest, url, site):
    with browser(guest, url, 'upgrade', https_first=True) as call:
        site.visit(call, window(call), 'upgrade', 'https-first', 'http', 'https')
    guest("grep 'compliant: 2 SCTs, embedded 2 logs/2 operators' /Data/upgrade.log", check=True)

    # Turn off opportunistic upgrades so the HSTS controls measure only HSTS.
    with browser(guest, url, 'transport') as call:
        normal = window(call)
        hsts = {'Strict-Transport-Security': 'max-age=600'}
        alt = {'Alt-Svc': f'h3=":{site.port}"; ma=600'}

        def visit(*args, **options):
            site.visit(call, normal, *args, **options)

        visit('hsts', 'plain', 'http', 'http')
        visit('hsts', 'third-party-set', 'https', 'https', hsts, frame='first')
        visit('hsts', 'other-site', 'http', 'http', frame='second')
        visit('hsts', 'after-third-party-set', 'http', 'http')
        visit('hsts', 'first-party-set', 'https', 'https', hsts)
        visit('hsts', 'first-party-upgraded', 'http', 'https')
        visit('alt', 'offer', 'https', 'https', alt)
        visit('alt', 'use', 'https', 'h3')
        visit('alt', 'embedded', 'https', 'https', frame='first')
        visit('third', 'iframe-offer', 'https', 'https', alt, frame='first')
        visit('third', 'iframe-use', 'https', 'h3', frame='first')
        visit('third', 'iframe-cross-site', 'https', 'https', frame='second')
        visit('third', 'top-level', 'https', 'https')
        private = window(call, True)
        site.visit(call, private, 'hsts', 'private-plain', 'http', 'http')
        site.visit(call, private, 'alt', 'private-no-h3', 'https', 'https')
        visit('alt', 'still-h3', 'https', 'h3')
        visit('hsts', 'still-hsts', 'http', 'https')
        state = call('clear_data', {'what': ['history', 'site_data', 'cache']})
        for _ in range(60):
            if state['pending'] == 0:
                break
            time.sleep(1)
            state = call('clear_data')
        else:
            raise RuntimeError('Clearing site data did not finish')
        visit('hsts', 'cleared-hsts', 'http', 'http')
        visit('alt', 'cleared-alt', 'https', 'https')
        visit('third', 'cleared-third', 'https', 'https', frame='first')


async def transport(work, guest, url):
    site = Site()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(work / 'sites.pem', work / 'sites.key')
    with ThreadingHTTPServer((LOOPBACK, 0), HTTP) as server:
        server.site = site
        server.context = ctx
        site.port = server.server_port
        config = QuicConfiguration(is_client=False, alpn_protocols=H3_ALPN)
        config.load_cert_chain(work / 'sites.pem', work / 'sites.key')
        quic = await serve(LOOPBACK, site.port, configuration=config,
                           create_protocol=lambda *a, **k: H3(*a, site=site, **k))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            await asyncio.to_thread(exercise, guest, url, site)
        finally:
            quic.close()
            server.shutdown()


def test_transport(work, guest, url):
    os.environ['no_proxy'] = LOOPBACK
    prepare(guest, work)
    asyncio.run(transport(work, guest, url))
    socks(guest, url)


def socks(guest, url):
    # Slirp makes both direct and proxied traffic appear to come from host
    # loopback. Give only the proxy the real port. Any direct request lands
    # on a separate listener and fails the test, even if a retry succeeds.
    direct = []
    with ExitStack() as stack:
        def listen(kind, handler, port=0):
            server = stack.enter_context(kind((LOOPBACK, port), handler))
            server.daemon_threads = True
            threading.Thread(target=server.serve_forever, daemon=True).start()
            stack.callback(server.shutdown)
            return server.server_address

        def unexpected(request, peer, server):
            direct.append(server.server_address[1])

        target = listen(ThreadingHTTPServer, fixture.Origin)
        _, port = listen(socketserver.ThreadingTCPServer, unexpected)
        # The existing page uses the origin's port + 3 and + 4 for STUN
        # (including TURN/TCP) and QUIC respectively.
        listen(socketserver.ThreadingTCPServer, unexpected, port + 3)
        for extra in (3, 4):
            listen(socketserver.ThreadingUDPServer, unexpected, port + extra)

        def destination(host, requested):
            if (host, requested) != (HOST, port):
                raise OSError('Only the local test origin is available')
            return target

        def proxy(sock, peer, server):
            fixture.socks_client(sock, peer[0], destination)

        _, proxy_port = listen(socketserver.ThreadingTCPServer, proxy)
        fixture.OPTIONS = SimpleNamespace(address=HOST, port=port, certificate_sha256='')
        network = fixture.profile('socks-local')['network']
        network['proxy']['socks'] = f'{HOST}:{proxy_port}'
        names = set(re.findall(r'[a-z]+\.probe\.test', fixture.probe_page('vm', True)))
        hosts(guest, names | {'page.probe.test'})
        profile = dict(version=1, tabs=[], selected=0, bookmarks=[], history=[], network=network)
        guest('mkdir /Data/socks && cat > /Data/socks/profile.json', input=json.dumps(profile).encode(), check=True)

        with browser(guest, url, 'socks') as call:
            for kind in ('normal', 'private'):
                key = window(call, kind == 'private')
                start = len(fixture.EVENTS)
                page = f'http://page.probe.test:{port}/probe.html?run={kind}&names=1'
                with tab(call, key, page):
                    for _ in range(120):
                        if any(e['kind'] == 'page' and e['run'] == kind for e in fixture.EVENTS[start:]):
                            break
                        time.sleep(0.5)
                    else:
                        raise RuntimeError(f'{kind} SOCKS page did not finish, direct ports {direct}')
                check_socks(kind, port, fixture.EVENTS[start:], direct)
        if direct:
            raise RuntimeError(f'Unexpected direct traffic to ports {direct}')


def check_socks(kind, port, events, direct):
    paths = {e['path'].rsplit('/', 1)[1] for e in events if e['kind'] == 'origin'
             and e['path'].startswith(f'/r/{kind}/')}
    required = {'frame.html', 'frame-destination', 'img.png', 'css.css', 'script.js', 'font.woff',
                'audio.wav', 'video.wav', 'fetch', 'xhr', 'beacon', 'ws', 'sse'}
    if missing := required - paths:
        raise RuntimeError(f'{kind} missing requests {sorted(missing)}')
    if 'ping' in paths:
        raise RuntimeError(f'{kind} sent a hyperlink audit ping')
    results = next(e['results'] for e in events if e['kind'] == 'page' and e['run'] == kind)
    if results.get('websocket') != 'echo hi' or results.get('eventsource') != 'event hello':
        raise RuntimeError(f'{kind} did not receive the WebSocket and EventSource responses')
    rtc = results.get('webrtc')
    if isinstance(rtc, dict) and rtc['candidates']:
        raise RuntimeError(f'{kind} exposed a WebRTC candidate with a SOCKS proxy')
    if direct:
        raise RuntimeError(f'Unexpected direct traffic to ports {direct}')
    if not any(e['kind'] == 'proxy' and e['proxy'] == 'socks' and not e['name']
               and e['target'] == f'{HOST}:{port}' for e in events):
        raise RuntimeError(f'{kind} did not resolve the origin locally')
    print(f'PASS {kind} SOCKS5 with local names ({len(paths)} paths, no ping or direct traffic)', flush=True)
