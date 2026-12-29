#!/usr/bin/env python3
"""Every libcurl handle is made by summit::network::OwnRequest, which gives it
the user's proxy and secure DNS and sends nothing without them. Fails with the
file and line of one made elsewhere."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAKER = 'src/core/OwnRequest.cpp'
MAKES = re.compile(r'\bcurl_easy_(?:init|duphandle)\s*\(|\bsoup_session_new\w*\s*\(|\bQNetworkAccessManager\s*[({]')
failures = []
found = set()
for folder in ('src', 'linux', 'windows', 'android/app/src/main/cpp'):
    for path in sorted((ROOT / folder).rglob('*')):
        if path.suffix not in ('.cpp', '.h', '.mm'):
            continue
        name = path.relative_to(ROOT).as_posix()
        for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
            if MAKES.search(line):
                found.add(name)
                if name != MAKER:
                    failures.append(f'{name}:{number}: {line.strip()}')
if MAKER not in found:
    failures.append(f'{MAKER} makes no handle')
print('\n'.join(failures) or f'{MAKER} alone')
sys.exit(bool(failures))
