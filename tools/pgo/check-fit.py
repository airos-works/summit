#!/usr/bin/env python3
"""How much of a Clang profile still fits the source? (docs/pgo.md)

    check-fit.py BUILD_DIR [--jobs N] [--units N] [--warn-above PERCENT] [--llvm-profdata PATH] [--llvm-nm PATH]

BUILD_DIR is a configured engine build that uses a profile (ninja, Clang), with its generated sources. Tried on Linux
x86_64 only. Nothing in it is written. About fifty units with hot code are compiled again, into a temporary folder, with
the compiler's warnings about the profile on, which the engine's own options turn off:

changed  the function's control flow is another one than when the profile was made: its counts are dropped
new      the profile has no record of the function: compiled as without a profile

The units are chosen by their names, so later runs take the same ones as long as they exist. The share of counts is the
number to follow from build to build. It says how much of the profile is lost, not how much slower the engine is. With
--warn-above it exits with 1 when the changed functions held more than that.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

# Where the hot code is, and how many units of each to take.
GROUPS = {r'WebCore.*UnifiedSource.*(css|style|layout|render)': 10, r'WebCore.*UnifiedSource.*(dom|html|page|bindings)': 8,
          r'WebCore.*(platform|DerivedSources).*UnifiedSource': 6, r'JavaScriptCore.*UnifiedSource': 12, r'Skia': 6,
          r'WebKit.*UnifiedSource.*WebProcess': 4, r'WTF|bmalloc': 3}
USES = re.compile(r'-fprofile-(?:instr-)?use=("?)([^ "]+)\1')
WARN = ('-Wno-error -Wbackend-plugin -Wprofile-instr-out-of-date -Wprofile-instr-unprofiled -mllvm -no-pgo-warn-mismatch=false '
        '-mllvm -no-pgo-warn-mismatch-comdat-weak=false -mllvm -pgo-warn-missing-function')


def counts(llvm_profdata, profile):
    """{function: sum of its counts}; functions local to a file are named "path;name"."""
    process = subprocess.Popen([llvm_profdata, 'show', '--all-functions', '--counts', profile], stdout=subprocess.PIPE, text=True, errors='replace')
    found, name = {}, None
    for line in process.stdout:
        if line.startswith('  ') and not line.startswith('   ') and line.rstrip().endswith(':'):
            name = line.strip()[:-1].split(';')[-1]
        elif line.startswith('    Block counts: [') and name:
            found[name] = max(found.get(name, 0), sum(map(int, re.findall(r'\d+', line))))
            name = None
    if process.wait() or not found:
        sys.exit(f'llvm-profdata could not read {profile}')
    return found


def compile_unit(args, folder, entry):
    """(functions compiled, changed, new) of one unit."""
    output = entry['output']
    target = os.path.join(folder, hashlib.sha1(output.encode()).hexdigest() + '.o')
    command = entry['command'].replace(f' -o {output}', f' -o {target}').replace(f'{output}.d', f'{target}.d')
    command = re.sub(r'-mllvm -(no-)?pgo-warn[^ ]*|(?<= )-w(?= )', '', command)
    result = subprocess.run(f'{command} {WARN}', shell=True, cwd=entry['directory'], capture_output=True, text=True, errors='replace')
    if result.returncode or not os.path.exists(target):
        sys.exit(f'{output} does not compile:\n{result.stderr[-2000:]}')
    symbols = subprocess.run([args.llvm_nm, '--defined-only', target], capture_output=True, text=True).stdout.splitlines()
    for path in (target, f'{target}.d'):
        if os.path.exists(path):
            os.unlink(path)
    return ({s.split()[-1] for s in symbols if len(s.split()) > 1 and s.split()[-2] in 'TtWw'},
            {n.split(';')[-1] for n in re.findall(r'control flow change detected \(hash mismatch\) (\S+)', result.stderr)},
            {n.split(';')[-1] for n in re.findall(r'[Nn]o profile data available for function (\S+)', result.stderr)})


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('build')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--units', type=int, default=49, help='about how many units to compile')
    parser.add_argument('--warn-above', type=float, help='exit with 1 when more percent of the counts are dropped')
    parser.add_argument('--llvm-profdata', default='llvm-profdata')
    parser.add_argument('--llvm-nm', default='llvm-nm')
    args = parser.parse_args()
    database = json.loads(subprocess.run(['ninja', '-t', 'compdb'], cwd=args.build, check=True, capture_output=True, text=True).stdout)
    units = [e for e in database if e.get('output', '').endswith('.o') and USES.search(e['command'])]
    if not units:
        sys.exit(f'nothing in {args.build} is compiled with a profile')
    profile = os.path.join(units[0]['directory'], USES.search(units[0]['command'])[2])
    chosen = {}
    for pattern, number in GROUPS.items():
        hits = sorted((e for e in units if re.search(pattern, e['output'])), key=lambda e: hashlib.sha1(e['output'].encode()).digest())
        chosen.update((e['output'], e) for e in hits[:max(1, round(number * args.units / sum(GROUPS.values())))])
    known = counts(args.llvm_profdata, profile)
    functions, changed, new = set(), set(), set()
    with tempfile.TemporaryDirectory() as folder, concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for result in pool.map(lambda e: compile_unit(args, folder, e), chosen.values()):
            for collected, more in zip((functions, changed, new), result):
                collected |= more
    total = sum(known.get(n, 0) for n in functions)
    lost = 100 * sum(known.get(n, 0) for n in changed) / max(total, 1)
    hottest = sorted(functions, key=lambda n: known.get(n, 0), reverse=True)[:500]
    print(f'{os.path.basename(profile)}: {len(chosen)} of {len(units)} units, {len(functions)} functions, '
          f'{100 * total / max(sum(known.values()), 1):.1f} % of the profile\'s counts')
    print(f'changed: {len(changed)} functions with {lost:.1f} % of these counts, {sum(n in changed for n in hottest)} of the 500 hottest')
    print(f'new: {len(new)} functions')
    if args.warn_above is not None and lost > args.warn_above:
        print(f'warning: over {args.warn_above:g} %, a new profile is due (docs/pgo.md)')
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
