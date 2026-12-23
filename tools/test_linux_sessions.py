#!/usr/bin/env python3
"""Every network session of Summit for Linux is made by Browser::makeSession,
which gives it the proxy and the secure DNS of Preferences (or tor's way)
before anything loads. Fails with the file and line of one made elsewhere."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAKES = re.compile(r'network_session_(?:new\w*|get_default)\s*\(|(?<!")WEBKIT_TYPE_NETWORK_SESSION\b|soup_session_new\w*\s*\(')
failures = []
made = 0
for path in sorted((ROOT / 'linux').rglob('*')):
    if path.suffix not in ('.cpp', '.h'):
        continue
    inside = False
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if line.startswith('WebKitNetworkSession* Browser::makeSession('):
            inside = True
        elif line == '}':
            inside = False
        if MAKES.search(line) and not line.startswith('extern "C"'):
            made += inside
            if not inside:
                failures.append(f'{path.relative_to(ROOT)}:{number}: {line.strip()}')
if not made:
    failures.append('Browser::makeSession was not found')
print('\n'.join(failures) or f'{made} calls, all in Browser::makeSession')
sys.exit(bool(failures))
