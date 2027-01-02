#!/usr/bin/env python3
"""Run the debug application's isolated WebKit check on Mac, iPhone and iPad."""
import argparse
import base64
import html
from contextlib import contextmanager
import tempfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import re
import time
from pathlib import Path
import subprocess
from threading import Event, Thread

ROOT = Path(__file__).resolve().parents[2]


def encrypted_video(sample):
    # This specific one-second fragmented file contains two half-second moofs.
    header = sample.index(b'moof') - 4
    end = sample.index(b'mfra') - 4
    key = os.urandom(16)
    segment = subprocess.check_output(
        ['openssl', 'enc', '-aes-128-cbc', '-nosalt', '-K', key.hex(), '-iv', '00' * 16],
        input=sample[header:end])
    license_key = dict(kty='oct', alg='A128KW', kid='summit', k=base64.b64encode(key).decode('ascii'))
    playlist = b'''#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:1
#EXT-X-PLAYLIST-TYPE:VOD
#EXT-X-MAP:URI="init.mp4"
#EXT-X-KEY:METHOD=AES-128,URI="clearkey:summit",IV=0x00000000000000000000000000000000
#EXTINF:1.0,
red.m4s
#EXT-X-ENDLIST
'''
    return {
        '/media': ('text/html', (ROOT / 'tests/apple/encrypted.html').read_bytes()),
        '/red.m3u8': ('application/vnd.apple.mpegurl', playlist),
        '/init.mp4': ('video/mp4', sample[:header]),
        '/red.m4s': ('video/mp4', segment),
        '/license/summit': ('application/json', json.dumps(dict(keys=[license_key])).encode()),
    }


class Fixture(BaseHTTPRequestHandler):
    """Observe what the networking process sends on a real navigation."""
    def do_POST(self):
        if self.path not in ('/submit', '/viewport', '/container-check') or self.headers.get('Content-Length') != '10' or self.rfile.read(10) != b'item=apple':
            self.send_error(400)
            return
        if self.path == '/container-check':
            self.server.container_posts += 1
            body = b'<!doctype html><title>Container POST</title>'
        elif self.path == '/viewport':
            self.server.viewport_posts += 1
            body = b'<!doctype html><title>Viewport form result</title>'
        else:
            self.server.posts += 1
            body = f'<!doctype html><title>Received {self.server.posts}</title>'.encode()
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        cookie = 'summit_smoke=present'
        title = 'Present' if cookie in self.headers.get('Cookie', '') else 'Absent'
        if self.path == '/set':
            title = 'Set'
        body = f'<!doctype html><title>{title}</title><h1>{title}</h1>'.encode()
        if self.path == '/container-form':
            body = (b'<!doctype html><title>Container form</title><form method="POST" action="/container-check">'
                    b'<input name="item" value="apple"></form>')
        if self.path == '/form':
            body = (b'<!doctype html><title>Test form</title><form method="POST" action="/submit">'
                    b'<input name="item" value="apple"><button>Submit</button></form>')
        if self.path == '/viewport':
            agent = html.escape(self.headers.get('User-Agent', ''))
            body = (f'<!doctype html><title>Viewport</title><p>{agent}</p>'
                    '<form method="POST"><input name="item" value="apple"></form>').encode()
        if self.path == '/appearance':
            body = b'''<!doctype html><title>Appearance</title>
                <meta name="viewport" content="width=device-width">
                <script>
                const event = new Event('copy', {cancelable:true});
                event.preventDefault();
                document.documentElement.dataset.cancelled = String(event.defaultPrevented);
                document.documentElement.dataset.early = getComputedStyle(document.documentElement)
                    .getPropertyValue('--summit-test').trim();
                </script>
                <header style="position:fixed;top:0;left:0;width:100%;height:40px">Trail Map</header>
                <p style="margin-top:60px">Trail notes</p>
                <canvas width="10" height="10"></canvas><video></video><img alt="map">'''
        if self.path == '/find':
            body = b'''<!doctype html><title>On the trail</title>
                <h1>North Ridge</h1><p>South ridge</p><p hidden>Hidden ridge</p>'''
        if self.path == '/print':
            body = b'''<!doctype html><title>Trip / Plan</title>
                <style>@page { size: letter landscape }
                @media print { nav { display: none } article { break-before: page } }</style>
                <script>window.print();window.print()</script>
                <nav>ScreenOnly</nav><h1>North</h1><article>South</article>'''
        if self.path.startswith('/tile/') and self.path[6:] in ('1', '2', '3', '4'):
            title = 'Page ' + self.path[6:]
            body = f'<!doctype html><title>{title}</title><h1>{title}</h1>'.encode()
        if self.path in ('/history/1', '/history/2', '/history/3'):
            body = ('<!doctype html><meta name="viewport" content="width=device-width">'
                    f'<title>History {self.path[-1]}</title><textarea></textarea><div style="height:5000px"></div>').encode()
        mime, body = self.server.media.get(self.path, ('text/html', body))
        if self.path == '/live/start':
            body = b'<!doctype html><title>Folder account</title>'
        if self.path == '/live/redirect':
            self.send_response(302)
            self.send_header('Location', '/live/start')
            self.end_headers()
            return
        if self.path == '/live/large':
            self.send_response(200)
            self.send_header('Content-Length', str(2 * 1024 * 1024 + 1))
            self.end_headers()
            return
        if self.path in ('/live/github', '/live/gitlab'):
            if self.headers.get('Accept') != 'application/json' or self.headers.get('Referer'):
                self.send_error(400)
                return
            if 'live_fixture=regular' not in self.headers.get('Cookie', ''):
                self.send_response(401)
                self.end_headers()
                return
            mime = 'application/json'
            if self.path == '/live/github':
                body = (b'{"payload":{"results":[{"number":41,"hl_title":"Restore the sidebar after reopening a window",'
                        b'"repo":{"repository":{"owner_login":"trail","name":"browser"}},"state":"draft","num_comments":3},'
                        b'{"number":39,"hl_title":"Improve contrast in Reader",'
                        b'"repo":{"repository":{"owner_login":"trail","name":"browser"}},"state":"open"}],'
                        b'"logged_in":true,"result_count":5}}')
            else:
                body = (b'[{"web_url":"https://forge.test/team/web/-/issues/12","title":"Remember zoom",'
                        b'"state":"opened","references":{"full":"team/web#12"}}]')
        if self.path == '/feed-offer':
            body = (b'<!doctype html><title>Trail News</title>'
                    b'<link rel="alternate" type="application/rss+xml" href="/trail.rss" title="Trail news">'
                    b'<link rel="alternate" type="application/rss+xml" href="/trail.rss">'
                    b'<link rel="alternate" type="application/atom+xml" href="file:///private">'
                    b'<link rel="alternate" type="application/json" href="/data.json">')
        if self.path == '/trail.rss':
            if any(self.headers.get(key) for key in ('Cookie', 'Referer', 'Authorization')):
                self.send_error(403)
                return
            if self.headers.get('If-None-Match') == '"summit-trail"' and self.headers.get('If-Modified-Since'):
                self.send_response(304)
                self.end_headers()
                return
            mime = 'application/rss+xml'
            body = (b'<rss version="2.0"><channel><title>Trail News</title><ttl>120</ttl>'
                    b'<item><title>River crossing</title><link>https://trail.test/river</link>'
                    b'<description><![CDATA[<p>Take the north route.</p><script>document.title="bad"</script>]]>'
                    b'</description></item></channel></rss>')
        if self.path == '/search-offer':
            body = (b'<!doctype html><title>Site Search</title><link rel="search" '
                    b'type="application/opensearchdescription+xml" href="/engine.xml">'
                    b'<script>window.fetch = () => Promise.reject("page fetch")</script>')
        if self.path in ('/engine.xml', '/large.xml') and 'engine_session=active' in self.headers.get('Cookie', ''):
            mime = 'application/opensearchdescription+xml'
            body = (b'<OpenSearchDescription><ShortName>Summit Maps</ShortName>'
                    b'<Url type="text/html" template="https://maps.test/find?q={searchTerms}"/>'
                    b'</OpenSearchDescription>')
            if self.path == '/large.xml':
                body += b' ' * 65536
        if self.path in ('/control.js', '/ads/custom_ads.js'):
            mime, body = 'application/javascript', b'/* local script */'
        self.send_response(200)
        if self.path == '/live/start':
            self.send_header('Set-Cookie', 'live_fixture=regular; Path=/live/; HttpOnly; SameSite=Lax')
        if self.path == '/feed-offer':
            self.send_header('Set-Cookie', 'feed_session=active; Path=/; HttpOnly; SameSite=Lax')
        if self.path == '/trail.rss':
            self.send_header('ETag', '"summit-trail"')
            self.send_header('Last-Modified', 'Thu, 17 Dec 2026 12:00:00 GMT')
        if self.path == '/search-offer':
            self.send_header('Set-Cookie', 'engine_session=active; Path=/; HttpOnly; SameSite=Lax')
        if self.path == '/download':
            self.send_header('Content-Disposition', 'attachment; filename="summit-test.bin"')
            # A displayable response must still honor Content-Disposition.
            mime = 'text/html'
        if self.path == '/move-download':
            self.send_header('Content-Disposition', 'attachment; filename="moved.bin"')
            mime, body = 'application/octet-stream', b'Summit' * 8192
        if self.path == '/finish-move':
            self.server.moved.set()
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        if self.path == '/set':
            self.send_header('Set-Cookie', cookie + '; Path=/; HttpOnly; SameSite=Lax')
        self.end_headers()
        try:
            if self.path == '/move-download':
                # Hold the last bytes until the real download changes windows.
                self.wfile.write(body[:-6])
                self.wfile.flush()
                if not self.server.moved.wait(45):
                    return
                body = body[-6:]
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            # AVFoundation can cancel speculative segment requests on seek
            # or navigation. The browser still has to confirm playback.
            pass

    def log_message(self, *args):
        pass


def simulator(*args, **options):
    return subprocess.run(['xcrun', 'simctl', *args], check=True, **options)


@contextmanager
def drive(executable):
    if not executable:
        yield []
        return
    with tempfile.TemporaryDirectory(prefix='summit-webdav-') as directory:
        with subprocess.Popen([executable, directory], stdout=subprocess.PIPE, text=True) as server:
            try:
                url = server.stdout.readline().strip().rstrip('/')
                if not url.startswith('http://127.0.0.1:'):
                    raise RuntimeError('Failed to start the loopback WebDAV drive')
                yield ['-SummitSyncPort', str(int(url.rsplit(':', 1)[1]))]
            finally:
                server.terminate()


def crash_summary(folder, device, pid, started):
    """Only the current simulator launch, without paths, registers or user data."""
    for path in folder.glob('Summit-*.ips'):
        try:
            if path.is_symlink() or path.stat().st_mtime < started:
                continue
            with path.open() as stream:
                header = json.loads(stream.readline())
                if header.get('bundleID') != 'works.airos.summit':
                    continue
                report = json.load(stream)
            if report.get('pid') != pid or f'/Devices/{device}/' not in report.get('procPath', ''):
                continue
            exception = report.get('exception', {})
            termination = report.get('termination', {})
            reason = (f"Summit simulator termination: {exception.get('type', '?')} "
                      f"{exception.get('signal', '')} {termination.get('namespace', '?')} "
                      f"code={termination.get('code', '?')}")
            thread = next((t for t in report.get('threads', []) if t.get('triggered')), {})
            frames = report.get('lastExceptionBacktrace') or thread.get('frames', [])
            symbols = [frame['symbol'][:180] for frame in frames[:16] if frame.get('symbol')]
            return '\n'.join([reason, *symbols])
        except (OSError, ValueError, AttributeError, TypeError):
            # ReportCrash may still be writing. Keep the original test failure.
            continue
    return None


def report_interruption(device, output, started):
    # simctl launch --console can exit successfully after a terminated app.
    # Look for a matching Apple crash report only on hosted simulator jobs.
    if not device or os.environ.get('GITHUB_ACTIONS') != 'true':
        return
    match = re.search(r'^works\.airos\.summit: (\d+)$', output, re.MULTILINE)
    if not match:
        print('No Summit process ID from simctl', flush=True)
        return
    folder = Path.home() / 'Library/Logs/DiagnosticReports'
    for attempt in range(6):
        if attempt:
            time.sleep(1)
        summary = crash_summary(folder, device, int(match[1]), started)
        if summary:
            print(summary, flush=True)
            return
    print('No matching Summit simulator crash report found', flush=True)


def install_simulator(launcher, env):
    # A new simulator can still be setting up application services after
    # bootstatus succeeds. Keep installation out of the app's test deadline.
    print('Installing the Summit simulator app', flush=True)
    try:
        subprocess.run(launcher, env=dict(env, SUMMIT_SIMULATOR_PHASE='install'),
                       check=True, timeout=180)
    except subprocess.TimeoutExpired:
        raise SystemExit('Summit simulator installation timed out before launch') from None
    print('Summit simulator installation finished', flush=True)


def check(sdk, device=None, filters=False, sync=None, stores=False):
    env = dict(os.environ)
    if device:
        env['DEVICE'] = device
    video = (ROOT / 'tests/windows/red.mp4').read_bytes()
    sample = base64.b64encode(video).decode('ascii')
    bundle = env.get('SUMMIT_APPLE_BUNDLE')
    launcher = [Path(bundle).resolve() / 'run.sh'] if bundle else [ROOT / 'tools/apple/run.sh', sdk]
    if bundle and (Path(bundle) / 'SDK').read_text().strip() != sdk:
        raise SystemExit('Wrong SDK in the development bundle')
    # Older archives always install and launch in one invocation. Calling
    # those launchers with no test arguments would open a normal session.
    if device and (not bundle or 'SUMMIT_SIMULATOR_PHASE' in launcher[0].read_text()):
        install_simulator(launcher, env)
        env['SUMMIT_SIMULATOR_PHASE'] = 'launch'
    with drive(sync) as options, ThreadingHTTPServer(('127.0.0.1', 0), Fixture) as server:
        server.media = encrypted_video(video)
        server.posts = 0
        server.viewport_posts = 0
        server.container_posts = 0
        server.moved = Event()
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            arguments = ['--summit-smoke', sample, *options]
            if sdk == 'macosx':
                # The fixture starts in Browser.init. A previous run can
                # otherwise restore an empty AppKit session with no window.
                arguments.extend(['-ApplePersistenceIgnoreState', 'YES'])
            if stores:
                arguments.extend(['--test-stores', 'YES'])
            if filters:
                # Keep switches paired with values. Otherwise AppKit can
                # interpret the last argument as a file to open at launch.
                arguments.extend(['--test-filters', 'YES'])
            print('Launching Summit and waiting for browser checks', flush=True)
            started = time.time()
            process = subprocess.run([*launcher, *arguments, '-SummitFixturePort', str(server.server_port)],
                                     env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                     text=True, timeout=480 if filters else 330)
        except subprocess.TimeoutExpired as error:
            output = (error.stdout or b'').decode(errors='replace')
            print(output, flush=True)
            if device and 'Testing private web process' not in output:
                print('The simulator did not report entering the browser checks', flush=True)
            raise SystemExit(f'Summit smoke test timed out on {device or sdk}') from None
        finally:
            server.shutdown()
    print(process.stdout, flush=True)
    if stores and 'Signed extension reviews passed' not in process.stdout.splitlines():
        raise SystemExit('Store reviews failed or WebKit does not support extensions on this OS')
    if process.returncode or 'SUMMIT_SMOKE_PASSED' not in process.stdout.splitlines():
        if 'SUMMIT_SMOKE_FAILED' not in process.stdout:
            report_interruption(device, process.stdout, started)
        raise SystemExit(f'Summit smoke test failed on {device or sdk} (exit {process.returncode})')
    if server.container_posts != 1:
        raise SystemExit(f'Container moves must never resubmit a form, got {server.container_posts} submissions')
    if server.posts != 2:
        raise SystemExit(f'Expected the initial form and one confirmed resend, got {server.posts} submissions')
    if sdk == 'macosx' and server.viewport_posts != 1:
        raise SystemExit(f'Expected one submission in Responsive Design Mode test, got {server.viewport_posts}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', choices=['macosx', 'iphonesimulator'])
    parser.add_argument('--filters', action='store_true', help='also test offline compilation by the shared updater')
    parser.add_argument('--sync', action='store_true', help='also sync two fresh profiles over a local WebDAV drive')
    parser.add_argument('--stores', action='store_true',
                        help='review signed packages from both live stores without installing them')
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument('--all', action='store_true',
                           help='test every installed iPhone and iPad on the newest simulator runtime')
    selection.add_argument('--device', help='run one available iPhone or iPad simulator by UDID')
    args = parser.parse_args()
    sync = None
    if args.sync:
        sync = ROOT / '.cache/apple/sync-bin/sync-webdav'
        subprocess.run([ROOT / 'tools/sync/build-rclone.sh', 'darwin', 'arm64', sync.with_name('summit-rclone')],
                       env=dict(os.environ, SUMMIT_SYNC_TESTS='1'), check=True)
    if args.sdk == 'macosx':
        if args.all or args.device:
            parser.error('device selection requires iphonesimulator')
        check(args.sdk, filters=args.filters, sync=sync, stores=args.stores)
        return
    available = simulator('list', 'devices', 'available', '-j', capture_output=True).stdout
    runtimes = json.loads(available)['devices']
    ios = [runtime for runtime in runtimes if '.iOS-' in runtime and runtimes[runtime]]
    if not ios:
        raise SystemExit('Install an iOS simulator runtime and create iPhone and iPad devices')
    newest = max(ios, key=lambda name: tuple(map(int, name.split('.iOS-')[1].split('-'))))
    devices = []
    # Run the larger tablet first on a clean runner. Only one simulator
    # runs at a time and both families must pass.
    for family in ('iPad', 'iPhone'):
        matches = [device for device in runtimes[newest]
                   if family in device.get('deviceTypeIdentifier', device['name'])]
        if args.device:
            devices.extend(device for device in matches if device['udid'] == args.device)
        elif not matches:
            raise SystemExit(f'Install a simulator for {family} on {newest}')
        else:
            devices.extend(matches if args.all else matches[:1])
    if not devices:
        raise SystemExit(f'Simulator {args.device} is unavailable on {newest}')
    failures = []
    for device in devices:
        print(f'Testing {device["name"]}', flush=True)
        udid = device['udid']
        boot = device['state'] == 'Shutdown'
        try:
            # The hosted iPad can spend over five minutes migrating OS
            # data on first boot. Keep the app's execution deadline separate.
            simulator('bootstatus', udid, '-b', timeout=600)
            check(args.sdk, udid, filters=args.filters, sync=sync, stores=args.stores)
        except (SystemExit, subprocess.SubprocessError) as error:
            failures.append(device['name'])
            print(f'{device["name"]} failed ({type(error).__name__}): {error}', flush=True)
        finally:
            if boot:
                simulator('shutdown', udid)
    if failures:
        raise SystemExit('Failed on ' + ', '.join(failures))


if __name__ == '__main__':
    main()
