#!/usr/bin/env python3
"""Identify, archive and restore installed Linux engines for ci-build.sh --app-only."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
ARCHES = ('x86_64', 'arm64')
REPO = 'airos-works/summit'
INPUTS = (
    'engine/sources.lock.json', 'engine/icu.lock.json', 'tools/prepare-webkit.py',
    'tools/pgo/fetch-profile.py', 'tools/pgo/check-capture.py',
    'tools/linux/Dockerfile', 'tools/linux/make-sysroot.sh', 'tools/linux/env.sh',
    'tools/linux/run.sh', 'tools/linux/ci-engine.sh', 'tools/linux/build-engine.sh',
    'tools/linux/build-deps.sh', 'tools/linux/build-media.sh', 'tools/linux/toolchain-x86_64.cmake',
    'tools/linux/toolchain-arm64.cmake',
    'tools/android/cerbero-recipes/gst-plugins-base-1.0/0001-decodebin-late-errors.patch',
    'tools/linux/patches/parsebin-late-errors.patch',
)


def sdk_name(arches):
    # Hash the inputs themselves so this also works in a local, dirty checkout.
    paths = [ROOT / name for name in INPUTS]
    lock = json.loads((ROOT / 'engine/sources.lock.json').read_text())
    patch = ROOT / lock['patch']['path']
    if hashlib.sha256(patch.read_bytes()).hexdigest() != lock['patch']['sha256']:
        sys.exit('WebKit patch differs from engine/sources.lock.json')
    paths.extend(sorted(ROOT.glob('tools/android/cerbero-recipes/libsoup/00[0-9][0-9]-*.patch')))
    files = {str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest() for path in paths}
    profiles = json.loads((ROOT / 'engine/pgo.json').read_text())
    pins = {arch: profiles.get('linux-' + arch) for arch in arches}
    digest = hashlib.sha256(json.dumps([files, pins], sort_keys=True).encode()).hexdigest()
    return 'linux-sdk-v1-' + '-'.join(arches) + '-' + digest


def api(path):
    return json.loads(subprocess.check_output(['gh', 'api', f'repos/{REPO}/actions/{path}']))


def trusted(artifact, name):
    # A PR or another workflow can upload an artifact with the same name.
    if artifact['name'] != name or artifact['expired']:
        return False
    run = artifact.get('workflow_run')
    if not run or run['head_branch'] != 'main' or run['head_repository_id'] != run['repository_id']:
        return False
    info = api(f"runs/{run['id']}")
    return (info['path'] == '.github/workflows/linux.yml' and info['event'] in ('push', 'workflow_dispatch')
            and info['head_repository']['full_name'] == REPO and info['head_branch'] == 'main')


def find(arches):
    # A normal two-architecture release can also supply a single-arch check.
    groups = (ARCHES,) if arches == ARCHES else (ARCHES, arches)
    for group in groups:
        name = sdk_name(group)
        for artifact in api(f'artifacts?name={name}&per_page=100')['artifacts']:
            if trusted(artifact, name):
                return artifact
    return None


def check_files(root, arches):
    for arch in arches:
        engine = root / 'engine' / arch
        for path in (engine / 'lib/pkgconfig/wpe-webkit-2.0.pc', engine / 'lib/libWPEWebKit-2.0.so',
                     root / 'deps' / arch / 'lib/libsoup-3.0.so', root / 'deps' / arch / 'lib/libssl.a',
                     root / 'deps' / arch / 'media/.stamp'):
            if not path.is_file():
                sys.exit(f'Incomplete Linux SDK: missing {path}')
        if not os.access(engine / 'libexec/wpe-webkit-2.0/WPEWebProcess', os.X_OK):
            sys.exit(f'Missing or non-executable WPEWebProcess for {arch}')


def pack(root, arches, output):
    check_files(root, arches)
    # upload-artifact compresses this tar. Let tar preserve permissions, hidden
    # files and versioned library symlinks, excluding all other builder state.
    with tarfile.open(output, 'w') as tar:
        for arch in arches:
            for folder in ('engine', 'deps'):
                entry = f'{folder}/{arch}'
                tar.add(root / entry, arcname=entry)


def fetch(root, arches, artifact_id=None):
    if root.exists() and any(root.iterdir()):
        sys.exit(f'Choose a fresh SUMMIT_LINUX_ROOT instead of overwriting {root}')
    if artifact_id:
        artifact = api(f'artifacts/{artifact_id}')
        if not any(trusted(artifact, sdk_name(group)) for group in (arches, ARCHES)):
            sys.exit('Unexpected SDK name or workflow')
    else:
        artifact = find(arches)
    if not artifact:
        sys.exit('No matching Linux SDK on main yet. See docs/linux.md for local builds.')
    print(f"Restoring {artifact['name']} from run {artifact['workflow_run']['id']}", flush=True)
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        archive = Path(tmp) / 'sdk.zip'
        with archive.open('wb') as out:
            subprocess.run(['gh', 'api', f"repos/{REPO}/actions/artifacts/{artifact['id']}/zip"],
                           stdout=out, check=True)
        with archive.open('rb') as source:
            digest = hashlib.file_digest(source, 'sha256').hexdigest()
        if 'sha256:' + digest != artifact['digest']:
            sys.exit('Linux SDK artifact digest mismatch')
        with zipfile.ZipFile(archive) as z, z.open('sdk.tar') as stream:
            with tarfile.open(fileobj=stream, mode='r|') as tar:
                tar.extractall(tmp, filter='data')
        check_files(Path(tmp), arches)
        for folder in ('engine', 'deps'):
            (Path(tmp) / folder).rename(root / folder)
    (root / 'sdk-id').write_text(artifact['name'] + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=['name', 'find', 'pack', 'fetch', 'check'])
    parser.add_argument('arches', nargs='*')
    parser.add_argument('--artifact-id', type=int)
    parser.add_argument('--output', type=Path, default=Path('sdk.tar'))
    args = parser.parse_args()
    arches = tuple(args.arches) or ARCHES
    if arches not in (ARCHES, ('x86_64',), ('arm64',)):
        parser.error('expected x86_64, arm64 or x86_64 arm64')
    if args.command == 'name':
        print(sdk_name(arches))
    elif args.command == 'find':
        artifact = find(arches)
        if artifact:
            print(artifact['id'])
    else:
        if not os.environ.get('SUMMIT_LINUX_ROOT'):
            sys.exit('Set SUMMIT_LINUX_ROOT to a dedicated build directory.')
        root = Path(os.environ['SUMMIT_LINUX_ROOT']).resolve()
        if args.command == 'pack':
            pack(root, arches, args.output)
        elif args.command == 'fetch':
            fetch(root, arches, args.artifact_id)
        else:
            marker = root / 'sdk-id'
            if not marker.is_file() or marker.read_text().strip() not in (sdk_name(arches), sdk_name(ARCHES)):
                sys.exit('No matching Linux SDK in SUMMIT_LINUX_ROOT. Run tools/linux/ci-sdk.py fetch first.')
            check_files(root, arches)


if __name__ == '__main__':
    main()
