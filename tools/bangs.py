#!/usr/bin/env python3
"""Reduce Kagi's bang list to resources/bangs/bangs.tsv (#624).

Summit resolves !bangs on the device from a list that ships with it (no
connection is made for it). The list is Kagi's community list
(https://github.com/kagisearch/bangs, data/bangs.json, MIT; its notice is
resources/bangs/LICENSE). This script keeps what Summit uses and writes one
line per bang, sorted by first trigger:

    triggers <TAB> name <TAB> template [<TAB> flags [<TAB> snap domain]]

- triggers: lower case, separated by spaces, the main one first. A trigger
  that an earlier bang already has is left out.
- template: the address with {s} where the query goes; "https://" is left
  out. A template that starts with "?" is a search with the user's own engine
  (Kagi's site searches, "/search?q={{{s}}}+site:..."): the text after it, with
  {s} replaced, is what is searched for.
- flags, left out when they are "bep" (Kagi's default for a bang without a
  snap domain): a = an AI answer service ("AI Chatbots"), b = open_base_path,
  s = open_snap_domain, e = url_encode_placeholder,
  p = url_encode_space_to_plus; "-" is none.
- snap domain: Kagi's "ad", given only when the s flag applies.

Usage: tools/bangs.py path/to/bangs.json  (download data/bangs.json from the
repository first; record its commit in resources/bangs/README.md).
"""
import json
import re
import sys
import urllib.parse

DEFAULT = set("bep")
FLAGS = {"open_base_path": "b", "open_snap_domain": "s", "url_encode_placeholder": "e", "url_encode_space_to_plus": "p"}
AI_SUBCATEGORIES = {"AI Chatbots", "AI"}


def clean(text):
    return re.sub(r"\s+", " ", text).strip()


def template_of(url):
    if url.startswith("/search?q="):
        # A Kagi site search: searched for with Summit's engine instead.
        query = urllib.parse.unquote_plus(url[len("/search?q="):].replace("{{{s}}}", "\x00"))
        if "&" in query or "\x00" not in query:
            return None
        return "?" + clean(query.replace("\x00", "{s}"))
    if not url.startswith(("https://", "http://")):
        return None
    if "$1" in url or "{{{s}}}" not in url and "{" in url:
        return None
    parts = url.split("{{{s}}}")
    # Spaces and other characters a URL cannot hold, outside the placeholder.
    parts = [urllib.parse.quote(part, safe="/:?#[]@!$&'()*+,;=%~-._") for part in parts]
    template = "{s}".join(parts)
    host = urllib.parse.urlsplit(template.replace("{s}", "x")).hostname
    if not host or "." not in host:
        return None
    return template[len("https://"):] if template.startswith("https://") else template


def main(path):
    entries = json.load(open(path, encoding="utf-8"))
    seen = set()
    lines = []
    for entry in entries:
        if "x" in entry:
            continue  # a regular expression splits the query: not supported
        template = template_of(entry["u"])
        name = clean(entry["s"])
        if template is None or not name or "\t" in name:
            continue
        triggers = []
        for trigger in [entry["t"]] + entry.get("ts", []):
            trigger = trigger.strip().lower()
            if not trigger or re.search(r"[\s!]", trigger) or trigger in seen:
                continue
            seen.add(trigger)
            triggers.append(trigger)
        if not triggers:
            continue
        flags = set(FLAGS[f] for f in entry["fmt"]) if "fmt" in entry else DEFAULT | {"s"}
        snap = entry.get("ad", "") if "s" in flags else ""
        if not snap:
            flags.discard("s")
        if entry.get("sc") in AI_SUBCATEGORIES:
            flags.add("a")
        fields = [" ".join(triggers), name, template]
        if flags != DEFAULT or snap:
            fields.append("".join(sorted(flags)) or "-")
        if snap:
            fields.append(snap)
        lines.append("\t".join(fields))
    lines.sort(key=lambda line: line.split("\t", 1)[0].split(" ", 1)[0])
    sys.stdout.write("\n".join(lines) + "\n")
    print(f"{len(lines)} bangs, {len(seen)} triggers", file=sys.stderr)


if __name__ == "__main__":
    main(sys.argv[1])
