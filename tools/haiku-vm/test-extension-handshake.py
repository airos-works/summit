#!/usr/bin/env python3
"""Check the extension handshake and privacy defaults on the packages from this build."""
import argparse
from contextlib import contextmanager
import functools
import http.client
import http.server
import json
import os
from pathlib import Path
import queue
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request

HERE = Path(__file__).resolve().parent
FIXTURE = HERE.parents[1] / 'tests/fixtures/extensions/content-helpers'


def loopback_port():
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        return sock.getsockname()[1]


@contextmanager
def mcp_forward(env):
    # The VM and the runner both listen only on loopback. Pass the disposable
    # token through stdin, including when starting Summit, so CI never logs it.
    port = loopback_port()
    forward = f'127.0.0.1:{port}:127.0.0.1:7828'
    with tempfile.TemporaryFile() as said:
        tunnel = subprocess.Popen([HERE / 'ssh.sh', '-N', '-o', 'ExitOnForwardFailure=yes', '-L', forward],
                                  stdin=subprocess.DEVNULL, stderr=said, env=env)
        try:
            deadline = time.monotonic() + 30
            while True:
                if tunnel.poll() is not None or time.monotonic() >= deadline:
                    raise SystemExit('Cannot reach Summit in the test VM')
                try:
                    with socket.create_connection(('127.0.0.1', port), timeout=1):
                        break
                except OSError:
                    time.sleep(0.2)
            yield f'http://127.0.0.1:{port}/mcp', said
        finally:
            tunnel.terminate()
            tunnel.wait(timeout=10)
            os.lseek(said.fileno(), 0, os.SEEK_SET)
            sys.stderr.write(said.read().decode(errors='replace'))


def refusals(said):
    # What ssh writes when nothing listens on the port in the VM.
    return os.pread(said.fileno(), 1 << 20, 0).count(b'open failed')


def wait_for_summit(url, said):
    # ssh takes a connection also while nothing listens in the VM yet, and then
    # closes it. Any answer over HTTP, a refusal too, is Summit's own. Each try
    # without one is printed. A connection that Summit took and closed without
    # an answer is a fault, not a reason to ask again.
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    start = time.monotonic()
    while True:
        refused = refusals(said)
        try:
            opener.open(url, timeout=30).close()
            return
        except urllib.error.HTTPError as answer:
            answer.close()
            return
        except (OSError, http.client.HTTPException) as error:
            waited = time.monotonic() - start
            # ssh writes its line before it closes the connection.
            listening = refusals(said) == refused
            print(f'No answer from Summit after {waited:.1f} s ({time.strftime("%H:%M:%S", time.gmtime())} UTC, '
                  f'{"connection taken" if listening else "not listening"}): {type(error).__name__}: {error}', flush=True)
            if listening:
                raise SystemExit('Summit took a connection and did not answer')
            if waited >= 90:
                raise SystemExit('Summit does not listen in the test VM')
        time.sleep(0.5)


def show_state(env):
    # Whether Summit still runs, and what it and the system wrote.
    print('State of the test VM:', flush=True)
    try:
        subprocess.run([HERE / 'ssh.sh', 'date; ps | grep -i summit; echo "== handshake.log"; tail -100 /Data/handshake.log; '
                        'echo "== syslog"; grep -av sshd /var/log/syslog | tail -80'],
                       stdin=subprocess.DEVNULL, env=env, timeout=60)
    except subprocess.TimeoutExpired:
        print('The test VM does not answer', flush=True)


def privacy(env, token):
    try:
        with mcp_forward(env) as (url, said):
            wait_for_summit(url, said)
            for kind in ('normal', 'private'):
                print(f'Testing privacy defaults in a {kind} window', flush=True)
                command = [sys.executable, HERE.parent / 'privacy-selftest.py', '--require-all',
                           '--url', url, '--token', '-']
                if kind == 'private':
                    command.append('--private')
                subprocess.run(command, input=token, env=dict(env, no_proxy='127.0.0.1'),
                               timeout=150, check=True)
    except (SystemExit, subprocess.SubprocessError):
        show_state(env)
        raise


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path == '/ext106/page.html?ci':
            self.server.navigation = self.headers
        super().do_GET()

    def do_POST(self):
        if self.path != '/results':
            self.send_error(404)
            return
        data = self.rfile.read(int(self.headers['Content-Length']))
        self.send_response(204)
        self.end_headers()
        self.server.results.put((data, self.headers))


def check_headers(method, headers):
    # curl 8.24 takes a snapshot of each list at setopt. Setting it after
    # just the first field dropped the others, including Sec-GPC (#492).
    if (headers is None or headers.get_all('Sec-GPC') != ['1']
            or not headers.get('User-Agent') or not headers.get('Accept-Language')):
        raise SystemExit(f'{method} did not send the expected privacy and browser headers')


def check(data, origin):
    result = json.loads(data)
    page, content = result['page'], result['content']
    expected = {
        'handshake': True, 'handshakePageObjects': True, 'unrelatedProxyRejected': True,
        'cloneIsPageObject': True, 'cloneFn': 'cloned function called',
        'nodeIsPageWrapper': True, 'plainDetail (no cloneInto)': 'null',
    }
    failures = [name for name, value in expected.items() if page.get(name) != value]
    if not content.get('handshakeIdentity'):
        failures.append('handshakeIdentity')
    if json.loads(page['initDetail']) != {'validated': True, 'origin': origin}:
        failures.append('initDetail')
    if failures:
        raise SystemExit(f"Failed {', '.join(failures)}\n{data.decode()}")
    print('PASS: cloned event detail, object identity, page prototypes and isolation')


def run(vm, work, packages, server=None):
    for name in ('disk.raw', 'data.raw', 'id_ed25519'):
        (work / name).symlink_to((vm / name).resolve(strict=True))
    port = str(loopback_port())
    env = dict(os.environ, SUMMIT_HAIKU_VM=str(work), SUMMIT_HAIKU_VM_PORT=port,
               SUMMIT_VM_SNAPSHOT='1')

    def guest(command, **options):
        return subprocess.run([HERE / 'ssh.sh', command], env=env, timeout=180, **options)

    subprocess.run([HERE / 'run-stock-vm.sh', work, port], env=env, check=True)
    pid = int((work / 'qemu.pid').read_text())
    try:
        deadline = time.monotonic() + 180
        while guest('test -d /Data', capture_output=True).returncode:
            if time.monotonic() >= deadline:
                raise SystemExit('Haiku guest did not boot')
            time.sleep(2)
        for name, path in packages.items():
            with path.open('rb') as package:
                guest(f'cat > /Data/{name}.hpkg', stdin=package, check=True)
        # The stock boot volume has about 139 MiB free. pkgman cleanup
        # retains old states, including an 80 MiB copy of Summit WebKit.
        # Drop only those inactive packages in this disposable snapshot.
        guest('rm -f /boot/system/packages/administrative/state_*/summit_webkit-[0-9]*.hpkg',
              check=True)
        # Install in the disposable overlay so the loader and WebProcess both
        # use the build under test. The VM already has the package dependencies.
        guest('pkgman install -y -R /Data/summit_webkit.hpkg /Data/summit.hpkg', check=True)
        if server is None:
            # Optional lab. Only this disposable snapshot ever receives the
            # .test root, the test CT list or the hosts file entries.
            sys.path.insert(0, str(HERE.parents[1] / 'tests/privacy-proxy'))
            from vm_transport import test_transport
            with mcp_forward(env) as (url, _):
                test_transport(work, guest, url)
            return
        origin = f'http://10.0.2.2:{server.server_port}'
        guest(f'EXT106_ORIGIN={origin} sh -s /Data/test-profile',
              input=(FIXTURE / 'setup-profile.sh').read_bytes(), check=True)
        token = (secrets.token_hex(32) + '\n').encode()
        guest('read -r SUMMIT_MCP_TOKEN && export SUMMIT_MCP_TOKEN || exit 1\n'
              'SUMMIT_MCP=1 SUMMIT_MCP_LOCAL=1 SUMMIT_MCP_PRIVATE=1 SUMMIT_MCP_PORT=7828 '
              'SUMMIT_EXTENSION_DEVELOPER_MODE=1 /boot/system/apps/Summit --testing '
              f'--profile /Data/test-profile "{origin}/ext106/page.html?ci" '
              '</dev/null >/Data/handshake.log 2>&1 &', input=token, check=True)
        try:
            data, headers = server.results.get(timeout=150)
            check(data, origin)
            check_headers('GET', server.navigation)
            check_headers('POST', headers)
        except queue.Empty:
            guest('tail -40 /Data/handshake.log')
            raise SystemExit('No extension handshake result')
        privacy(env, token)
    finally:
        os.kill(pid, signal.SIGTERM)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('vm', type=Path)
    parser.add_argument('package_list', type=Path)
    parser.add_argument('--transport', action='store_true',
                        help='run the HTTPS, HSTS, HTTP/3 and local SOCKS lab instead (requires aioquic)')
    args = parser.parse_args()
    paths = [Path(line) for line in args.package_list.read_text().splitlines()]
    packages = {}
    for name in ('summit', 'summit_webkit'):
        matches = [p for p in paths if p.match(f'{name}-[0-9]*-x86_64.hpkg')]
        if len(matches) != 1:
            raise SystemExit(f'Expected one x86_64 {name} package, got {matches}')
        packages[name] = matches[0]
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        if args.transport:
            run(args.vm, work, packages)
            return
        site = work / 'site'
        shutil.copytree(FIXTURE, site / 'ext106')
        manifest = site / 'ext106/ext/manifest.json'
        config = json.loads(manifest.read_text())
        config['content_scripts'][0]['matches'] = ['http://10.0.2.2/ext106/*']
        manifest.write_text(json.dumps(config))
        handler = functools.partial(Handler, directory=site)
        with http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
            server.results = queue.Queue()
            server.navigation = None
            threading.Thread(target=server.serve_forever, daemon=True).start()
            run(args.vm, work, packages, server)


if __name__ == '__main__':
    main()
