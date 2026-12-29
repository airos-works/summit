#!/usr/bin/env python3
"""Serve Summit's shared profile-training workload (workload.json, docs/pgo.md).

    serve.py OUT_DIR [--port 8940] [--speedometer DIR] [--jetstream DIR] [--motionmark DIR]

Any browser on any platform runs a segment from one URL:

    http://127.0.0.1:PORT/__pgo/segment/NAME      (NAME: a segment of workload.json)

The server sends it to the segment's start page as often as the segment's
`runs` (?runs=N on that URL overrides it). Each page or benchmark ends by
going to /__pgo/finished/NAME; after the last run the server writes
OUT_DIR/NAME.done, which drivers wait for. Results: Speedometer's, JetStream's
and MotionMark's in OUT_DIR/NAME-RUN.json, the training pages' and the load
timings in OUT_DIR/reports.jsonl. The benchmark checkouts are served as they
are, with a small script added to each one's start page that reports the
result and moves on (and for Speedometer the cross-origin isolation headers of
browserbench.org). Serve on loopback (an SSH or adb forward for another
machine): Speedometer is only cross-origin isolated in a secure context.

Checkouts (defaults under the repository's .cache):
  git clone --depth 1 --branch release/3.1 https://github.com/WebKit/Speedometer .cache/speedometer-3.1
  git clone --depth 1 --branch JetStream3.0 https://github.com/WebKit/JetStream .cache/jetstream-3.0
  git clone --depth 1 --branch release/MotionMark1.3.1 https://github.com/WebKit/MotionMark .cache/motionmark-1.3.1
"""
import argparse
import email.utils
import hashlib
import html
import http.server
import json
import mimetypes
import pathlib
import random
import threading
import time
import urllib.parse

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WORKLOAD = json.loads((HERE / 'workload.json').read_text())
SEGMENTS = {**WORKLOAD['segments'], **WORKLOAD['measure']}

MIME = {'.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.json': 'application/json',
        '.html': 'text/html; charset=utf-8', '.css': 'text/css', '.svg': 'image/svg+xml', '.z': 'application/octet-stream'}

# Added to the benchmarks' start pages. Each reports its result to the server
# and then goes on; nothing runs while the benchmark measures.
SPEEDOMETER = r'''<script type="module" id="summit-pgo">
const client = globalThis.benchmarkClient;
const finish = (kind, payload) => fetch("/__pgo/result/speedometer?kind=" + kind, { method: "POST", body: JSON.stringify(payload) })
    .finally(() => location.assign("/__pgo/finished/speedometer"));
const environment = () => ({ href: location.href, userAgent: navigator.userAgent, crossOriginIsolated: globalThis.crossOriginIsolated === true,
    hardwareConcurrency: navigator.hardwareConcurrency, innerWidth, innerHeight, devicePixelRatio, visibilityState: document.visibilityState });
const wrap = (name, after) => {
    const original = client[name];
    client[name] = function (...args) {
        const value = typeof original === "function" ? original.apply(this, args) : undefined;
        after.apply(this, args);
        return value;
    };
};
wrap("didFinishLastIteration", async function (metrics) {
    const { params } = await import("./resources/params.mjs");
    const plain = JSON.parse(JSON.stringify(metrics));
    finish("result", { benchmark: "Speedometer 3.1", instrumented: false, params: JSON.parse(JSON.stringify(params)), environment: environment(),
        displayed: { score: document.getElementById("result-number").textContent, confidence: document.getElementById("confidence-number").textContent,
            valid: document.getElementById("summary").className },
        score: plain.Score, metrics: plain, measuredValuesList: this._measuredValuesList });
});
wrap("handleError", (error) => finish("error", { message: String(error), stack: error && error.stack, environment: environment() }));
</script>
'''
JETSTREAM = r'''<script id="summit-pgo">
addEventListener("JetStreamDone", (event) => {
    fetch("/__pgo/result/jetstream", { method: "POST", body: JSON.stringify({ benchmark: "JetStream 3.0", userAgent: navigator.userAgent, results: event.detail }) })
        .finally(() => location.assign("/__pgo/finished/jetstream"));
});
</script>
'''
MOTIONMARK = r'''<script type="module" id="summit-pgo">
const determined = benchmarkController.frameRateDeterminationComplete;
benchmarkController.frameRateDeterminationComplete = function (rate) {
    determined.call(this, rate);
    setTimeout(() => benchmarkController.startBenchmark(), 500);
};
const finished = benchmarkRunnerClient.didFinishLastIteration;
benchmarkRunnerClient.didFinishLastIteration = function () {
    finished.call(this);
    const results = this.results;
    fetch("/__pgo/result/motionmark", { method: "POST", body: JSON.stringify({ benchmark: "MotionMark " + results.version, userAgent: navigator.userAgent,
        score: results.score, scoreLowerBound: results._results.scoreLowerBound, scoreUpperBound: results._results.scoreUpperBound,
        frameRate: results._targetFrameRate, iterations: results.results }) })
        .finally(() => location.assign("/__pgo/finished/motionmark"));
};
</script>
'''

WORDS = ('profile engine layout style paint render script parser frame tile scroll cache network socket stream video '
         'audio font glyph summit mountain river valley glacier ridge harbor market library garden station bridge '
         'quickly slowly gently bright quiet ancient modern tiny vast careful').split()


def sentence(rng, n):
    return ' '.join(rng.choice(WORDS) for _ in range(n))


def article():
    """A long article: sections, paragraphs with inline markup, lists, quotes, figures, a table of contents."""
    rng = random.Random(1)
    sections = []
    toc = []
    for s in range(1, 41):
        toc.append(f'<li><a href="#s{s}">{sentence(rng, 3).title()}</a></li>')
        parts = [f'<section id="s{s}"><h2>{s}. {sentence(rng, 5).title()}</h2>']
        if s % 6 == 0:
            parts.append(f'<aside><strong>Note.</strong> {sentence(rng, 25)}.</aside>')
        for p in range(5):
            words = [rng.choice(WORDS) for _ in range(rng.randint(50, 110))]
            for i in range(3, len(words) - 3, rng.randint(9, 17)):
                kind = rng.randrange(4)
                if kind == 0:
                    words[i] = f'<a href="#s{rng.randint(1, 40)}">{words[i]}</a>'
                elif kind == 1:
                    words[i] = f'<em>{words[i]}</em>'
                elif kind == 2:
                    words[i] = f'<code>{words[i]}()</code>'
                else:
                    words[i] = f'<strong>{words[i]}</strong>'
            parts.append(f'<p>{" ".join(words).capitalize()} end.</p>')
        if s % 3 == 0:
            parts.append('<ul>' + ''.join(f'<li>{sentence(rng, 8)}</li>' for _ in range(6)) + '</ul>')
        if s % 4 == 0:
            parts.append(f'<blockquote><p>{sentence(rng, 30)}.</p></blockquote>')
        if s % 5 == 0:
            hue = rng.randrange(360)
            parts.append(f'<figure><svg width="160" height="90" viewBox="0 0 160 90"><rect width="160" height="90" fill="hsl({hue} 60% 70%)"/>'
                         f'<circle cx="{rng.randint(20, 140)}" cy="45" r="30" fill="hsl({hue + 90} 60% 50%)"/></svg>'
                         f'<figcaption>{sentence(rng, 12)}.</figcaption></figure>')
        if s % 8 == 0:
            parts.append('<table class="data"><tr><th>Item</th><th>Value</th></tr>' + ''.join(
                f'<tr><td>{sentence(rng, 2)}</td><td class="num">{rng.random() * 1000:.2f}</td></tr>' for _ in range(8)) + '</table>')
        parts.append('</section>')
        sections.append(''.join(parts))
    return f'<article><h1>{sentence(rng, 6).title()}</h1><nav class="toc"><ol>{"".join(toc)}</ol></nav>{"".join(sections)}</article>'


def grid():
    rng = random.Random(2)
    tags = ['travel', 'food', 'art', 'tech', 'music', 'sport', 'news', 'home']
    cards = []
    for i in range(600):
        chosen = rng.sample(tags, rng.randint(1, 3))
        cards.append(f'<div class="card" data-tags="{" ".join(chosen)}" style="--h: {rng.randrange(360)}"><div class="thumb"></div>'
                     f'<div class="body"><h3>{sentence(rng, 3).title()}</h3><p>{sentence(rng, rng.randint(8, 24))}.</p>'
                     f'<div class="tags">{"".join(f"<span>{t}</span>" for t in chosen)}</div></div></div>')
    return '\n'.join(cards)


def table():
    rng = random.Random(3)
    cities = ['Berlin', 'Lisbon', 'Osaka', 'Nairobi', 'Lima', 'Oslo', 'Hanoi', 'Quebec', 'Lagos', 'Perth', 'Seville', 'Tbilisi']
    rows = []
    for i in range(1, 1501):
        status = 'open' if rng.random() < .6 else 'closed'
        rows.append(f'<tr><td>{i}</td><td>{sentence(rng, 2).title()}</td><td>{rng.choice(cities)}</td>'
                    f'<td class="num">{rng.random() * 5000:.2f}</td><td>2026-{rng.randint(1, 12):02}-{rng.randint(1, 28):02}</td>'
                    f'<td class="status-{status}">{status}</td></tr>')
    return '\n'.join(rows)


def records(n):
    rng = random.Random(4)
    return [{'id': i, 'user': {'name': sentence(rng, 2).title(), 'email': f'user{i}@example.com', 'tags': rng.sample(WORDS, 3)},
             'total': rng.random() * 900, 'created': f'2026-{rng.randint(1, 12):02}-{rng.randint(1, 28):02}T10:00:00Z',
             'items': [{'sku': f'SKU-{rng.randrange(10 ** 6):06}', 'qty': rng.randint(1, 5), 'price': round(rng.random() * 99, 2)}
                       for _ in range(rng.randint(1, 4))]} for i in range(n)]


GENERATED = {'article': article, 'grid': grid, 'table': table}


class State:
    def __init__(self, out, instrumented=False):
        self.out = out
        self.instrumented = instrumented
        self.lock = threading.Lock()
        self.runs = {}      # segment -> runs wanted
        self.done = {}      # segment -> runs finished
        self.cache = {}

    def record(self, name, data):
        with self.lock:
            run = self.done.get(name, 0) + 1
            if self.instrumented:
                data['instrumented'] = True
            (self.out / f'{name}-{run}.json').write_text(json.dumps(data, indent=1) + '\n')

    def report(self, data):
        with self.lock, (self.out / 'reports.jsonl').open('a') as reports:
            run = self.done.get(data.get('segment'), 0) + 1
            reports.write(json.dumps({'time': time.time(), 'segmentRun': run, **data}) + '\n')


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    server_version = 'SummitPGO/1'

    def log_message(self, format, *args):
        pass

    def send(self, status, body=b'', content_type='text/plain; charset=utf-8', headers=()):
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        if self.command != 'HEAD' and body:
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass  # the page went on before the answer

    def redirect(self, location):
        self.send(302, b'', headers=[('Location', location), ('Cache-Control', 'no-store')])

    def body(self):
        return self.rfile.read(int(self.headers.get('Content-Length') or 0))

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        query = urllib.parse.parse_qs(url.query)
        path = urllib.parse.unquote(url.path)
        state = self.server.state
        if path.startswith('/__pgo/segment/'):
            name = path.rsplit('/', 1)[1]
            if name not in SEGMENTS or 'start' not in SEGMENTS[name]:
                return self.send(404, b'no such segment')
            with state.lock:
                state.runs[name] = int(query.get('runs', [SEGMENTS[name].get('runs', 1)])[0])
                state.done[name] = 0
                (state.out / f'{name}.done').unlink(missing_ok=True)
            return self.redirect(SEGMENTS[name]['start'])
        if path.startswith('/__pgo/finished/'):
            name = path.rsplit('/', 1)[1]
            with state.lock:
                state.done[name] = state.done.get(name, 0) + 1
                finished = state.done[name] >= state.runs.get(name, 1)
                if finished:
                    (state.out / f'{name}.done').write_text(f'{state.done[name]}\n')
            print(f'[serve] {name}: run {state.done[name]} of {state.runs.get(name, 1)} finished', flush=True)
            if not finished:
                return self.redirect(SEGMENTS[name]['start'])
            return self.send(200, f'<!DOCTYPE html><title>{html.escape(name)} finished</title><p>{html.escape(name)} finished.'.encode(),
                             'text/html; charset=utf-8')
        if path == '/__pgo/data.json':
            n = min(int(query.get('n', ['1000'])[0]), 20000)
            with state.lock:
                if n not in state.cache:
                    state.cache[n] = json.dumps(records(n)).encode()
            return self.send(200, state.cache[n], 'application/json', [('Cache-Control', 'no-store')])
        if path == '/__pgo/workload.json':
            return self.send(200, json.dumps(WORKLOAD).encode(), 'application/json')
        for prefix, root in self.server.roots.items():
            if path.startswith(prefix):
                return self.file(prefix, root, path[len(prefix):])
        if path in ('/', '/index.html'):
            return self.redirect('/pages/index.html')
        self.send(404, b'not found')

    def do_POST(self):
        url = urllib.parse.urlsplit(self.path)
        path = url.path
        state = self.server.state
        data = self.body()
        if path.startswith('/__pgo/result/'):
            name = path.rsplit('/', 1)[1]
            payload = json.loads(data or b'{}')
            payload['kind'] = urllib.parse.parse_qs(url.query).get('kind', ['result'])[0]
            state.record(name, payload)
            return self.send(204)
        if path == '/__pgo/report':
            state.report(json.loads(data or b'{}'))
            return self.send(204)
        if path == '/__pgo/echo':
            fields = {key: values[-1] for key, values in urllib.parse.parse_qs(data.decode()).items()}
            return self.send(200, json.dumps(fields).encode(), 'application/json')
        self.send(404, b'not found')

    def file(self, prefix, root, relative):
        if not relative or relative.endswith('/'):
            relative += 'index.html'
        target = (root / relative).resolve()
        if root.resolve() not in target.parents or not target.is_file():
            return self.send(404, b'not found')
        name = f'{prefix}{relative}'
        body = target.read_bytes()
        headers = []
        if prefix == '/pages/':
            headers.append(('Cache-Control', 'no-store'))
            if target.suffix == '.html':
                for key, make in GENERATED.items():
                    marker = f'<!--pgo:{key}-->'.encode()
                    if marker in body:
                        with self.server.state.lock:
                            cached = self.server.state.cache.setdefault(key, make().encode())
                        body = body.replace(marker, cached)
        else:
            injected = {'/speedometer/index.html': SPEEDOMETER, '/jetstream/index.html': JETSTREAM,
                        '/motionmark/MotionMark/index.html': MOTIONMARK}.get(name)
            if injected:
                body = body.replace(b'</body>', injected.encode() + b'</body>', 1) if b'</body>' in body else body + injected.encode()
            stat = target.stat()
            etag = '"%s"' % hashlib.sha1(body).hexdigest()[:16]
            headers += [('ETag', etag), ('Last-Modified', email.utils.formatdate(stat.st_mtime, usegmt=True))]
            if self.headers.get('If-None-Match') == etag:
                return self.send(304, b'', headers=headers)
        if prefix == '/speedometer/':
            # As browserbench.org: a cross-origin isolated page, whose
            # performance.now() WebKit makes finer.
            headers += [('Cross-Origin-Opener-Policy', 'same-origin'), ('Cross-Origin-Embedder-Policy', 'require-corp')]
        content_type = MIME.get(target.suffix) or mimetypes.guess_type(target.name)[0] or 'application/octet-stream'
        self.send(200, body, content_type, headers)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 128


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('out', type=pathlib.Path)
    parser.add_argument('--instrumented', action='store_true', help='label diagnostic results as instrumented')
    parser.add_argument('--port', type=int, default=8940)
    parser.add_argument('--bind', default='127.0.0.1')
    parser.add_argument('--speedometer', type=pathlib.Path, default=ROOT / '.cache/speedometer-3.1')
    parser.add_argument('--jetstream', type=pathlib.Path, default=ROOT / '.cache/jetstream-3.0')
    parser.add_argument('--motionmark', type=pathlib.Path, default=ROOT / '.cache/motionmark-1.3.1')
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    server = Server((args.bind, args.port), Handler)
    server.state = State(args.out, args.instrumented)
    server.roots = {'/pages/': HERE / 'pages', '/speedometer/': args.speedometer, '/jetstream/': args.jetstream,
                    '/motionmark/': args.motionmark}
    missing = [prefix for prefix, root in server.roots.items() if not root.is_dir()]
    print(f'[serve] http://{args.bind}:{args.port}/__pgo/segment/NAME, results in {args.out}'
          + (f' (missing: {" ".join(missing)})' if missing else ''), flush=True)
    server.serve_forever()


if __name__ == '__main__':
    main()
