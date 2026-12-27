#!/usr/bin/env python3
"""Run against a disposable air/OS VM with Summit running and its cache enabled.

Set MCP_URL and MCP_TOKEN for Summit and SUMMIT_HAIKU_VM and
SUMMIT_HAIKU_VM_PORT as for ssh.sh. QEMU forwards 10.0.2.2 to the host.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import sys
import threading
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'interop2026'))
from mcp import Client, text_of

COUNT = 512


class Page(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == '/':
            # Keep the document and all its modules alive during fdinfo.
            body = ('<!doctype html><script>window.loaded = 0;'
                    'onload = () => document.title = "loaded " + window.loaded</script>'
                    + ''.join(f'<script type="module" src="/{i}.js"></script>' for i in range(COUNT)))
            mime = 'text/html'
        elif self.path.endswith('.js') and self.path[1:-3].isdigit():
            # Distinct cacheable bodies large enough to use the file mapping path.
            body = 'window.loaded++; //' + self.path + 'x' * 12000
            mime = 'text/javascript'
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Type', mime)
        self.send_header('Cache-Control', 'public, max-age=3600')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body.encode('ascii'))


def check(url):
    client = Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **args):
        return json.loads(text_of(client.call(tool, args)))

    tab = call('open_tab', url=url, select=False)['opened']
    try:
        deadline = time.monotonic() + 90
        while True:
            item = next(t for w in call('tabs')['windows'] for t in w['tabs'] if t['id'] == tab)
            if item['title'] == f'loaded {COUNT}' and not item['loading']:
                break
            if item.get('loadOutcome') in ('failed', 'process-exited') or time.monotonic() > deadline:
                raise SystemExit(f"Modules did not load: {item['loadOutcome']} {item['title']}")
            time.sleep(0.5)
        # A disabled disk cache would also leave very few descriptors open.
        # Wait for the web process to replace responses with mapped buffers.
        team = int(item['webProcess'])
        while True:
            areas = subprocess.check_output([HERE / 'ssh.sh', f'listarea {team}'], text=True)
            mappings = sum('libWebKit' in line and 'mmap area' in line for line in areas.splitlines())
            if mappings >= COUNT * 3 // 4:
                break
            if time.monotonic() > deadline:
                raise SystemExit(f'Only {mappings} mappings found. Is the disk cache enabled?')
            time.sleep(1)
        info = subprocess.check_output([HERE / 'ssh.sh', f'fdinfo {team}'], text=True)
        if f'Team: ({team})' not in info or 'WebProcess' not in info:
            raise SystemExit('Could not inspect the test web process')
        count = sum(line.split()[0].isdigit() for line in info.splitlines() if line.strip())
        print(f'{COUNT} modules loaded, {mappings} WebKit mappings, {count} open descriptors')
        if not 0 < count < COUNT // 2:
            raise SystemExit('Expected the web process to release the cache descriptors')
    finally:
        call('tab_control', tab=tab, action='close')


if __name__ == '__main__':
    with ThreadingHTTPServer(('127.0.0.1', 0), Page) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        check(f'http://10.0.2.2:{server.server_port}/')
