"""Run the same local website in a real Summit tab on each port."""
import argparse
import http.server
from email.parser import BytesParser
from email.policy import default
import io
import json
import os
from pathlib import Path
import queue
import re
import subprocess
import threading
import urllib.parse

HERE = Path(__file__).resolve().parent
# A missing check, a partial report or a truthy string must never turn a run green.
CHECKS = (
    'grid', 'flex', 'cascade', 'text', 'scroll', 'hit testing', 'shadow DOM',
    'editing', 'animation', 'module', 'form', 'storage', 'fetch', 'worker',
    'database', 'image', 'canvas', 'history',
    'aspect ratio', 'logical edges', 'table', 'float clearance',
    'columns', 'absolute inset', 'resize observer', 'stylesheet',
    'disclosure', 'inert focus', 'dialog', 'radio group',
    'multiple select', 'number step', 'event delegation', 'mutation records',
    'editable range', 'file upload', 'blob URL', 'stream',
    'channel', 'canvas compositing',
    'article', 'highlight', 'reader', 'translation',
)


def validate(report):
    if not isinstance(report, dict):
        raise ValueError('Expected a website test report')
    errors = [f'{name}: {report.get(name, "missing")}' for name in CHECKS if report.get(name) is not True]
    errors.extend(f'unexpected check: {name}' for name in report.keys() - set(CHECKS))
    if errors:
        raise ValueError('Website test failed\n' + '\n'.join(errors))


# Use the shipped scripts on a controlled document. Two are expressions
# evaluated on demand by the browser, so give them callable names here.
SCRIPTS = {
    '/Readability.js': ('reader/Readability.js', ''),
    '/purify.js': ('reader/purify.js', ''),
    '/document.js': ('translation/document.js', ''),
    '/extract.js': ('reader/extract.js', 'window.extractArticle = () => '),
    '/selection-link.js': ('text-fragment/selection-link.js', 'window.selectionLink = () => '),
}


class Site(http.server.BaseHTTPRequestHandler):
    def reply(self, mime, data, status=200, headers=()):
        self.send_response(status)
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        for key, value in headers:
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = urllib.parse.urlsplit(self.path).path
        if path == '/':
            self.reply('text/html; charset=utf-8', (HERE / 'index.html').read_bytes(),
                       headers=[('Set-Cookie', 'server=present; Path=/; HttpOnly')])
        elif path == '/article':
            self.reply('text/html; charset=utf-8', (HERE / 'article.html').read_bytes())
        elif path in SCRIPTS:
            script, prefix = SCRIPTS[path]
            self.reply('text/javascript; charset=utf-8', prefix.encode() + (HERE.parents[1] / 'resources' / script).read_bytes())
        elif path == '/style.css':
            self.reply('text/css', (HERE / 'style.css').read_bytes())
        elif path in ('/component.js', '/interactions.js'):
            self.reply('text/javascript', (HERE / path[1:]).read_bytes())
        elif path == '/worker.js':
            self.reply('text/javascript', b'onmessage = e => postMessage(new Uint8Array(e.data).reverse())')
        elif path == '/redirect':
            self.reply('text/plain', b'', 302, [('Location', '/data')])
        elif path == '/data':
            self.reply('application/json', json.dumps({'cookies': self.headers.get('Cookie', '')}).encode())
        elif path == '/tile.svg':
            self.reply('image/svg+xml', b'<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20">'
                       b'<rect width="40" height="20" fill="#1464c8"/></svg>')
        else:
            self.send_error(404)

    def do_POST(self):
        size = int(self.headers.get('Content-Length', 0))
        if not 0 < size <= 8192:
            return self.send_error(400)
        data = self.rfile.read(size)
        if self.path == '/order':
            fields = urllib.parse.parse_qs(data.decode('ascii'), keep_blank_values=True)
            if fields != {'item': ['café & tea'], 'extra': ['milk'], 'submit': ['send']}:
                return self.send_error(400)
            self.reply('text/html', b'<!doctype html><title>Order received</title>')
        elif self.path == '/upload':
            mime = self.headers.get('Content-Type', '')
            message = BytesParser(policy=default).parsebytes(
                f'Content-Type: {mime}\r\n\r\n'.encode() + data)
            parts = [(part.get_param('name', header='content-disposition'), part.get_filename(),
                      part.get_payload(decode=True)) for part in message.iter_parts()]
            if message.get_content_type() != 'multipart/form-data' or parts != [
                    ('note', None, b'first'), ('note', None, b'second'), ('photo', 'tile.bin', bytes([0, 255, 65]))]:
                return self.send_error(400)
            self.reply('text/plain', b'OK')
        elif self.path == '/report':
            self.reply('text/plain', b'OK', headers=[('Set-Cookie', 'server=; Max-Age=0; Path=/; HttpOnly')])
            self.server.results.put(data)
        else:
            self.send_error(404)

    def log_message(self, *args):
        pass


def run(open_page, host='127.0.0.1', timeout=60):
    with http.server.ThreadingHTTPServer(('127.0.0.1', 0), Site) as server:
        server.results = queue.Queue()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            url = f'http://{host}:{server.server_port}/'
            open_page(url)
            try:
                report = server.results.get(timeout=timeout)
            except queue.Empty:
                raise RuntimeError(f'No website test report within {timeout} seconds') from None
            validate(json.loads(report))
            print(f'PASS website ({len(CHECKS)} checks)', flush=True)
        finally:
            server.shutdown()


def android(serial):
    from PIL import Image
    import paint

    def capture():
        png = subprocess.check_output(['adb', '-s', serial, 'exec-out', 'screencap', '-p'], timeout=30)
        image = Image.open(io.BytesIO(png)).convert('RGB')
        return image.width, image.height, image.tobytes()

    def adb(*args):
        subprocess.run(['adb', '-s', serial, *args], check=True, timeout=30)

    port = None

    def visit(url):
        nonlocal port
        address = f'tcp:{urllib.parse.urlsplit(url).port}'
        adb('reverse', '--no-rebind', address, address)
        port = address
        adb('shell', 'am', 'start', '-a', 'android.intent.action.VIEW', '-d', url, 'works.airos.summit')

    try:
        # A cold start competes with Android finishing setup on a new emulator.
        run(visit, timeout=120)
        paint.check(capture, lambda x, y, w, h: adb('shell', 'input', 'tap', str(x), str(y)))
    finally:
        if port:
            adb('reverse', '--remove', port)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    platform = parser.add_mutually_exclusive_group()
    platform.add_argument('--windows', metavar='SUMMIT_EXE', help='Only in a clean installer test account')
    platform.add_argument('--android', action='store_true', help='Use the emulator named by ANDROID_SERIAL')
    args = parser.parse_args()
    if args.android:
        serial = os.environ.get('ANDROID_SERIAL', '')
        if not re.fullmatch(r'emulator-\d+', serial):
            parser.error('Set ANDROID_SERIAL to the disposable emulator')
        android(serial)
    elif args.windows:
        # Install.ps1 closes the window through the native helper after the test.
        run(lambda url: subprocess.run([args.windows, '--no-first-run', url], check=True, timeout=15))
    else:
        run(lambda url: print(f'Open in Summit within 60 seconds: {url}', flush=True))
