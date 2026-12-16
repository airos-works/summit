#!/usr/bin/env python3
"""Finalize Setup before hashing it and check the tested identity at publication."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

POLICY = Path(__file__).resolve().parents[2] / "windows/Authenticode.json"


def publisher():
    policy = json.loads(POLICY.read_text(encoding="utf-8"))
    if policy == {"mode": "unsigned"}:
        return ""
    if (policy.get("mode") != "required" or set(policy) != {"mode", "publisher", "certificateSha256"}
            or not re.fullmatch(r"[\w][\w .,&'()-]{0,119}", policy["publisher"])
            or policy["publisher"] != policy["publisher"].strip()
            or not re.fullmatch(r"[0-9a-f]{64}", policy["certificateSha256"])):
        raise SystemExit("Invalid Windows signing policy")
    return policy["publisher"]


def sign(installer):
    if (os.environ.get("GITHUB_REPOSITORY") != "airos-works/summit"
            or os.environ.get("GITHUB_REF") != "refs/heads/main"):
        raise SystemExit("Signing is restricted to Summit's main branch")
    # The runner supplies the approved service adapter. Its credentials and
    # timestamping configuration stay outside the source and build directories.
    adapter = Path(os.environ.get("SUMMIT_SIGNING_DIR", "/data2/signing")) / "summit-authenticode"
    with tempfile.TemporaryDirectory(dir=installer.parent) as directory:
        signed = Path(directory) / installer.name
        subprocess.run([adapter, installer, signed], check=True)
        if signed.is_symlink() or not signed.is_file() or signed.stat().st_size <= installer.stat().st_size:
            raise SystemExit("No signed installer returned")
        signed.replace(installer)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--prepare", type=Path, metavar="INSTALLER")
    modes.add_argument("--tested-publisher", action="store_true")
    args = parser.parse_args()
    expected = publisher()
    if args.tested_publisher:
        if os.environ.get("SUMMIT_TESTED_PUBLISHER", "") != expected:
            raise SystemExit("Windows did not verify the configured publisher")
        print(expected)
    elif expected:
        sign(args.prepare.resolve(strict=True))


if __name__ == "__main__":
    main()
