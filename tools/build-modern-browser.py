#!/usr/bin/env python3
"""Build a native preview or Summit browser, then freeze a completed modern WebKit build.

Run through build-modern-browser-in-vm.sh, which locks engine and ICU builds before bundling.
--compile-only uses isolated staged headers and sources, without accessing the native engine build.
"""
import argparse
import datetime
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SOURCE = pathlib.Path('/boot/home/summit-webkit')
ENGINE = SOURCE / 'WebKitBuild/Modern'
ICU = pathlib.Path('/boot/home/summit-deps/icu78')
LIBZIP = pathlib.Path('/boot/home/summit-deps/libzip-1.11.4')
IMAGE_CODECS = pathlib.Path('/boot/home/summit-deps/image-codecs-20261216-3')
FFMPEG_HEADERS = pathlib.Path('/boot/home/summit-deps/ffmpeg-6.1.2-headers')
# The browser's developer tools show text with the system's Scintilla and
# Lexilla. They are copied into the bundle, so that it runs where those
# packages are not installed.
SYSTEM_LIBRARIES = pathlib.Path('/boot/system/lib')
TEXT_LIBRARIES = ['libscintilla.so', 'liblexilla.so']
TEXT_LICENSE = pathlib.Path('/boot/system/data/licenses/Scintilla')


def digest(path):
    value = hashlib.sha256()
    with path.open('rb') as source:
        for data in iter(lambda: source.read(1024 * 1024), b''):
            value.update(data)
    return value.hexdigest()


def run(arguments):
    return subprocess.run([str(argument) for argument in arguments], check=True,
                          capture_output=True, text=True).stdout


def dynamic(path, name):
    return re.findall(r'\((?:' + name + r')\).*?\[([^\]]*)\]', run(['readelf', '-d', path]))


def relocate(path, search_path, required=False):
    old = dynamic(path, 'RUNPATH|RPATH')
    if not old:
        if required:
            raise RuntimeError(f'{path.name} has no configured library search path')
        return
    if len(old) != 1:
        raise RuntimeError(f'{path.name} has ambiguous library search paths')
    script = path.parent / '.relocate.cmake'
    script.write_text(f'file(RPATH_CHANGE FILE [==[{path}]==] OLD_RPATH [==[{old[0]}]==] NEW_RPATH [==[{search_path}]==])\n')
    try:
        run(['cmake', '-P', script])
    finally:
        script.unlink(missing_ok=True)
    if dynamic(path, 'RUNPATH|RPATH') != [search_path]:
        raise RuntimeError(f'Failed to set the private library path for {path.name}')


def require_idle():
    # The host wrapper holds our two build locks. Native ps cannot expose a
    # process working directory, so refuse any direct make/ninja/cmake activity.
    # A ninja run on another WebKitBuild directory does not touch this engine,
    # so a finished build can be bundled while an experiment builds beside it.
    # Other projects on a shared machine build under /boot/home/build (the
    # airTime player runs make there); those never touch Summit's trees.
    active = [line for line in run(['ps']).splitlines()
              if re.search(r'(?:^|\s)(?:\S*/)?(?:ninja|cmake|make)(?:\s|$)', line)
              and '/boot/home/build/' not in line
              and not (re.search(r'WebKitBuild/[A-Za-z0-9_-]+', line)
                       and not re.search(r'WebKitBuild/' + re.escape(ENGINE.name) + r'(?:\s|$)', line))]
    if active:
        raise RuntimeError('An engine or ICU build is active in the VM: ' + active[0].strip())


def engine_processes(configuration):
    processes = ['WebProcess', 'NetworkProcess']
    if configuration.get('ENABLE_GPU_PROCESS') == 'ON':
        processes.append('GPUProcess')
    return processes


def engine_inputs(inputs):
    require_idle()
    manifest = SOURCE / '.summit-source-manifest.json'
    if json.loads(manifest.read_text()).get('patch_sha256') != inputs['engine']['patch']['sha256']:
        raise RuntimeError('The native engine source patch differs from sources.lock.json; complete the engine build first')
    cache_path = ENGINE / 'CMakeCache.txt'
    cache = dict(re.findall(r'^([A-Za-z_][A-Za-z0-9_-]*):[^=\r\n]*=([^\r\n]*)$', cache_path.read_text(), re.MULTILINE))
    expected = {'PORT': 'Haiku', 'ENABLE_WEBKIT': 'ON', 'ENABLE_WEBKIT_LEGACY': 'OFF',
                'CMAKE_HOME_DIRECTORY': str(SOURCE), 'ICU_ROOT': str(ICU),
                'ENABLE_WK_WEB_EXTENSIONS': 'ON' if 'libzip' in inputs else 'OFF',
                'ENABLE_CONTENT_EXTENSIONS': 'ON' if 'libzip' in inputs else 'OFF'}
    mismatches = [f'{key}: expected {value!r}, found {cache.get(key)!r}'
                  for key, value in expected.items() if cache.get(key) != value]
    if mismatches:
        raise RuntimeError('Modern CMake configuration does not match the native WebKit/ICU build: ' + '; '.join(mismatches))
    for name, relative in inputs['public_headers'].items():
        if digest(SOURCE / 'Source/WebKit' / relative) != inputs['sha256']['include/WebKit/' + name]:
            raise RuntimeError(f'Public header {name} differs from the engine source')
    processes = engine_processes(cache)
    missing = [name for name in ['bin/' + process for process in processes] + ['lib/libWebKit.so']
               if not (ENGINE / name).is_file()]
    if missing:
        raise RuntimeError('Modern engine is not fully linked; missing: ' + ', '.join(missing))
    # A matching source manifest alone does not prove these executables were rebuilt.
    dry_run = run(['ninja', '-C', ENGINE, '-n', *processes])
    work = [line for line in dry_run.splitlines()
            if line and not line.startswith('ninja: Entering directory') and line != 'ninja: no work to do.']
    if work or 'ninja: no work to do.' not in dry_run:
        raise RuntimeError('Complete the modern process targets before freezing: ' + '\n'.join(work[:10]))
    paths = [manifest, cache_path, ENGINE / 'build.ninja', ENGINE / '.ninja_log']
    paths += [ENGINE / 'bin' / name for name in processes]
    paths += [(ENGINE / 'lib' / name).resolve(strict=True)
              for name in ['libWebKit.so', 'libJavaScriptCore.so']]
    paths += [(ICU / 'lib' / name).resolve(strict=True)
              for name in ['libicudata.so', 'libicui18n.so', 'libicuuc.so']]
    if 'libzip' in inputs:
        lock = inputs['libzip']
        if lock['version'] != '1.11.4':
            raise RuntimeError('Update the private libzip prefix for the new locked version')
        for source, relative in [('lib/libzip.so.5.5', 'lib/libzip.so.5.5'),
                                 ('develop/headers/zip.h', 'include/zip.h')]:
            path = LIBZIP / relative
            if digest(path) != lock['files'][source]:
                raise RuntimeError('Private libzip differs from its locked input: ' + relative)
            paths.append(path)
    if any(cache.get(feature) == 'ON' for feature in ('USE_JPEGXL', 'USE_HEIF', 'USE_JPEGXR')):
        if inputs['image_codecs']['revision'] != '20261216-3':
            raise RuntimeError('Update the private codec prefix for the new locked revision')
        report_path = IMAGE_CODECS / 'summit-dependency-manifest.json'
        report = json.loads(report_path.read_text())
        if report.get('lock_sha256') != digest(ROOT / 'engine/image-codecs.lock.json') or report.get('sources') != inputs['image_codecs']['sources']:
            raise RuntimeError('Private image codecs do not match their locked sources; prepare them again')
        paths.append(report_path)
        for relative, expected_hash in report['files'].items():
            path = IMAGE_CODECS / relative
            if not path.is_relative_to(IMAGE_CODECS) or '..' in pathlib.Path(relative).parts or digest(path) != expected_hash:
                raise RuntimeError('Private codec input differs from its manifest: ' + relative)
            paths.append(path)
    if cache.get('ENABLE_MEDIA_SOURCE') == 'ON' and 'ffmpeg_headers' in inputs:
        report_path = FFMPEG_HEADERS / 'summit-dependency-manifest.json'
        report = json.loads(report_path.read_text())
        if inputs['ffmpeg_headers']['version'] != '6.1.2' or report.get('lock_sha256') != digest(ROOT / 'engine/ffmpeg-headers.lock.json'):
            raise RuntimeError('Public FFmpeg headers differ from the locked dependency')
        paths.append(report_path)
        for relative, expected_hash in report['files'].items():
            path = FFMPEG_HEADERS / relative
            if not path.is_relative_to(FFMPEG_HEADERS) or '..' in pathlib.Path(relative).parts or digest(path) != expected_hash:
                raise RuntimeError('Public FFmpeg header differs from its manifest: ' + relative)
            paths.append(path)
    configuration = dict(expected)
    if cache.get('HAIKU_QUIC_ROOT'):
        prefix = pathlib.Path(cache['HAIKU_QUIC_ROOT'])
        report_path = prefix / 'summit-webtransport-manifest.json'
        if report_path.is_file() and cache.get('HAIKU_NGTCP2_LIBRARY') == str(prefix / 'develop/lib/libngtcp2.a'):
            paths.append(report_path)
            for relative, expected_hash in json.loads(report_path.read_text()).items():
                path = prefix / relative
                if not path.is_relative_to(prefix) or '..' in pathlib.Path(relative).parts or digest(path) != expected_hash:
                    raise RuntimeError('Private WebTransport input differs from its manifest: ' + relative)
                paths.append(path)
            configuration['HAIKU_QUIC_ROOT'] = str(prefix)
    for key in ('USE_MIMALLOC', 'USE_SYSTEM_MALLOC', 'USE_SKIA',
                'USE_HAIKU_GL_COMPOSITING', 'ENABLE_ASYNC_SCROLLING', 'CMAKE_CXX_FLAGS',
                'ENABLE_MEDIA_SOURCE', 'ENABLE_FULLSCREEN_API', 'ENABLE_CANVAS_HIT_REGIONS', 'ENABLE_OFFSCREEN_CANVAS',
                'ENABLE_OFFSCREEN_CANVAS_IN_WORKERS', 'ENABLE_WEBGL', 'ENABLE_GPU_PROCESS', 'USE_JPEGXL', 'USE_HEIF', 'USE_JPEGXR'):
        configuration[key] = cache.get(key)
    return configuration, paths


def library(name, directory):
    source = (directory / name).resolve(strict=True)
    if source.parent != directory.resolve():
        raise RuntimeError(f'{name} resolves outside the required private library directory')
    sonames = dynamic(source, 'SONAME')
    if len(sonames) != 1 or pathlib.Path(sonames[0]).name != sonames[0]:
        raise RuntimeError(f'Invalid library identity in {source}')
    return name, sonames[0], source


def verify_hashes(hashes):
    for path, before in hashes.items():
        if digest(pathlib.Path(path)) != before:
            raise RuntimeError(f'Build input changed while creating the app: {path}')


def bundle_sync_helper(bundle, hashes):
    # A self-contained Haiku executable, independent of the engine's
    # private library paths. Keep its original bytes and the matching notices.
    assets = []
    for name, target in [('summit-rclone', 'summit-rclone'),
                         ('summit-rclone.notices.txt', 'licenses/summit-rclone-notices.txt')]:
        destination = bundle / target
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / name, destination)
        if digest(destination) != hashes[name]:
            raise RuntimeError(f'Staged sync helper input changed: {name}')
        assets.append(target)
    (bundle / 'summit-rclone').chmod(0o755)
    return assets


def freeze(work, inputs, commands, before, configuration, build, executable_name, browser):
    require_idle()
    verify_hashes(before)
    bundle = pathlib.Path(tempfile.mkdtemp(prefix='bundle-', dir=build))
    try:
        (bundle / 'lib').mkdir()
        libraries = [library(name, ENGINE / 'lib') for name in ['libWebKit.so', 'libJavaScriptCore.so']]
        libraries += [library(name, ICU / 'lib') for name in ['libicudata.so', 'libicui18n.so', 'libicuuc.so']]
        if inputs['icu']['version'] != '78.3' or any('.so.78' not in soname for _, soname, _ in libraries[2:]):
            raise RuntimeError('The app requires the pinned private ICU 78.3 build')
        if 'libzip' in inputs:
            libraries.append(library('libzip.so', LIBZIP / 'lib'))
        with_codecs = any(configuration.get(feature) == 'ON' for feature in ('USE_JPEGXL', 'USE_HEIF', 'USE_JPEGXR'))
        if with_codecs:
            # Include the private dependency closure (Brotli, HEVC, CMS and
            # JPEG XR glue), with both link-time aliases and runtime SONAMEs.
            libraries += [library(path.name, IMAGE_CODECS / 'lib')
                          for path in sorted((IMAGE_CODECS / 'lib').glob('*.so'))]
        files = {executable_name: work / executable_name}
        files.update({name: ENGINE / 'bin' / name for name in engine_processes(configuration)})
        files.update({'lib/' + source.name: source for _, _, source in libraries})
        if browser:
            files.update({'lib/' + name: (SYSTEM_LIBRARIES / name).resolve(strict=True) for name in TEXT_LIBRARIES})
        before = {**before, str(work / executable_name): digest(work / executable_name)}
        for relative, source in files.items():
            destination = bundle / relative
            try:
                shutil.copy2(source, destination)
            except OSError as error:
                copied = destination.stat().st_size if destination.exists() else 0
                raise RuntimeError(f'Cannot copy {source} to {destination}: {error}; '
                                   f'{copied} of {source.stat().st_size} bytes copied, '
                                   f'{shutil.disk_usage(bundle).free} bytes free') from error
            if digest(destination) != before[str(source)]:
                raise RuntimeError(f'{source.name} changed while being copied')
            relocate(destination, '$ORIGIN' if relative.startswith('lib/') else '$ORIGIN/lib',
                     required=not relative.startswith('lib/') or source.name.startswith(('libWebKit', 'libJavaScriptCore')))
        for name, soname, source in libraries:
            for alias in {name, soname} - {source.name}:
                (bundle / 'lib' / alias).symlink_to(source.name)
        dependencies = {name: dynamic(bundle / name, 'NEEDED') for name in files}
        for name, needed in dependencies.items():
            for dependency in needed:
                if dependency.startswith(('libWebKit', 'libJavaScriptCore', 'libicu', 'libzip')
                                         + (('libjxl', 'libheif', 'libde265', 'libjxrglue', 'libjpegxr', 'libbrotli') if with_codecs else ())) and not (bundle / 'lib' / dependency).is_file():
                    raise RuntimeError(f'{name} has an unbundled engine dependency: {dependency}')
        shutil.copy2(ROOT / 'LICENSE-Summit', bundle / 'LICENSE-Summit')
        assets = []
        if browser:
            if 'sync_helper' in inputs:
                assets.extend(bundle_sync_helper(bundle, inputs['sync_helper']))
            (bundle / 'licenses/Scintilla').mkdir(parents=True)
            shutil.copy2(TEXT_LICENSE, bundle / 'licenses/Scintilla/License.txt')
            (bundle / 'licenses/FontAwesome').mkdir(parents=True)
            shutil.copy2(ROOT / 'resources/artwork/fontawesome/LICENSE.txt', bundle / 'licenses/FontAwesome/LICENSE.txt')
            shutil.copy2(ROOT / 'resources/artwork/fontawesome/README.md', bundle / 'licenses/FontAwesome/README.md')
            assets.extend(['licenses/Scintilla/License.txt', 'licenses/FontAwesome/LICENSE.txt', 'licenses/FontAwesome/README.md'])
            (bundle / 'licenses/Reader').mkdir(parents=True)
            for name in ['LICENSE-Readability', 'NOTICE-Readability', 'LICENSE-DOMPurify', 'sources.json']:
                shutil.copy2(ROOT / 'resources/reader' / name, bundle / 'licenses/Reader' / name)
                assets.append('licenses/Reader/' + name)
            (bundle / 'resources').mkdir()
            (bundle / 'licenses/CLD2').mkdir(parents=True)
            for name in ('LICENSE', 'README.md'):
                shutil.copy2(ROOT / 'vendor/cld2' / name, bundle / 'licenses/CLD2' / name)
                assets.append('licenses/CLD2/' + name)
            (bundle / 'licenses/Translation').mkdir(parents=True)
            for name in ('bergamot-license.txt', 'translation-runtime-notices.txt'):
                shutil.copy2(ROOT / 'docs' / name, bundle / 'licenses/Translation' / name)
                assets.append('licenses/Translation/' + name)
            shutil.copy2(ROOT / 'resources/translation/sources.json', bundle / 'licenses/Translation/sources.json')
            assets.append('licenses/Translation/sources.json')
            for asset in ('resources/start.html', 'resources/i915-egl.json'):
                shutil.copy2(ROOT / asset, bundle / asset)
                assets.append(asset)
        for license_file in (SOURCE / 'Source').rglob('*'):
            if license_file.is_file() and license_file.name.upper().startswith(('LICENSE', 'COPYING')):
                destination = bundle / 'licenses/WebKit' / license_file.relative_to(SOURCE / 'Source')
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(license_file, destination)
        icu_license = pathlib.Path('/boot/home/summit-deps/icu-78.3/LICENSE')
        (bundle / 'licenses/ICU').mkdir(parents=True)
        shutil.copy2(icu_license, bundle / 'licenses/ICU/LICENSE')
        if 'libzip' in inputs:
            # The locked development header contains libzip's complete notice.
            # Haiku's binary package does not include a separate license file.
            (bundle / 'licenses/libzip').mkdir(parents=True)
            shutil.copy2(LIBZIP / 'include/zip.h', bundle / 'licenses/libzip/zip.h')
            if digest(bundle / 'licenses/libzip/zip.h') != before[str(LIBZIP / 'include/zip.h')]:
                raise RuntimeError('The libzip license header changed during copying')
            assets.append('licenses/libzip/zip.h')
        if configuration.get('HAIKU_QUIC_ROOT'):
            prefix = pathlib.Path(configuration['HAIKU_QUIC_ROOT'])
            for name in ('ngtcp2/COPYING', 'nghttp3/COPYING', 'nghttp3/sfparse-COPYING'):
                source = prefix / 'share/licenses' / name
                relative = 'licenses/' + name
                destination = bundle / relative
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source, destination)
                if digest(destination) != before[str(source)]:
                    raise RuntimeError('The WebTransport license changed during copying: ' + name)
                assets.append(relative)
        if 'ffmpeg_headers' in inputs and configuration.get('ENABLE_MEDIA_SOURCE') == 'ON':
            for source in sorted((FFMPEG_HEADERS / 'share/licenses').rglob('*')):
                if not source.is_file():
                    continue
                relative = 'licenses/' + str(source.relative_to(FFMPEG_HEADERS / 'share/licenses'))
                destination = bundle / relative
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source, destination)
                if digest(destination) != before[str(source)]:
                    raise RuntimeError('The FFmpeg header license changed during copying')
                assets.append(relative)
        if with_codecs:
            for source in sorted((IMAGE_CODECS / 'share/licenses').rglob('*')):
                if not source.is_file():
                    continue
                relative = 'licenses/image-codecs/' + str(source.relative_to(IMAGE_CODECS / 'share/licenses'))
                destination = bundle / relative
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source, destination)
                if digest(destination) != before[str(source)]:
                    raise RuntimeError('A codec license changed while copying: ' + str(source))
                assets.append(relative)
        launcher = bundle / ('run-browser.sh' if browser else 'run-preview.sh')
        launcher.write_text(
            '#!/bin/sh\nset -eu\n'
            'SUMMIT_BUNDLE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\n'
            'export WEBKIT_EXEC_PATH="$SUMMIT_BUNDLE"\n'
            'export LIBRARY_PATH="$SUMMIT_BUNDLE/lib:/boot/system/lib"\n'
            f'exec "$SUMMIT_BUNDLE/{executable_name}" "$@"\n')
        launcher.chmod(0o755)
        (bundle / 'README.txt').write_text(
            ('Summit browser with modern WebKit for Haiku/KunanyiOS.\n'
             'Run ./run-browser.sh [--profile PATH] [URL ...].\n'
             'Default settings are stored separately in the SummitModern profile.\n'
             if browser else
             'Summit modern WebKit native preview for Haiku/KunanyiOS.\n'
             'Run ./run-preview.sh [URL], or --smoke with tools/serve-fixtures.py on the host.\n') +
            'The engine processes are resolved beside the app executable.\n'
            'Private WebKit, JavaScriptCore and ICU libraries are in lib with relative runtime paths.\n'
            + ('Scintilla and Lexilla, which the developer tools show text with, are copies of the\n'
               'system\'s libraries; their license is in licenses/Scintilla.\n' if browser else '')
            + ('The extension-enabled engine includes pinned libzip; its license notice is in licenses/libzip/zip.h.\n'
               if 'libzip' in inputs else '')
            + ('Private image codec libraries are in lib; notices and licenses are in licenses/image-codecs.\n' if with_codecs else '') +
            'The app source and build inputs are preserved in source.\n')
        shutil.copytree(ROOT, bundle / 'source',
                        ignore=shutil.ignore_patterns('summit-rclone', 'summit-rclone.notices.txt'))
        for name, expected in inputs['sha256'].items():
            if digest(bundle / 'source' / name) != expected:
                raise RuntimeError(f'Staged input changed while creating the bundle: {name}')
        require_idle()
        verify_hashes(before)
        manifest = {
            'created_at': datetime.datetime.now(datetime.timezone.utc).isoformat(),
            'kind': 'modern-native-browser' if browser else 'modern-native-preview',
            'inputs': inputs, 'configuration': configuration,
            'compiler': run(['c++', '--version']).splitlines()[0],
            'compile_commands': commands, 'original_sha256': before,
            'bundled_sha256': {name: digest(bundle / name) for name in [*files, launcher.name, *assets]},
            'needed': dependencies,
            'runtime_search_paths': {name: dynamic(bundle / name, 'RPATH|RUNPATH') for name in files},
            'symlinks': {str(path.relative_to(bundle)): os.readlink(path)
                         for path in (bundle / 'lib').iterdir() if path.is_symlink()},
        }
        (bundle / 'build-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
        latest = build / 'latest-bundle.json'
        temporary = latest.with_suffix('.tmp')
        temporary.write_text(json.dumps({'bundle': str(bundle), **manifest}, indent=2) + '\n')
        temporary.replace(latest)
        return {'bundle': str(bundle), **manifest}
    except BaseException:
        shutil.rmtree(bundle)
        raise


def main():
    global SOURCE, ENGINE
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--compile-only', action='store_true')
    mode.add_argument('--bundle', action='store_true')
    parser.add_argument('--build-root', default='/boot/home/summit',
                        choices=('/boot/home/summit', '/SummitExtensions/summit'))
    arguments = parser.parse_args()
    inputs = json.loads((ROOT / 'inputs.json').read_text())
    variant = inputs.get('engine_variant', 'modern')
    if variant not in ('modern', 'modern-extensions') or ('libzip' in inputs) != (variant == 'modern-extensions'):
        raise RuntimeError('Unknown engine variant or inconsistent libzip input')
    SOURCE = pathlib.Path('/boot/home/summit-webkit' + ('-extensions' if variant == 'modern-extensions' else ''))
    engine_build_name = inputs.get('engine_build_name', 'Modern')
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]{0,31}', engine_build_name):
        raise RuntimeError('Invalid engine build name')
    ENGINE = SOURCE / 'WebKitBuild' / engine_build_name
    target = inputs.get('target', 'preview')
    if target not in ('preview', 'browser'):
        raise RuntimeError('Unknown native app target: ' + str(target))
    browser = target == 'browser'
    executable_name = 'Summit' if browser else 'SummitModernPreview'
    build_root = pathlib.Path(arguments.build_root)
    if build_root.parts[1] == 'SummitExtensions' and not os.path.ismount('/SummitExtensions'):
        raise RuntimeError('The SummitExtensions volume must be mounted before building there')
    build = build_root / ('build-modern-' + target)
    if build.resolve() != build:
        raise RuntimeError('The native build directory must not use an indirect path')
    for name, expected in inputs['sha256'].items():
        if digest(ROOT / name) != expected:
            raise RuntimeError('Staged input hash mismatch: ' + name)
    if not arguments.compile_only:
        require_idle()
    configuration, original_paths = ({}, []) if arguments.compile_only else engine_inputs(inputs)
    if browser and not arguments.compile_only:
        original_paths += [(SYSTEM_LIBRARIES / name).resolve(strict=True) for name in TEXT_LIBRARIES]
    build.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix='compile-', dir=build))
    # Hardening (#458), as CI's build (airos-ci summit/hardening.sh): the
    # stack protector (libroot has the guard and __stack_chk_fail), and
    # _FORTIFY_SOURCE where this system's libroot has the checking functions
    # (air/OS from haiku 4236e95d9f, which has headers/posix/fortify). Linked
    # with -z relro -z now -z noexecstack below.
    flags = ['c++', '-std=c++23', '-O2', '-fstack-protector-strong', '-Wall', '-Wextra', '-Wno-multichar',
             '-DBUILDING_HAIKU__=1', '-I' + str(ROOT / 'include')]
    if pathlib.Path('/boot/system/develop/headers/posix/fortify/fortify.h').exists():
        flags.append('-D_FORTIFY_SOURCE=3')
    sources = ['tests/ModernBrowser.cpp']
    if browser:
        flags += ['-DSUMMIT_MODERN_WEBKIT=1', '-I' + str(ROOT / 'src'),
                  '-I' + str(ROOT / 'vendor'), '-I/boot/system/develop/headers/private/netservices',
                  # app/AppMisc.h, for the view token a synthesized mouse wheel
                  # message needs to reach the page (see BrowserWindow::SimulateScroll).
                  '-I/boot/system/develop/headers/private', '-I/boot/system/develop/headers/private/app',
                  # The developer tools show text with Scintilla and Lexilla, as Kiri does.
                  '-I/boot/system/develop/headers/scintilla', '-I/boot/system/develop/headers/lexilla']
        sources = ['src/main.cpp', 'src/core/Address.cpp', 'src/core/AutoFill.cpp', 'src/core/PaymentCards.cpp', 'src/core/SyncPanel.cpp', 'src/core/CloudSync.cpp', 'src/core/SyncRecords.cpp', 'src/core/SyncTabs.cpp', 'src/core/SyncVault.cpp', 'src/core/SyncTransport.cpp', 'src/core/RequestRoute.cpp', 'src/core/UserAgent.cpp', 'src/core/Protocol.cpp', 'src/core/HistoryVisits.cpp', 'src/core/Profile.cpp', 'src/core/ProfileWriter.cpp', 'src/core/Bookmarks.cpp', 'src/core/BookmarkIO.cpp', 'src/core/ImportDatabase.cpp', 'src/core/BrowserImport.cpp', 'src/core/BrowserImportChromium.cpp', 'src/core/BrowserImportFirefox.cpp', 'src/core/BrowserImportArc.cpp', 'src/core/BrowserImportZen.cpp', 'src/core/BrowserImportArdia.cpp', 'src/core/SidebarImport.cpp', 'src/core/BrowserImportStore.cpp', 'src/core/EngineCookies.cpp', 'src/core/BookmarkKeywords.cpp', 'src/core/BookmarkQueries.cpp', 'src/core/ExtensionBrowserData.cpp', 'src/core/ExtensionPrivacy.cpp', 'src/core/ExtensionCatalog.cpp', 'src/core/ExtensionIdentity.cpp', 'src/core/ExtensionStore.cpp',
                   'src/core/ExtensionPackage.cpp', 'src/core/StoreOffer.cpp', 'src/core/DownloadText.cpp', 'src/core/DownloadHistory.cpp', 'src/core/FormHistory.cpp',
                   'src/core/Favicon.cpp', 'src/core/LogText.cpp', 'src/core/InternalPages.cpp', 'src/core/Zoom.cpp', 'src/core/Suggest.cpp', 'src/core/Bangs.cpp', 'src/core/ContainerRules.cpp', 'src/core/ContainerHistory.cpp', 'src/core/Calculator.cpp', 'src/core/UnitConversion.cpp', 'src/core/Commands.cpp', 'src/core/SettingsIndex.cpp', 'src/core/SiteSearch.cpp', 'src/core/SearchSuggest.cpp', 'src/core/AddressField.cpp', 'src/core/Shortcuts.cpp', 'src/core/FirstRun.cpp', 'src/core/PageLinks.cpp',
                   'src/core/DevTools.cpp', 'src/core/DevToolsFormat.cpp', 'src/core/DevToolsElements.cpp', 'src/core/PageSource.cpp', 'src/core/Mcp.cpp', 'src/core/McpHttp.cpp', 'src/core/HttpsOnly.cpp', 'src/core/McpClients.cpp', 'src/core/McpAgent.cpp', 'src/core/McpInspector.cpp', 'src/core/UpdateCheck.cpp', 'src/core/ReleaseSignature.cpp', 'src/core/ListsManifest.cpp', 'src/core/CertificateRevocations.cpp', 'src/core/Spelling.cpp', 'src/core/LoadError.cpp', 'src/core/TestingSwitches.cpp', 'src/core/ProfileLock.cpp', 'src/ui/SourceView.cpp',
                   'src/ui/DevToolsWindow.cpp', 'src/ui/DevToolsNetwork.cpp', 'src/ui/DevToolsConsole.cpp', 'src/ui/DevToolsStorage.cpp', 'src/ui/DevToolsElements.cpp', 'src/ui/DevToolsSources.cpp', 'src/ui/DevToolsPerformance.cpp', 'src/ui/PageSourceWindow.cpp', 'src/ui/FaviconCache.cpp', 'src/ui/PreferencesWindow.cpp', 'src/ui/DefaultBrowser.cpp', 'src/ui/SharedProfile.cpp', 'src/ui/Containers.cpp', 'src/ui/DirectWindowRescue.cpp',
                   'src/ui/BrowserWindow.cpp', 'src/ui/BookmarkEditor.cpp', 'src/ui/BookmarkImport.cpp', 'src/ui/ProtocolHandlers.cpp', 'src/ui/AddressSuggestions.cpp', 'src/ui/SitePermissions.cpp', 'src/ui/Location.cpp', 'src/ui/Chrome.cpp', 'src/ui/ExtensionPermissionPrompt.cpp',
                   'src/ui/ItemAccess.cpp', 'src/ui/ExtensionController.cpp', 'src/ui/ExtensionInstaller.cpp', 'src/ui/ExtensionManager.cpp', 'src/core/ExtensionStoreDownload.cpp', 'src/core/OwnRequest.cpp', 'src/core/ProxyTimeZone.cpp', 'src/ui/DownloadList.cpp', 'src/ui/DownloadsPanel.cpp', 'src/ui/CertificateInfoWindow.cpp', 'src/ui/ReaderMode.cpp',
                   'src/ui/BrowserWindowMcp.cpp', 'src/ui/McpService.cpp', 'src/ui/McpLog.cpp', 'src/ui/McpBrowserTools.cpp', 'src/ui/McpAgentTools.cpp', 'src/ui/McpApproval.cpp', 'src/ui/McpSystemTools.cpp', 'src/ui/McpPageTools.cpp', 'src/ui/McpEngineTools.cpp', 'src/ui/McpDebugHelper.cpp', 'src/ui/CrashReporter.cpp',
                   'src/ui/BrowserWindowFeatures.cpp', 'src/ui/BrowserWindowLoadErrors.cpp', 'src/ui/NoticeBar.cpp', 'src/ui/CaptureIndicator.cpp', 'src/ui/PageScripts.cpp', 'src/ui/PasswordStore.cpp', 'src/ui/WatchedKeyStore.cpp', 'src/ui/SyncStores.cpp', 'src/ui/SyncPreferences.cpp', 'src/ui/AutoFillStore.cpp', 'src/ui/AutoFillPreferences.cpp', 'src/ui/BrowserWindowAutoFill.cpp', 'src/ui/AuthenticationPrompt.cpp', 'src/ui/PasskeyPrompt.cpp', 'src/ui/FingerprintReader.cpp', 'src/ui/BrowserWindowAuthentication.cpp',
                   'src/ui/PictureInPictureWindow.cpp', 'src/ui/PrintJob.cpp', 'src/ui/BrowsingPreferences.cpp',
                   'src/ui/WebApps.cpp', 'src/core/WebAppManifest.cpp', 'src/core/Wording.cpp', 'src/core/WebAppIcon.cpp', 'src/core/Feeds.cpp', 'src/core/FeedPages.cpp', 'src/ui/FeedService.cpp', 'src/ui/BrowserWindowFeeds.cpp', 'src/core/TabTiling.cpp', 'src/core/TabHygiene.cpp', 'src/core/TabOrganizer.cpp', 'src/core/TabStrip.cpp', 'src/core/LinkRouting.cpp', 'src/core/MouseGestures.cpp', 'src/core/PagePinch.cpp', 'src/core/MemorySaver.cpp', 'src/core/CloseQuestions.cpp', 'src/core/SiteDefaults.cpp', 'src/core/TabGroups.cpp', 'src/core/LiveFolders.cpp', 'src/core/Spaces.cpp', 'src/core/SpaceLock.cpp', 'src/core/PageWatch.cpp', 'src/core/PlaceLinks.cpp', 'src/core/ReaderLook.cpp', 'src/core/SpaceTheme.cpp', 'src/core/Pins.cpp', 'src/ui/BrowserWindowTiling.cpp', 'src/ui/BrowserWindowTabHygiene.cpp', 'src/ui/BrowserWindowTabChanges.cpp', 'src/ui/BrowserWindowTabCards.cpp', 'src/ui/BrowserWindowTabCommands.cpp', 'src/ui/BrowserWindowArchive.cpp', 'src/ui/NeverSuggestPreferences.cpp', 'src/ui/BrowserWindowPlaceLinks.cpp', 'src/ui/BrowserWindowReaderLook.cpp', 'src/ui/BrowserWindowTabMoves.cpp', 'src/ui/TabCards.cpp', 'src/ui/BrowserWindowNesting.cpp', 'src/ui/GroupPanel.cpp', 'src/ui/BrowserWindowPageTools.cpp', 'src/ui/BrowserWindowDarkPages.cpp', 'src/ui/BrowserWindowCapture.cpp', 'src/ui/CapturedPictureWindow.cpp', 'src/ui/BrowserWindowUnloadedPage.cpp', 'src/ui/CloseQuestionWindow.cpp', 'src/ui/StartupPreferences.cpp', 'src/ui/SiteDefaultsPreferences.cpp', 'src/ui/MemorySaverService.cpp', 'src/ui/BrowserWindowSmall.cpp', 'src/ui/LinkRouter.cpp', 'src/ui/LinkRulesPreferences.cpp', 'src/ui/BrowserWindowGestures.cpp', 'src/ui/MousePreferences.cpp', 'src/ui/ProfileCheckBox.cpp', 'src/ui/BrowserWindowFindReplace.cpp', 'src/ui/BrowserWindowSpaces.cpp', 'src/ui/BrowserWindowSpaceLock.cpp', 'src/ui/SpaceLockPreferences.cpp', 'src/ui/PageWatcher.cpp', 'src/ui/PageWatchPreferences.cpp', 'src/ui/BrowserWindowPageWatch.cpp', 'src/ui/SpaceThemes.cpp', 'src/ui/BrowserWindowPins.cpp', 'src/ui/BrowserWindowPinCommands.cpp', 'src/ui/BrowserWindowCompact.cpp', 'src/ui/BrowserWindowCoverage.cpp', 'src/ui/BrowserWindowExtensionTabs.cpp', 'src/ui/BrowserWindowExtensionUI.cpp', 'src/ui/BrowserWindowCommands.cpp', 'src/ui/BrowserWindowCopyLinks.cpp', 'src/ui/UpdateChecker.cpp',
                   'src/core/ExtensionShortcut.cpp', 'src/core/ExtensionUpdate.cpp', 'src/core/ExtensionUpdateCheck.cpp', 'src/core/ExtensionBlocklist.cpp', 'src/core/ExtensionManagement.cpp', 'src/ui/ExtensionShortcuts.cpp',
                   'src/ui/ExtensionShortcutsWindow.cpp', 'src/ui/ExtensionUpdater.cpp', 'src/core/PageLanguage.cpp',
                   'src/core/TranslationModels.cpp', 'src/ui/PageTranslation.cpp', 'src/ui/BrowserWindowTranslation.cpp',
                   'src/core/SafeBrowsing.cpp', 'src/ui/SafeBrowsingService.cpp', 'src/ui/SecretVault.cpp', 'src/core/PasswordHealth.cpp', 'src/core/PasswordReport.cpp', 'src/core/PasswordSuggestion.cpp', 'src/core/DownloadPlace.cpp', 'src/core/UploadFolder.cpp', 'src/core/CrashReport.cpp', 'src/ui/BrowserWindowSafeBrowsing.cpp', 'src/ui/BrowserWindowFormResend.cpp', 'src/ui/DownloadPlaces.cpp',
                   'src/ui/ResponsiveDesign.cpp', 'src/ui/BrowserWindowResponsive.cpp', 'src/ui/BrowserWindowMobile.cpp',
                   # Browser profiles (#157).
                   'src/core/BrowserProfiles.cpp', 'src/ui/Profiles.cpp', 'src/ui/BrowserWindowProfiles.cpp',
                   'src/core/ReadingList.cpp', 'src/ui/BrowserWindowReadingList.cpp', 'src/ui/ExtensionNamespaces.cpp',
                   # Since Last Visit (docs/since-last-visit.md).
                   'src/core/SinceLastVisit.cpp', 'src/core/SinceLastVisitScript.cpp', 'src/ui/BrowserWindowSinceLastVisit.cpp', 'src/ui/SinceLastVisitPreferencesView.cpp', 'src/ui/ShortcutsPreferences.cpp', 'src/ui/FirstRunWindow.cpp',
                   'src/core/EnergySaver.cpp', 'src/ui/PowerSource.cpp', 'src/ui/BrowserWindowEnergy.cpp', 'src/ui/TaskManagerWindow.cpp',
                   # Tools for the page (#710-#740).
                   'src/core/FindReplace.cpp', 'src/core/PageSelection.cpp', 'src/core/ScrollChrome.cpp',
                   'src/core/SelectionSearch.cpp', 'src/core/AutoPictureInPicture.cpp', 'src/core/DarkPages.cpp',
                   'src/core/PageCapture.cpp',
                   # Website colours (#643), Page Tweaks (#637), media and call cards (#646).
                   'src/core/PageTweaks.cpp', 'src/ui/BrowserWindowWebsiteColors.cpp', 'src/ui/BrowserWindowPageTweaks.cpp', 'src/ui/PageTweaksPanel.cpp', 'src/ui/BrowserWindowMediaCards.cpp', 'src/ui/MediaPanel.cpp',
                   # The built-in ad and tracker blocker (#318).
                   'src/core/ContentBlocker.cpp', 'src/core/ContentBlockerService.cpp', 'src/core/FilterListText.cpp', 'src/core/BlockElement.cpp', 'src/core/Connection.cpp', 'src/core/CertificateWarning.cpp', 'src/ui/ContentBlockerPlatformHaiku.cpp', 'src/ui/ContentBlockerPreferences.cpp', 'src/ui/ProtectionEvents.cpp',
                   # Block Element… (#320).
                   'src/ui/BlockElementWindow.cpp', 'src/ui/BrowserWindowElementPicker.cpp',
                   # Privacy statistics and the Privacy Report (#342).
                   'src/core/PrivacyStats.cpp', 'src/ui/PrivacyStatsService.cpp', 'src/ui/BrowserWindowPrivacy.cpp',
                   # The shield button and its panel (#319).
                   'src/core/PageProtections.cpp', 'src/core/PrivacyTest.cpp', 'src/ui/ShieldPanel.cpp', 'src/ui/BrowserWindowShields.cpp', 'src/ui/BrowserWindowSiteStopping.cpp', 'src/ui/ContainerPreferences.cpp', 'src/ui/ContainerHistory.cpp', 'src/ui/BrowserWindowContainers.cpp', 'src/ui/Vpn.cpp', 'src/ui/BrowserWindowVpn.cpp', 'src/ui/TranslateWindow.cpp', 'src/ui/LanguagePreferences.cpp',
                   # Fingerprinting protection (#322, #323).
                   'src/core/Fingerprinting.cpp', 'src/ui/FingerprintingPreferences.cpp', 'src/ui/ScrollingPanel.cpp', 'src/ui/SettingsSearch.cpp',
                   # The address field's memory, site search and own engines (#721, #722).
                   'src/ui/BrowserWindowAddressField.cpp', 'src/ui/SearchEnginePreferences.cpp', 'src/ui/SessionRequest.cpp',
                   # Tabs of the other devices (#725).
                   'src/ui/BrowserWindowSyncTabs.cpp',
                   # Live folders (#737) and import from other browsers (#726).
                   'src/ui/BrowserWindowLiveFolders.cpp', 'src/ui/LiveFoldersView.cpp', 'src/ui/BrowserImportWindow.cpp',
                   # Link privacy, network settings and forgetting sites (#324-#329, #338).
                   'src/core/LinkPrivacy.cpp', 'src/core/BeforeContact.cpp', 'src/core/ProxyScript.cpp', 'src/core/NetworkSettings.cpp', 'src/core/SiteForgetting.cpp',
                   'src/core/Tor.cpp', 'src/ui/TorService.cpp', 'src/ui/BrowserWindowTor.cpp', 'src/ui/TorPreferences.cpp',
                   'src/core/RequestOtr.cpp', 'src/ui/BrowserWindowOffTheRecord.cpp',
                   'src/ui/LinkPrivacyService.cpp', 'src/ui/AppNetwork.cpp', 'src/ui/LinkPrivacyPreferences.cpp',
                   'src/ui/NetworkPreferences.cpp', 'src/ui/ForgettingPreferences.cpp', 'src/ui/PrivateWindowLock.cpp',
                   # Keep these entries equal to vendor/cld2/sources.list.
                   # Release CI parses this literal list without running Python.
                   'vendor/cld2/internal/cldutil.cc',
                   'vendor/cld2/internal/cldutil_shared.cc',
                   'vendor/cld2/internal/compact_lang_det.cc',
                   'vendor/cld2/internal/compact_lang_det_hint_code.cc',
                   'vendor/cld2/internal/compact_lang_det_impl.cc',
                   'vendor/cld2/internal/debug.cc',
                   'vendor/cld2/internal/fixunicodevalue.cc',
                   'vendor/cld2/internal/generated_entities.cc',
                   'vendor/cld2/internal/generated_language.cc',
                   'vendor/cld2/internal/generated_ulscript.cc',
                   'vendor/cld2/internal/getonescriptspan.cc',
                   'vendor/cld2/internal/lang_script.cc',
                   'vendor/cld2/internal/offsetmap.cc',
                   'vendor/cld2/internal/scoreonescriptspan.cc',
                   'vendor/cld2/internal/tote.cc',
                   'vendor/cld2/internal/utf8statetable.cc',
                   'vendor/cld2/internal/cld_generated_cjk_uni_prop_80.cc',
                   'vendor/cld2/internal/cld2_generated_cjk_compatible.cc',
                   'vendor/cld2/internal/cld_generated_cjk_delta_bi_4.cc',
                   'vendor/cld2/internal/generated_distinct_bi_0.cc',
                   'vendor/cld2/internal/cld2_generated_quadchrome_2.cc',
                   'vendor/cld2/internal/cld2_generated_deltaoctachrome.cc',
                   'vendor/cld2/internal/cld2_generated_distinctoctachrome.cc',
                   'vendor/cld2/internal/cld_generated_score_quad_octa_2.cc']
    objects = [work / pathlib.Path(source).with_suffix('.o') for source in sources]
    commands = [flags + ['-c', str(ROOT / source), '-o', str(output)]
                for source, output in zip(sources, objects)]
    if not arguments.compile_only:
        commands.append(['c++', *map(str, objects), '-L' + str(ENGINE / 'lib'),
                         # The loader searches the executable's libraries first, in
                         # this order: the ones most symbols are found in come
                         # right after libWebKit (see the engine's PlatformHaiku.cmake).
                         '-lWebKit', '-lJavaScriptCore', '-lbe', '-lstdc++', '-lroot', '-lnetwork', '-lcrypto',
                         *(['-lbnetapi', '-ltranslation', '-ltracker', '-lgame', '-lscintilla', '-llexilla', '-lcurl',
                            # BColumnListView, a static library of the system's.
                            '-lcolumnlistview'] if browser else []),
                         # A GNU hash table: the loader settles most misses by
                         # its bloom filter (see the engine's OptionsHaiku.cmake).
                         '-Wl,--hash-style=both', '-Wl,-z,relro,-z,now,-z,noexecstack',
                         '-Wl,-rpath,' + ':'.join(map(str, [ENGINE / 'lib', ICU / 'lib']
                             + ([LIBZIP / 'lib'] if 'libzip' in inputs else []) + [IMAGE_CODECS / 'lib'])),
                         '-o', str(work / executable_name)])
        if browser:
            commands += [['rc', '-I', str(ROOT / 'resources'),
                          '-o', str(work / 'Summit.rsrc'), str(ROOT / 'resources/Summit.rdef')],
                         ['xres', '-o', str(work / executable_name), str(work / 'Summit.rsrc')]]
    before = {str(path): digest(path) for path in original_paths}
    try:
        for output in objects:
            output.parent.mkdir(parents=True, exist_ok=True)
        for command in commands:
            run(command)
        verify_hashes(before)
        if arguments.compile_only:
            shutil.copytree(ROOT, work / 'source')
            report = {'kind': 'compile-only', 'target': target,
                      'objects': {str(output): digest(output) for output in objects}, 'inputs': inputs,
                      'compiler': run(['c++', '--version']).splitlines()[0], 'compile_commands': commands}
            (work / 'build-manifest.json').write_text(json.dumps(report, indent=2) + '\n')
        else:
            report = freeze(work, inputs, commands, before, configuration, build, executable_name, browser)
        print(json.dumps(report, indent=2))
    except BaseException:
        shutil.rmtree(work)
        raise


if __name__ == '__main__':
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(f'Command failed ({error.returncode}): {error.cmd}\n{error.stdout or ""}{error.stderr or ""}')
    except (OSError, RuntimeError) as error:
        raise SystemExit(str(error))
