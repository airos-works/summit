#!/usr/bin/env python3
"""Manual Windows local network access checks in a fresh Summit profile.

Start this server and launch Summit with SUMMIT_LNA_PUBLIC_FOR_TESTING=127.0.0.1:18985.
Open http://127.0.0.1:18985/ and try each button with no saved decision.
No "target connected" line may appear before Allow, or after Don't allow.
Use a new tab for a new decision if Remember was unchecked. WebSocket
only tests the handshake. Cancel or remove the small test download.
Open http://127.0.0.1:18986/page directly and reload. Both loads, including
the image, should work without a question.

For #1087 set SUMMIT_LNA_PUBLIC_FOR_TESTING=127.0.0.1:18985,127.0.0.1:18987.
Open each path in FRAMES below on port 18985. /alias, /header-allow and
/policy-allow should ask and fetch after Allow. The other cases must say
Denied without asking, even with a saved Allow answer.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Thread


# Frame allow attribute, optional policy on the embedding document.
FRAMES = {
    '/alias': ('local-network-access', None),
    '/explicit': ("local-network-access; loopback-network 'none'", None),
    '/reverse': ("loopback-network 'none'; local-network-access", None),
    '/header-allow': ('loopback-network', 'local-network-access=*'),
    '/policy-block': ('loopback-network', 'local-network-access=()'),
    '/policy-allow': ('loopback-network', 'local-network-access=(), loopback-network=*'),
    '/header-deny': ('loopback-network', 'local-network-access=*, loopback-network=()'),
}


class Handler(BaseHTTPRequestHandler):
    def setup(self):
        if self.server.server_port == 18986:
            print('target connected', flush=True)
        super().setup()

    def do_GET(self):
        content = 'text/html'
        policy = None
        if self.server.server_port == 18987:
            body = b"""<!doctype html><title>Frame</title><script>
fetch('http://127.0.0.1:18986/frame-fetch',{mode:'no-cors'}).then(
  () => parent.postMessage('Fetched', 'http://127.0.0.1:18985'),
  () => parent.postMessage('Denied', 'http://127.0.0.1:18985'));
</script>"""
        elif self.server.server_port == 18985 and self.path in FRAMES:
            allow, policy = FRAMES[self.path]
            body = f"""<!doctype html><title>Waiting</title><script>
onmessage = event => {{
    if (event.origin === 'http://127.0.0.1:18987')
        document.title = document.querySelector('output').value = event.data;
}};
</script><output>Waiting</output>
<iframe allow="{allow}" src="http://127.0.0.1:18987/"></iframe>""".encode()
        elif self.server.server_port == 18985:
            body = b"""<!doctype html><title>Network test</title>
<button onclick="fetch('http://127.0.0.1:18986/fetch',{mode:'no-cors'}).then(()=>document.title='Fetched',()=>document.title='Denied')">Fetch</button>
<button onclick="new WebSocket('ws://127.0.0.1:18986/socket')">Socket</button>
<a download href="http://127.0.0.1:18986/save">Download</a>"""
        elif self.path == '/page':
            body = b'<!doctype html><title>Local page</title>Local image <img src="/dot.svg">'
        elif self.path == '/dot.svg':
            content = 'image/svg+xml'
            body = b'<svg xmlns="http://www.w3.org/2000/svg" width="40" height="40"><circle cx="20" cy="20" r="20" fill="red"/></svg>'
        else:
            body = b'local request'
        self.send_response(200)
        if policy:
            self.send_header('Permissions-Policy', policy)
        self.send_header('Content-Type', content)
        if self.path == '/save':
            self.send_header('Content-Disposition', 'attachment; filename=local-check.txt')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == '__main__':
    with ThreadingHTTPServer(('127.0.0.1', 18986), Handler) as target:
        Thread(target=target.serve_forever, daemon=True).start()
        with ThreadingHTTPServer(('127.0.0.1', 18987), Handler) as frame:
            Thread(target=frame.serve_forever, daemon=True).start()
            with ThreadingHTTPServer(('127.0.0.1', 18985), Handler) as public:
                public.serve_forever()
