#!/usr/bin/env python3
"""Run the Firefox content-helper fixture on the packages from this build."""
import argparse
import functools
import http.server
import json
import os
from pathlib import Path
import queue
import shutil
import signal
import socket
import subprocess
import tempfile
import threading
import time

HERE = Path(__file__).resolve().parent
FIXTURE = HERE.parents[1] / 'tests/fixtures/extensions/content-helpers'


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_POST(self):
        if self.path != '/results':
            self.send_error(404)
            return
        data = self.rfile.read(int(self.headers['Content-Length']))
        self.send_response(204)
        self.end_headers()
        self.server.results.put(data)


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


def run(vm, work, packages, server):
    for name in ('disk.raw', 'data.raw', 'id_ed25519'):
        (work / name).symlink_to((vm / name).resolve(strict=True))
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = str(sock.getsockname()[1])
    env = dict(os.environ, SUMMIT_HAIKU_VM=str(work), SUMMIT_HAIKU_VM_PORT=port,
               SUMMIT_VM_SNAPSHOT='1')
    origin = f'http://10.0.2.2:{server.server_port}'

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
        # Install in the disposable overlay so the loader and WebProcess both
        # use the build under test. The VM already has the package dependencies.
        guest('pkgman install -y -R /Data/summit_webkit.hpkg /Data/summit.hpkg', check=True)
        guest(f'EXT106_ORIGIN={origin} sh -s /Data/test-profile',
              input=(FIXTURE / 'setup-profile.sh').read_bytes(), check=True)
        guest('SUMMIT_EXTENSION_DEVELOPER_MODE=1 /boot/system/apps/Summit --testing '
              f'--profile /Data/test-profile "{origin}/ext106/page.html?ci" '
              '</dev/null >/Data/handshake.log 2>&1 &', check=True)
        try:
            check(server.results.get(timeout=150), origin)
        except queue.Empty:
            guest('tail -40 /Data/handshake.log')
            raise SystemExit('No extension handshake result')
    finally:
        os.kill(pid, signal.SIGTERM)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('vm', type=Path)
    parser.add_argument('package_list', type=Path)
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
        site = work / 'site'
        shutil.copytree(FIXTURE, site / 'ext106')
        manifest = site / 'ext106/ext/manifest.json'
        config = json.loads(manifest.read_text())
        config['content_scripts'][0]['matches'] = ['http://10.0.2.2/ext106/*']
        manifest.write_text(json.dumps(config))
        handler = functools.partial(Handler, directory=site)
        with http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
            server.results = queue.Queue()
            threading.Thread(target=server.serve_forever, daemon=True).start()
            run(args.vm, work, packages, server)


if __name__ == '__main__':
    main()
