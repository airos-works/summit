#!/usr/bin/env python3
"""Reproduce the 70-document Media Source sample used for Windows validation.

Point this loopback-only server at a WPT checkout (revision in docs/windows.md).
Open the printed URL in the guest. Redirect stdout to save JSON Lines results.
"""
import argparse
import hashlib
import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import mimetypes
from pathlib import Path
import re
import sys
import time
from urllib.parse import parse_qs, urlsplit

# Keep exactly the historical selection, including its omissions. This is
# a comparison against the 0.1.66.1 sample, not a full WPT runner.
OMITTED = {
    'URL-createObjectURL-null.html', 'mediasource-append-buffer.html',
    'mediasource-appendbuffer-quota-exceeded.html', 'mediasource-iamf-playback.html',
    'mediasource-video-is-visible.html', 'mediasource-video-is-visible-ref.html',
}
DOCUMENTS_SHA256 = '7b9c2efc82bd80733109cd45a25e4010bbfcebceb09ea8a2591fd950c1f08088'

# Use WPT's own timeouts and assertions. Keep harness errors distinct from
# failed subtests, including when no subtests were reported.
REPORT = b"""
setup({output: false});
add_completion_callback((tests, status) => {
    parent.postMessage({
        summitDone: true, status: status.status, message: status.message,
        readiness: window.summitReadiness,
        total: tests.length,
        failed: tests.filter(t => t.status !== 0)
                     .map(t => [t.name, t.status, String(t.message).slice(0, 400)])
    }, location.origin);
});
"""


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    disable_nagle_algorithm = True

    def setup(self):
        super().setup()
        self.connection.settimeout(35)

    def send_data(self, data, mime):
        self.send_response(200)
        self.send_header('Content-Type', mime)
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        url = urlsplit(self.path)
        if url.path == '/':
            return self.send_data(self.server.page, 'text/html; charset=utf-8')
        if url.path in ('/mse-selection.html', '/mse-output.html'):
            case = Path(__file__).with_name(url.path[1:])
            return self.send_data(case.read_bytes(), 'text/html; charset=utf-8')
        if url.path == '/resources/testharnessreport.js':
            return self.send_data(REPORT, 'text/javascript; charset=utf-8')
        if not url.path.startswith(('/media-source/', '/resources/', '/media/', '/html/', '/common/', '/fonts/')):
            return self.send_error(404)
        path = (self.server.root / url.path[1:]).resolve()
        if not path.is_relative_to(self.server.root) or not path.is_file():
            return self.send_error(404)

        pipe = parse_qs(url.query).get('pipe', [''])[0]
        delay = re.fullmatch(r'trickle\(d(\d+(?:\.\d+)?)\)', pipe)
        if delay:
            time.sleep(min(3, float(delay[1])))

        size = path.stat().st_size
        requested = re.fullmatch(r'bytes=(\d+)-(\d*)', self.headers.get('Range', ''))
        start = int(requested[1]) if requested else 0
        end = min(size - 1, int(requested[2])) if requested and requested[2] else size - 1
        if requested and start > end:
            return self.send_error(416)
        self.send_response(206 if requested else 200)
        self.send_header('Accept-Ranges', 'bytes')
        if requested:
            self.send_header('Content-Range', f'bytes {start}-{end}/{size}')
        mime = mimetypes.guess_type(path.name)[0] or 'application/octet-stream'
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(end - start + 1))
        self.end_headers()
        with path.open('rb') as stream:
            stream.seek(start)
            try:
                self.wfile.write(stream.read(end - start + 1))
            except (BrokenPipeError, ConnectionResetError):
                pass  # Media elements may cancel a range on seek or detach.

    def do_POST(self):
        size = self.headers.get('Content-Length', '')
        if (self.path != '/submit' or self.headers.get('Origin') != 'http://' + self.headers.get('Host', '')
                or not size.isdecimal() or not 0 < int(size) < 1048576):
            return self.send_error(400)
        try:
            result = json.loads(self.rfile.read(int(size)))
        except ValueError:
            return self.send_error(400)
        if not isinstance(result, dict) or not re.fullmatch('[a-zA-Z0-9]{1,32}', str(result.get('run', ''))):
            return self.send_error(400)
        print(json.dumps(result), flush=True)
        self.send_data(b'ok', 'text/plain')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wpt', type=Path)
    parser.add_argument('--port', type=int, default=18613)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--focus', action='store_true',
                      help='Run 12 WPT documents plus Summit selection and readiness checks')
    mode.add_argument('--repeat-selection', type=int, metavar='N',
                      help='Repeat just the four Summit tests in N fresh frames')
    args = parser.parse_args()
    root = args.wpt.resolve()
    tests = sorted('/media-source/' + p.name for p in (root / 'media-source').glob('*.html')
                   if p.name not in OMITTED)
    digest = hashlib.sha256(''.join(url + '\n' for url in tests).encode()).hexdigest()
    if digest != DOCUMENTS_SHA256:
        parser.error('Media Source document list differs from the reference revision in docs/windows.md')
    if args.focus:
        tests = [tests[i] for i in (4, 5, 6, 9, 15, 42, 44, 45, 57, 64, 66, 67)]
        tests.append('/mse-selection.html')
    if args.repeat_selection is not None:
        if not 1 <= args.repeat_selection <= 1000:
            parser.error('--repeat-selection must be between 1 and 1000')
        tests = ['/mse-selection.html'] * args.repeat_selection
    page = Path(__file__).with_suffix('.html').read_text(encoding='utf-8')
    with ThreadingHTTPServer(('127.0.0.1', args.port), Handler) as server:
        server.root = root
        server.page = page.replace('TEST_URLS', json.dumps(tests)).encode()
        print(f'Open http://10.0.2.2:{server.server_port}/?run=sample in QEMU', file=sys.stderr)
        server.serve_forever()


if __name__ == '__main__':
    main()
