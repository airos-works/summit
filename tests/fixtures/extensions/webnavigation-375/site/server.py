# Serves this folder; /slow.js?delay=MS answers after MS milliseconds, so the
# document's DOMContentLoaded comes well after its commit.
import http.server, sys, time, urllib.parse

class Handler(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        if url.path == '/slow.js':
            delay = int(urllib.parse.parse_qs(url.query).get('delay', ['1000'])[0])
            time.sleep(delay / 1000)
            body = b'window.slowScriptRanAt = Date.now();'
            self.send_response(200)
            self.send_header('Content-Type', 'text/javascript')
            self.send_header('Content-Length', str(len(body)))
            self.send_header('Cache-Control', 'no-store')
            self.end_headers()
            self.wfile.write(body)
            return
        super().do_GET()

http.server.ThreadingHTTPServer(('', int(sys.argv[1]) if len(sys.argv) > 1 else 8903), Handler).serve_forever()
