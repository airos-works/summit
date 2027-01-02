#!/usr/bin/env python3
"""Register the shared port's new files in the pinned Cocoa build.

Xcode uses Sources.txt for unified compilation only. It has explicit build
phases for stand-alone sources and for header maps, including private headers
consumed across framework boundaries. Keep those lists next to the IDL list.
Run once in a freshly patched checkout.
"""
import hashlib
from pathlib import Path
import re
import sys

source = Path(sys.argv[1]) / 'Source'


def insert_before(text, pattern, lines):
    matches = list(re.finditer(pattern, text, re.M))
    if len(matches) != 1:
        raise SystemExit(f'Expected one Xcode anchor for {pattern}, got {len(matches)}')
    index = matches[0].start()
    return text[:index] + ''.join(line + '\n' for line in lines) + text[index:]


def project(name, headers, sources, private=()):
    directory = source / name
    path = directory / f'{name}.xcodeproj/project.pbxproj'
    text = path.read_text()
    references, builds, members = [], [], {'Headers': [], 'Sources': []}
    for item in headers + sources:
        generated = item.startswith('$(BUILT_PRODUCTS_DIR)')
        if not generated and not (directory / item).is_file():
            raise SystemExit(f'Missing {name} file {item}')
        leaf = Path(item).name
        header = item.endswith('.h')
        phase = 'Headers' if header else 'Sources'
        kind = 'sourcecode.c.h' if header else 'sourcecode.cpp.cpp'
        tree = '"<absolute>"' if generated else 'SOURCE_ROOT'
        ref, build = [hashlib.sha256(f'{name}/{item}/{tag}'.encode()).hexdigest()[:24].upper()
                      for tag in ('ref', 'build')]
        settings = ''
        if leaf in private:
            settings = 'settings = {ATTRIBUTES = (Private, ); }; '
        elif leaf == 'IntlLunisolarCalendar.cpp':
            settings = 'settings = {COMPILER_FLAGS = "-frtti"; }; '
        references.append(f'\t\t{ref} /* {leaf} */ = {{isa = PBXFileReference; lastKnownFileType = {kind}; '
                          f'path = "{item}"; sourceTree = {tree}; }};')
        builds.append(f'\t\t{build} /* {leaf} in {phase} */ = {{isa = PBXBuildFile; '
                      f'fileRef = {ref} /* {leaf} */; {settings}}};')
        members[phase].append(f'\t\t\t\t{build} /* {leaf} in {phase} */,')
    text = insert_before(text, r'^/\* End PBXFileReference section', references)
    text = insert_before(text, r'^/\* End PBXBuildFile section', builds)
    for phase, anchor in [('Headers', 'config.h'), ('Sources', 'UnifiedSource1.cpp')]:
        text = insert_before(text, r'^\s*[A-F0-9]{24} /\* ' + re.escape(anchor) + ' in ' + phase + r' \*/,',
                             members[phase])
    path.write_text(text)


project('JavaScriptCore', [
    'bytecode/ModuleAnalysisSummit.h', 'runtime/IntlLunisolarCalendar.h',
    'runtime/IntlLunisolarData.h', 'runtime/IntlLunisolarYear.h',
], ['runtime/IntlLocaleCanonicalizer.cpp', 'runtime/IntlLunisolarCalendar.cpp'])

webcore = source / 'WebCore'
sensors = sorted((webcore / 'Modules/sensors').glob('*.idl'))
idls = [str(path.relative_to(webcore)) for path in sensors]
idls += ['html/canvas/CanvasHitRegionOptions.idl', 'page/NavigatorContentUtils.idl']
# Register additions from the shared patch only when present in this pin.
# Sources.txt already compiles the generated media dictionaries.
media = sorted((webcore / 'Modules/mediacapabilities').glob('MediaCapabilitiesKeySystem*.idl'))
idls += [str(path.relative_to(webcore)) for path in media]
headers = sorted(str(path.relative_to(webcore)) for path in (webcore / 'Modules/sensors').glob('*.h'))
headers += [str(path.with_suffix('.h').relative_to(webcore)) for path in media]
headers += [item for item in ('html/parser/SimpleHTMLCommentSummit.h', 'page/FingerprintingCapabilitiesSummit.h')
            if (webcore / item).is_file()]
makefile = webcore / 'DerivedSources.make'
text = insert_before(makefile.read_text(), r'^    \$\(WebCore\)/html/canvas/CanvasGradient.idl ',
                     ['    $(WebCore)/' + item + ' ' + chr(92) for item in idls])
text = insert_before(text, r'^WEBCORE_CSS_VALUE_KEYWORDS := .*SVGCSSValueKeywords',
                     ['WEBCORE_CSS_VALUE_KEYWORDS += $(WebCore)/css/SummitCSSValueKeywords.in'])
makefile.write_text(text)

project('WebCore', [
    'Modules/mediastream/RTCIceCandidatePair.h', 'Modules/reporting/PermissionsPolicyViolationReportBody.h',
    'contentextensions/ContentExtensionURLConditions.h',
    'contentextensions/SummitContentBlocker.h', 'contentextensions/SummitGenericIndex.h',
    'html/CanvasNoisePixelsSummit.h', 'html/canvas/CanvasHitRegionOptions.h',
    'html/canvas/CanvasReadbacksSummit.h', 'page/FingerprintingLedgerSummit.h',
    'page/PaintedContentRectSummit.h', 'page/ProtocolHandlerUtilities.h', 'page/SummitPageFreezing.h',
    'platform/CookieChange.h', 'platform/graphics/CanvasDisplayPixelsSummit.h',
    'platform/graphics/CanvasSnapshotDelaySummit.h', 'platform/graphics/DirectCanvasFrameSummit.h',
    'platform/mediastream/TabAudioMixBuffer.h',
    'platform/mediastream/TabAudioOutput.h', 'platform/mediastream/TabCaptureVideoSource.h',
    'style/SummitRenderingCounters.h',
] + headers, [
    'page/SummitPageFreezing.cpp',
    '$(BUILT_PRODUCTS_DIR)/DerivedSources/WebCore/JSCanvasHitRegionOptions.cpp',
], private={'ContentExtensionURLConditions.h', 'DirectCanvasFrameSummit.h',
            'SummitPageFreezing.h', 'CookieChange.h',
            'TabAudioOutput.h', 'TabCaptureVideoSource.h', 'CanvasSnapshotDelaySummit.h',
            'TabAudioMixBuffer.h'})

# The optional disk bytecode store transfers Unix descriptors over IPC.
# Cocoa uses Mach IPC, so leave that transport out of these targets.
webkit = source / 'WebKit'
# The shared port moves several Cocoa-only extension implementations into
# C++. Register the new cross-directory includes in the Xcode header map.
existing = (webkit / 'WebKit.xcodeproj/project.pbxproj').read_text()
extension_headers = sorted(str(path.relative_to(webkit))
    for folder in ('Shared/Extensions', 'UIProcess/Extensions', 'WebProcess/Extensions',
                   'WebProcess/Extensions/Bindings', 'WebProcess/Extensions/API')
    for path in (webkit / folder).glob('*.h') if f'/* {path.name} */' not in existing)

project('WebKit', extension_headers + [
    'Shared/ContentRuleListAllowedSites.h', 'Shared/ResourceLoadType.h',
    'UIProcess/Sensors/SensorBackend.h', 'UIProcess/Sensors/WebSensorProviderProxy.h',
    'WebProcess/WebCoreSupport/WebSensorProvider.h', 'Platform/summit/SummitFingerprinting.h',
    'Platform/summit/SummitWebPagePreferences.h',
    'Platform/summit/SummitSpareProcess.h',
    'NetworkProcess/ChosenFileSummit.h', 'UIProcess/RemoteWorkerSessionsSummit.h',
    'UIProcess/WebsiteData/UnansweredDataRequestsSummit.h',
    'WebProcess/GPU/graphics/WebGLFramePacerSummit.h', 'GPUProcess/graphics/WorkerWebGLFrameBudgetSummit.h',
    'WebProcess/Storage/RemoteWorkerSiteDefaultsSummit.h', 'WebProcess/Storage/RemoteWorkerSiteBlockingSummit.h',
], [
    'Platform/summit/SummitSpareProcess.cpp', 'Platform/summit/SummitWebPagePreferences.cpp',
])
