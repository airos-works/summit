#!/usr/bin/env python3
"""Check that every engine patch still applies, without compiling anything.

    tools/check-engine-patches.py                      the files in this checkout
    tools/check-engine-patches.py --ref HEAD           the files of a commit
    tools/check-engine-patches.py --webkit DIR         use a WebKit clone that has the pinned commit

It checks the checksum in engine/sources.lock.json, applies the port's patch to
the pinned WebKit commit, then checks the Apple patch independently of the
Windows patches. It checks the Windows patches in the order in which
tools/windows/prepare.sh applies them. That script is the only list: a patch in
engine/windows that it does not name is an error. Everything happens in a
scratch Git index: no files are checked out, and a clone given with --webkit is
not written to. Without one it downloads only the files that the patches touch
(about 25 MB of traffic) to .cache/engine-patches.
"""
import argparse
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
PREPARE = 'tools/windows/prepare.sh'


class Files:
    """The repository's files, in the working tree or in a commit."""

    def __init__(self, ref):
        self.ref = ref

    def read(self, path):
        if not self.ref:
            return (ROOT / path).read_bytes()
        return subprocess.run(['git', '-C', str(ROOT), 'show', f'{self.ref}:{path}'], check=True,
                              stdout=subprocess.PIPE).stdout

    def windows_patches(self):
        if not self.ref:
            return {f'engine/windows/{path.name}' for path in (ROOT / 'engine/windows').glob('*.patch')}
        names = subprocess.run(['git', '-C', str(ROOT), 'ls-tree', '--name-only', self.ref, 'engine/windows/'],
                               check=True, text=True, stdout=subprocess.PIPE).stdout.split()
        return {name for name in names if name.endswith('.patch')}


def windows_order(files):
    """The patches in the order of prepare.sh's "git apply" lines."""
    variables, order = {}, []
    for line in files.read(PREPARE).decode().splitlines():
        line = line.strip()
        if match := re.fullmatch(r'(\w+)="\$repo/(engine/windows/[\w.-]+\.patch)"', line):
            variables[match[1]] = match[2]
        elif match := re.fullmatch(r'git -C "\$checkout" apply "\$(?:repo/(engine/windows/[\w.-]+\.patch)|(\w+))"', line):
            order.append(match[1] or variables.get(match[2]) or sys.exit(f'{PREPARE}: ${match[2]} is not a patch'))
    unnamed = files.windows_patches() - set(order)
    if unnamed or not order:
        sys.exit(f'{PREPARE} does not apply: {", ".join(sorted(unnamed)) or "any patch"}')
    return order


def fetch(url, pin, patches):
    """A clone of the pinned commit with only the files that the patches touch."""
    if not url.startswith('https://'):
        sys.exit(f'Not an https address: {url}')
    clone = ROOT / '.cache/engine-patches'
    git = ['git', '-C', str(clone)]
    if not (clone / '.git').is_dir():
        subprocess.run(['git', 'init', '-q', str(clone)], check=True)
        subprocess.run([*git, 'remote', 'add', 'origin', url], check=True)
        subprocess.run([*git, 'config', 'remote.origin.promisor', 'true'], check=True)
        subprocess.run([*git, 'config', 'remote.origin.partialclonefilter', 'blob:none'], check=True)
    subprocess.run([*git, 'fetch', '-q', '--depth=1', '--no-tags', '--filter=blob:none', 'origin', pin], check=True)
    touched = set()
    for patch in patches:
        touched.update(re.findall(rb'^(?:--- a/|rename from |copy from )([^\t\n]+)', patch, re.M))
        touched.update(re.findall(rb'^diff --git a/(.+) b/\1$', patch, re.M))
    tree = subprocess.run([*git, 'ls-tree', '-r', '-z', pin], check=True, stdout=subprocess.PIPE).stdout
    blobs = sorted({entry.split(b'\t', 1)[0].split()[2] for entry in tree.split(b'\0')
                    if entry and entry.split(b'\t', 1)[1] in touched})
    # As Git itself fetches the missing files of a partial clone, but all at once.
    subprocess.run([*git, '-c', 'fetch.negotiationAlgorithm=noop', 'fetch', '-q', 'origin', '--no-tags',
                    '--no-write-fetch-head', '--recurse-submodules=no', '--filter=blob:none', '--stdin'],
                   input=b'\n'.join(blobs) + b'\n', check=True)
    return clone


def check(files, webkit):
    lock = json.loads(files.read('engine/sources.lock.json'))
    pin, port = lock['upstream']['commit'], lock['patch']['path']
    if not re.fullmatch(r'[0-9a-f]{40}', pin):
        sys.exit('engine/sources.lock.json: the upstream commit is not a full commit ID')
    failed = False
    if hashlib.sha256(files.read(port)).hexdigest() != lock['patch']['sha256']:
        print(f'FAILED  engine/sources.lock.json: the checksum is not that of {port}')
        failed = True
    apple = "engine/apple/cocoa.patch"
    order = [port, apple, *windows_order(files)]
    patches = [files.read(path) for path in order]
    with tempfile.TemporaryDirectory() as scratch:
        environment = dict(os.environ, GIT_INDEX_FILE=f'{scratch}/index')
        if webkit:
            objects = subprocess.run(['git', '-C', str(webkit), 'rev-parse', '--path-format=absolute', '--git-path', 'objects'],
                                     check=True, text=True, stdout=subprocess.PIPE).stdout.strip()
            os.mkdir(f'{scratch}/objects')
            environment.update(GIT_OBJECT_DIRECTORY=f'{scratch}/objects', GIT_ALTERNATE_OBJECT_DIRECTORIES=objects)
        else:
            webkit = fetch(lock['upstream']['url'], pin, patches)
        git = ['git', '-C', str(webkit)]
        subprocess.run([*git, 'read-tree', pin], check=True, env=environment)
        for path, patch in zip(order, patches):
            # Both platforms start from the port. Keep the Windows index
            # untouched by the Cocoa build settings and engine marker.
            patch_environment = environment
            if path == apple:
                index = shutil.copyfile(environment["GIT_INDEX_FILE"], f'{scratch}/apple-index')
                patch_environment = dict(environment, GIT_INDEX_FILE=index)
            result = subprocess.run([*git, 'apply', '--cached', '--whitespace=nowarn', '-'], input=patch,
                                    stderr=subprocess.PIPE, env=patch_environment)
            if not result.returncode:
                print(f'ok      {path}')
                continue
            print(f'FAILED  {path}')
            print(result.stderr.decode(errors='replace').rstrip())
            print('The patches after it were not tried.')
            failed = True
            break
    if failed:
        sys.exit(1)
    print(f'All {len(order)} engine patches apply to WebKit {pin[:12]}.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--ref', help='check the files of this commit instead of the working tree')
    parser.add_argument('--webkit', type=pathlib.Path, help='a WebKit clone that has the pinned commit')
    arguments = parser.parse_args()
    check(Files(arguments.ref), arguments.webkit)
