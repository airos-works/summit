#!/usr/bin/env python3
"""Serve a no-cache citation, redirect and slow response for manual preview checks (#580)."""

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import time


PAGE = """<!doctype html>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Reading</title>
<style>
body {font:18px sans-serif; margin:16px; height:5000px}
a,button,input {font:inherit; display:block; margin:8px 0; padding:10px}
output {overflow-wrap:anywhere}
</style>
<div style="height:500px"></div>
<a href="/redirect">Citation</a>
<a href="/slow">Slow page</a>
<a href="mailto:reader@example.test">Mail</a>
<input aria-label="Notes" placeholder="Notes">
<button onclick="sound()">Play tone</button>
<output></output>
<script>
const stamp = Date.now()
let audio
function sound() {
  audio = new AudioContext()
  const tone = audio.createOscillator(), gain = audio.createGain()
  gain.gain.value = .01
  tone.connect(gain).connect(audio.destination)
  tone.start()
  audio.resume()
}
function state() {
  return [location.pathname, stamp, scrollY, document.querySelector('input').value,
          document.activeElement.tagName, audio?.state, localStorage.getItem('store')]
}
function prepare() {
  const field = document.querySelector('input')
  field.value = 'Keep these notes'
  field.focus()
  scrollTo(0, 500)
}
if (location.pathname !== '/') {
  document.title = 'Citation'
  document.querySelector('div').remove()
}
setInterval(() => {document.querySelector('output').textContent = state().join(' | ')}, 250)
</script>""".encode()


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/article")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            return
        if self.path == "/slow":
            time.sleep(12)
        if self.path not in ("/", "/article", "/slow", "/other"):
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        try:
            self.wfile.write(PAGE)
        except ConnectionError:
            pass


if __name__ == "__main__":
    ThreadingHTTPServer(("127.0.0.1", 18580), Handler).serve_forever()
