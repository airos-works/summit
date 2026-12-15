#!/usr/bin/env python3
"""Fetch the SDK archives by digest, then let xwin extract and arrange them.

The runner has IPv4 connectivity. curl falls back when a Microsoft mirror
also advertises an unreachable IPv6 address. xwin 0.10 fails on that address.
"""
import concurrent.futures
import hashlib
import json
import pathlib
import subprocess

here = pathlib.Path(__file__).resolve().parent
cache = pathlib.Path(".xwin/dl")


def fetch(name, digest, url, *variants):
    expected = (digest, *variants)
    path = cache / name
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest() in expected:
        return path
    part = path.with_suffix(path.suffix + ".part")
    subprocess.run(["curl", "--proto", "=https", "-fsSL", "--retry", "4",
                    "-o", str(part), url], check=True)
    if hashlib.sha256(part.read_bytes()).hexdigest() not in expected:
        raise ValueError(f"Unexpected digest for {name}")
    part.replace(path)
    return path


def main():
    channel = json.loads((here / "sdk.json").read_text())
    manifest = channel["channelItems"][0]["payloads"][0]
    digest = manifest["sha256"]
    # Microsoft's CDN also serves a compact copy of this manifest. Both
    # describe 17.14.38010.16. The actual packages are pinned separately.
    index = fetch(f"pkg_manifest_{digest}.vsman", digest, manifest["url"],
                  "bd78f6c7cb9edc1e9247ef071a42c47fb0a5fe5c5636a118744c8388d801dae1")
    packages = json.loads(index.read_text(encoding="utf-8-sig"))["packages"]
    urls = {p["sha256"].lower(): p["url"] for package in packages
            for p in package.get("payloads", []) if "sha256" in p and "url" in p}
    paths = json.loads((here / "sdk-cache.json").read_text())
    with concurrent.futures.ThreadPoolExecutor(max_workers=5) as pool:
        jobs = [pool.submit(fetch, name, sha, urls[sha]) for name, sha in paths.items()]
        for job in jobs:
            job.result()


if __name__ == "__main__":
    main()
