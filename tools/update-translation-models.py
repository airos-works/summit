#!/usr/bin/env python3
"""Writes resources/translation/models.json from Mozilla's Firefox Translations
model collection (Remote Settings "translations-models", #334).

For every direction, the newest released version (no a/b suffix) that
Firefox's desktop release channel gets (no filter expression, or one that only
excludes Android's release channel); every file of that version with its
attachment URL, size and SHA-256. Summit downloads only the files of the pairs
the user translates and checks them against this pinned list; the collection
itself is never read at run time.

    tools/update-translation-models.py [--records FILE] [--output FILE]
"""
import argparse
import json
import re
import sys
import urllib.request
from datetime import date
from pathlib import Path

COLLECTION = "https://firefox.settings.services.mozilla.com/v1/buckets/main/collections/translations-models/records"
ATTACHMENTS = "https://firefox-settings-attachments.cdn.mozilla.net/"
DESKTOP_RELEASE = {"", "env.appinfo.OS != 'Android' || env.channel != 'release'"}
PARTS = {"model", "lex", "vocab", "srcvocab", "trgvocab"}


def version_key(version):
    return tuple(int(part) for part in version.split("."))


def select(records):
    chosen = {}
    for record in records:
        if record.get("filter_expression", "") not in DESKTOP_RELEASE:
            continue
        if not re.fullmatch(r"\d+\.\d+", record["version"]) or record["fileType"] not in PARTS:
            continue
        pair = (record["fromLang"], record["toLang"])
        chosen.setdefault(pair, {}).setdefault(record["version"], []).append(record)
    models = []
    for (source, target), versions in sorted(chosen.items()):
        version = max(versions, key=version_key)
        files = {}
        for record in versions[version]:
            attachment = record["attachment"]
            if record["fileType"] in files:
                sys.exit(f"{source}-{target} {version}: two {record['fileType']} files")
            files[record["fileType"]] = {
                "url": ATTACHMENTS + attachment["location"],
                "size": attachment["size"],
                "sha256": attachment["hash"],
                "name": record["name"],
            }
        parts = set(files)
        if parts not in ({"model", "lex", "vocab"}, {"model", "lex", "srcvocab", "trgvocab"}):
            print(f"skipped {source}-{target} {version}: files {sorted(parts)}", file=sys.stderr)
            continue
        # Firefox's rule: "alphas" models quantise with per-tensor alphas.
        precision = "int8shiftAlphaAll" if "alphas" in files["model"]["name"] else "int8shiftAll"
        for entry in files.values():
            del entry["name"]
        models.append({"from": source, "to": target, "version": version, "precision": precision, "files": files})
    return models


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--records", help="a saved copy of the collection's records")
    parser.add_argument("--output", default=str(Path(__file__).resolve().parent.parent / "resources/translation/models.json"))
    args = parser.parse_args()
    if args.records:
        data = json.loads(Path(args.records).read_text())
    else:
        with urllib.request.urlopen(COLLECTION, timeout=60) as response:
            data = json.load(response)
    models = select(data["data"])
    registry = {"source": COLLECTION, "updated": date.today().isoformat(), "models": models}
    Path(args.output).write_text(json.dumps(registry, indent=1, sort_keys=False) + "\n")
    languages = sorted({m["from"] for m in models} | {m["to"] for m in models})
    print(f"{len(models)} directions, {len(languages)} languages, "
          f"{sum(f['size'] for m in models for f in m['files'].values()) / 1e9:.2f} GB in all")


if __name__ == "__main__":
    main()
