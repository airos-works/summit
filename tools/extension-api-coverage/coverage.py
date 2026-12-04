#!/usr/bin/env python3
"""Extension API coverage: Summit's surface against Chrome's and Firefox's (#400).

  coverage.py surface IDL_DIR                       Summit's members, one per line
  coverage.py check IDL_DIR CHROME_TYPES BCD [--expected FILE] [--write-expected]
  coverage.py table IDL_DIR CHROME_TYPES BCD        the namespace table of docs/extensions.md

IDL_DIR is Source/WebKit/WebProcess/Extensions/Interfaces of the engine tree with
Summit's patch applied. CHROME_TYPES is the chrome-types npm package (a folder
holding no-browser.d.ts, or the .tgz), BCD @mdn/browser-compat-data (a folder
holding data.json, or the .tgz). The versions CI uses are in versions.json.

check lists every namespace, function, event, property, enum object and
constant that Chrome or Firefox offers extensions and Summit's IDL does not.
Each must be in the expected list (expected-missing.txt) with a reason;
check fails on a gap that is not listed, and on a listed one that is no longer
a gap (so the list stays true). --write-expected rewrites the list, keeping
the reasons of lines that stay and marking new ones "TODO".

Summit's surface is read from the IDL: members with no Platform= or with SUMMIT
in it, walked from WebExtensionAPINamespace.idl. Run-time checks (members a
build hides, fields of returned objects) are the probe fixture's job:
tests/fixtures/extensions/api-surface and probe.py.
"""
import glob, io, json, os, re, sys, tarfile

# --- Summit (IDL) ---------------------------------------------------------

ENABLED_CONDITIONALS = {'WK_WEB_EXTENSIONS', 'WK_WEB_EXTENSIONS_OFFSCREEN'}


def _strip_comments(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)


def _allowed(attributes):
    match = re.search(r'Platform=([A-Z|]+)', attributes)
    if match and 'SUMMIT' not in match.group(1).split('|'):
        return False
    match = re.search(r'Conditional=([A-Z_]+)', attributes)
    if match and match.group(1) not in ENABLED_CONDITIONALS:
        return False
    return True


def summit_surface(idl_dir):
    """{'ns.member': kind} for every member Summit builds."""
    interfaces = {}
    for path in glob.glob(os.path.join(idl_dir, '*.idl')):
        text = _strip_comments(open(path, encoding='utf-8').read())
        for match in re.finditer(r'(\[[^\]]*\])?\s*interface\s+(\w+)\s*\{(.*?)\n\};', text, flags=re.S):
            members = []
            for statement in match.group(3).split(';'):
                statement = ' '.join(statement.split())
                if not statement:
                    continue
                parts = re.match(r'^(\[[^\]]*\])?\s*(.*)$', statement)
                attributes, rest = parts.group(1) or '', parts.group(2)
                if not _allowed(attributes):
                    continue
                attribute = re.match(r'(?:readonly )?attribute (.+) (\w+)$', rest)
                if attribute:
                    members.append(('attribute', attribute.group(2), attribute.group(1)))
                    continue
                function = re.match(r'(\S+) (\w+)\((.*)\)$', rest)
                if function:
                    members.append(('function', function.group(2), None))
            interfaces[match.group(2)] = members
    surface = {}

    def walk(interface, prefix, seen):
        for kind, name, type_name in interfaces.get(interface, []):
            full = prefix + name
            if kind == 'function':
                surface[full] = 'function'
            elif type_name.startswith('WebExtensionAPI') and 'Event' in type_name:
                surface[full] = 'event'
            elif type_name.startswith('WebExtensionAPI') and type_name in interfaces and type_name not in seen:
                surface[full] = 'namespace'
                walk(type_name, full + '.', seen | {type_name})
            else:
                surface[full] = 'property'

    walk('WebExtensionAPINamespace', '', {'WebExtensionAPINamespace'})
    return surface


# --- Reference packages -----------------------------------------------------

def _read_package_file(location, name):
    """A file of an npm package given as a folder or a .tgz."""
    if os.path.isdir(location):
        for candidate in (os.path.join(location, name), os.path.join(location, 'package', name)):
            if os.path.exists(candidate):
                return open(candidate, encoding='utf-8').read()
        raise SystemExit(f'{name} not found in {location}')
    with tarfile.open(location) as archive:
        return archive.extractfile('package/' + name).read().decode('utf-8')


CHROME_SKIPPED_CHANNELS = {'dev', 'canary', 'trunk', 'beta'}


def chrome_surface(text):
    """{'ns.member': kind} of chrome-types' no-browser.d.ts: namespaces for
    extensions on desktop platforms, without ChromeOS-only, policy-only,
    Chrome Apps or pre-stable namespaces and members."""
    start = text.index('declare namespace chrome {')
    surface = {}
    namespace = None
    depth = 0
    comment, pending = [], []
    in_comment = False

    def tags(lines):
        found = {}
        for match in re.finditer(r'@([\w-]+) ?([^\n]*)', '\n'.join(lines)):
            found.setdefault(match.group(1), []).append(match.group(2).strip().rstrip('*/').strip())
        return found

    def skipped(found):
        platforms = set(' '.join(found.get('chrome-platform', [])).split())
        if platforms and platforms <= {'chromeos', 'lacros'}:
            return True
        if 'chrome-install-location' in found or 'chrome-platform-apps' in found:
            return True
        channels = set(' '.join(found.get('chrome-channel', [])).split())
        if channels & CHROME_SKIPPED_CHANNELS:
            return True
        return False

    namespace_skipped = False
    for line in text[start:].split('\n')[1:]:
        stripped = line.strip()
        if in_comment:
            comment.append(stripped)
            if '*/' in stripped:
                in_comment, pending = False, comment
            continue
        if stripped.startswith('/**'):
            comment = [stripped]
            if '*/' in stripped:
                pending = comment
            else:
                in_comment = True
            continue
        if depth == 0 and stripped.startswith('}'):
            break
        if depth == 0:
            match = re.match(r'export namespace ([\w.]+) \{', stripped) or re.match(r'namespace (_debugger) \{', stripped)
            if match:
                namespace = match.group(1).lstrip('_')
                namespace_skipped = skipped(tags(pending))
                if not namespace_skipped:
                    surface[namespace] = 'namespace'
                    parts = namespace.split('.')
                    for index in range(1, len(parts)):
                        surface.setdefault('.'.join(parts[:index]), 'namespace')
                pending = []
                depth = 1
                continue
        if namespace and depth == 1 and not namespace_skipped:
            member_tags = tags(pending)
            name, kind = None, None
            match = re.match(r'export function (\w+)', stripped)
            if match:
                name, kind = match.group(1), 'function'
            match = re.match(r'export (?:const|let|var) (\w+): ([^;]*)', stripped)
            if match:
                name = match.group(1)
                kind = 'event' if re.match(r'(events\.)?\w*Event\b', match.group(2)) else 'property'
            match = re.match(r'export type (\w+) = ("[^;]*);?$', stripped)
            if match:
                name, kind = match.group(1), 'enum'
            if name and not skipped(member_tags):
                surface[namespace + '.' + name] = kind
            if stripped.startswith('export'):
                pending = []
        depth += stripped.count('{') - stripped.count('}')
        if depth == 0:
            namespace = None
    # Manifest keys have namespaces of types only (oauth2, sharedModule): not API.
    for name in [name for name, kind in surface.items() if kind == 'namespace']:
        if not any(other.startswith(name + '.') for other in surface):
            del surface[name]
    return surface


FIREFOX_PRIVILEGED = {'activityLog', 'experiments', 'geckoProfiler', 'networkStatus', 'normandyAddonStudy',
                      'telemetry', 'urlbar', 'trial', 'ml'}


def _firefox_supported(compat):
    support = compat.get('support', {}).get('firefox')
    if support is None:
        return False
    if isinstance(support, list):
        support = support[0]
    added = support.get('version_added')
    if not added or added == 'preview' or support.get('version_removed') or support.get('flags'):
        return False
    return True


# Firefox namespaces whose members are namespaces (privacy.network, devtools.panels).
FIREFOX_NAMESPACE_GROUPS = {'devtools', 'privacy'}


def firefox_surface(text):
    """{'ns.member': kind} that Firefox supports according to MDN's data. Type
    names (capitalised) are left out: the data does not say which are enum
    objects; Chrome's enums cover those. Children of a function are its options,
    not members."""
    api = json.loads(text)['webextensions']['api']
    surface = {}

    def add(node, prefix, depth):
        for name, child in node.items():
            if name == '__compat' or not isinstance(child, dict):
                continue
            if child.get('__compat') and not _firefox_supported(child['__compat']):
                continue
            if name[:1].isupper() and not re.fullmatch(r'[A-Z0-9_]+', name):
                continue
            full = prefix + name
            if depth == 0:
                if name in FIREFOX_PRIVILEGED:
                    continue
                surface[full] = 'namespace'
                add(child, full + '.', 1)
            elif depth == 1 and prefix[:-1] in FIREFOX_NAMESPACE_GROUPS:
                surface[full] = 'namespace'
                add(child, full + '.', 2)
            else:
                surface[full] = 'event' if re.match(r'on[A-Z]', name) else 'member'

    add(api, '', 0)
    return surface


# --- Comparison ---------------------------------------------------------------

def gaps(summit, reference):
    """Members of reference that Summit lacks; a namespace Summit lacks as a whole
    counts once (as 'ns.*')."""
    missing = set()
    absent_namespaces = set()
    for name in sorted(reference):
        parts = name.split('.')
        # An absent parent namespace stands for all its members.
        if any('.'.join(parts[:index]) in absent_namespaces for index in range(1, len(parts))):
            continue
        if name in summit:
            continue
        if reference[name] == 'namespace':
            absent_namespaces.add(name)
            missing.add(name + '.*')
        else:
            missing.add(name)
    return missing


def read_expected(path):
    expected = {}
    if not os.path.exists(path):
        return expected
    for line in open(path, encoding='utf-8'):
        line = line.rstrip('\n')
        if not line.strip() or line.lstrip().startswith('#'):
            continue
        fields = line.split(None, 2)
        if len(fields) < 2:
            continue
        expected[(fields[0], fields[1])] = fields[2] if len(fields) > 2 else ''
    return expected


def _group(name):
    # devtools.panels and system.cpu read better as namespaces of their own.
    parts = name.split('.')
    return '.'.join(parts[:2]) if parts[0] in ('devtools', 'system') and len(parts) > 1 else parts[0]


def table(summit, chrome, firefox, expected):
    """Markdown: one row per namespace Chrome or Firefox has, with Summit's
    member count and what it lacks from each (from gaps(), with reasons kept in
    expected-missing.txt)."""
    missing = {'chrome': gaps(summit, chrome), 'firefox': gaps(summit, firefox)}
    namespaces = sorted(({_group(name) for name in chrome} | {_group(name) for name in firefox}) - {'devtools', 'system'})
    lines = ['| Namespace | Summit members | Chrome | Firefox |', '|---|---|---|---|']
    for namespace in namespaces:
        def column(browser, reference):
            if not any(_group(name) == namespace for name in reference):
                return '(none)'
            lacking = sorted(name for name in missing[browser] if _group(name.removesuffix('.*')) == namespace)
            if any(name == namespace + '.*' for name in lacking):
                return 'not in Summit'
            if not lacking:
                return 'all'
            return 'all but ' + ', '.join('`' + name[len(namespace) + 1:] + '`' for name in lacking)
        count = sum(1 for name in summit if _group(name) == namespace and name != namespace)
        lines.append(f'| `{namespace}` | {count} | {column("chrome", chrome)} | {column("firefox", firefox)} |')
    return '\n'.join(lines)


def main(argv):
    if len(argv) >= 2 and argv[0] == 'surface':
        for name, kind in sorted(summit_surface(argv[1]).items()):
            print(name, kind)
        return 0
    if len(argv) < 4 or argv[0] not in ('check', 'table'):
        print(__doc__)
        return 2
    idl_dir, chrome_location, bcd_location = argv[1:4]
    here = os.path.dirname(os.path.abspath(__file__))
    expected_path = os.path.join(here, 'expected-missing.txt')
    if '--expected' in argv:
        expected_path = argv[argv.index('--expected') + 1]
    summit = summit_surface(idl_dir)
    if len(summit) < 100:
        raise SystemExit(f'only {len(summit)} members read from {idl_dir}: wrong folder?')
    chrome = chrome_surface(_read_package_file(chrome_location, 'no-browser.d.ts'))
    firefox = firefox_surface(_read_package_file(bcd_location, 'data.json'))
    if argv[0] == 'table':
        print(table(summit, chrome, firefox, read_expected(expected_path)))
        return 0
    found = {('chrome', name) for name in gaps(summit, chrome)} | {('firefox', name) for name in gaps(summit, firefox)}
    expected = read_expected(expected_path)
    if '--write-expected' in argv:
        with open(expected_path, 'w', encoding='utf-8') as out:
            out.write(open(os.path.join(here, 'expected-header.txt'), encoding='utf-8').read())
            for browser, name in sorted(found):
                out.write(f'{browser} {name} {expected.get((browser, name)) or "TODO"}\n')
        print(f'wrote {len(found)} entries to {expected_path}')
        return 0
    new = sorted(found - set(expected))
    gone = sorted(set(expected) - found)
    print(f'Summit: {len(summit)} members; Chrome: {len(chrome)}; Firefox: {len(firefox)}; '
          f'gaps: {len(found)} ({len(found & set(expected))} expected)')
    for browser, name in new:
        print(f'NEW GAP     {browser} {name}: Summit lacks it and expected-missing.txt does not list it')
    for browser, name in gone:
        print(f'NOT A GAP   {browser} {name}: listed in expected-missing.txt but Summit has it (or the reference '
              'dropped it): remove the line')
    todo = [key for key, reason in expected.items() if key in found and reason.strip() in ('', 'TODO')]
    for browser, name in todo:
        print(f'NO REASON   {browser} {name}: give the expected gap a reason')
    return 1 if new or gone or todo else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
