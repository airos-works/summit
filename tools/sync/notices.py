#!/usr/bin/env python3
"""Collect notices from the exact Go modules linked into the transport."""
import os
from pathlib import Path
import subprocess
import sys

go, helper, destination, commit, *sources = sys.argv[1:]
if sources:
    deps = subprocess.check_output([go, "list", "-mod=vendor", "-tags", "noselfupdate", "-deps",
                                    "-f", "{{with .Module}}{{.Path}}\t{{.Version}}{{end}}", *sources], text=True)
    version = subprocess.check_output([go, "env", "GOVERSION"], text=True).strip()
    modules = version + "\n" + "\n".join("\tdep\t" + s for s in sorted(set(deps.splitlines())) if s)
else:
    modules = subprocess.check_output([go, "version", "-m", helper], text=True)
notices = {}


def add(label, path):
    text = path.read_text(encoding="utf-8").strip()
    notices.setdefault(text, []).append(label)


add("Go " + modules.splitlines()[0].split(": ")[-1], Path(os.environ["GOROOT"]) / "LICENSE")
add("github.com/airos-works/rclone " + commit, Path("COPYING"))
for line in modules.splitlines():
    if not line.startswith("\tdep\t"):
        continue
    _, _, module, version, *_ = line.split("\t")
    if module == "github.com/rclone/rclone":
        continue
    folder = Path("vendor") / module
    documents = sorted(f for f in folder.iterdir() if f.is_file() and
                       f.name.lower().startswith(("license", "licence", "copying", "notice", "copyright")))
    if not documents:
        sys.exit("No notice found for " + module)
    for path in documents:
        add(module + " " + version + " (" + path.name + ")", path)

with Path(destination).open("w", encoding="utf-8") as output:
    print("Summit Sync\nhttps://github.com/airos-works/summit", file=output)
    for text, labels in notices.items():
        print("\n" + "-" * 72 + "\n" + "\n".join(labels) + "\n\n" + text, file=output)
