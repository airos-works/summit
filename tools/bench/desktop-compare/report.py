"""The tables of desktop-compare, from the samples.jsonl of one or more result folders.

Median with the quartiles in brackets, and the paired difference of the first browser against each other one, round by
round, with its 95 % confidence interval (compare-builds.py): positive means the first browser took less.
"""
import importlib.util
import json
import pathlib
import statistics
import sys

UNITS = {'memory': 'MiB', 'size': 'MiB', 'idle.cpu': '% of a CPU', 'idle.wakeups': '/s', 'speedometer': 'score', 'motionmark': 'score', 'background': ''}


def statistics_of_builds():
    path = pathlib.Path(__file__).resolve().parents[1] / 'compare-builds.py'
    spec = importlib.util.spec_from_file_location('compare_builds', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load(folders):
    values, conditions, loaded, failed = {}, [], set(), []
    for number, folder in enumerate(folders):
        for line in (pathlib.Path(folder) / 'samples.jsonl').read_text().splitlines():
            s = json.loads(line)
            if s['what'] in ('conditions', 'program', 'engine'):
                conditions.append(s)
            elif s['what'] == 'failed':
                failed.append(s['why'])
            elif s.get('loaded'):
                loaded.add((number, s['round']))
            elif s['value'] is not None:
                values.setdefault(s['what'], {}).setdefault(s['browser'], {})[number, s['round']] = s
    return values, conditions, len(loaded), failed


def spread(samples):
    values = sorted(s['value'] for s in samples.values())
    if len(values) < 2:
        return f'{values[0]:.4g}'
    low, middle, high = statistics.quantiles(values, n=4, method='inclusive')
    digits = 2 if middle < 10 else 1 if middle < 100 else 0
    return f'{middle:.{digits}f} [{low:.{digits}f}-{high:.{digits}f}]'


def main(folders):
    values, conditions, loaded, failed = load(folders)
    paired = statistics_of_builds().paired
    for c in conditions:
        if c['what'] == 'program':
            print(f"{c['browser']} ran {', '.join(c['program'])}")
            continue
        if c['what'] == 'engine':
            print(f"{c['browser']}: engine {c['engine']} in {', '.join(c['processes'])}")
            continue
        print(f"{c['date']}: {', '.join(c['versions'])}; {c['size']}, {c['cpus']} CPUs")
        if c.get('switches'):
            print('Browser switches', c['switches'])
    names = list(dict.fromkeys(b for by in values.values() for b in by))
    if not names:
        print(f'No usable samples ({loaded} rounds excluded for load)')
        for reason in failed:
            print(f'Failed session: {reason}')
        return 1
    names.sort(key=lambda n: (n.startswith('ardia'), n))
    print('| Measure | n | ' + ' | '.join(names) + ' | ' + ' | '.join(f'{names[0]} against {n}' for n in names[1:]) + ' |')
    print('| --- | --- |' + ' ---: |' * (2 * len(names) - 1))
    for what, by in values.items():
        unit = next((u for k, u in UNITS.items() if what.startswith(k)), 'ms')
        cells = [spread(by[n]) if n in by else '-' for n in names]
        differences = []
        for other in names[1:]:
            if names[0] not in by or other not in by:
                differences.append('-')
                continue
            a = {k: s['value'] for k, s in by[names[0]].items()}
            b = {k: s['value'] for k, s in by[other].items()}
            n, change, low, high = paired(b, a, unit != 'score')
            differences.append('-' if change is None else f'{change:+.0f} %' + ('' if low is None else f' ({low:+.0f} to {high:+.0f})'))
        n = max(len(by[b]) for b in by)
        print(f"| {what}{', ' + unit if unit else ''} | {n} | " + ' | '.join(cells + differences) + ' |')
    others = [s['others'] for by in values.values() for samples in by.values() for s in samples.values() if 'others' in s]
    if others:
        print(f"\nOther work on these CPUs in the sessions: median {statistics.median(others):.0f} %, highest {max(others):.0f} %; "
              f'{loaded} rounds left out because it was more')
    if failed:
        print(f"\nSessions that failed and were run again: {'; '.join(failed)}")
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
