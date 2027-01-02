#!/bin/bash
# Starts both interfaces of the x86_64 build once, without a screen, with a
# profile whose session has a tab on a site with a long name:
#
#   SUMMIT_LINUX_NETWORK=none tools/linux/run.sh tools/linux/start-test.sh
#
# With an AppImage it starts that one's two interfaces instead, unpacked, as a
# distribution without Summit's packages has them; appimage-start-test.sh runs
# this in a system newer than the build's. With a folder it starts the interfaces
# installed there (packages-start-test.sh).
#
# Each must bring its window and the tab back (the test's server is asked for
# the tab's page), still run some seconds later, let an extension's script run
# in a page and in its frames, but not where it has no permission (#1070), let
# the processes of closed tabs go, and end by itself when asked. An AppImage
# must also record picture and sound: it carries GStreamer's plugins (#1129).
# Installed packages and AppImages must show a JPEG XL picture and play an HLS
# film (start-test-film.ts): the one needs the library the engine was built for,
# the other the settings of the launcher, which starts them here as on a desktop.
# A click on a file field's own button must open the file dialog in them (#1300),
# except in GNOME's packages: broadway doesn't tell which windows are open.
# The limits are long: a busy build server took 17 seconds. A crash ends the wait.
# GNOME draws with GTK's broadway, from an AppImage on X11. KDE needs an X
# server: Qt 6.4's offscreen platform cannot show the pages' OpenGL widget. The
# image needs xvfb for it (SUMMIT_LINUX_IMAGE names another image than env.sh's).
set -euo pipefail
. "$(dirname "$0")/env.sh"
summit_require_container "$@"
summit_linux_arch x86_64
APPIMAGE="${1:+$(realpath "$1")}" INSTALLED=
if [ -d "$APPIMAGE" ]; then INSTALLED="$APPIMAGE" APPIMAGE=; fi
WORK="$(mktemp -d)"
SERVER= DISPLAY_PID=
command -v Xvfb >/dev/null || { echo "start-test.sh: this image has no Xvfb, which KDE's interface needs here" >&2; exit 2; }
trap 'kill $SERVER $DISPLAY_PID 2>/dev/null || true; rm -rf "$WORK"' EXIT
HOST=a-site-with-a-rather-long-name-in-front-of-it.localhost
cat > "$WORK/server.py" <<'P'
import base64, http.server, os, sys
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(sys.argv[1] + '/asked', 'a') as asked: asked.write(self.headers.get('Host', '') + self.path + '\n')
        body = b'<!DOCTYPE html><title>Came back</title><p>The tab came back.'
        if self.path.endswith('-tweak'):
            body = b"""<!DOCTYPE html><title>Page Tweaks</title><script>
const timer = setInterval(() => {
    if (document.documentElement.dataset.summit !== 'ok') return;
    clearInterval(timer);
    fetch(location.pathname + '-result?' + typeof globalThis.fromSummit);
}, 25);
</script>"""
        if self.path.endswith('-minimap'):
            body = b"""<!DOCTYPE html><title>Minimap</title><body style="height:500vh">
<script>
const report = value => fetch(location.pathname + '-result?' + value);
const observer = new MutationObserver(() => {
    const map = document.querySelector('html > div[inert][aria-hidden="true"]');
    if (!map) return;
    observer.disconnect();
    clearInterval(scrolling);
    const bounds = map.getBoundingClientRect();
    if (globalThis.summitPageMinimap || map.shadowRoot || getComputedStyle(map).pointerEvents !== 'none'
        || !bounds.width || bounds.width > 128 || bounds.height > innerHeight || bounds.right > innerWidth)
        return report('bad-overlay');
    new MutationObserver(() => { if (!map.isConnected) report('hidden'); })
        .observe(document.documentElement, {childList:true});
});
observer.observe(document.documentElement, {childList:true});
// The window and its scrollable area may still be settling at load.
const scrolling = setInterval(() => scrollTo(0, scrollY ? 0 : innerHeight), 250);
</script>"""
        if self.path.endswith('-extension'):
            port = self.server.server_port
            body = ''.join(f'<iframe src="{site}/frame"></iframe>' for site in ('', f'http://another-site.localhost:{port}', f'http://no-permission.localhost:{port}'))
            body += '<iframe></iframe><iframe srcdoc="<p>embedded</p>"></iframe>'
            body = ('<!DOCTYPE html><title>Extension</title>' + body).encode()
        if self.path.endswith('-record'):
            with open(sys.argv[1] + '/record.html', 'rb') as page: body = page.read()
        if self.path.endswith('-file'):
            body = b'''<!DOCTYPE html><title>File</title><style>#file, #file::file-selector-button { width: 200px }</style><input type=file id=file><script>
file.oncancel = () => fetch(location.pathname + 'said?cancel');
</script>'''
        if self.path.endswith('-media'):
            with open(sys.argv[1] + '/media.html', 'rb') as page: body = page.read()
            with open(os.path.join(os.path.dirname(sys.argv[2]), 'start-test-hevc.mp4'), 'rb') as film:
                body = body.replace(b'HEVC_DATA', base64.b64encode(film.read()))
            body = body.replace(b'CHECK_HEVC', b'true' if sys.argv[3] else b'false')
        kind = 'text/html'
        if self.path == '/film.m3u8':
            kind, body = 'application/vnd.apple.mpegurl', b'#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:3\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXTINF:3.0,\nfilm.ts\n#EXT-X-ENDLIST\n'
        if self.path == '/film.ts':
            kind = 'video/mp2t'
            with open(sys.argv[2], 'rb') as film: body = film.read()
        self.send_response(200); self.send_header('Content-Type', kind); self.send_header('Content-Length', str(len(body)))
        self.end_headers(); self.wfile.write(body)
    def log_message(self, *arguments): pass
server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
with open(sys.argv[1] + '/port', 'w') as port: port.write(str(server.server_port))
server.serve_forever()
P
# Records a canvas with a tone after a click, plays it, and tells the server.
cat > "$WORK/record.html" <<'P'
<!DOCTYPE html><title>Record</title><canvas id=canvas width=320 height=240></canvas><video id=video muted></video><script>
const say = text => fetch(location.pathname + 'ed?' + encodeURIComponent(text));
const within = (promise, seconds, what) => Promise.race([promise, new Promise((_, no) => setTimeout(() => no(what + ' after ' + seconds + ' s'), seconds * 1000))]);
canvas.onclick = async () => {
    canvas.onclick = null;
    try {
        const draw = canvas.getContext('2d'); let count = 0;
        setInterval(() => { draw.fillStyle = count++ % 2 ? 'red' : 'blue'; draw.fillRect(0, 0, 320, 240); }, 50);
        const audio = new AudioContext, tone = audio.createOscillator(), sound = audio.createMediaStreamDestination();
        tone.connect(sound); tone.start();
        const recorder = new MediaRecorder(new MediaStream([...canvas.captureStream(20).getTracks(), ...sound.stream.getTracks()]), { mimeType: 'video/mp4' });
        const parts = [], stopped = new Promise(done => recorder.onstop = done);
        recorder.ondataavailable = event => parts.push(event.data);
        const started = performance.now();
        recorder.start(); setTimeout(() => recorder.state === 'inactive' || recorder.stop(), 3000);
        await within(stopped, 60, 'not stopped');
        const elapsed = (performance.now() - started) / 1000;
        const file = new Blob(parts, { type: recorder.mimeType });
        if (!file.size) throw 'an empty file';
        const shown = new Promise((yes, no) => { video.onloadeddata = yes; video.onerror = () => no(video.error.message); });
        // The whole file was delivered at once. The initial metadata must
        // describe all three seconds, even before playback advances (#1110).
        let initialDuration;
        video.onloadedmetadata = () => { initialDuration = video.duration; };
        video.src = URL.createObjectURL(file);
        await within(shown, 60, 'no picture');
        if (!(initialDuration >= 2 && initialDuration < elapsed + 1))
            throw `initial length ${initialDuration} s for ${elapsed} s of recording`;
        say(video.videoWidth === 320 && video.audioTracks.length === 1 ? 'right' : `${video.videoWidth} wide, ${video.audioTracks.length} sounds`);
    } catch (error) { say(String(error)); }
};
</script>
P
# Shows a picture of 64x48 in one green as JPEG XL, plays a film in another as
# HLS, and tells the server.
cat > "$WORK/media.html" <<'P'
<!DOCTYPE html><title>Media</title><canvas id=canvas width=64 height=48></canvas><video id=video muted></video><script>
const say = text => fetch(location.pathname + 'said?' + encodeURIComponent(text));
const within = (promise, seconds, what) => Promise.race([promise, new Promise((_, no) => setTimeout(() => no(what + ' after ' + seconds + ' s'), seconds * 1000))]);
const color = shown => { const draw = canvas.getContext('2d', { willReadFrequently: true }); draw.drawImage(shown, 0, 0, 64, 48); return [...draw.getImageData(32, 24, 1, 1).data].slice(0, 3); };
const green = seen => seen[1] > 120 && seen[0] < 60 && seen[2] < 110;
(async () => {
    let what = 'JPEG XL';
    try {
        const picture = new Image;
        picture.src = 'data:image/jxl;base64,/wrLQEBxIQgCAQBYAEsYixUA1B9jMP4vEAEAn/ztF6Dg3R8=';
        await within(picture.decode(), 60, 'no picture');
        if (picture.width !== 64 || !green(color(picture))) throw `${picture.width} wide, ${color(picture)}`;
        what = 'HLS';
        const plays = new Promise((yes, no) => { video.ontimeupdate = () => video.currentTime > 1 && yes(); video.onerror = () => no(`error ${video.error.code} ${video.error.message}`); });
        video.src = '/film.m3u8';
        await Promise.race([video.play().then(() => plays), within(plays, 60, 'does not play')]);
        if (video.videoWidth !== 64 || !green(color(video))) throw `${video.videoWidth} wide, ${color(video)}`;
        // AppImage only. Two seconds of solid green, encoded with x265
        // at 64x48 and 10 fps, with the MP4 index at the end (#1248, #1271).
        const film = 'HEVC_DATA';
        if (CHECK_HEVC) {
            what = 'HEVC';
            const contentType = 'video/mp4; codecs="hvc1.1.6.L30.B0"';
            const info = await navigator.mediaCapabilities.decodingInfo({ type: 'file',
                video: { contentType, width: 64, height: 48, framerate: 10, bitrate: 10000 } });
            if (!video.canPlayType(contentType) || !info.supported) throw 'reported unsupported';
            const frame = new Promise((yes, no) => {
                video.onloadeddata = yes;
                video.onerror = () => no(video.error.message);
            });
            video.src = 'data:video/mp4;base64,' + film;
            await within(frame, 30, 'no picture');
            if (video.videoWidth !== 64 || !green(color(video))) throw `${video.videoWidth} wide, ${color(video)}`;
        }
        // The system GStreamer in .deb and .rpm installs can also lose an
        // early demuxer error. No HEVC decoder is needed to reject this file.
        what = 'truncated MP4';
        const bytes = Uint8Array.from(atob(film), ch => ch.charCodeAt(0));
        for (let i = 0; i < 8; ++i) {
            const cut = new Blob([bytes.slice(0, bytes.length * (i % 2 ? 0.2 : 0.6))], { type: 'video/mp4' });
            const failed = new Promise((yes, no) => {
                video.onerror = yes;
                video.onloadeddata = () => no('unexpected picture');
            });
            const url = URL.createObjectURL(cut);
            video.src = url;
            const rejected = video.play().then(() => { throw 'unexpected playback'; }, () => {});
            await within(Promise.all([failed, rejected]), 15, 'missing error or play() rejection');
            URL.revokeObjectURL(url);
        }
        say('right');
    } catch (error) { say(`${what}: ${error}`); }
})();
</script>
P
# Opens tabs of one site through Summit's tool server and closes them. Of one
# site the engine keeps one web process for later, so nearly all must end.
cat > "$WORK/tabs.py" <<'P'
import json, os, sys, time, urllib.parse, urllib.request
work, shell, site, pid = sys.argv[1:]
TABS = 12
def call(tool, **arguments):
    body = json.dumps({'jsonrpc': '2.0', 'id': 1, 'method': 'tools/call', 'params': {'name': tool, 'arguments': arguments}}).encode()
    head = {'Content-Type': 'application/json', 'Accept': 'application/json, text/event-stream', 'Authorization': 'Bearer start-test'}
    answer = json.load(urllib.request.urlopen(urllib.request.Request('http://127.0.0.1:7791/mcp', body, head), timeout=60))
    if 'error' in answer or answer['result'].get('isError'): sys.exit(f'{tool}: {json.dumps(answer)[:300]}')
    return answer['result']['content'][0]['data' if tool == 'screenshot' else 'text']
def tabs(): return [tab['id'] for window in json.loads(call('tabs')) for tab in window['tabs']]
def processes():
    found = []
    for process in filter(str.isdigit, os.listdir('/proc')):
        try: stat = open(f'/proc/{process}/stat').read()
        except OSError: continue
        if stat[stat.index('(') + 1:].startswith('WPEWebProcess') and stat[stat.rindex(')') + 2] != 'Z': found.append(process)
    return found
def wait(done, seconds):
    end = time.time() + seconds
    while not done() and time.time() < end: time.sleep(0.5)
    return done()
soft, hard = [line for line in open(f'/proc/{pid}/limits') if line.startswith('Max open files')][0].split()[3:5]
if soft != 'unlimited' and int(soft) < (8192 if hard == 'unlimited' else min(8192, int(hard))): sys.exit(f'only {soft} open files of {hard}')
first = tabs()
# The build container has the checkout and ImageMagick. The installed
# package and AppImage containers deliberately have neither.
if os.environ.get('SUMMIT_START_TEST_WEBSITE'):
    import base64, subprocess
    sys.path.insert(0, os.environ['SUMMIT_START_TEST_WEBSITE'])
    import paint, webcheck
    webcheck.run(lambda url: call('open_tab', url=url))
    def capture():
        image = call('screenshot', max_width=8192)
        ppm = subprocess.check_output(['convert', 'png:-', '-depth', '8', 'ppm:-'],
                                      input=base64.b64decode(image), timeout=15)
        return paint.ppm(ppm)
    paint.check(capture, lambda x, y, w, h: call('click', selector='#tiles button'))
    for tab in tabs():
        if tab not in first: call('tab_control', tab=tab, action='close')
# The isolated script can change the document without exposing its globals.
call('open_tab', url=f'{site}/{shell}-tweak')
script = lambda: [line.strip().split('-result?')[1] for line in open(work + '/asked') if f'/{shell}-tweak-result?' in line]
if not wait(script, 30) or script() != ['undefined']:
    sys.exit(f'approved site script did not run in isolation: {script()}')
print('an approved site script changed the DOM in an isolated world')
call('open_tab', url=f'{site}/{shell}-minimap')
overview = lambda: [line.strip().split('-result?')[1] for line in open(work + '/asked') if f'/{shell}-minimap-result?' in line]
if not wait(overview, 30) or overview() != ['hidden']:
    sys.exit(f'page minimap did not appear and hide after scrolling: {overview()}')
print('the isolated page minimap appeared and hid after scrolling')
if os.environ.get('SUMMIT_START_TEST_RECORDS'):
    call('open_tab', url=f'{site}/{shell}-record')
    told = lambda: [line.strip().split('-recorded?')[1] for line in open(work + '/asked') if f'/{shell}-recorded?' in line]
    for attempt in range(30):
        time.sleep(1)
        try: call('click', selector='#canvas'); break
        except SystemExit: pass
    if not wait(told, 150): sys.exit('the recording page did not answer')
    if urllib.parse.unquote(told()[0]) != 'right': sys.exit(f'a recording of picture and sound: {urllib.parse.unquote(told()[0])}')
    print('picture and sound were recorded and played')
    for tab in tabs():
        if tab not in first: call('tab_control', tab=tab, action='close')
if os.environ.get('SUMMIT_START_TEST_MEDIA'):
    call('open_tab', url=f'{site}/{shell}-media')
    told = lambda: [line.strip().split('-mediasaid?')[1] for line in open(work + '/asked') if f'/{shell}-mediasaid?' in line]
    if not wait(told, 150): sys.exit('the page with a JPEG XL picture and an HLS film did not answer: its process may have ended')
    if urllib.parse.unquote(told()[0]) != 'right': sys.exit(f'a JPEG XL picture and an HLS film: {urllib.parse.unquote(told()[0])}')
    print('a JPEG XL picture showed and an HLS film played')
    for tab in tabs():
        if tab not in first: call('tab_control', tab=tab, action='close')
if os.environ.get('SUMMIT_START_TEST_FILES'):
    call('open_tab', url=f'{site}/{shell}-file')
    import windows
    before = windows.shown()
    # The middle of the field is its button.
    for attempt in range(30):
        time.sleep(1)
        try: call('click', selector='#file'); break
        except SystemExit: pass
    else: sys.exit('the page with a file field did not come')
    new = lambda: [window for window in windows.shown() if window not in before]
    if not wait(new, 60): sys.exit('a click on a file field opened no file dialog')
    # Closed, the page hears of it: it was this field's dialog.
    windows.close(new()[0])
    if not wait(lambda: any(f'/{shell}-filesaid?cancel' in line for line in open(work + '/asked')), 60): sys.exit('the page did not hear that the file dialog was closed')
    print('a click on a file field opened the file dialog')
    for tab in tabs():
        if tab not in first: call('tab_control', tab=tab, action='close')
# The extension answers with the addresses its script saw (extension.py).
page, mark = f'{site}/{shell}-extension', f'/{shell}-said?'
said = lambda: [line.strip().split(mark)[1] for line in open(work + '/asked') if mark in line]
call('open_tab', url=page)
if not wait(said, 120): sys.exit('the extension did not answer')
seen = json.loads(urllib.parse.unquote(said()[0]))
wanted = sorted([page, f'{site}/frame', 'http://another-site.localhost:' + site.rsplit(':', 1)[1] + '/frame', 'about:blank', 'about:srcdoc'])
for stage, value in [('inserted', 'yes'), ('removed', '')]:
    if sorted(seen.get(stage, [])) != [[url, value] for url in wanted]:
        sys.exit(f"extension styles {stage}: {seen} (expected frames {wanted})")
print('an extension\'s script inserted and removed styles in the page and its permitted frames')
for number in range(TABS): call('open_tab', url=f'{site}/{shell}-tab-{number}')
asked = lambda: sum(f'/{shell}-tab-' in line for line in open(work + '/asked'))
if not wait(lambda: asked() >= TABS, 120): sys.exit(f'only {asked()} of {TABS} new tabs loaded')
most = len(processes())
if most < TABS // 2: sys.exit(f'only {most} web processes for {TABS} tabs: this test sees nothing')
for tab in tabs():
    if tab not in first: call('tab_control', tab=tab, action='close')
if not wait(lambda: len(processes()) <= 4, 60): sys.exit(f'{len(processes())} web processes (of {most}) still run after {TABS} tabs were closed')
print(f'web processes: {most} with {TABS} more tabs, {len(processes())} after they were closed')
if os.environ.get('SUMMIT_TEST_SHARED_TABS'):
    def evaluate(tab, script):
        return json.loads(call('evaluate', tab=tab, script=script))['value']
    if len(first) != 1: sys.exit(f'unexpected starting tab list {first}')
    marker = evaluate(first[0], "globalThis.sharedMarker = Math.random().toString(36)")
    import windows
    before = windows.shown()
    other = json.loads(call('open_window'))['id']
    if first[0].split('.')[0] == other.split('.')[0]: sys.exit('did not open a second window')
    if not wait(lambda: tabs() == [other], 10): sys.exit(f'shared page listed more than once: {tabs()}')
    if evaluate(other, 'globalThis.sharedMarker') != marker: sys.exit('the page reloaded on handover')
    call('tab_control', tab=other, action='pin')
    listed = [tab for window in json.loads(call('tabs')) for tab in window['tabs']]
    if len(listed) != 1 or not listed[0]['pinned']: sys.exit(f'pin duplicated or lost: {listed}')
    call('tab_control', tab=other, action='unpin')
    new = lambda: [window for window in windows.shown() if window not in before]
    if not wait(new, 10): sys.exit('no second window on screen')
    windows.close(new()[0])
    if not wait(lambda: tabs() == first and not new(), 10): sys.exit(f'tabs after closing second window: {tabs()}')
    if evaluate(first[0], 'globalThis.sharedMarker') != marker: sys.exit('closing a window reloaded the page')
    print('shared tab kept one live document through handover, pinning and window close')
P
# The windows on the X server, which has no window manager here: those of the
# root window that a program shows as windows, not as menus or tooltips.
cat > "$WORK/windows.py" <<'P'
from ctypes import *
class Attributes(Structure):
    _fields_ = [('x', c_int), ('y', c_int), ('width', c_int), ('height', c_int), ('border', c_int), ('depth', c_int), ('visual', c_void_p), ('root', c_ulong), ('kind', c_int),
        ('bit_gravity', c_int), ('win_gravity', c_int), ('backing_store', c_int), ('planes', c_ulong), ('pixel', c_ulong), ('save_under', c_int), ('colormap', c_ulong),
        ('map_installed', c_int), ('map_state', c_int), ('all_events', c_long), ('events', c_long), ('do_not_propagate', c_long), ('override_redirect', c_int), ('screen', c_void_p)]
class Message(Structure):
    _fields_ = [('type', c_int), ('serial', c_ulong), ('send_event', c_int), ('display', c_void_p), ('window', c_ulong), ('message_type', c_ulong), ('format', c_int), ('data', c_long * 5), ('rest', c_long * 24)]
X = CDLL('libX11.so.6')
X.XOpenDisplay.restype = c_void_p; X.XDefaultRootWindow.restype = c_ulong; X.XInternAtom.restype = c_ulong
handler = CFUNCTYPE(c_int, c_void_p, c_void_p)(lambda display, error: 0)
X.XSetErrorHandler(handler) # a window may go while it is asked about
display = c_void_p(X.XOpenDisplay(None))
if not display: raise SystemExit('no X server')
def shown():
    root, parent, children, count, found = c_ulong(), c_ulong(), POINTER(c_ulong)(), c_uint(), []
    X.XQueryTree(display, c_ulong(X.XDefaultRootWindow(display)), byref(root), byref(parent), byref(children), byref(count))
    for window in children[:count.value]:
        about = Attributes()
        if X.XGetWindowAttributes(display, c_ulong(window), byref(about)) and about.map_state == 2 and not about.override_redirect and about.width > 100 and about.height > 100: found.append(window)
    if children: X.XFree(children)
    return found
def close(window):
    atom = lambda name: X.XInternAtom(display, name, 0)
    message = Message(type=33, window=window, message_type=atom(b'WM_PROTOCOLS'), format=32)
    message.data[0] = atom(b'WM_DELETE_WINDOW')
    X.XSendEvent(display, c_ulong(window), 0, c_long(0), byref(message)); X.XSync(display, 0)
P
# Puts the extension into a profile as if it had been installed. The
# fingerprint is the engine's (WebExtensionPackageSnapshotHaiku.cpp).
cat > "$WORK/extension.py" <<'P'
import hashlib, json, os, sys
catalog, shell, host, port = sys.argv[1:]
hosts = [f'http://{host}/*', 'http://another-site.localhost/*']
script = '''chrome.tabs.onUpdated.addListener(async (id, change, tab) => {
    if (change.status !== "complete" || !tab.url || !tab.url.endsWith("-extension")) return;
    const target = { tabId: id, allFrames: true };
    const style = { target, css: ":root { --start-test: yes }" };
    const read = async () => (await chrome.scripting.executeScript({ target, func: () =>
        [location.href, getComputedStyle(document.documentElement).getPropertyValue("--start-test").trim()]
    })).map(one => one.error ? ["refused", String(one.error)] : one.result);
    const seen = {};
    try {
        await chrome.scripting.insertCSS(style);
        seen.inserted = await read();
        await chrome.scripting.removeCSS(style);
        seen.removed = await read();
    } catch (error) { seen.error = String(error); }
    chrome.tabs.update(id, { url: "SAID?" + encodeURIComponent(JSON.stringify(seen)) });
});'''.replace('SAID', f'http://{host}:{port}/{shell}-said')
manifest = {'manifest_version': 3, 'name': 'Start test', 'version': '1', 'permissions': ['scripting', 'tabs'], 'host_permissions': hosts, 'background': {'service_worker': 'background.js'}}
files = {'background.js': script.encode(), 'manifest.json': json.dumps(manifest).encode()}
digest = hashlib.sha256(b'Kunanyi-WebExtension-Package-v1')
def frame(kind, name, size): digest.update(kind + len(name).to_bytes(8, 'big') + name.encode() + size.to_bytes(8, 'big'))
frame(b'D', '', 0)
package = catalog + '/packages/pkg-start1/package'
os.makedirs(package, mode=0o700)
for name, data in sorted(files.items()):
    frame(b'F', name, len(data)); digest.update(data)
    with open(f'{package}/{name}', 'wb') as file: file.write(data)
entry = {'identifier': 'start-test', 'name': 'Start test', 'version': '1', 'fingerprint': digest.hexdigest().upper(), 'package': 'pkg-start1', 'enabled': True, 'allow_file_urls': False,
    'allow_private_browsing': False, 'excludes_private_browsing': False, 'installation_order': 1, 'permissions': manifest['permissions'], 'origins': hosts}
with open(catalog + '/catalog.json', 'w') as file: json.dump({'format': 1, 'extensions': [entry]}, file)
P
python3 -I "$WORK/server.py" "$WORK" "$(dirname "$(realpath "$0")")/start-test-film.ts" "$APPIMAGE" & SERVER=$!
# Python took more than 5 seconds to start on a busy build server.
for _ in $(seq 600); do [ -s "$WORK/port" ] && break; sleep 0.1; done
PORT="$(cat "$WORK/port")"

export LC_ALL=C.UTF-8 LIBGL_ALWAYS_SOFTWARE=1 GSETTINGS_BACKEND=memory
unset SUMMIT_START_TEST_WEBSITE
if [ -n "$APPIMAGE" ]; then
    install -m 755 "$APPIMAGE" "$WORK/Summit.AppImage"
    (cd "$WORK" && ./Summit.AppImage --appimage-extract >/dev/null)
elif [ -z "$INSTALLED" ]; then
    export SUMMIT_START_TEST_WEBSITE="$SUMMIT_REPO/tests/browser"
    export LD_LIBRARY_PATH="$SUMMIT_PREFIX/lib:$SUMMIT_DEPS_PREFIX/lib"
fi
export GTK_A11Y=none NO_AT_BRIDGE=1
unset DISPLAY WAYLAND_DISPLAY
# The build container gives no namespaces for the web process's sandbox; what it
# loads here is this script's own page.
export WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1
failed=0
for shell in gnome kde; do
    export HOME="$WORK/$shell" XDG_RUNTIME_DIR="$WORK/$shell/run"
    export XDG_CONFIG_HOME="$HOME/.config" XDG_DATA_HOME="$HOME/.local/share" XDG_CACHE_HOME="$HOME/.cache"
    mkdir -p "$XDG_CONFIG_HOME/summit" "$XDG_RUNTIME_DIR"
    chmod 700 "$XDG_RUNTIME_DIR"
    shared=false
    if [ -n "${SUMMIT_TEST_SHARED_TABS:-}" ]; then shared=true; fi
    cat > "$XDG_CONFIG_HOME/summit/profile.json" <<J
{"version": 1, "bookmarks": [], "history": [], "tabs": [],
 "pageMinimap": true,
 "pageTweaks": {"$HOST": {"script": "if (location.pathname === '/$shell-tweak') { globalThis.fromSummit = 1; document.documentElement.dataset.summit = 'ok'; }"}},
 "localPageScripts": {"$HOST": false},
 "tabPreferences": {"shareAcrossWindows": $shared},
 "mcp": {"enabled": true, "port": 7791, "network": false, "askClients": false, "token": "start-test"}, "windows": [{"selected": 0, "tabs": [{"title": "Came back", "url": "http://$HOST:$PORT/$shell"}]}]}
J
    python3 -I "$WORK/extension.py" "$XDG_DATA_HOME/summit/extensions/catalog" $shell $HOST "$PORT"
    program="$SUMMIT_APP_BUILD/summit-$shell"
    # Through the launcher, as the packages' desktop file does it.
    [ -z "$INSTALLED" ] || { program="$INSTALLED/bin/summit"; export SUMMIT_SHELL=$shell SUMMIT_START_TEST_MEDIA=1; }
    [ -z "$APPIMAGE" ] || { program="$WORK/squashfs-root/AppRun"; export SUMMIT_SHELL=$shell SUMMIT_START_TEST_RECORDS=1 SUMMIT_START_TEST_MEDIA=1; }
    unset SUMMIT_START_TEST_FILES
    if [ $shell = gnome ] && [ -z "$APPIMAGE" ] && [ "$shared" = false ]; then
        export GDK_BACKEND=broadway BROADWAY_DISPLAY=:7
        gtk4-broadwayd :7 >"$WORK/broadway.log" 2>&1 & DISPLAY_PID=$!
        sleep 1
    else
        export GDK_BACKEND=x11 QT_QPA_PLATFORM=xcb DISPLAY=:7
        Xvfb :7 -screen 0 1280x800x24 -nolisten tcp >"$WORK/xvfb.log" 2>&1 & DISPLAY_PID=$!
        sleep 1
        [ -z "$INSTALLED$APPIMAGE" ] || export SUMMIT_START_TEST_FILES=1
    fi
    status=0
    dbus-run-session -- bash -c '
        "$0" --testing --no-first-run & pid=$!
        for ((i = 0; i < 240; i++)); do
            kill -0 $pid 2>/dev/null || { wait $pid; echo "ended by itself: status $?"; exit 1; }
            grep -qs "/$2$" "$1/asked" && break
            sleep 0.5
        done
        [ $i -lt 240 ] || { echo "the tab did not come back in 120 seconds"; kill -9 $pid; exit 1; }
        echo "the tab came back after $((i / 2)) s"
        sleep 3
        python3 -B "$1/tabs.py" "$1" "$2" "$3" $pid || { kill -0 $pid 2>/dev/null || echo "ended while tabs opened and closed"; kill -9 $pid; exit 1; }
        kill -TERM $pid 2>/dev/null || { wait $pid; echo "ended after the tab came back: status $?"; exit 1; }
        for ((i = 0; i < 120; i++)); do kill -0 $pid 2>/dev/null || break; sleep 0.5; done
        kill -0 $pid 2>/dev/null && { echo "does not end"; kill -9 $pid; exit 1; }
        wait $pid || { echo "ended with status $?"; exit 1; }
    ' "$program" "$WORK" $shell "http://$HOST:$PORT" >"$WORK/$shell.log" 2>&1 || status=$?
    # With NVIDIA's driver Summit starts once more after a crash (StartGuard.cpp).
    if grep -q "crashed while starting" "$WORK/$shell.log"; then status=1; fi
    if [ $status = 0 ]; then
        if [ -n "${SUMMIT_START_TEST_WEBSITE:-}" ]; then grep "^PASS " "$WORK/$shell.log"; fi
        echo "summit-$shell: starts, brings its tab back and ends ($(grep "came back after" "$WORK/$shell.log"); $(grep "^an extension" "$WORK/$shell.log"); ${APPIMAGE:+$(grep "^picture and" "$WORK/$shell.log"); }${SUMMIT_START_TEST_MEDIA:+$(grep "^a JPEG XL" "$WORK/$shell.log"); }${SUMMIT_START_TEST_FILES:+$(grep "^a click on" "$WORK/$shell.log"); }${SUMMIT_TEST_SHARED_TABS:+$(grep "^shared tab" "$WORK/$shell.log"); }$(grep "^web processes" "$WORK/$shell.log"))"
    else
        echo "summit-$shell: FAILED"
        tail -40 "$WORK/$shell.log"
        failed=1
    fi
    if [ -n "$DISPLAY_PID" ]; then kill $DISPLAY_PID 2>/dev/null || true; DISPLAY_PID=; fi
done
exit $failed
