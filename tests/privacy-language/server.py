#!/usr/bin/env python3
"""What a site learns of the browser's language (#472, Blend in).

python3 server.py PORT, then open http://127.0.0.1:PORT/ . The page shows the
Accept-Language of its own request and of a fetch() and an image, beside
navigator.language(s) and Intl's default locale, as JSON in window.languageResult
once the page has loaded (read it with the MCP server's evaluate tool).
"""
import json
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

seen = {}

PAGE = """<!doctype html><meta charset=utf-8><title>language</title>
<pre id=out>...</pre>
<script>
const page = %s;
(async () => {
  const sub = await (await fetch('/echo')).json();
  await new Promise(r => { const i = new Image(); i.onload = i.onerror = r; i.src = '/img.gif'; });
  const img = await (await fetch('/seen')).json();
  window.languageResult = {
    pageAcceptLanguage: page, fetchAcceptLanguage: sub.acceptLanguage, imageAcceptLanguage: img.image,
    language: navigator.language, languages: navigator.languages,
    intlLocale: Intl.DateTimeFormat().resolvedOptions().locale,
    numberLocale: new Intl.NumberFormat().resolvedOptions().locale,
    timeZone: Intl.DateTimeFormat().resolvedOptions().timeZone,
  };
  document.getElementById('out').textContent = JSON.stringify(window.languageResult, null, 1);
})();
</script>"""


class Handler(BaseHTTPRequestHandler):
    def send(self, body, kind):
        data = body.encode()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        language = self.headers.get("Accept-Language")
        path = self.path.split("?")[0]
        if path == "/echo":
            self.send(json.dumps({"acceptLanguage": language}), "application/json")
        elif path == "/img.gif":
            seen["image"] = language
            data = bytes.fromhex("47494638396101000100800000000000ffffff21f90401000000002c00000000010001000002024401003b")
            self.send_response(200)
            self.send_header("Content-Type", "image/gif")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif path == "/seen":
            self.send(json.dumps(seen), "application/json")
        else:
            self.send(PAGE % json.dumps(language), "text/html; charset=utf-8")

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    ThreadingHTTPServer(("0.0.0.0", int(sys.argv[1]) if len(sys.argv) > 1 else 8000), Handler).serve_forever()
