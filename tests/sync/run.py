#!/usr/bin/env python3
"""Run the browser worker against a throwaway, loopback-only WebDAV drive."""
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    test, transport, server = (Path(p).resolve() for p in sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="summit-sync-") as work:
        cloud = Path(work) / "drive"
        cloud.mkdir()
        with subprocess.Popen([server, cloud], stdout=subprocess.PIPE, text=True) as fixture:
            try:
                url = fixture.stdout.readline().strip()
                if not url.startswith("http://127.0.0.1:"):
                    raise RuntimeError("WebDAV server did not start")
                subprocess.run([test, transport, Path(work) / "profiles", cloud, url], check=True, timeout=300)
            finally:
                fixture.terminate()


if __name__ == "__main__":
    main()
