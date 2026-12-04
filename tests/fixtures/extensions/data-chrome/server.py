#!/usr/bin/env python3
# Test server for the data fixtures: python3 server.py PORT
#   /auth?client_id&redirect_uri&scope[&prompt=none]  fake OAuth2 implicit flow:
#       redirects to redirect_uri#access_token=...; client_id "deny" gets
#       error=access_denied, and prompt=none with client_id "consent" gets
#       error=interaction_required.
#   /file/NAME   a small text file named NAME (Content-Disposition)
#   /status/N    an error page with HTTP status N
#   /slow/NAME   a file sent slowly (10 s), for estimatedEndTime
#   /page/TITLE  a page with that title
#   /changing    a page whose title changes at each load (history.onTitleChanged)
import http.server, sys, time, urllib.parse, itertools

counter = itertools.count(1)

class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        query = dict(urllib.parse.parse_qsl(url.query))
        parts = url.path.split("/")
        if url.path == "/auth":
            redirect = query.get("redirect_uri", "")
            client = query.get("client_id", "")
            if client == "deny":
                fragment = "error=access_denied"
            elif client == "consent" and query.get("prompt") == "none":
                fragment = "error=interaction_required"
            else:
                fragment = urllib.parse.urlencode({"access_token": "token-%d" % next(counter), "token_type": "Bearer",
                    "expires_in": "3600", "scope": query.get("scope", "")})
            self.send_response(302)
            self.send_header("Location", redirect + "#" + fragment)
            self.end_headers()
            return
        if len(parts) >= 3 and parts[1] == "file":
            body = ("file " + parts[2] + "\n").encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Disposition", 'attachment; filename="%s"' % parts[2])
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if len(parts) >= 3 and parts[1] == "slow":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Disposition", 'attachment; filename="%s"' % parts[2])
            self.send_header("Content-Length", str(10 * 1024))
            self.end_headers()
            for _ in range(10):
                self.wfile.write(b"x" * 1024)
                self.wfile.flush()
                time.sleep(1)
            return
        if len(parts) >= 3 and parts[1] == "status":
            body = b"error page\n"
            self.send_response(int(parts[2]))
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if url.path == "/changing":
            body = ("<title>Changing %d</title><p>page" % next(counter)).encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if len(parts) >= 3 and parts[1] == "page":
            body = ("<title>%s</title><p>page" % urllib.parse.unquote(parts[2])).encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(404)
        self.end_headers()

http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
