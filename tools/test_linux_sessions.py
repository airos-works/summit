#!/usr/bin/env python3
"""Every network session of Summit for Linux is made by Browser::makeSession,
which gives it the proxy and the secure DNS of Preferences (or tor's way)
before anything loads. Fails with the file and line of one made elsewhere."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAKES = re.compile(r'network_session_(?:new\w*|get_default)\s*\(|(?<!")WEBKIT_TYPE_NETWORK_SESSION\b|soup_session_new\w*\s*\(')
# Made elsewhere on purpose: the file and the whole line, each with its reason.
KNOWN = {
    # A program of its own for tests/engine/web, not part of Summit: it opens
    # only the repository's test files and never sees anybody's Preferences.
    ('linux/tests/WebTests.cpp', 'g_autoptr(WebKitNetworkSession) session = webkit_network_session_new_ephemeral();'),
    # The salt isolation test needs a second store. It opens no pages.
    ('linux/tests/WebTests.cpp', 'g_autoptr(WebKitNetworkSession) other = webkit_network_session_new_ephemeral();'),
    # The same runner compares private and ordinary downloads on loopback.
    # Its ordinary profile lives in a new temporary directory.
    ('linux/tests/WebTests.cpp', 'g_autoptr(WebKitNetworkSession) ordinary = webkit_network_session_new(folder, folder);'),
    # FolderDropTests runs a standalone upload on loopback in a temporary
    # profile, once with a private session and once with a persistent one.
    ('linux/tests/FolderDropTests.cpp', 'g_autoptr(WebKitNetworkSession) session = ephemeral ? webkit_network_session_new_ephemeral()'),
    ('linux/tests/FolderDropTests.cpp', ': webkit_network_session_new(root.c_str(), root.c_str());'),
}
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
            if not inside and (path.relative_to(ROOT).as_posix(), line.strip()) not in KNOWN:
                failures.append(f'{path.relative_to(ROOT)}:{number}: {line.strip()}')
if not made:
    failures.append('Browser::makeSession was not found')
print('\n'.join(failures) or f'{made} calls, all in Browser::makeSession')
sys.exit(bool(failures))
