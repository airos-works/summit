#!/usr/bin/env python3
"""Play Widevine streams in Summit on one Android device, with Widevine's public test licence server.

ANDROID_SERIAL=emulator-5554 tools/android/test-widevine.py --allow
ANDROID_SERIAL=... tools/android/test-widevine.py --file enc.mp4 'video/mp4; codecs="avc1.4d401e"' cbcs --file ...

Without --file it plays Shaka's public demo stream (AVC and AAC-LC, cenc). Files of one kind (video or audio) play one
after another. Make others with Shaka Packager and its documented widevine_test signer; docs/android-widevine.md has
the commands. The page talks to the licence server itself: no certificate, request or licence passes through here.
"""
import argparse
import http.server
import json
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import threading
import time
import urllib.request

SHAKA = "https://storage.googleapis.com/shaka-demo-assets/angel-one-widevine/"
DEMO = [("v-0144p-0100k-libx264.mp4", 'video/mp4; codecs="avc1.42c01e"', "cenc"),
        ("a-eng-0128k-aac-2c.mp4", 'audio/mp4; codecs="mp4a.40.2"', "cenc")]


def adb(*args, check=True):
    return subprocess.run(["adb", *args], check=check, capture_output=True, text=True).stdout


def tap(label):
    """Taps the button with this text, if the screen shows one."""
    adb("shell", "uiautomator", "dump", "/data/local/tmp/summit-ui.xml", check=False)
    screen = adb("shell", "cat", "/data/local/tmp/summit-ui.xml", check=False)
    found = re.search(rf'text="{label}"[^>]*bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"', screen)
    if not found:
        return False
    left, top, right, bottom = map(int, found.groups())
    adb("shell", "input", "tap", str((left + right) // 2), str((top + bottom) // 2))
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--file", nargs=3, action="append", metavar=("PATH", "TYPE", "SCHEME"))
    parser.add_argument("--allow", action="store_true", help="Tap Allow in the permission question")
    parser.add_argument("--block", action="store_true", help="Tap Block; the page must then be refused")
    parser.add_argument("--certificate", action="store_true", help="Give the server's certificate first, as Netflix does")
    parser.add_argument("--capabilities", action="store_true", help="Obtain access twice through MediaCapabilities for one audio file")
    parser.add_argument("--seek", action="store_true", help="Seek near the end while playing")
    parser.add_argument("--pssh", help="Base64 Widevine PSSH from the manifest for WebM or MP4 without an embedded PSSH")
    parser.add_argument("--abort", action="store_true", help="Call abort() between two files of a kind, as dash.js does")
    parser.add_argument("--package", default="works.airos.summit")
    parser.add_argument("--license", default="https://proxy.uat.widevine.com/proxy")
    args = parser.parse_args()
    if not os.environ.get("ANDROID_SERIAL"):
        sys.exit("Set ANDROID_SERIAL to the test device")
    if args.capabilities and (not args.file or len(args.file) != 1 or not args.file[0][1].startswith("audio/")):
        parser.error("--capabilities needs one audio file")
    files, tracks = {}, []
    for index, (path, kind, scheme) in enumerate(args.file or DEMO):
        name = f"{index}.mp4"
        if args.file:
            files[name] = Path(path).read_bytes()
        else:
            with urllib.request.urlopen(SHAKA + path, timeout=30) as response:
                files[name] = response.read(20_000_000)
        tracks.append({"file": name, "type": kind, "scheme": scheme})
    test = {"tracks": tracks, "certificate": args.certificate, "capabilities": args.capabilities,
            "seek": args.seek, "abort": args.abort, "license": args.license, "pssh": args.pssh}
    page = Path(__file__).with_name("widevine.html").read_text().replace("/*TEST*/null", json.dumps(test)).encode()
    token = "/" + secrets.token_urlsafe(16) + "/"
    messages = []
    done = threading.Event()

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            name = self.path.removeprefix(token)
            if self.path == token:
                body, kind = page, "text/html; charset=utf-8"
            elif self.path.startswith(token) and name in files:
                body, kind = files[name], "video/mp4"
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            if self.path != token + "progress" or not 0 < length <= 2000:
                self.send_error(404)
                return
            message = self.rfile.read(length).decode("utf-8", errors="replace")
            print(" ", ascii(message)[1:-1], flush=True)
            messages.append(message)
            self.send_response(204)
            self.end_headers()
            if message.startswith(("PASS ", "FAIL ")):
                done.set()

    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        port = f"tcp:{server.server_port}"
        adb("reverse", "--no-rebind", port, port)
        try:
            start = adb("shell", "date", "+%s.%3N").strip()
            adb("shell", "am", "start", "-a", "android.intent.action.VIEW", "-d", f"http://127.0.0.1:{server.server_port}{token}",
                "-n", f"{args.package}/works.airos.summit.ui.MainActivity")
            deadline = time.monotonic() + 130
            while not done.wait(1) and time.monotonic() < deadline:
                # The last two: messages sent together can arrive in either order.
                if (args.allow or args.block) and any(message.startswith("Asking") for message in messages[-2:]):
                    tap("Allow" if args.allow else "Block")
        finally:
            adb("reverse", "--remove", port, check=False)
            server.shutdown()
    last = messages[-1] if messages else ""
    if args.block:
        sys.exit(0 if last.startswith("FAIL create keys: NotSupportedError") else "The page was not refused")
    if not last.startswith("PASS "):
        sys.exit("Playback failed" if last.startswith("FAIL ") else "Timed out waiting for Summit")
    if any(track["type"].startswith("audio") for track in tracks):
        # The clock can advance even when the audio track was dropped.
        if "Widevine audio: delivered one second of PCM" not in adb("logcat", "-d", "-T", start):
            sys.exit("No decoded audio seen for this playback")
        print("  Decoded audio seen")


if __name__ == "__main__":
    main()
