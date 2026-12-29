#!/usr/bin/env python3
"""Measure the eight-site tab one browser at a time with the Linux SDK."""
import argparse
import os
from pathlib import Path
import statistics
import subprocess
import sys


def measure(root, image, desktop, isolation):
    binary = f"/build/summit-{desktop}"
    command = [
        "docker", "run", "--rm", "--init", "--network", "none", "--shm-size=1g",
        "--user", f"{os.getuid()}:{os.getgid()}",
        "-v", f"{root}/engine/x86_64:/opt/summit:ro",
        "-v", f"{root}/deps/x86_64:/opt/summit-deps:ro",
        "-v", f"{root}/build/app-x86_64:/build:ro",
        "-v", f"{Path(__file__).resolve().parent}:/tests:ro",
        "-e", f"SUMMIT_SITE_ISOLATION={isolation}", "-e", "SUMMIT_HTTPS_FIRST=0",
        "-e", "LD_LIBRARY_PATH=/opt/summit/lib:/opt/summit-deps/lib",
        "-e", "DISPLAY=:7", "-e", "GDK_BACKEND=x11", "-e", "QT_QPA_PLATFORM=xcb",
        "-e", "GTK_A11Y=none", "-e", "GSETTINGS_BACKEND=memory",
        "-e", "LIBGL_ALWAYS_SOFTWARE=1", "-e", "GSK_RENDERER=cairo",
        # As in the original memory run, only the loopback fixture is accessible.
        "-e", "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1",
    ]
    for i in range(8):
        command.extend(["--add-host", f"frame{i}.test:127.0.0.1"])
    command.extend([image, "bash", "-ec", """
        export HOME=$(mktemp -d) XDG_RUNTIME_DIR=$(mktemp -d)
        Xvfb :7 -screen 0 1280x800x24 -nolisten tcp &
        exec dbus-run-session -- bash -ec '
            /opt/summit/bin/WPEWebDriver --port=4444 &
            for attempt in {1..100}; do
                if (: </dev/tcp/127.0.0.1/4444) 2>/dev/null; then break; fi
                sleep .1
            done
            python3 -u /tests/site-isolation.py --memory sites "$1"
        ' bash "$1"
    """, "bash", binary])
    output = subprocess.check_output(command, text=True, timeout=150)
    row, = (line for line in output.splitlines() if line.startswith("busy,"))
    _, frames, processes, pss = row.split(",")
    # One process for each site (including the parent), with at most one spare.
    expected = 9 if isolation else 1
    if int(frames) != 8 or int(processes) not in (expected, expected + 1):
        raise RuntimeError(f"Unexpected frame or process count on {desktop}: {row}")
    return int(processes), float(pss)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pairs", type=int, default=3)
    args = parser.parse_args()
    if args.pairs < 1 or not os.environ.get("SUMMIT_LINUX_ROOT"):
        parser.error("Set SUMMIT_LINUX_ROOT and use at least one pair")
    root = Path(os.environ["SUMMIT_LINUX_ROOT"]).resolve()
    image = os.environ.get("SUMMIT_LINUX_IMAGE", "summit-linux-build:6")
    runs = {"gnome": ([], []), "kde": ([], [])}
    print("desktop,pair,isolation,web_processes,pss_MiB", flush=True)
    # Concurrent containers map the same libraries. Their shared pages would
    # be divided among both browsers, changing the denominator of the ratio.
    for pair in range(args.pairs):
        for desktop, samples in runs.items():
            for isolation in (pair % 2, 1 - pair % 2):
                processes, pss = measure(root, image, desktop, isolation)
                samples[isolation].append(pss)
                print(f"{desktop},{pair + 1},{isolation},{processes},{pss:.1f}", flush=True)
    passed = True
    for desktop, samples in runs.items():
        off, on = map(statistics.median, samples)
        print(f"{desktop} median off {off:.1f} MiB, on {on:.1f} MiB, {on / off:.3f}x", file=sys.stderr)
        passed &= on <= 1.5 * off
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
