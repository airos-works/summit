#!/usr/bin/env python3
"""Rotate three installed WPE engines through paired Speedometer 3.1 runs (#610)."""
import argparse
import csv
import json
import math
from pathlib import Path
import statistics
import subprocess

TRAINER = Path(__file__).resolve().with_name('linux.sh')
BUILDS = ('baseline', 'pgo', 'thin')


def measure(engine, output):
    subprocess.run([TRAINER, 'measure', engine, output, 'speedometer'], check=True)
    path = output / 'serve' / 'speedometer-1.json'
    data = json.loads(path.read_text())
    if (data.get('kind') != 'result' or data.get('benchmark') != 'Speedometer 3.1'
            or data.get('instrumented') is not False or data['displayed']['valid'] != 'valid'):
        raise SystemExit(f'Invalid benchmark run in {path}')
    score = data['score']['mean']
    if not math.isfinite(score) or score <= 0:
        raise SystemExit(f'Invalid score in {path}')
    return score


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in BUILDS:
        parser.add_argument(name, type=Path)
    parser.add_argument('output', type=Path, help='new directory for raw reports and scores.csv')
    parser.add_argument('--rounds', type=int, default=12)
    args = parser.parse_args()
    engines = [getattr(args, name).resolve(strict=True) for name in BUILDS]
    if args.rounds < 1 or len(set(engines)) != len(engines):
        parser.error('Use a positive round count and three different engine directories')
    # Never pick up an old report when a run fails to post its results.
    args.output.mkdir(parents=True, exist_ok=False)
    gains = [[], []]
    with (args.output / 'scores.csv').open('w', newline='') as file:
        writer = csv.writer(file)
        writer.writerow(['round', 'first', *BUILDS])
        for i in range(args.rounds):
            scores = {}
            for j in range(3):
                k = (i + j) % 3
                scores[k] = measure(engines[k], args.output / str(i + 1) / BUILDS[k])
            writer.writerow([i + 1, BUILDS[i % 3], scores[0], scores[1], scores[2]])
            file.flush()
            for k in (1, 2):
                gains[k - 1].append(100 * (scores[k] / scores[0] - 1))
    for name, paired in zip(BUILDS[1:], gains):
        print(f'{name} vs baseline, median paired change {statistics.median(paired):+.2f}%')


if __name__ == '__main__':
    main()
