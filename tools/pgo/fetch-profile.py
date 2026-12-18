#!/usr/bin/env python3
"""fetch-profile.py KEY DIR: the Clang profile engine/pgo.json names for KEY
(linux-x86_64, linux-arm64), downloaded into DIR, checked against its SHA-256
and unpacked. Prints its path, DIR/<sha256>.profdata (a new profile has a new
name, so the engine is compiled again), or nothing when engine/pgo.json has no
KEY. Keeps the last few profiles in DIR. (The GCC profiles of the Haiku and
air/OS engines: airos-ci summit/build-engine.sh.)
"""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile
import urllib.request

key, directory = sys.argv[1], pathlib.Path(sys.argv[2])
entry = json.loads((pathlib.Path(__file__).resolve().parents[2] / 'engine/pgo.json').read_text()).get(key)
if not entry:
    sys.exit(0)
profile = directory / f"{entry['sha256']}.profdata"
if not profile.exists():
    directory.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=directory) as work:
        packed = pathlib.Path(work) / 'profile.zst'
        with urllib.request.urlopen(entry['url'], timeout=300) as response:
            packed.write_bytes(response.read())
        if hashlib.sha256(packed.read_bytes()).hexdigest() != entry['sha256']:
            sys.exit(f"{entry['url']}: wrong sha256")
        unpacked = pathlib.Path(work) / 'profile'
        subprocess.run(['zstd', '-q', '-d', str(packed), '-o', str(unpacked)], check=True)
        unpacked.chmod(0o644)
        unpacked.rename(profile)
    for old in sorted(directory.glob('*.profdata'), key=lambda p: p.stat().st_mtime)[:-4]:
        if old != profile:
            old.unlink()
print(profile.resolve())
