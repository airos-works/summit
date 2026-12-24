#!/usr/bin/env python3
"""Every libcurl handle is made by summit::network::OwnRequest, which gives it
the user's proxy and secure DNS and sends nothing without them. Fails with the
file and line of one made elsewhere. The files below still make their own and
ask ApplyToCurl; none may be added, and one that no longer does goes."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAKER = 'src/core/OwnRequest.cpp'
NOT_YET = {
    'android/app/src/main/cpp/ContentBlockerJni.cpp',
    'src/ui/AppNetwork.cpp', 'src/ui/BrowsingPreferences.cpp', 'src/ui/FeedService.cpp', 'src/ui/Location.cpp',
    'src/ui/PageTranslation.cpp', 'src/ui/SafeBrowsingService.cpp', 'src/ui/SessionRequest.cpp', 'src/ui/UpdateChecker.cpp',
    'src/ui/WebApps.cpp',
    'windows/Blocker.cpp', 'windows/LiveFolders.cpp', 'windows/Translation.cpp', 'windows/Update.cpp',
}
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
                if name != MAKER and name not in NOT_YET:
                    failures.append(f'{name}:{number}: {line.strip()}')
if MAKER not in found:
    failures.append(f'{MAKER} makes no handle')
failures += [f'{name} makes none any more: take it off the list' for name in sorted(NOT_YET - found)]
print('\n'.join(failures) or f'{MAKER}, and {len(NOT_YET)} files that still make their own')
sys.exit(bool(failures))
