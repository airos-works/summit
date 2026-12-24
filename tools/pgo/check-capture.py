#!/usr/bin/env python3
"""Check a profile capture before it is used (docs/pgo.md, #612).

    check-capture.py clang FILE.profdata [--merged] [--names msvc] [--llvm-profdata PATH]
    check-capture.py gcc COUNTER_DIR --build BUILD_DIR [--merged] [--gcov-dump PATH]

Fails (exit status 1) when the capture is empty or corrupt, or when one of
workload.json's checks finds no counts: functions that only the web process
runs (the HTML and JavaScript parsers, style, layout, the JIT tiers), the
network process and the UI process. A process whose counters were lost (it
was killed before writing them, or writes from several processes raced, as
in September 2026) shows up here instead of as a slower build. Without
--merged only the checks marked "every" apply: those every segment's capture
must pass; with it, all of them (the merged training profile).

clang: llvm-profdata reads the whole file (a corrupt one fails) and the names
of functions with a nonzero block count are matched against each check's
regular expression. gcc: each check names an engine source file; the counter
file of the object that compiles it (directly or in a unified source of the
build) must exist and functions in it must have counts (gcov-dump -l).
"""
import argparse
import json
import os
import pathlib
import re
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
CHECKS = {name: check for name, check in json.loads((HERE / 'workload.json').read_text())['checks'].items() if name != 'about'}
# A capture of a whole segment has hundreds of thousands of functions with
# counts; far fewer means most of it is missing.
MINIMUM_FUNCTIONS = 20000


def clang(args, checks):
    command = [args.llvm_profdata, 'show', '--all-functions', '--counts', str(args.capture)]
    process = subprocess.Popen(command, stdout=subprocess.PIPE, text=True, errors='replace')
    patterns = {name: re.compile(check[args.names]) for name, check in checks.items()}
    found = {name: 0 for name in checks}
    name = None
    counted = 0
    for line in process.stdout:
        line = line.rstrip()
        if line.startswith('  ') and not line.startswith('    ') and line.endswith(':'):
            name = line.strip()[:-1]
            # Functions local to a file are named "path;name".
            name = name.rsplit(';', 1)[-1]
        elif line.startswith('    Block counts: [') and name:
            if line.rstrip(']').split('[', 1)[1].strip(' 0,'):
                counted += 1
                for check, pattern in patterns.items():
                    if pattern.search(name):
                        found[check] += 1
            name = None
    if process.wait() != 0:
        return [f'llvm-profdata could not read {args.capture}'], found, counted
    problems = [] if counted >= MINIMUM_FUNCTIONS else [f'only {counted} functions have counts']
    return problems, found, counted


def unified_objects(build):
    """Engine source path (Source/...) -> object path, from build.ninja and the unified sources."""
    objects = {}
    unified = {}
    source_root = None
    pattern = re.compile(r'^build ([^ :]+\.(?:cpp|c|mm)\.o): \S+ (\S+\.(?:cpp|c))(?:\s|$)')
    with open(build / 'build.ninja', errors='replace') as ninja:
        for line in ninja:
            match = pattern.match(line)
            if not match:
                continue
            obj, source = match.groups()
            if '/unified-sources/' in source:
                unified[source] = obj
            elif '/Source/' in source:
                root, relative = source.split('/Source/', 1)
                source_root = source_root or root
                objects['Source/' + relative] = obj
    include = re.compile(r'^#include "([^"]+)"')
    for source, obj in unified.items():
        path = pathlib.Path(source) if os.path.isabs(source) else build / source
        try:
            lines = path.read_text(errors='replace').splitlines()
        except OSError:
            continue
        # The unified sources include paths relative to their library's directory.
        library = re.search(r'/(WebCore|JavaScriptCore|WebKit|WTF|bmalloc|WebGPU|PAL)/DerivedSources/', source)
        prefix = f'Source/{library.group(1)}/' if library else ''
        for line in lines:
            match = include.match(line)
            if match:
                objects.setdefault(prefix + match.group(1), obj)
    return objects


def gcc(args, checks):
    objects = unified_objects(args.build)
    problems = []
    found = {}
    files = list(args.capture.glob('*.gcda'))
    if len(files) < 100:
        problems.append(f'only {len(files)} counter files')
    for name, check in checks.items():
        obj = objects.get(check['gcc'])
        if not obj:
            problems.append(f'{name}: {check["gcc"]} is not compiled in {args.build}')
            found[name] = 0
            continue
        counters = args.capture / (obj[:-2].replace('/', '#') + '.gcda')
        if not counters.is_file():
            found[name] = 0
            continue
        # The summary's sum_max is the whole program's: count the object's own
        # functions whose arcs ran.
        dump = subprocess.run([args.gcov_dump, '-l', str(counters)], capture_output=True, text=True, errors='replace')
        found[name] = 0 if dump.returncode else len(re.findall(r'COUNTERS arcs [1-9]\d* counts\n', dump.stdout))
    return problems, found, len(files)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('compiler', choices=['clang', 'gcc'])
    parser.add_argument('capture', type=pathlib.Path)
    parser.add_argument('--merged', action='store_true', help='apply every check, not only those for each segment')
    parser.add_argument('--build', type=pathlib.Path, help='gcc: the instrumented build directory')
    parser.add_argument('--names', choices=['clang', 'msvc'], default='clang', help="clang: the checks' names for Itanium (clang) or MSVC (clang-cl, Windows) mangling")
    parser.add_argument('--llvm-profdata', default=os.environ.get('LLVM_PROFDATA', 'llvm-profdata'))
    parser.add_argument('--gcov-dump', default=os.environ.get('GCOV_DUMP', 'gcov-dump'))
    args = parser.parse_args()
    checks = {name: check for name, check in CHECKS.items() if args.merged or check.get('every')}
    if args.compiler == 'gcc' and not args.build:
        parser.error('gcc needs --build')
    problems, found, total = (clang if args.compiler == 'clang' else gcc)(args, checks)
    unit = 'functions with counts' if args.compiler == 'clang' else 'counter files'
    print(f'capture {args.capture}: {total} {unit}')
    for name, count in found.items():
        print(f'  {"ok  " if count else "FAIL"} {name}: {count}')
        if not count:
            problems.append(f'no counts for {name}')
    if problems:
        print('capture check failed: ' + '; '.join(problems), file=sys.stderr)
        sys.exit(1)


if __name__ == '__main__':
    main()
