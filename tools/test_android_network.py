#!/usr/bin/env python3
"""Summit for Android's own requests use the network settings of the tabs'
sessions: they go through libcurl, each with network::ApplyToCurl (or core's
downloads, which call it). Fails with the file and line of a request made in
another way, and of a network session made in a new place, which has to be
given its proxy and DNS before anything loads (Extensions.kt)."""
import pathlib
import re
import sys

APP = pathlib.Path(__file__).resolve().parent.parent / 'android/app/src/main'
REQUEST = re.compile(r'\bopenConnection\s*\(|\bopenStream\s*\(|\bDownloadManager\.Request\b|\bHttpEngine\b|\bandroid\.webkit\.WebView\b')
SESSION = re.compile(r'(?<![\w.])WebContext\s*\(')
# The VPN's exit is asked for on the VPN's own network, and only without a proxy.
REQUESTS = {'VpnTimeZone.kt': 1}
# Browser.kt: ordinary, container, private, Tor and off-the-record tabs.
SESSIONS = {'Browser.kt': 5, 'TranslationWorker.kt': 1}
failures = []


def check(pattern, allowed, what):
    found = {}
    for path in sorted((APP / 'java').rglob('*.kt')):
        for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
            if pattern.search(line) and not line.lstrip().startswith(('import ', '*', '//')):
                found.setdefault(path.name, []).append(f'{path.relative_to(APP)}:{number}: {line.strip()}')
    for name in found.keys() | allowed.keys():
        if len(found.get(name, [])) != allowed.get(name, 0):
            failures.extend([f'{what} in {name}: {len(found.get(name, []))}, expected {allowed.get(name, 0)}'] + found.get(name, []))


check(REQUEST, REQUESTS, 'requests')
check(SESSION, SESSIONS, 'network sessions')
for path in sorted((APP / 'cpp').glob('*.cpp')):
    text = path.read_text(encoding='utf-8')
    if text.count('curl_easy_init(') > text.count('network::ApplyToCurl('):
        failures.append(f'{path.relative_to(APP)}: curl_easy_init without network::ApplyToCurl')
print('\n'.join(failures) or 'every request and session is known')
sys.exit(bool(failures))
