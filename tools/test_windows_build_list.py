#!/usr/bin/env python3
"""Every src/core/*.cpp and windows/*.cpp is in the lists of the Windows build
(windows/CMakeLists.txt), or below with the reason. The host tests have a list of
their own, and Summit for Windows only fails when it is linked."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIST = ROOT / 'windows/CMakeLists.txt'
NOT_BUILT = {
    'BrowserProfiles': 'Windows has no browser profiles yet',
    'CertificateRevocations': 'the list of revoked certificates is not used on Windows',
    'DevTools': "the developer tools are the engine's own on Windows",
    'DevToolsElements': 'as DevTools',
    'DevToolsFormat': 'as DevTools',
    'Fingerprinting': 'Windows has no fingerprinting protection yet',
    'FrequentSites': "Android's start page",
    'McpInspector': 'as DevTools',
    'PrivacyTest': 'Windows has no privacy self-test yet',
    'ProfileLock': 'air/OS',
    'ProxyTimeZone': 'not used on Windows',
    'SiteForgetting': 'Windows does not forget sites by itself yet',
    'Spelling': 'Hunspell dictionaries, for air/OS',
    'TestingSwitches': 'Windows does not name the switches that are set',
    'UploadFolder': 'Linux',
    'WellKnown': 'Linux and Android; elsewhere the engine reads the list of related origins itself',
    'VideoCodecHelp': 'codecs from the packages of a Linux distribution',
    'Wording': 'its one function is called on air/OS only',
}
text = re.sub(r'#.*', '', LIST.read_text(encoding='utf-8'))
words = set(re.findall(r'\w+', text))
core = {path.stem for path in (ROOT / 'src/core').glob('*.cpp')}
own = {path.stem for path in (ROOT / 'windows').glob('*.cpp')}
name = LIST.relative_to(ROOT).as_posix()
failures = [f'src/core/{stem}.cpp is not in {name}' for stem in sorted(core - words - set(NOT_BUILT))]
failures += [f'windows/{stem}.cpp is not in {name}' for stem in sorted(own - words)]
failures += [f'{stem} is no exception any more: take it off' for stem in sorted(NOT_BUILT) if stem in words or stem not in core]
print('\n'.join(failures) or f'{len(core & words)} files of src/core, {len(own)} of windows, {len(NOT_BUILT)} exceptions')
sys.exit(bool(failures))
