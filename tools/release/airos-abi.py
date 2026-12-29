#!/usr/bin/env python3
"""Audit the Haiku interfaces used by the final air/OS package, including Mesa.

For a new baseline use --list on each architecture's combined staging tree,
then mark lines unique to one with its architecture. Review additions against the
minimum image before accepting them. See docs/airos-abi.md.
"""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent


def symbols(path, defined):
    mode = "--defined-only" if defined else "--undefined-only"
    output = subprocess.check_output(["nm", "-D", mode, "--format=posix", path], text=True)
    return {line.split()[0].replace("@@", "@") for line in output.splitlines() if line.strip()}


def inventory(name, arch):
    for line in (HERE / name).read_text().splitlines():
        if line.startswith(("arm64 ", "x86_64 ")):
            if not line.startswith(arch + " "):
                continue
            line = line.split(" ", 1)[1]
        yield line


def imports(stage, system, arch):
    libraries = {}
    for name in inventory("airos-libraries.txt", arch):
        exports = symbols(system / "lib" / name, True)
        libraries[name] = exports | {symbol.split("@")[0] for symbol in exports}
    for path in sorted(stage.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as stream:
            if stream.read(4) != b"\x7fELF":
                continue
        used = symbols(path, False)
        for name, exports in libraries.items():
            for symbol in used:
                if symbol not in exports:
                    continue
                yield path.relative_to(stage), f"{name} {symbol}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arch", choices=["x86_64", "arm64"])
    parser.add_argument("stage", type=Path)
    parser.add_argument("sysroot", type=Path)
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    system = args.sysroot / "boot/system"
    if args.list:
        for item in sorted({item for _, item in imports(args.stage, system, args.arch)}):
            print(item)
        return 0

    allowed = set(inventory("airos-imports.txt", args.arch))
    problems = []
    count = 0
    for path, item in imports(args.stage, system, args.arch):
        count += 1
        if item not in allowed:
            problems.append(f"{path} imports an unaudited symbol from {item}")
    if not count:
        problems.append(f"no Haiku imports under {args.stage}")

    # A layout or message change can keep every symbol name intact.
    for line in (HERE / "airos-headers.sha256").read_text().splitlines():
        digest, name = line.split()
        header = system / "develop/headers" / name
        if hashlib.sha256(header.read_bytes()).hexdigest() != digest:
            problems.append(f"review SDK header {name} for binary compatibility")
    if problems:
        print(*problems, sep="\n", file=sys.stderr)
        return 1
    print(f"air/OS ABI checks passed for {count} imports in {args.stage}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
