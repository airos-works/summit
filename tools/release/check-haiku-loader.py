#!/usr/bin/env python3
"""Test the final ELF files in one Summit package before it enters the pool."""

import argparse
from pathlib import Path
import subprocess
import sys


# Haiku src/system/runtime_loader/images.cpp, map_image(). Mappings use
# B_PAGE_SIZE, while the limit on unused space uses the linker's MAX_PAGE_SIZE.
PAGE = 4096
MAX_PAGE = {"arm64": 0x10000, "x86_64": 0x200000}

# hrev60523's libbe exports these in addition to the beta6 entry points.
# Older libbe (including RenkusOS) has only the latter. Check both constructor
# variants, explicit calls and the vtable references emitted for subclasses.
NEW_MENU_SYMBOLS = {
    "_ZN9BMenuItem15_OldSetShortcutEcj",
    "_ZN9BMenuItem11SetShortcutEjj",
    "_ZN9BMenuItemC1EPKcP8BMessagejj",
    "_ZN9BMenuItemC2EPKcP8BMessagejj",
    "_ZN5BMenu7SetFontEPK5BFontj",
}


def load_gap(path):
    """Unused bytes in the reserved span, including all PT_LOADs and BSS (#563)."""
    segments = []
    for line in subprocess.check_output(["readelf", "-Wl", path], text=True).splitlines():
        fields = line.split()
        if fields and fields[0] == "LOAD":
            address, size = int(fields[2], 16), int(fields[5], 16)
            start = address // PAGE * PAGE
            end = (address + size + PAGE - 1) // PAGE * PAGE
            segments.append((start, end))
    if not segments:
        raise ValueError(f"{path}: no loadable segments")
    reserved = max(end for _, end in segments) - segments[0][0]
    return reserved - sum(end - start for start, end in segments)


def incompatible_imports(path):
    """Check dynamic imports, including versioned libbe symbols (#564)."""
    output = subprocess.check_output(["nm", "-D", "--undefined-only", "--format=posix", path],
                                     text=True)
    imports = {line.split()[0].split("@")[0] for line in output.splitlines() if line.strip()}
    return NEW_MENU_SYMBOLS & imports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arch", choices=MAX_PAGE)
    parser.add_argument("stage", type=Path)
    args = parser.parse_args()
    limit = 2 * MAX_PAGE[args.arch]
    checked = 0
    problems = []
    for path in sorted(args.stage.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as file:
            if file.read(4) != b"\x7fELF":
                continue
        checked += 1
        name = path.relative_to(args.stage)
        gap = load_gap(path)
        if gap > limit:
            problems.append(f"{name}: PT_LOAD gaps total {gap:#x}, loader limit {limit:#x} (#563)")
        for symbol in sorted(incompatible_imports(path)):
            problems.append(f"{name}: libbe import unavailable on beta6: {symbol} (#564)")
    if not checked:
        problems.append(f"no ELF files in {args.stage}")
    for problem in problems:
        print(f"runtime_loader: {problem}", file=sys.stderr)
    if problems:
        return 1
    print(f"runtime_loader: {checked} {args.arch} ELF files passed segment and menu ABI checks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
