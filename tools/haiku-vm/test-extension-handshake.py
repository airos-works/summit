#!/usr/bin/env python3
"""Check the extension handshake and privacy defaults on the packages from this build.

With --before, first an update: a profile that the packages of the release
before made is opened by this build's, which must quit, and start again with it.
VM_DIR is made by make-stock-vm.sh, from a stock Haiku or an air/OS image."""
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


def summits_part(env):
    # Why a connection closed without an answer is Summit's fault, or None. It
    # notes each connection that it loses itself (McpHttp.cpp, NoteDropped).
    look = subprocess.run([HERE / 'ssh.sh', 'ps | grep -q "[a]pps/Summit --testing" || echo "Summit does not run"; '
                           'grep "connection lost while\\|server stopped" /Data/handshake.log; '
                           'test -s /Data/handshake.log && echo complete'],
                          stdin=subprocess.DEVNULL, capture_output=True, text=True, env=env, timeout=60)
    lines = look.stdout.splitlines()
    if lines == ['complete']:
        return None
    return '; '.join(line for line in lines if line != 'complete') or "Summit's log cannot be read"


class Repeats:
    # Haiku's local TCP sometimes loses a new connection before the server's
    # accept() sees it: a small server and client in the VM show it too, without
    # Summit and without ssh. Only such a connection is tried again, each is
    # printed, and never more than LIMIT in a row.
    LIMIT = 5

    def __init__(self, env):
        self.env = env
        self.count = 0

    def lost(self, what):
        self.count += 1
        fault = summits_part(self.env)
        print(f'{what} got no answer ({time.strftime("%H:%M:%S", time.gmtime())} UTC, {self.count} in a row): '
              f'{fault or "Summit runs and noted no lost connection"}', flush=True)
        if fault:
            raise SystemExit('Summit took a connection and did not answer: ' + fault)
        if self.count > self.LIMIT:
            raise SystemExit(f'{self.count} connections in a row got no answer')


def wait_for_summit(url, said, env):
    # ssh takes a connection also while nothing listens in the VM yet, and then
    # closes it. Any answer over HTTP, a refusal too, is Summit's own. Each try
    # without one is printed.
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    start = time.monotonic()
    repeats = Repeats(env)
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
                # A URLError has the fault of the sending half in its reason.
                if not isinstance(getattr(error, 'reason', error), ConnectionError):
                    raise SystemExit('Summit took a connection and did not answer in time')
                repeats.lost('A new connection')
            elif waited >= 90:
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
            wait_for_summit(url, said, env)
            for kind in ('normal', 'private'):
                print(f'Testing privacy defaults in a {kind} window', flush=True)
                command = [sys.executable, HERE.parent / 'privacy-selftest.py', '--require-all',
                           '--url', url, '--token', '-']
                if kind == 'private':
                    command.append('--private')
                repeats = Repeats(env)
                while True:
                    refused = refusals(said)
                    done = subprocess.run(command, input=token, env=env, timeout=150)
                    # 3: its first request got no answer, so nothing has started.
                    if done.returncode != 3:
                        done.check_returncode()
                        break
                    if refusals(said) != refused:
                        raise SystemExit('Summit does not listen in the test VM any more')
                    repeats.lost('The first request')
                    time.sleep(0.5)
            if fault := summits_part(env):
                raise SystemExit('Summit lost a connection: ' + fault)
    except (SystemExit, subprocess.SubprocessError):
        show_state(env)
        raise


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path == '/ext106/page.html?ci':
            self.server.navigation = self.headers
        super().do_GET()

    def do_POST(self):
        answers = {'/results': self.server.results, '/kept': self.server.kept}.get(self.path)
        if answers is None:
            self.send_error(404)
            return
        data = self.rfile.read(int(self.headers['Content-Length']))
        self.send_response(204)
        self.end_headers()
        answers.put((data, self.headers))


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


def install(guest, packages):
    for name, path in packages.items():
        with path.open('rb') as package:
            guest(f'cat > /Data/{name}.hpkg', stdin=package, check=True)
    # The stock boot volume has about 139 MiB free. pkgman cleanup
    # retains old states, including an 80 MiB copy of Summit WebKit.
    # Drop only those inactive packages in this disposable snapshot.
    guest('rm -f /boot/system/packages/administrative/state_*/summit_webkit-[0-9]*.hpkg',
          check=True)
    # Stay offline when the image has everything. A new build can require
    # a newer library (e.g. Brotli) than the image's repository cache lists.
    # Let pkgman resolve it with the same local packages after a refresh.
    files = '/Data/summit_webkit.hpkg /Data/summit.hpkg'
    result = guest(f'pkgman install -y -R {files}', stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(result.stdout.decode(errors='replace'), end='', flush=True)
    if result.returncode == 1 and b'nothing provides ' in result.stdout:
        guest(f'pkgman install -y {files}', check=True)
    else:
        result.check_returncode()


def start(guest, token, profile, address, log):
    guest('read -r SUMMIT_MCP_TOKEN && export SUMMIT_MCP_TOKEN || exit 1\n'
          'SUMMIT_MCP=1 SUMMIT_MCP_LOCAL=1 SUMMIT_MCP_PRIVATE=1 SUMMIT_MCP_PORT=7828 '
          'SUMMIT_EXTENSION_DEVELOPER_MODE=1 /boot/system/apps/Summit --testing '
          f'--profile {profile} "{address}" </dev/null >>{log} 2>&1 &', input=token, check=True)


def update(guest, server, origin, token, before, packages):
    profile, log, value = '/Data/update-profile', '/Data/update.log', secrets.token_hex(8)

    def opened(query, what):
        start(guest, token, profile, f'{origin}/update/keep.html{query}', log)
        try:
            data, _ = server.kept.get(timeout=150)
        except queue.Empty:
            raise SystemExit(f'{what}: the page did not load')
        if json.loads(data) != {'cookie': value, 'localStorage': value, 'indexedDB': value}:
            raise SystemExit(f'{what}: the site has {data.decode()}, not {value}')
        print(f'PASS: {what}', flush=True)

    def quit():
        guest('hey Summit quit >/dev/null; for n in $(seq 60); do '
              'ps | grep -q "[a]pps/Summit --testing" || exit 0; sleep 1; done; exit 1', check=True)
        while not server.kept.empty():
            server.kept.get()

    try:
        print('Testing an update of the release before', flush=True)
        install(guest, before)
        guest(f'EXT106_ORIGIN={origin} sh -s {profile}', input=(FIXTURE / 'setup-profile.sh').read_bytes(), check=True)
        opened(f'?set={value}', 'a profile of the release before')
        quit()
        install(guest, packages)
        opened('', 'the same profile after the update')
        quit()
        opened('?next', 'the same profile after quitting and starting again')
        data, _ = server.results.get(timeout=150)
        check(data, origin)
        quit()
        while not server.results.empty():
            server.results.get()
    except (SystemExit, queue.Empty, subprocess.SubprocessError):
        guest(f'ps | grep -i summit; tail -60 {log}')
        raise


def run(vm, work, packages, server=None, before=None, haiku=None):
    for name in ('disk.raw', 'data.raw', 'id_ed25519'):
        (work / name).symlink_to((vm / name).resolve(strict=True))
    if haiku:
        # Another Haiku than the image's, in a copy that goes with this run.
        (work / 'disk.raw').unlink()
        subprocess.run(['cp', '--sparse=always', '--reflink=auto', (vm / 'disk.raw').resolve(strict=True),
                        work / 'disk.raw'], check=True)
        if subprocess.run([HERE / 'swap-haiku.sh', work / 'disk.raw', haiku]).returncode:
            raise SystemExit(f'The test machine could not be given the Haiku of {haiku}')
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
                raise SystemExit(f'The test machine does not boot with the Haiku of {haiku} in place of its image\'s'
                                 if haiku else 'Haiku guest did not boot')
            time.sleep(2)
        guest('uname -a')
        if server is not None:
            origin = f'http://10.0.2.2:{server.server_port}'
            token = (secrets.token_hex(32) + '\n').encode()
        if before:
            update(guest, server, origin, token, before, packages)
        else:
            install(guest, packages)
        if server is None:
            # Optional lab. Only this disposable snapshot ever receives the
            # .test root, the test CT list or the hosts file entries.
            sys.path.insert(0, str(HERE.parents[1] / 'tests/privacy-proxy'))
            from vm_transport import test_transport
            with mcp_forward(env) as (url, _):
                test_transport(work, guest, url)
            return
        guest(f'EXT106_ORIGIN={origin} sh -s /Data/test-profile',
              input=(FIXTURE / 'setup-profile.sh').read_bytes(), check=True)
        start(guest, token, '/Data/test-profile', f'{origin}/ext106/page.html?ci', '/Data/handshake.log')
        try:
            data, headers = server.results.get(timeout=150)
            check(data, origin)
            check_headers('GET', server.navigation)
            check_headers('POST', headers)
        except queue.Empty:
            guest('tail -40 /Data/handshake.log')
            raise SystemExit('No extension handshake result')
        # Exercise another page in the same installed browser and profile.
        sys.path.insert(0, str(HERE.parents[1] / 'tests/browser'))
        sys.path.insert(0, str(HERE.parent))
        import webcheck
        import paint
        from vm import QMP
        webcheck.run(lambda url: start(guest, token, '/Data/test-profile', url, '/Data/handshake.log'),
                     host='10.0.2.2')
        screen = QMP(work / 'qmp.sock')

        def capture():
            target = work / 'screen.ppm'
            screen.command('screendump', filename=str(target), format='ppm')
            return paint.ppm(target.read_bytes())

        try:
            paint.check(capture, screen.click)
        finally:
            screen.file.close()
            screen.socket.close()
        privacy(env, token)
    finally:
        os.kill(pid, signal.SIGTERM)


def pair(paths, where):
    packages = {}
    for name in ('summit', 'summit_webkit'):
        matches = [p for p in paths if p.match(f'{name}-[0-9]*-x86_64.hpkg')]
        if len(matches) != 1:
            raise SystemExit(f'Expected one x86_64 {name} package in {where}, got {matches}')
        packages[name] = matches[0]
    return packages


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('vm', type=Path)
    parser.add_argument('package_list', type=Path)
    parser.add_argument('--transport', action='store_true',
                        help='run the HTTPS, HSTS, HTTP/3 and local SOCKS lab instead (requires aioquic)')
    parser.add_argument('--before', type=Path, metavar='DIR',
                        help='packages of the release before: also check that a profile survives the update')
    parser.add_argument('--haiku', type=Path, metavar='HAIKU.hpkg',
                        help="run on this build of the Haiku system package, not the image's (swap-haiku.sh: needs TOOLS)")
    args = parser.parse_args()
    if args.transport and (args.before or args.haiku):
        parser.error('--before and --haiku are not part of the --transport lab')
    packages = pair([Path(line) for line in args.package_list.read_text().splitlines()], args.package_list)
    before = pair(list(args.before.iterdir()), args.before) if args.before else None
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        if args.transport:
            run(args.vm, work, packages)
            return
        site = work / 'site'
        shutil.copytree(FIXTURE, site / 'ext106')
        shutil.copytree(HERE.parents[1] / 'tests/fixtures/update-profile', site / 'update')
        manifest = site / 'ext106/ext/manifest.json'
        config = json.loads(manifest.read_text())
        config['content_scripts'][0]['matches'] = ['http://10.0.2.2/ext106/*']
        manifest.write_text(json.dumps(config))
        handler = functools.partial(Handler, directory=site)
        with http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
            server.results = queue.Queue()
            server.kept = queue.Queue()
            server.navigation = None
            threading.Thread(target=server.serve_forever, daemon=True).start()
            run(args.vm, work, packages, server, before, args.haiku)


if __name__ == '__main__':
    main()
