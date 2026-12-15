#!/usr/bin/env python3
"""Local Blend in check. Open http://127.0.0.1:18549/ before and after a reload.
On an Android test device, use adb reverse tcp:18549 tcp:18549 first.
"""

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json

PAGE = b"""<!doctype html><meta name="viewport" content="width=device-width">
<title>Blend in</title><style>pre { white-space:pre-wrap; overflow-wrap:anywhere }</style>
<pre>Checking...</pre>
<script>
function limits(api) {
    const gl = document.createElement('canvas').getContext(api);
    if (!gl) return null;
    const names = ['MAX_TEXTURE_SIZE', 'MAX_RENDERBUFFER_SIZE', 'MAX_COMBINED_TEXTURE_IMAGE_UNITS',
        'MAX_VIEWPORT_DIMS', 'MAX_VARYING_VECTORS'];
    if (api === 'webgl2') names.push('MAX_UNIFORM_BLOCK_SIZE');
    const result = {};
    for (const name of names) {
        const value = gl.getParameter(gl[name]);
        result[name] = ArrayBuffer.isView(value) ? Array.from(value) : value;
    }
    result.rendererExtension = !!gl.getExtension('WEBGL_debug_renderer_info');
    return result;
}
async function sample() {
    const report = {navigation: NAVIGATION, fetch: await (await fetch('/language')).json(),
        languages: navigator.languages, locale: Intl.DateTimeFormat().resolvedOptions().locale,
        zone: Intl.DateTimeFormat().resolvedOptions().timeZone, offset: new Date().getTimezoneOffset(),
        agent: navigator.userAgent, webgl: limits('webgl'), webgl2: limits('webgl2')};
    document.querySelector('pre').textContent = JSON.stringify(report, null, 2);
    window.result = report;
}
sample();
</script>"""


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        language = json.dumps(self.headers.get('Accept-Language', '')).encode()
        if self.path == '/language':
            content, kind = language, 'application/json'
        else:
            content = PAGE.replace(b'NAVIGATION', language.replace(b'<', b'\\u003c'))
            kind = 'text/html'
        self.send_response(200)
        self.send_header('Content-Type', kind + '; charset=utf-8')
        self.send_header('Content-Length', str(len(content)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(content)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bind', default='127.0.0.1')
    args = parser.parse_args()
    ThreadingHTTPServer((args.bind, 18549), Handler).serve_forever()
