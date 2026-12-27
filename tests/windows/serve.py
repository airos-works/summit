#!/usr/bin/env python3
"""Serve the browser smoke test and local clips to QEMU over its loopback gateway."""
import argparse
import json
import re
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Lock
from urllib.parse import urlsplit

TYPES = {'.mp4': 'video/mp4', '.m4s': 'video/iso.segment', '.webm': 'video/webm',
         '.mpd': 'application/dash+xml', '.m3u8': 'application/vnd.apple.mpegurl',
         '.pdf': 'application/pdf', '.ts': 'video/mp2t', '.wav': 'audio/wav', '.flac': 'audio/flac',
         '.avif': 'image/avif', '.jxl': 'image/jxl', '.html': 'text/html; charset=utf-8'}


class Handler(BaseHTTPRequestHandler):
    result_lock = Lock()

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        name = urlsplit(self.path).path[1:] or 'probe.html'
        ext = Path(name).suffix
        if not re.fullmatch(r'[a-zA-Z0-9._-]+', name) or ext not in TYPES:
            return self.send_error(404)
        fixture = name in ('probe.html', 'startup.html', 'extensions.html', 'resume.html', 'alignment.html', 'youtube.html', 'upload.html',
                           'svg-text.html', 'pair.html', 'drag.html', 'element-sound.html', 'rtc.html', 'touch.html',
                           'red.avif', 'red.jxl', 'red.mp4', 'tone.flac', 'opus.mp4', 'flac.mp4')
        path = Path(__file__).with_name(name) if fixture else clips / name
        if not path.is_file():
            return self.send_error(404)
        size = path.stat().st_size
        first, last = 0, size - 1
        requested = self.headers.get('Range', '')
        if requested:
            parts = re.fullmatch(r'bytes=(\d*)-(\d*)', requested)
            if not parts or not any(parts.groups()):
                return self.send_error(416)
            start, end = parts.groups()
            first = int(start) if start else max(0, size - int(end))
            if start and end:
                last = min(int(end), last)
            if first > last:
                return self.send_error(416)
        self.send_response(206 if requested else 200)
        self.send_header('Accept-Ranges', 'bytes')
        self.send_header('Content-Type', TYPES[ext])
        self.send_header('Cache-Control', 'no-store')
        if requested:
            self.send_header('Content-Range', f'bytes {first}-{last}/{size}')
        self.send_header('Content-Length', last - first + 1)
        if name == 'probe.html':
            self.send_header('Set-Cookie', 'summit_http=ok; Path=/; SameSite=Lax')
        self.end_headers()
        if self.command == 'HEAD':
            return
        with path.open('rb') as f:
            f.seek(first)
            remaining = last - first + 1
            # Only delay the initial range of the synthetic MP4. Both
            # responses take over four seconds. Only one stops sending data.
            pace = urlsplit(self.path).query if not first and name == 'h264.mp4' else ''
            try:
                if pace == 'wait':
                    time.sleep(4.5)
                while remaining:
                    chunk = f.read(min(32768 if pace == 'slow' else 65536, remaining))
                    if not chunk:
                        break
                    self.wfile.write(chunk)
                    remaining -= len(chunk)
                    if pace == 'slow' and remaining and f.tell() < 262144:
                        time.sleep(0.65)
            except (BrokenPipeError, ConnectionResetError):
                pass  # A seek can cancel an in-flight range.

    def do_POST(self):
        if self.path != '/result' or not 0 < int(self.headers.get('Content-Length', 0)) <= 32768:
            return self.send_error(400)
        try:
            report = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        except ValueError:
            return self.send_error(400)
        # Several frame and playback reports can arrive together. A print
        # can write its newline separately under unbuffered Python.
        with self.result_lock:
            print(json.dumps(report, ensure_ascii=True), flush=True)
        self.send_response(204)
        self.end_headers()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--port', type=int, default=18993)
    args = parser.parse_args()
    clips = args.directory.resolve()
    ThreadingHTTPServer(('127.0.0.1', args.port), Handler).serve_forever()
