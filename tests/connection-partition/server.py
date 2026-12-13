#!/usr/bin/env python3
"""Connection partitioning by top-level site (#560): a test server for the
libsoup ports (Linux, Android) and air/OS.

  server.py [--port 8090]

Serves every host it is reached by on one port (point site-a.test, site-b.test
and tracker.test at it, e.g. in /etc/hosts or docker --add-host), keeping
HTTP/1.1 connections open:

  http://site-a.test:PORT/?n=1      a first-party page (n: the visit; tag=X
                                    logs it as site-a-X): three fetches in a
                                    row, an image and an iframe, all from
                                    tracker.test; its title is "done" at the end
  http://tracker.test:PORT/res?...  what the page asks for: each request is
                                    logged with the client's port, which names
                                    its TCP connection
  http://site-a.test:PORT/cdn       a page using Google Fonts and cdnjs; its
                                    title gives their connection times
  http://ANY:PORT/log               the log, one JSON object a line
  http://ANY:PORT/report            the log by top-level site: the
                                    connections each visit's tracker requests
                                    used, those two sites share (none may), and
                                    whether a site's later visits reused its own

Visit site-a, then site-b, then site-a again within a minute: with the pool
partitioned, site-b's tracker requests never use a connection site-a's used,
while each site reuses its own.
"""
import argparse, json, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

LOCK = threading.Lock()
ENTRIES = []

PAGE = """<!doctype html><meta charset=utf-8><title>loading</title>
<h1>%(site)s</h1><p id=out></p>
<img src="http://tracker.test:%(port)d/res?site=%(site)s&kind=img&n=%(n)s" width=1 height=1>
<script>
(async () => {
  for (let i = 1; i <= 3; i++)
    await fetch('http://tracker.test:%(port)d/res?site=%(site)s&kind=fetch&i=' + i + '&n=%(n)s', {mode: 'no-cors', cache: 'no-store'});
  const frame = document.createElement('iframe');
  frame.src = 'http://tracker.test:%(port)d/res?site=%(site)s&kind=frame&n=%(n)s';
  frame.onload = () => { document.getElementById('out').textContent = 'done'; document.title = 'done'; };
  document.body.appendChild(frame);
})();
</script>"""


# A page using fonts.gstatic.com and cdnjs, as many sites do: the second site
# that uses them pays for its own connections once the pool is partitioned.
# Its title is a JSON summary of those connections (Resource Timing).
CDN_PAGE = """<!doctype html><meta charset=utf-8><title>loading</title>
<link rel=stylesheet href="https://fonts.googleapis.com/css2?family=Roboto:wght@400&display=block">
<script src="https://cdnjs.cloudflare.com/ajax/libs/lodash.js/4.17.21/lodash.min.js"></script>
<h1 style="font-family: Roboto">%(site)s uses Google Fonts and cdnjs</h1>
<script>
addEventListener('load', () => document.fonts.ready.then(() => setTimeout(() => {
  const out = {};
  for (const e of performance.getEntriesByType('resource')) {
    const host = new URL(e.name).host;
    if (!/gstatic|googleapis|cdnjs/.test(host)) continue;
    out[host] = {connect: Math.round(e.connectEnd - e.connectStart), duration: Math.round(e.duration), protocol: e.nextHopProtocol};
  }
  const nav = performance.getEntriesByType('navigation')[0];
  out.load = Math.round(nav.loadEventStart);
  document.title = JSON.stringify(out);
}, 100)));
</script>"""


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *args):
        pass

    def send(self, body, content_type='text/html; charset=utf-8'):
        data = body.encode() if isinstance(body, str) else body
        self.send_response(200)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Access-Control-Allow-Origin', '*')
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        url = urlparse(self.path)
        host = (self.headers.get('Host') or '').split(':')[0]
        query = {k: v[0] for k, v in parse_qs(url.query).items()}
        if url.path == '/log':
            with LOCK:
                return self.send('\n'.join(json.dumps(e) for e in ENTRIES) + '\n', 'text/plain')
        if url.path == '/report':
            return self.send(report(), 'text/plain')
        if url.path == '/res':
            with LOCK:
                ENTRIES.append({'t': round(time.time(), 3), 'host': host, 'site': query.get('site', ''), 'kind': query.get('kind', ''),
                                'n': query.get('n', ''), 'port': self.client_address[1]})
            if query.get('kind') == 'frame':
                return self.send('<!doctype html><p>frame</p>')
            return self.send(b'GIF89a\x01\x00\x01\x00\x80\x00\x00\x00\x00\x00\xff\xff\xff!\xf9\x04\x01\x00\x00\x00\x00,'
                             b'\x00\x00\x00\x00\x01\x00\x01\x00\x00\x02\x02D\x01\x00;', 'image/gif')
        # ?tag=X: another label for the site in the log (e.g. its visit in a private window).
        site = host.split('.')[0] + ('-' + query['tag'] if query.get('tag') else '')
        if url.path == '/cdn':
            return self.send(CDN_PAGE % {'site': site})
        return self.send(PAGE % {'site': site, 'port': self.server.server_address[1], 'n': query.get('n', '1')})


def report():
    with LOCK:
        entries = list(ENTRIES)
    sites = {}
    for e in entries:
        sites.setdefault(e['site'] + ('#' + e['n'] if e['n'] else ''), []).append(e['port'])
    lines = []
    for visit, ports in sites.items():
        lines.append('%s: %d requests on %d connections %s' % (visit, len(ports), len(set(ports)), sorted(set(ports))))
    by_site = {}
    for e in entries:
        by_site.setdefault(e['site'], set()).add(e['port'])
    names = sorted(by_site)
    shared = []
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            common = by_site[a] & by_site[b]
            if common:
                shared.append('%s and %s share %s' % (a, b, sorted(common)))
    lines.append('SHARED ACROSS SITES: ' + ('; '.join(shared) if shared else 'none'))
    # Within a site: the connections a later visit took over from an earlier one.
    for name in names:
        visits = {}
        for e in entries:
            if e['site'] == name:
                visits.setdefault(e['n'], set()).add(e['port'])
        ordered = [visits[n] for n in sorted(visits)]
        reused = sum(1 for i in range(1, len(ordered)) if ordered[i] & set().union(*ordered[:i]))
        if len(ordered) > 1:
            lines.append('%s: %d of %d later visits reused a connection of an earlier one' % (name, reused, len(ordered) - 1))
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--port', type=int, default=8090)
    options = parser.parse_args()
    ThreadingHTTPServer(('0.0.0.0', options.port), Handler).serve_forever()


if __name__ == '__main__':
    main()
