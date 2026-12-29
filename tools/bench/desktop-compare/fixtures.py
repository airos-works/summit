#!/usr/bin/env python3
"""The local pages of desktop-compare: 24 articles, each with a background colour of its own.

/page/N is about 23 KB of text (60 paragraphs), 8 pictures of about 47 KB, a style sheet and a script that fills a table. Every page is
on an address of its own (127.0.0.N, port 8000), so that a browser that keeps sites apart has as many sites as tabs.
screenwatch finds a page on the screen by its colour. Nothing is random: every run gets the same bytes.
"""
import http.server
import random
import struct
import sys
import threading
import zlib

PORT = 8000
COLORS = [f'{r:02x}{g:02x}{b:02x}' for r in (0xa1, 0xc3, 0xe5) for g in (0xa1, 0xc3, 0xe5) for b in (0xa1, 0xc3, 0xe5)
          if not r == g == b]
WORDS = ('the river ran past an old mill where nobody had ground corn since the railway came and the path beside it was '
         'used by walkers who wanted the quiet more than the view').split()


def url(n):
    return f'http://127.0.0.{n}:{PORT}/page/{n}'


def color(n):
    return COLORS[(n - 1) % len(COLORS)]


def picture(n, i):
    """A 160 x 120 PNG with a gradient and some noise (about 7 KB)."""
    rng = random.Random(n * 100 + i)
    rows = b''.join(b'\0' + bytes(v for x in range(160) for v in ((x + n * 9) % 256, (y * 2 + i * 20) % 256,
                                                                  rng.randrange(8) * 8)) for y in range(120))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 160, 120, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))


def page(n):
    rng = random.Random(n)
    out = [f'<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><title>Page {n}</title>'
           f'<link rel="icon" href="data:,"><link rel="stylesheet" href="/style.css"><style>html{{background:#{color(n)}}}'
           f'</style></head><body><h1>Page {n}</h1><div id="pictures">']
    out += [f'<img src="/picture/{n}/{i}.png" width="160" height="120" alt="">' for i in range(8)]
    out.append('</div>')
    for i in range(60):
        if i % 10 == 0:
            out.append(f'<h2>Part {i // 10 + 1}</h2>')
        out.append('<p>' + ' '.join(rng.choice(WORDS) for _ in range(rng.randrange(40, 90))) + f' <a href="#p{i}">{i}</a>.</p>')
    out.append('<table id="table"></table><script src="/script.js"></script></body></html>')
    return ''.join(out).encode()


STYLE = b"""body{margin:24px auto;max-width:760px;font:16px/1.5 "DejaVu Sans",sans-serif;color:#222}
#pictures{display:grid;grid-template-columns:repeat(4,1fr);gap:8px}
#pictures img{border-radius:6px;max-width:100%;height:auto}
h1,h2{font-family:"DejaVu Serif",serif}table{border-collapse:collapse;width:100%}td{border:1px solid #6666;padding:2px 6px}
"""
SCRIPT = b"""const table = document.getElementById("table");
for (let i = 0; i < 300; ++i) {
    const row = table.insertRow();
    for (let j = 0; j < 5; ++j)
        row.insertCell().textContent = (i * 31 + j * 17) % 1000;
}
"""


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    cache = {}
    disable_nagle_algorithm = True  # else a kept-alive connection waits 40 ms for an acknowledgement

    def do_GET(self):
        parts = self.path.split('?')[0].strip('/').split('/')
        kind, body = 'text/html; charset=utf-8', None
        try:
            if self.path in self.cache:
                kind, body = self.cache[self.path]
            elif parts[0] == 'page':
                body = page(int(parts[1]))
            elif parts[0] == 'picture':
                kind, body = 'image/png', picture(int(parts[1]), int(parts[2].split('.')[0]))
            elif parts[0] == 'style.css':
                kind, body = 'text/css', STYLE
            elif parts[0] == 'script.js':
                kind, body = 'text/javascript', SCRIPT
        except (IndexError, ValueError):
            body = None
        if body is None:
            self.send_error(404)
            return
        self.cache[self.path] = (kind, body)
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(body)))
        if parts[0] != 'page':
            self.send_header('Cache-Control', 'max-age=86400')
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 256


def start():
    server = Server(('0.0.0.0', PORT), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    # Made before anything is timed.
    for n in range(1, len(COLORS) + 1):
        Handler.cache[f'/page/{n}'] = ('text/html; charset=utf-8', page(n))
        for i in range(8):
            Handler.cache[f'/picture/{n}/{i}.png'] = ('image/png', picture(n, i))
    return server


if __name__ == '__main__':
    start()
    print(f'pages on port {PORT}', file=sys.stderr)
    threading.Event().wait()
