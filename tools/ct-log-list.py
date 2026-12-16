#!/usr/bin/env python3
"""Builds resources/ct/logs.cnf, the Certificate Transparency log list Summit
ships (#408), from Chrome's log list (log_list.json, schema v3): Summit never
fetches it at run time. .github/workflows/ct-log-list.yml runs this weekly and
commits a changed list; a build more than 70 days past its list's date stops
refusing certificates (as Chrome does) but keeps checking them.

Format (read by the engine's CurlCertificateTransparencyHaiku): OpenSSL's CT
log file (enabled_logs; per log a section with description and key, the
base64 DER public key), which CTLOG_STORE_load_file reads, plus Summit's keys:
summit_list_time (the list's log_list_timestamp, Unix seconds),
summit_operators, and per log summit_operator (index), summit_state
(qualified, usable, readonly or retired) and summit_state_time (when the log
entered that state, Unix seconds). Pending and rejected logs are left out, as
Chrome's policy does not count them. The section summit_public_roots names the
public roots (SHA-256 of each root's DER, in hex). Mozilla's NSS certdata
provides both those fingerprints and roots.pem, the TLS server trust
anchors and their distrust dates. Both files ship with the browser.

  tools/ct-log-list.py [path-or-url-of-log_list.json] [--out FILE]
      [--roots path-or-url-of-certdata.txt] [--roots-out PEM] [--extra-root PEM]...
      [--without-operator NAME]... [--list-time ISO-8601]

--without-operator, --list-time and --extra-root make test lists (a site with
too few SCTs, a list too old to enforce, a test root held to the policy); the
shipped list never uses them.
"""
import argparse
import base64
import datetime
import hashlib
import json
import re
import urllib.request
from pathlib import Path

import nss_roots

SOURCE = 'https://www.gstatic.com/ct/log_list/v3/log_list.json'
ROOTS = nss_roots.SOURCE
OUT = Path(__file__).resolve().parent.parent / 'resources/ct/logs.cnf'
STATES = ('qualified', 'usable', 'readonly', 'retired')


def seconds(text: str) -> int:
    return int(datetime.datetime.fromisoformat(text.replace('Z', '+00:00')).timestamp())


def read(source: str) -> bytes:
    if source.startswith('https://'):
        with urllib.request.urlopen(source, timeout=60) as response:
            return response.read()
    return Path(source).read_bytes()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument('source', nargs='?', default=SOURCE)
    parser.add_argument('--out', type=Path, default=OUT)
    parser.add_argument('--roots', default=ROOTS)
    parser.add_argument('--roots-out', type=Path)
    parser.add_argument('--extra-root', action='append', default=[])
    parser.add_argument('--without-operator', action='append', default=[])
    parser.add_argument('--list-time')
    args = parser.parse_args()

    data = json.loads(read(args.source))
    raw = read(args.roots)
    extra = [der for path in args.extra_root for der, _ in nss_roots.pem_certificates(Path(path).read_text())]
    fixture = args.roots != ROOTS and b'CKA_CLASS ' not in raw and b'-----BEGIN CERTIFICATE-----' in raw
    roots, pem = nss_roots.bundle(raw, extra, fixture=fixture)
    if len(roots) < 50:
        raise SystemExit(f'{args.roots}: only {len(roots)} roots')
    list_time = seconds(args.list_time or data['log_list_timestamp'])

    operators = [op for op in data['operators'] if op['name'] not in args.without_operator]
    lines = []
    names = []
    used_operators = 0
    for index, operator in enumerate(operators):
        used = False
        for log in operator.get('logs', []) + operator.get('tiled_logs', []):
            state = next((name for name in STATES if name in log.get('state', {})), None)
            if not state:
                continue
            key = base64.b64decode(log['key'])
            if base64.b64encode(hashlib.sha256(key).digest()).decode() != log['log_id']:
                raise SystemExit(f"{log['description']}: log_id is not the key's SHA-256")
            name = f'log{len(names)}'
            names.append(name)
            used = True
            # OpenSSL's configuration syntax treats quotes, $, # and \\ specially.
            description = re.sub(r'[^A-Za-z0-9 ._()-]', '', log['description']) or name
            lines += ['', f'[{name}]', f'description = {description}', f"key = {log['key']}",
                      f'summit_operator = {index}', f'summit_state = {state}',
                      f"summit_state_time = {seconds(log['state'][state]['timestamp'])}"]
        used_operators += used

    stamp = datetime.datetime.fromtimestamp(list_time, datetime.timezone.utc).strftime('%Y-%m-%d %H:%M:%S UTC')
    header = ['# Certificate Transparency logs (#408), made by tools/ct-log-list.py from',
              f"# Chrome's log_list.json (version {data.get('version', '?')}, {stamp}). Do not edit.",
              '# Operators: ' + ', '.join(f"{index} {re.sub(r'[^A-Za-z0-9 ._-]', '', op['name'])}"
                                          for index, op in enumerate(operators)),
              f'summit_list_time = {list_time}', f'summit_operators = {used_operators}',
              'enabled_logs = ' + ','.join(names)]
    lines += ['', '# The public roots (SHA-256 of their DER), from ' + args.roots.split('/')[-1] + '.', '[summit_public_roots]']
    lines += [f'root{index} = {digest}' for index, digest in enumerate(roots)]
    args.out.parent.mkdir(parents=True, exist_ok=True)
    if args.roots_out or args.out == OUT:
        (args.roots_out or OUT.with_name('roots.pem')).write_text(pem)
    args.out.write_text('\n'.join(header + lines) + '\n')
    print(f'{args.out}: {len(names)} logs of {used_operators} operators, list of {stamp}, {len(roots)} public roots')


if __name__ == '__main__':
    main()
