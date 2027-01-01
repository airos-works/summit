#!/usr/bin/env python3
"""Serve a page that plays PlayReady streams in Summit for Windows, and say what it reports.

tools/windows/test-playready.py --license URL --pssh pssh.bin \\
    --file video.mp4 'video/mp4; codecs="avc1.4d401e"' cenc --file audio.mp4 'audio/mp4; codecs="mp4a.40.2"' cenc

Open the address it prints in the browser to test, and answer the question there. EME needs a secure origin, so the
address is on localhost: from another computer, bring the port over with ssh -R. The page talks to the licence server
itself. See docs/windows-playready.md for test media. Exit status 0 means playback ended or the expected
refusal occurred. The refusal checks need no files or licence server.
"""
import argparse
import http.server
import json
from pathlib import Path
import sys
import threading

PAGE = Path(__file__).with_name("playready.html")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--file", nargs=3, action="append", metavar=("PATH", "TYPE", "SCHEME"))
    parser.add_argument("--license", help="Address of a PlayReady licence server that knows the files' keys")
    parser.add_argument("--pssh", help="PlayReady's box, for files without one")
    parser.add_argument("--system", default="com.microsoft.playready.recommendation")
    parser.add_argument("--robustness", default="", help="150 or 2000, or 3000 for hardware video. Empty uses the browser's choice.")
    parser.add_argument("--seek", action="store_true", help="Seek near the end while playing")
    parser.add_argument("--embedded", action="store_true", help="Embed the player at 127.0.0.1 on a localhost page")
    negative = parser.add_mutually_exclusive_group()
    negative.add_argument("--refused", action="store_true", help="The key system must be unsupported")
    negative.add_argument("--denied", action="store_true", help="Access must succeed but creating keys must be denied")
    negative.add_argument("--no-eme", action="store_true", help="The EME API must be absent, as in Tor windows")
    parser.add_argument("--port", type=int, default=8791)
    parser.add_argument("--timeout", type=int, default=240)
    args = parser.parse_args()

    if not (args.refused or args.denied or args.no_eme) and not (args.file and args.license):
        parser.error("playback needs --file and --license")
    files = {f"{index}.mp4": Path(path).read_bytes() for index, (path, _, _) in enumerate(args.file or [])}
    test = {"system": args.system, "robustness": args.robustness, "license": args.license, "seek": args.seek,
            "tracks": [{"file": f"{index}.mp4", "type": kind, "scheme": scheme} for index, (_, kind, scheme) in enumerate(args.file or [])]}
    if not test["tracks"]:
        test["tracks"] = [{"type": 'video/mp4; codecs="avc1.4d401e"', "scheme": "cenc"}]
    if args.pssh:
        files["pssh.bin"] = Path(args.pssh).read_bytes()
        test["pssh"] = "pssh.bin"
    page = PAGE.read_text().replace("/*TEST*/null", json.dumps(test).replace("<", "\\u003c")).encode()
    result, finished = [], threading.Event()

    class Handler(http.server.BaseHTTPRequestHandler):
        def answer(self, body, kind):
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            name = self.path.split("?")[0].lstrip("/")
            if not name and args.embedded:
                frame = (f'<!doctype html><title>Embedded player</title><iframe width="760" height="850" '
                         f'allow="encrypted-media; autoplay" src="http://127.0.0.1:{args.port}/player"></iframe>')
                self.answer(frame.encode(), "text/html; charset=utf-8")
            elif name in ("", "player"):
                self.answer(page, "text/html; charset=utf-8")
            elif name in files:
                self.answer(files[name], "application/octet-stream")
            else:
                self.send_error(404)

        def do_POST(self):
            line = self.rfile.read(min(int(self.headers.get("Content-Length", 0)), 4096)).decode(errors="replace")
            self.answer(b"", "text/plain")
            print(line, flush=True)
            if line.startswith(("PASS ", "FAIL ")):
                result.append(line)
                finished.set()

        def log_message(self, *_):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print(f"Open http://localhost:{args.port}/", flush=True)
    finished.wait(args.timeout)
    server.shutdown()
    if not result:
        sys.exit("The page reported no result")
    expected = "PASS "
    if args.refused:
        expected = "FAIL request access: NotSupportedError"
    elif args.denied:
        expected = "FAIL create MediaKeys: NotSupportedError"
    elif args.no_eme:
        expected = "FAIL EME unavailable"
    sys.exit(0 if result[0].startswith(expected) else 1)


if __name__ == "__main__":
    main()
