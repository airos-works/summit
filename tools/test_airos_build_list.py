#!/usr/bin/env python3
"""Every src/core/*.cpp and src/ui/*.cpp is in the list of the air/OS build
(tools/build-modern-browser.py), or below with the reason. The host tests and the
other platforms have lists of their own and do not notice one that is missing."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIST = ROOT / 'tools/build-modern-browser.py'
NOT_BUILT = {
    'src/core/CommandLine.cpp': 'the summit-cli command, a program of its own',
    'src/core/ExtensionArchiveInstall.cpp': 'Windows; air/OS has src/ui/ExtensionInstaller.cpp',
    'src/core/FrequentSites.cpp': "Android's start page",
    'src/core/LocalCards.cpp': 'cards on Windows, which has no key store of the system for them',
    'src/core/LocalSignIns.cpp': 'sync on Windows and Android, which have no key store of the system for it',
    'src/core/SafeBrowsingUpdater.cpp': 'Windows; air/OS has src/ui/SafeBrowsingService.cpp',
    'src/core/SavedDetails.cpp': 'sync on Windows and Android',
    'src/core/SignedExtensionFolder.cpp': 'Apple loads folders, air/OS verifies the archive in WebKit',
    'src/core/WellKnown.cpp': 'Linux and Android; elsewhere the engine reads the list of related origins itself',
    'src/core/VideoCodecHelp.cpp': 'codecs from the packages of a Linux distribution',
}
listed = set(re.findall(r"'(src/[\w/]+\.cpp)'", LIST.read_text(encoding='utf-8')))
there = {path.relative_to(ROOT).as_posix() for folder in ('src/core', 'src/ui') for path in (ROOT / folder).glob('*.cpp')}
failures = [f'{name} is not in {LIST.name}' for name in sorted(there - listed - set(NOT_BUILT))]
failures += [f'{LIST.name} has {name}, which is not there' for name in sorted(listed) if not (ROOT / name).exists()]
failures += [f'{name} is no exception any more: take it off' for name in sorted(NOT_BUILT) if name in listed or name not in there]
for name in sorted(NOT_BUILT):
    header = re.compile(rf'#include "(?:core/)?{pathlib.Path(name).stem}\.h"')
    failures += [f'{name} is needed by {user}' for user in sorted(listed)
                 if (ROOT / user).exists() and header.search((ROOT / user).read_text(encoding='utf-8'))]
print('\n'.join(failures) or f'{len(listed)} files, {len(NOT_BUILT)} exceptions')
sys.exit(bool(failures))
