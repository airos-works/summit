"""Pause, leave a player in the background and resume by MPRIS (#1280).

Run through tools/linux/test-mpris.sh, optionally with --handlers to install
page callbacks or --pause-first to hide a paused tab. The test profile,
session bus and X server are disposable.
"""
import ctypes as c
import http.server
import io
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time
import wave


def tone():
    data = io.BytesIO()
    with wave.open(data, 'wb') as wav:
        wav.setnchannels(1)
        wav.setsampwidth(1)
        wav.setframerate(8000)
        second = bytes(int(128 + 8 * math.sin(i * 2 * math.pi * 440 / 8000)) for i in range(8000))
        wav.writeframes(second * 180)
    return data.getvalue()


class Player(http.server.BaseHTTPRequestHandler):
    sound = tone()
    playing = threading.Event()
    paused = threading.Event()
    progressing = threading.Event()
    page = b'''<!doctype html><title>Background player</title>
<audio id="track" src="/tone.wav"></audio>
<button style="position:fixed;inset:0" onclick="track.play()">Play</button>
<script>
navigator.mediaSession.metadata = new MediaMetadata({title: "Paused track"});
for (const event of ["playing", "pause", "error", "ended"])
    track.addEventListener(event, () => fetch("/" + event + "?" + track.currentTime));
// A command wakes a frozen page for 30 seconds. Check the page still
// runs after the wake timer, even if the desktop caches Playing.
track.addEventListener("playing", () => {
    const start = track.currentTime;
    const timer = setTimeout(() => {
        if (!track.paused && track.currentTime > start + 30) fetch("/progress");
    }, 35000);
    track.addEventListener("pause", () => clearTimeout(timer), {once:true});
});
'''
    if '--handlers' in sys.argv:
        page += b'''
navigator.mediaSession.setActionHandler("pause", () => track.pause());
navigator.mediaSession.setActionHandler("play", () => track.play());
'''
    page += b'</script>'

    def do_GET(self):
        path = self.path.partition('?')[0]
        if path == '/playing':
            self.playing.set()
        if path == '/pause':
            self.paused.set()
        if path == '/progress':
            self.progressing.set()
        audio = path == '/tone.wav'
        body = self.sound if audio else self.page if path == '/' else b''
        self.send_response(200)
        self.send_header('Content-Type', 'audio/wav' if audio else 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def wait_for(query, label, timeout=60):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if browser.poll() is not None:
            raise RuntimeError(f'{browser.args[0]} exited while waiting for {label}')
        result = query()
        if result:
            return result
        time.sleep(.5)
    raise RuntimeError(f'Timed out waiting for {label}')


x = c.CDLL('libX11.so.6')
xt = c.CDLL('libXtst.so.6')
x.XOpenDisplay.restype = c.c_void_p
display = c.c_void_p(x.XOpenDisplay(None))
if not display:
    raise RuntimeError('Xvfb is unavailable')


def player_window():
    count = c.c_uint()
    windows = c.POINTER(c.c_ulong)()
    x.XQueryTree(display, x.XDefaultRootWindow(display), c.byref(c.c_ulong()), c.byref(c.c_ulong()),
                 c.byref(windows), c.byref(count))
    try:
        for window in windows[:count.value]:
            title = c.c_char_p()
            if x.XFetchName(display, window, c.byref(title)):
                match = b'Background player' in (title.value or b'')
                x.XFree(title)
                if match:
                    return window
    finally:
        if windows:
            x.XFree(windows)


def call(bus, path, method, *args):
    return subprocess.check_output(['gdbus', 'call', '--session', '--dest', bus,
                                    '--object-path', path, '--method', method, *args], text=True, timeout=10)


def player_name():
    names = call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus.ListNames')
    match = re.search(r'org\.mpris\.MediaPlayer2[.\w-]+', names)
    return match.group() if match else None


def command(name):
    call(player, '/org/mpris/MediaPlayer2', 'org.mpris.MediaPlayer2.Player.' + name)


def pause():
    Player.playing.clear()
    command('Pause')
    wait_for(Player.paused.is_set, 'pause event')


def check(expected):
    def get(name):
        return call(player, '/org/mpris/MediaPlayer2', 'org.freedesktop.DBus.Properties.Get',
                    'org.mpris.MediaPlayer2.Player', name)
    status, metadata = get('PlaybackStatus'), get('Metadata')
    print(browser.args[0], time.monotonic(), status.strip(), metadata.strip())
    if expected not in status or 'Paused track' not in metadata:
        raise RuntimeError(f'Expected {expected} with the original track title')


server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Player)
threading.Thread(target=server.serve_forever, daemon=True).start()
url = f'http://127.0.0.1:{server.server_port}/'
profile = Path(os.environ['XDG_CONFIG_HOME']) / 'summit/profile.json'
profile.write_text(json.dumps(dict(version=1, bookmarks=[], history=[], tabs=[],
                                   windows=[dict(selected=0, tabs=[dict(title='Player', url=url)])])))
browser = subprocess.Popen([sys.argv[1], '--testing', '--no-first-run'])
try:
    target = wait_for(player_window, 'player window')
    time.sleep(2)
    x.XSetInputFocus(display, target, 2, 0)
    xt.XTestFakeMotionEvent(display, -1, 450, 390, 0)
    for state in (1, 0):
        xt.XTestFakeButtonEvent(display, 1, state, 30)
    x.XSync(display, 0)
    wait_for(Player.playing.is_set, 'initial playback')
    player = wait_for(player_name, 'MPRIS registration')
    time.sleep(3)
    check('Playing')
    pause_first = '--pause-first' in sys.argv
    if pause_first:
        pause()
    keys = [x.XKeysymToKeycode(display, x.XStringToKeysym(key)) for key in (b'Control_L', b't')]
    for key in keys:
        xt.XTestFakeKeyEvent(display, key, 1, 0)
    for key in reversed(keys):
        xt.XTestFakeKeyEvent(display, key, 0, 0)
    x.XSync(display, 0)
    wait_for(lambda: not player_window(), 'the new foreground tab')
    if not pause_first:
        pause()
    time.sleep(16)
    check('Paused')
    time.sleep(184)
    check('Paused')
    command('Play')
    wait_for(Player.playing.is_set, 'playback after freezing', timeout=20)
    wait_for(Player.progressing.is_set, 'continued playback after the wake timer', timeout=60)
    check('Playing')
finally:
    server.shutdown()
    browser.terminate()
    try:
        browser.wait(timeout=7)
    except subprocess.TimeoutExpired:
        browser.kill()
        browser.wait()
