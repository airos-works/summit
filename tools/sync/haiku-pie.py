#!/usr/bin/env python3
"""Build-only overlay for the air/OS Go 1.27.1 cross toolchain.

Its ELF linker already supports PIC and RELRO on both architectures.
Enable that path for Haiku and emit a non-executable GNU_STACK header.
Only cmd/go and cmd/link see the overlay. Neither the installed toolchain
nor the sources compiled into Summit are edited.
"""
import json
from pathlib import Path
import sys

directory = Path(sys.argv[1]).resolve()
files = {}


def replace(source, edits):
    path = Path(source).resolve()
    text = path.read_text()
    for old, new in edits:
        if text.count(old) != 1:
            sys.exit(f"Update the Haiku PIE overlay for {source}")
        text = text.replace(old, new)
    target = directory / path.name
    target.write_text(text)
    files[str(path)] = str(target)


replace("internal/platform/supported.go", [
    ('case "pie":\n\t\tswitch platform {',
     'case "pie":\n\t\tswitch platform {\n\t\tcase "haiku/amd64", "haiku/arm64":\n\t\t\treturn true'),
    ('case "android/arm64",\n\t\t"darwin/amd64",',
     'case "haiku/amd64", "haiku/arm64", "android/arm64",\n\t\t"darwin/amd64",'),
])
replace("cmd/link/internal/ld/elf.go", [
    ("if ctxt.HeadType == objabi.Hlinux || ctxt.HeadType == objabi.Hfreebsd {",
     "if ctxt.HeadType == objabi.Hlinux || ctxt.HeadType == objabi.Hfreebsd || ctxt.HeadType == objabi.Hhaiku {"),
])
(directory / "overlay.json").write_text(json.dumps({"Replace": files}))
