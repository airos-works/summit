#!/usr/bin/env python3
"""The shared core's unit tests on air/OS itself, in QEMU.

  tools/haiku-vm/test-core.py --sdk DIR --work DIR [--image FILE.iso.xz]

Builds src/core and its tests (CMakeLists.txt, SUMMIT_TESTS_ONLY) with the
air/OS cross SDK (airos-ci's, DIR/env.sh), puts them with their fixtures on a
second disk, and boots a throwaway copy of an air/OS x86_64 image that runs
them once. The results come back on the serial port. The image is the newest
one published by airos-works/haiku, unless --image names another; its checksum
is checked and it is kept in the work directory.

Needs KVM, qemu, cmake, ninja, gh (to find the image) and a Linux build of
Haiku's bfs_shell (the SDK's TOOLS). For the tests on stock Haiku see
.github/workflows/unit-tests.yml.
"""
import argparse
import hashlib
import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VOLUME = 'SummitTests'
REPOSITORY = 'airos-works/haiku'
# What the tests read, apart from the programs.
TREES = ('CMakeLists.txt', 'resources', 'src', 'tests', 'tools', 'linux', 'windows', 'android')


def run(*command, **options):
    return subprocess.run([str(word) for word in command], check=True, **options)


def sdk_settings(sdk):
    settings = {}
    for line in (sdk / 'env.sh').read_text().splitlines():
        match = re.fullmatch(r'([A-Z_]+)=(.*)', line)
        if match:
            settings[match[1]] = ' '.join(shlex.split(match[2]))
    return settings


def build(sdk, build_dir, jobs):
    root = f"{sdk['SYSROOT']}/boot/system"
    build_dir.mkdir(parents=True, exist_ok=True)
    toolchain = build_dir / 'toolchain.cmake'
    toolchain.write_text(f"""set(CMAKE_SYSTEM_NAME Haiku)
set(CMAKE_SYSTEM_PROCESSOR {sdk['AIROS_ARCH']})
set(CMAKE_SYSROOT {sdk['SYSROOT']})
set(CMAKE_CXX_COMPILER {sdk['CROSS']}g++)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-specs={sdk['UNWIND_SPECS']} -Wl,-rpath-link,{root}/lib")
set(CMAKE_FIND_ROOT_PATH {root} {root}/develop)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
""")
    run('cmake', '-S', ROOT, '-B', build_dir, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DSUMMIT_TESTS_ONLY=ON',
        '-DCMAKE_SKIP_RPATH=ON', f'-DCMAKE_TOOLCHAIN_FILE={toolchain}',
        f'-DOPENSSL_INCLUDE_DIR={root}/develop/headers', f'-DOPENSSL_CRYPTO_LIBRARY={root}/develop/lib/libcrypto.so')
    run('ninja', '-C', build_dir, '-j', jobs)
    listing = json.loads(subprocess.check_output(['ctest', '--show-only=json-v1'], cwd=build_dir))
    tests = []
    for test in listing['tests']:
        command = test.get('command', [])
        disabled = any(p['name'] == 'DISABLED' and p['value'] for p in test.get('properties', []))
        # The scripts for the build machine's Python, Node.js or CMake ran there.
        if command and not disabled and command[0].startswith(f'{build_dir}/'):
            tests.append((test['name'], command))
    if not tests:
        sys.exit('no tests were built')
    return tests


def runner(tests, build_dir):
    def device(word):
        return word.replace(str(build_dir), f'/{VOLUME}/build').replace(str(ROOT), f'/{VOLUME}/source')
    lines = ['#!/bin/sh', '# Written by tools/haiku-vm/test-core.py.', 'exec >/dev/dprintf 2>&1',
             'until hey -s application/x-vnd.Be-input_server get Name; do sleep 1; done',
             f'mountvolume {VOLUME}; sleep 2; cd /{VOLUME} && tar xf tests.tar || {{ echo "SUMMIT TESTS DONE"; exit 1; }}',
             'uname -a', 'one() {', '\tname=$1; shift',
             '\ttimeout -s KILL 300 "$@" > /boot/system/cache/tmp/summit-test.log 2>&1; status=$?',
             '\t[ $status = 0 ] || tail -n 25 /boot/system/cache/tmp/summit-test.log | cut -c1-300 | sed "s/^/SUMMIT OUTPUT $name: /"',
             '\techo "SUMMIT TEST $name: exit $status"', '}']
    for name, command in tests:
        lines.append('one ' + ' '.join(shlex.quote(device(word)) for word in [name, *command]))
    lines.append('echo "SUMMIT TESTS DONE"')
    return '\n'.join(lines) + '\n'


def bfs(tools, arguments, commands):
    result = subprocess.run([f'{tools}/bfs_shell/bfs_shell', *map(str, arguments)], input='\n'.join([*commands, 'sync', 'quit', '']),
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
    if result.returncode:
        sys.exit(f'bfs_shell failed:\n{result.stdout[-3000:]}')
    return result.stdout


def test_disk(path, tools, tests, build_dir, strip, scratch):
    archive = scratch / 'tests.tar'
    files = subprocess.check_output(['git', 'ls-files', '-z', '--', *TREES], cwd=ROOT, text=True).split('\0')
    with tarfile.open(archive, 'w') as tar:
        for name in filter(None, files):
            tar.add(ROOT / name, f'source/{name}', recursive=False)
        for program in sorted({command[0] for _, command in tests} | {word for _, c in tests for word in c[1:]
                               if word.startswith(f'{build_dir}/') and os.path.isfile(word)}):
            stripped = scratch / 'program'
            run(strip, '-o', stripped, program)
            tar.add(stripped, 'build/' + os.path.relpath(program, build_dir))
    with open(path, 'wb') as disk:
        disk.truncate(max(1 << 30, 3 * archive.stat().st_size))
    bfs(tools, ['--initialize', path, VOLUME], [])
    listing = bfs(tools, [path], [f'cp :{archive} /myfs/tests.tar', 'ls /myfs'])
    if 'tests.tar' not in listing:
        sys.exit(f'the tests were not copied:\n{listing[-2000:]}')


def newest_image(work):
    releases = json.loads(subprocess.check_output(['gh', 'release', 'list', '-R', REPOSITORY, '--limit', '100', '--json', 'tagName']))
    tag = next((r['tagName'] for r in releases if r['tagName'].startswith('image-x86_64-')), None)
    if not tag:
        sys.exit(f'{REPOSITORY} has no x86_64 image')
    folder = work / 'images' / tag
    image = folder / 'airos-x86_64.iso.xz'
    if not (folder / 'checked').exists():
        shutil.rmtree(work / 'images', ignore_errors=True)
        folder.mkdir(parents=True)
        run('gh', 'release', 'download', tag, '-R', REPOSITORY, '-D', folder, '-p', 'airos-x86_64.iso.xz*')
        expected = (folder / 'airos-x86_64.iso.xz.sha256').read_text().split()[0]
        with open(image, 'rb') as file:
            if hashlib.file_digest(file, 'sha256').hexdigest() != expected:
                sys.exit('the image does not match its checksum')
        (folder / 'checked').touch()
    print(f'image: {tag}', flush=True)
    return image


def bfs_offsets(disk):
    with open(disk, 'rb') as file:
        table = file.read(512)[446:510]
    for entry in (table[i:i + 16] for i in range(0, 64, 16)):
        if entry[4] == 0xeb:
            start, size = struct.unpack('<II', entry[8:16])
            return ['--start-offset', start * 512, '--end-offset', (start + size) * 512]
    return []


def boot(disk, tests_disk, serial, limit):
    qemu = subprocess.Popen(['qemu-system-x86_64', '-enable-kvm', '-cpu', 'host', '-m', '4096', '-smp', '4',
        '-device', 'ahci,id=ahci', '-drive', f'file={disk},format=raw,if=none,id=system',
        '-device', 'ide-hd,drive=system,bus=ahci.0,bootindex=0',
        '-drive', f'file={tests_disk},format=raw,if=none,id=tests', '-device', 'ide-hd,drive=tests,bus=ahci.1',
        '-vga', 'std', '-display', 'none', '-nic', 'none', '-serial', f'file:{serial}', '-no-reboot'], stdin=subprocess.DEVNULL)
    try:
        deadline = time.monotonic() + limit
        while time.monotonic() < deadline:
            time.sleep(3)
            log = serial.read_bytes().decode('utf-8', 'replace') if serial.exists() else ''
            if 'SUMMIT TESTS DONE' in log or 'PANIC:' in log or 'Welcome to Kernel Debugging Land' in log or qemu.poll() is not None:
                return log
        return log
    finally:
        qemu.kill()
        qemu.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True, help='kept between runs: the build and the image')
    parser.add_argument('--image', type=Path)
    parser.add_argument('--jobs', type=int, default=8)
    parser.add_argument('--timeout', type=int, default=1200, help='seconds for the boot and the tests')
    args = parser.parse_args()
    sdk, work = sdk_settings(args.sdk), args.work.resolve()
    build_dir = work / 'build'
    tests = build(sdk, build_dir, args.jobs)
    image = args.image or newest_image(work)
    with tempfile.TemporaryDirectory(dir=work, prefix='run-') as directory:
        scratch = Path(directory)
        disk = scratch / 'system.raw'
        with open(disk, 'wb') as file:
            run('xz', '-dc', image, stdout=file)
        script, job = scratch / 'runner', scratch / 'job'
        script.write_text(runner(tests, build_dir))
        job.write_text('job x-vnd.summit-core-tests {\n\tlaunch /bin/sh /boot/home/summit-core-tests.sh\n\ton initial_volumes_mounted\n}\n')
        listing = bfs(sdk['TOOLS'], [*bfs_offsets(disk), disk], [
            'mkdir -p /myfs/system/settings/launch', f'cp :{script} /myfs/home/summit-core-tests.sh',
            f'cp :{job} /myfs/system/settings/launch/summit-core-tests', 'ls /myfs/home /myfs/system/settings/launch'])
        if 'summit-core-tests.sh' not in listing:
            sys.exit(f'the runner was not copied into the image:\n{listing[-2000:]}')
        tests_disk = scratch / 'tests.raw'
        test_disk(tests_disk, sdk['TOOLS'], tests, build_dir, sdk['CROSS'] + 'strip', scratch)
        log = boot(disk, tests_disk, scratch / 'serial.log', args.timeout)
    (work / 'serial.log').write_text(log)
    status = {name: int(code) for name, code in re.findall(r'SUMMIT TEST (\S+): exit (\d+)', log)}
    for line in re.findall(r'SUMMIT OUTPUT .*', log):
        print(line)
    failed = [name for name, _ in tests if status.get(name) != 0]
    for name in failed:
        print(f"FAIL {name}: " + (f'exit {status[name]}' if name in status else 'did not run'))
    print(f'{len(tests) - len(failed)} of {len(tests)} core tests passed on air/OS')
    if failed:
        sys.exit(f"serial log: {work / 'serial.log'}")


if __name__ == '__main__':
    main()
