#!/usr/bin/env python3
"""Endpoint scan (#625): every host the shipped code names in an http(s)://
or ws(s):// address must be one of Summit's own connections (a "hosts" list
in src/core/OwnConnections.h) or in tools/own-connections-named.txt, the hosts
named without being contacted by Summit itself. Fails with the file and line
of each host that is in neither, and with entries of the named list that the
code no longer names."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCANNED = [ROOT / 'src', ROOT / 'linux', ROOT / 'android' / 'app' / 'src' / 'main']
SKIPPED_PARTS = {'tests', 'test', 'androidTest'}
SUFFIXES = {'.cpp', '.h', '.c', '.cc', '.inc', '.mm', '.kt', '.java', '.js', '.json', '.xml', '.html', '.css', '.txt',
            '.desktop', '.in', '.py', '.sh', '.toml', '.properties', '.pro', '.aidl'}
URL = re.compile(r'\b(?:https?|wss?)://([A-Za-z0-9.-]+)')


def own_hosts():
    text = (ROOT / 'src' / 'core' / 'OwnConnections.h').read_text(encoding='utf-8')
    hosts = set()
    for match in re.finditer(r'\.hosts\s*=\s*((?:"[^"]*"\s*)+)', text):
        joined = ''.join(re.findall(r'"([^"]*)"', match.group(1)))
        hosts.update(joined.split())
    return hosts


def named_hosts():
    hosts = {}
    path = ROOT / 'tools' / 'own-connections-named.txt'
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        host, _, reason = line.partition(' ')
        if not reason.strip():
            sys.exit(f'{path}:{number}: {host} has no reason')
        hosts[host.lower()] = number
    return hosts


def exempt(host):
    """RFC 2606 / 6761 names, single labels and addresses."""
    if '.' not in host or re.fullmatch(r'[0-9.]+', host):
        return True
    labels = host.split('.')
    if labels[-1] in ('example', 'test', 'invalid', 'localhost', 'local', 'internal'):
        return True
    return '.'.join(labels[-2:]) in ('example.com', 'example.org', 'example.net') or host.endswith('.example.co.uk')


def scanned_files():
    for root in SCANNED:
        for path in sorted(root.rglob('*')):
            if not path.is_file() or path.suffix not in SUFFIXES:
                continue
            if SKIPPED_PARTS & set(path.relative_to(ROOT).parts):
                continue
            yield path


def main():
    own = own_hosts()
    named = named_hosts()
    if not own:
        sys.exit('no hosts found in src/core/OwnConnections.h')
    found = {}
    for path in scanned_files():
        try:
            text = path.read_text(encoding='utf-8')
        except UnicodeDecodeError:
            continue
        for number, line in enumerate(text.splitlines(), 1):
            for match in URL.finditer(line):
                host = match.group(1).lower().rstrip('.')
                if host and not exempt(host):
                    found.setdefault(host, f'{path.relative_to(ROOT)}:{number}')
    unknown = sorted(host for host in found if host not in own and host not in named)
    stale = sorted(host for host in named if host not in found)
    for host in unknown:
        print(f'{found[host]}: {host} is neither one of Summit\'s own connections (src/core/OwnConnections.h) '
              'nor named in tools/own-connections-named.txt')
    for host in stale:
        print(f'tools/own-connections-named.txt:{named[host]}: {host} is no longer named in the code')
    print(f'{len(found)} hosts named: {len(found.keys() & own)} own connections, {len(found.keys() & named.keys())} only named')
    return 1 if unknown or stale else 0


if __name__ == '__main__':
    sys.exit(main())
