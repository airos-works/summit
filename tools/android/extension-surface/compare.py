#!/usr/bin/env python3
"""compare.py PROBE.json ENGINE_TREE: compare a probe's runtime WebExtension surface with the IDL's (what air/OS builds: all but Platform=COCOA)."""
import json, re, sys, glob, os
IDL = sys.argv[2] + '/Source/WebKit/WebProcess/Extensions/Interfaces'
def parse(path):
    s = open(path).read()
    s = re.sub(r'/\*.*?\*/', '', s, flags=re.S); s = re.sub(r'//[^\n]*', '', s)
    m = re.search(r'interface\s+(\w+)\s*\{(.*)\}', s, re.S)
    if not m: return None, {}
    members = {}
    for stmt in m.group(2).split(';'):
        stmt = ' '.join(stmt.split())
        if not stmt: continue
        attrs, rest = '', stmt
        if stmt.startswith('['):
            d = 0
            for i, ch in enumerate(stmt):
                d += ch == '['; d -= ch == ']'
                if d == 0: attrs, rest = stmt[1:i], stmt[i+1:].strip(); break
        if 'Platform=COCOA' in attrs: continue
        mm = re.match(r'(?:readonly\s+)?attribute\s+([\w?]+)\s+(\w+)', rest)
        if mm: members[mm.group(2)] = mm.group(1).rstrip('?'); continue
        mm = re.match(r'(?:static\s+)?(?:\[[^\]]*\]\s*)?[\w<>?, ]+?\s+(\w+)\s*\(', rest)
        if mm: members[mm.group(1)] = 'function'
    return m.group(1), members
ifaces = dict(parse(p) for p in glob.glob(IDL + '/*.idl'))
ns_iface = ifaces.pop('WebExtensionAPINamespace', {})
probe = json.load(open(sys.argv[1]))
print('user agent:', probe['ua'])
for root in ('browser', 'chrome'):
    got = probe[root]
    missing_ns = [n for n in ns_iface if n not in got]
    missing = []
    total = 0
    for n, t in ns_iface.items():
        if n not in got or not isinstance(got[n], dict): continue
        for m, mt in ifaces.get(t, {}).items():
            total += 1
            if m not in got[n]: missing.append(f'{n}.{m}')
    extra_ns = [n for n in got if n not in ns_iface]
    print(f'{root}: {len(got)} namespaces at runtime, IDL has {len(ns_iface)}; members checked {total}')
    print(f'  IDL namespaces absent at runtime ({len(missing_ns)}):', ' '.join(missing_ns) or '-')
    print(f'  IDL members absent at runtime ({len(missing)}):', ' '.join(missing) or '-')
    print(f'  runtime namespaces not in the IDL namespace ({len(extra_ns)}):', ' '.join(extra_ns) or '-')
