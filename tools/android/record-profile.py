#!/usr/bin/env python3
"""Record an Android engine profile from a debuggable, instrumented Summit (docs/android.md)."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import threading
import time

PGO = Path(__file__).resolve().parents[1] / "pgo"
sys.path.insert(0, str(PGO))
import serve


def adb(*args, **kwargs):
    return subprocess.run(["adb", *args], check=True, timeout=300, **kwargs)


def shell(*args):
    return adb("shell", shlex.join(args), capture_output=True, text=True).stdout.strip()


def train(args, server):
    port = server.server_port

    def visit(url):
        result = shell("am", "start", "-a", "android.intent.action.VIEW", "-d", url, args.package)
        if "Error:" in result:
            raise RuntimeError(result)

    visit(f"http://127.0.0.1:{port}/__pgo/segment/speedometer?runs=2")
    print("Running Speedometer 3.1 twice", flush=True)
    deadline = time.monotonic() + serve.SEGMENTS["speedometer"]["timeout"]
    while not (args.out / "speedometer.done").exists():
        if time.monotonic() >= deadline:
            raise TimeoutError("Speedometer did not finish")
        time.sleep(2)
    for run in (1, 2):
        result = json.loads((args.out / f"speedometer-{run}.json").read_text())
        score = result.get("score", {}).get("mean", 0)
        if result["kind"] != "result" or not math.isfinite(score) or score <= 0:
            raise RuntimeError(f"Speedometer run {run} failed")
        print(f"Speedometer run {run} finished ({score:.2f}, training)", flush=True)
    width, height = map(int, re.findall(r"(\d+)x(\d+)", shell("wm", "size"))[-1])
    for url in serve.SEGMENTS["sites"]["urls"]:
        print(f"Scrolling {url}", flush=True)
        visit(url)
        time.sleep(serve.SEGMENTS["sites"]["dwell"])
        for _ in range(4):
            focus = shell("dumpsys", "window")
            if not any("mCurrentFocus=" in line and f" {args.package}/" in line
                       for line in focus.splitlines()):
                raise RuntimeError("Training app lost focus, stopping before scrolling")
            shell("input", "swipe", str(width // 2), str(3 * height // 4),
                  str(width // 2), str(height // 4), "400")
            time.sleep(1)
    time.sleep(15)  # The engine replaces its counters every ten seconds.


def merge(folder, output, profdata):
    profiles = sorted(folder.glob("*.profraw"))
    if not profiles:
        raise RuntimeError("No completed profiles. Was the engine built with SUMMIT_ANDROID_PGO=generate?")
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        candidate = Path(tmp) / "summit.profdata"
        subprocess.run([profdata, "merge", "-o", candidate, *profiles], check=True)
        subprocess.run([sys.executable, PGO / "check-capture.py", "clang", candidate,
                        "--llvm-profdata", profdata], check=True)
        candidate.rename(output)
        print(f"Merged {len(profiles)} captures into {output}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path, help="New output directory")
    parser.add_argument("--package", required=True, help="Installed training app ID")
    parser.add_argument("--speedometer", type=Path, default=serve.ROOT / ".cache/speedometer-3.1")
    parser.add_argument("--llvm-profdata", default=os.getenv("LLVM_PROFDATA", "llvm-profdata"))
    args = parser.parse_args()
    if not (args.speedometer / "index.html").is_file():
        parser.error("Supply a Speedometer 3.1 checkout with --speedometer")
    if not re.fullmatch(r"[a-zA-Z][\w.]*", args.package):
        parser.error("Invalid package")
    if not os.getenv("ANDROID_SERIAL"):
        parser.error("Select the training device with ANDROID_SERIAL")
    if not shutil.which(args.llvm_profdata):
        parser.error("Supply the NDK llvm-profdata executable with --llvm-profdata")
    args.out.mkdir(parents=True)
    package = args.package
    root = shell("run-as", package, "pwd")
    if not root.startswith("/"):
        parser.error("Use a debuggable training app")
    with serve.Server(("127.0.0.1", 0), serve.Handler) as server:
        port = f"tcp:{server.server_port}"
        remote = f"files/pgo-{server.server_port}"
        env = "files/summit.env"
        server.state = serve.State(args.out)
        server.roots = {"/speedometer/": args.speedometer}
        threading.Thread(target=server.serve_forever, daemon=True).start()
        adb("reverse", "--no-rebind", port, port)
        try:
            # Never overwrite a developer's existing switches or counters.
            shell("run-as", package, "mkdir", "-p", "files")
            shell("run-as", package, "mkdir", remote)
            switches = f"JSC_numberOfGCMarkers=1\nSUMMIT_PGO_DIR={root}/{remote}\n"
            shell("run-as", package, "sh", "-c", f"set -C; printf %s {shlex.quote(switches)} > {env}")
            try:
                shell("am", "force-stop", package)
                train(args, server)
            finally:
                shell("am", "force-stop", package)
                shell("run-as", package, "rm", env)
            # Keep interrupted writes (.writing) out of the merge. Use a
            # separate host path for each validated counter file.
            for name in shell("run-as", package, "ls", remote).splitlines():
                if re.fullmatch(r"[\w-]+\.profraw", name):
                    with (args.out / name).open("xb") as output:
                        adb("exec-out", "run-as", package, "cat", f"{remote}/{name}", stdout=output)
            try:
                merge(args.out, args.out / "summit.profdata", args.llvm_profdata)
            except (RuntimeError, subprocess.CalledProcessError):
                print(f"Training files retained at {root}/{remote}", file=sys.stderr)
                raise
            shell("run-as", package, "rm", "-r", remote)
        finally:
            adb("reverse", "--remove", port)
            server.shutdown()


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"Android profile recording failed: {error}")
