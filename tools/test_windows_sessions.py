#!/usr/bin/env python3
"""On Windows a network process has one proxy for all its sessions: the last
one a session sets. So a data store may be made, and a proxy set, only where
this list says; a new place has to give its store the proxy of Preferences
(Application::applyProxy) or a network process of its own.
And a navigation is refused only where the load that was for it ends too
(Tab::refuse): the engine does not say so, and the tab would load for good.
Fails with the file and line of one elsewhere."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAKES = re.compile(r'WKWebsiteDataStore(?:Create\w*DataStore|CreateWithConfiguration|GetDefaultDataStore)\s*\(')
SETS = re.compile(r'(?:WKWebsiteDataStore(?:Enable(?:Custom|Default)|Disable)NetworkProxySettings|WKSummitSetNetworkRoute)\s*\(')
PAGES = re.compile(r'WKPageConfigurationCreate\s*\(')
# The function, how often it makes a store, sets a proxy, and makes a page's
# configuration (which has the engine's own store until it is given one).
KNOWN = {
    'WKWebsiteDataStoreRef Application::dataStore(': (3, 0, 0),
    'Owned<WKPageConfigurationRef> Application::configuration(': (0, 0, 1),
    'void Application::setTorProxy(': (0, 1, 0),
    'void Application::applyProxy(': (0, 1, 0),
    'void Translation::startPage(': (1, 1, 1),
    'void Tab::visitOffTheRecord(': (1, 0, 0), # and applyProxy
}
OWN = 'WKSummitWebsiteDataStoreUseOwnNetworkProcess('
REFUSES = 'WKFramePolicyListenerIgnore('
# Tab::refuse, a watched page's visit (which ends with it), Stop's own, the translator's page, a form that is not sent
# again (FormResend.cpp), and the four in Tab::connect
# after which another address or a question comes in the same tab.
REFUSALS = {'void Tab::refuse(': 1, 'void PageWatches::refuse(': 1, 'bool Application::dropNavigations(': 1, 'void Translation::startPage(': 1, 'void Tab::connect(': 4,
    'void giveUp(': 1}
refused = {name: 0 for name in REFUSALS}
found = {name: [0, 0, 0] for name in KNOWN}
own = []
failures = []
for path in sorted((ROOT / 'windows').rglob('*')):
    if path.suffix not in ('.cpp', '.h'):
        continue
    function = place = ''
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        if line[:1].isalpha() and '(' in line and not line.endswith(';'):
            function = next((name for name in KNOWN if line.startswith(name)), '')
            place = next((name for name in REFUSALS if line.startswith(name)), '')
        elif line == '}':
            function = place = ''
        if REFUSES in line:
            if place:
                refused[place] += 1
            else:
                failures.append(f'{path.relative_to(ROOT)}:{number}: {line.strip()}')
        if OWN in line and 'extern' not in line:
            own.append(re.split('[.)]', line.split(OWN, 1)[1], maxsplit=1)[0])
        for kind, pattern in enumerate((MAKES, SETS, PAGES)):
            if pattern.search(line) and not line.startswith('extern "C"'):
                if function:
                    found[function][kind] += 1
                else:
                    failures.append(f'{path.relative_to(ROOT)}:{number}: {line.strip()}')
for name, counts in KNOWN.items():
    if tuple(found[name]) != counts:
        failures.append(f'{name}...): makes a store, sets a proxy, makes a page {tuple(found[name])} times, expected {counts}')
for name, count in REFUSALS.items():
    if refused[name] != count:
        failures.append(f'{name}...): refuses {refused[name]} navigations, expected {count} (use Tab::refuse)')
# Count each one by name. A missing private process can silently reroute
# ordinary pages through the private proxy even after the window closes.
# Containers.cpp names a container's "store" too; the translator's is the other.
expected = ['privateStore', 'store', 'store', 'torStore']
if sorted(own) != expected:
    failures.append(f'stores with their own network process: {sorted(own)}, expected {expected}')
print('\n'.join(failures) or f'{sum(map(sum, found.values()))} calls, all in the known places')
sys.exit(bool(failures))
