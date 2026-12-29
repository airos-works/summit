#!/usr/bin/env python3
"""Builds resources/hsts/preload.bin, Summit's HSTS preload list (#407), from
Chromium's net/http/transport_security_state_static.json (the list Chrome,
Firefox, Safari and Edge ship).

Format (read by the engine's CurlHSTSHaiku and SoupNetworkSession): the 8 bytes "SHSTS1\\0\\0", a
little-endian uint64 count, then that many little-endian uint64 sorted: the
64-bit FNV-1a hash of the lower-case host name with its lowest bit replaced
by include_subdomains. Only "force-https" entries; pins are not used.

  tools/hsts-preload.py [path-or-url-of-the-json]
"""
import json
import struct
import sys
import urllib.request
from pathlib import Path

SOURCE = 'https://raw.githubusercontent.com/chromium/chromium/main/net/http/transport_security_state_static.json'
OUT = Path(__file__).resolve().parent.parent / 'resources/hsts/preload.bin'


def fnv1a64(text: str) -> int:
    value = 0xcbf29ce484222325
    for byte in text.encode('ascii'):
        value ^= byte
        value = (value * 0x100000001b3) & 0xffffffffffffffff
    return value


def main() -> None:
    where = sys.argv[1] if len(sys.argv) > 1 else SOURCE
    if where.startswith('https://'):
        with urllib.request.urlopen(where) as response:
            text = response.read().decode()
    else:
        text = Path(where).read_text()
    text = '\n'.join(line for line in text.split('\n') if not line.lstrip().startswith('//'))
    entries = json.loads(text)['entries']
    values = set()
    for entry in entries:
        if entry.get('mode') != 'force-https':
            continue
        name = entry['name'].lower().rstrip('.')
        values.add((fnv1a64(name) & ~1) | (1 if entry.get('include_subdomains') else 0))
    values = sorted(values)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    with open(OUT, 'wb') as out:
        out.write(b'SHSTS1\0\0')
        out.write(struct.pack('<Q', len(values)))
        for value in values:
            out.write(struct.pack('<Q', value))
    print(f'{OUT}: {len(values)} hosts')


if __name__ == '__main__':
    main()
