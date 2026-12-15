#!/usr/bin/env python3
"""Serve the two offline regression fixtures for #540 on consecutive loopback ports."""
import argparse
from contextlib import ExitStack
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import threading


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        # Each reload needs the fixture's scripts, even after another
        # navigation has installed the service worker.
        self.send_header('Cache-Control', 'no-store')
        super().end_headers()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=18540)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    # Both fixtures need the origin root. Only the second one installs
    # a service worker. Keep it out of the first one's scope.
    with ExitStack() as stack:
        for port, folder in enumerate(('blend-in-probe', 'fixtures/worker-noise'), args.port):
            handler = partial(Handler, directory=root / folder)
            server = stack.enter_context(ThreadingHTTPServer(('127.0.0.1', port), handler))
            threading.Thread(target=server.serve_forever, daemon=True).start()
            stack.callback(server.shutdown)
            print(f'{folder} at http://localhost:{port}/', flush=True)
        try:
            threading.Event().wait()
        except KeyboardInterrupt:
            pass


if __name__ == '__main__':
    main()
