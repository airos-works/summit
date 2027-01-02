#!/usr/bin/env python3
"""Synchronize Xcode dependency lists and verify source generation before compiling WebKit."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()


def synchronize(path, added, removed=()):
    # Xcode snapshots declared outputs before the first build. Generating a
    # file in DerivedSources.make alone can still leave an input "missing"
    # when a later Compile Sources phase starts in the same invocation.
    original = path.read_text()
    lines = [line for line in original.splitlines() if line not in removed]
    lines.extend(sorted(set(added).difference(lines)))
    updated = '\n'.join(lines) + '\n'
    if original != updated:
        path.write_text(updated)


webcore = root / 'Source/WebCore'
idls = list((webcore / 'Modules/sensors').glob('*.idl'))
idls.extend([webcore / 'html/canvas/CanvasHitRegionOptions.idl', webcore / 'page/NavigatorContentUtils.idl'])
# Sources.txt is also used by the CMake ports. A new unified binding
# can appear there before Xcode knows how to generate its .cpp and .h.
unified = (webcore / 'Sources.txt').read_text().splitlines()
rules = (webcore / 'DerivedSources.make').read_text()
project = (webcore / 'WebCore.xcodeproj/project.pbxproj').read_text()
for name in ('MediaCapabilitiesKeySystemConfiguration', 'MediaCapabilitiesKeySystemTrackConfiguration'):
    if f'JS{name}.cpp' not in unified:
        continue
    path = webcore / 'Modules/mediacapabilities' / f'{name}.idl'
    if not path.is_file() or str(path.relative_to(webcore)) not in rules or f'/* {name}.h */' not in project:
        raise SystemExit(f'Missing Xcode binding inputs for {name}')
    idls.append(path)
for header in ('page/FingerprintingCapabilitiesSummit.h', 'html/parser/SimpleHTMLCommentSummit.h'):
    if (webcore / header).is_file() and header not in project:
        raise SystemExit(f'Missing Xcode header map entry for {header}')
synchronize(webcore / 'DerivedSources-input.xcfilelist',
            ['$(PROJECT_DIR)/' + str(path.relative_to(webcore)) for path in idls]
            + ['$(PROJECT_DIR)/css/SummitCSSValueKeywords.in'])
synchronize(webcore / 'DerivedSources-output.xcfilelist',
            [f'$(BUILT_PRODUCTS_DIR)/DerivedSources/WebCore/JS{path.stem}.{suffix}'
             for path in idls for suffix in ('cpp', 'h')])

# CodeGeneratorExtensions chooses .cpp or .mm from each IDL. Its output
# filename must agree with the Xcode import list, even on a clean machine.
webkit = root / 'Source/WebKit'
rules = (webkit / 'DerivedSources.make').read_text()
interfaces = set()
outputs, obsolete = set(), set()
for prefix, cpp in (('', False), ('CPP_', True)):
    name = prefix + 'EXTENSION_INTERFACES'
    block = re.search(rf'^{name} = (.*?)^#', rules, re.M | re.S)
    if not block:
        raise SystemExit(f'Cannot find {name} in WebKit/DerivedSources.make')
    for interface in re.findall(r'WebExtensionAPI\w+', block[1]):
        if interface in interfaces:
            raise SystemExit(f'Duplicate binding for {interface}')
        interfaces.add(interface)
        idl = webkit / 'WebProcess/Extensions/Interfaces' / (interface + '.idl')
        if ('UseCPPAPI' in idl.read_text()) != cpp:
            raise SystemExit(f'Wrong binding language for {interface} in {name}')
        base = '$(BUILT_PRODUCTS_DIR)/DerivedSources/WebKit/JS' + interface
        outputs.update([base + '.h', base + ('.cpp' if cpp else '.mm')])
        obsolete.add(base + ('.mm' if cpp else '.cpp'))
if 'WebExtensionAPINamespace' not in interfaces:
    raise SystemExit('Missing WebExtensionAPINamespace binding')
synchronize(webkit / 'DerivedSources-output.xcfilelist', outputs, obsolete)

with tempfile.TemporaryDirectory() as products:
    for project in ('JavaScriptCore', 'WebCore', 'WebKit', 'WebKitLegacy'):
        source = root / 'Source' / project
        subprocess.run(['plutil', '-lint', source / f'{project}.xcodeproj/project.pbxproj'], check=True)
        derived = Path(products) / 'DerivedSources' / project
        derived.mkdir(parents=True)
        environment = dict(os.environ, BUILT_PRODUCTS_DIR=products, SRCROOT=str(source),
                           BUILD_SCRIPTS_DIR=str(root / 'Source/WTF/Scripts'))
        # A fixed-size Xcode project must get even the empty padding units.
        # Bound this step so a non-advancing flush_to_max fails promptly.
        subprocess.run(['bash', source / 'Scripts/generate-unified-sources.sh'],
                       check=True, env=environment, timeout=60)
        if not (derived / 'unified-sources/UnifiedSource1.cpp').is_file():
            raise SystemExit(f'{project} generated no unified source')
