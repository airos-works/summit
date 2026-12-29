#!/usr/bin/env python3
"""Split Speedometer 3.1 steps by elapsed time, page thread CPU and other web process CPU.

Capture stderr from a fresh Summit with SUMMIT_MARK_CPU_TRACE=1 on a trusted
benchmark page. Supply the result JSON from the same run. On Linux,
tools/pgo/linux.sh profile ENGINE_DIR OUT_DIR captures both and runs this report.
"""
import argparse
import csv
import json
import re
from collections import defaultdict
from pathlib import Path
from typing import NamedTuple


MARK = re.compile(r'SummitMarkCPU pid=(\d+) origin=(\d+) wall=(\d+) thread=(\d+) process=(-?\d+) '
                  r'(?:elements=(\d+) lookups=(\d+) full=(\d+) partial=(\d+) blocks=(\d+) repeated=(\d+) '
                  r'(?:svg=(\d+) '
                  r'(?:rects=(\d+) rectUpdateNS=(\d+) rectElements=(\d+) rectBlocks=(\d+) '
                  r'(?:invalidationQueries=(\d+) invalidationTriggers=(\d+) partialUpdates=(\d+) '
                  r'svgUpdates=(\d+) continuedBoxes=(\d+) )?)?)?)?'
                  r'name=(.+)$')
STYLE = re.compile(r'Summit style phases: wall=\S+ document=\S+ total=(\d+(?:\.\d+)?) ')
LAYOUT = re.compile(r'Summit document layout: wall=\S+ document=\S+ total=\S+ style=\S+ layout=(\d+(?:\.\d+)?) ')
RASTER = re.compile(r'Summit raster sync pid=(\d+) main=1 start=(\d+) end=(\d+) '
                    r'queue=([\d.]+) context=([\d.]+) task=([\d.]+) resume=([\d.]+)')
PROBE = re.compile(r'Summit raster probe pid=(\d+) main=1 start=(\d+) end=(\d+) timeout=([01])')
SUFFIXES = ('-start', '-sync-end', '-async-start', '-async-end')


class Step(NamedTuple):
    iteration: int
    suite: str
    test: str
    phase: str
    benchmark_ms: float
    wall_ms: float
    thread_ms: float
    off_cpu_ms: float
    other_threads_ms: float | None
    pid: int
    start_us: int
    end_us: int
    max_style_ms: float | None
    max_layout_ms: float | None
    max_raster_sync_ms: float | None = None
    queue_ms: float | None = None
    context_ms: float | None = None
    task_ms: float | None = None
    resume_ms: float | None = None
    max_raster_probe_ms: float | None = None
    raster_timeouts: int = 0
    element_resolutions: int | None = None
    declaration_lookups: int | None = None
    full_hits: int | None = None
    partial_hits: int | None = None
    block_layouts: int | None = None
    repeated_child_layouts: int | None = None
    direct_svg_hits: int | None = None
    bounding_rect_reads: int | None = None
    bounding_rect_update_ms: float | None = None
    bounding_rect_elements: int | None = None
    bounding_rect_blocks: int | None = None
    invalidation_queries: int | None = None
    invalidation_triggers: int | None = None
    partial_style_updates: int | None = None
    direct_svg_updates: int | None = None
    continued_inline_boxes: int | None = None


def steps(result, lines):
    run = result.get('payload', result)
    if run.get('benchmark') != 'Speedometer 3.1':
        raise ValueError('expected a Speedometer 3.1 result')
    count = run['params']['iterationCount']
    metrics = run['metrics']
    tests = {}
    for key in metrics:
        if not key.endswith('/Sync'):
            continue
        suite, test, _ = key.split('/')
        for phase in ('Sync', 'Async'):
            if len(metrics[f'{suite}/{test}/{phase}']['values']) != count:
                raise ValueError(f'incomplete metric for {key}')
        label = f'{suite}.{test}'
        if label in tests:
            raise ValueError(f'ambiguous label {label}')
        tests[label] = suite, test
    if not tests or count < 1:
        raise ValueError('no measured tests')

    # Iteration fences prevent a missing mark from silently shifting the
    # remaining iterations of a test. Suite order can vary between runs.
    expected = {label + suffix: (label, index)
                for label in tests for index, suffix in enumerate(SUFFIXES)}
    source = None
    previous = None
    iteration = 0
    active = False
    rows = []
    for line in lines:
        match = MARK.search(line.rstrip('\r\n'))
        if not match:
            # Verbose rendering logs report on return. Keep peaks, since
            # Document::updateLayout can itself call resolveStyle.
            if active and len(marks) in (1, 3):
                phase_index = len(marks) // 2
                peaks = rendering[phase_index]
                if wait := RASTER.search(line):
                    start, end = int(wait[2]), int(wait[3])
                    if wait[1] == source[0] and marks[-1][0] <= start <= end:
                        duration = (end - start) / 1000
                        if not raster[phase_index] or duration > raster[phase_index][0]:
                            raster[phase_index] = (duration, *map(float, wait.groups()[3:]))
                if probe := PROBE.search(line):
                    start, end = int(probe[2]), int(probe[3])
                    if probe[1] == source[0] and marks[-1][0] <= start <= end:
                        probe_ms[phase_index] = max(probe_ms[phase_index] or 0, (end - start) / 1000)
                        timeouts[phase_index] += int(probe[4])
                for i, pattern in enumerate((STYLE, LAYOUT)):
                    if event := pattern.search(line):
                        peaks[i] = max(peaks[i] or 0, float(event[1]))
            continue
        pid, origin, wall, thread, process, *work, name = match.groups()
        if name not in expected and name not in ('iteration-start', 'iteration-end'):
            continue
        if source is None:
            source = pid, origin
        if (pid, origin) != source:
            raise ValueError('marks from multiple processes or documents')
        stamp = int(wall), int(thread), int(process)
        if work[0] is not None:
            stamp += tuple(int(value) for value in work if value is not None)
        if previous and len(previous) != len(stamp):
            raise ValueError(f'inconsistent rendering counters at {name}')
        if previous and any(b < a for a, b in zip(previous[3:], stamp[3:])):
            raise ValueError(f'rendering counter decreased at {name}')
        if previous and any(0 <= new < old for old, new in zip(previous[:3], stamp[:3])):
            raise ValueError(f'clock moved backwards at {name}')
        previous = stamp
        if name == 'iteration-start':
            if active or iteration == count:
                raise ValueError('unexpected iteration-start')
            active = True
            current = None
            completed = set()
            marks = []
            continue
        if not active:
            raise ValueError(f'{name} outside iteration')
        if name == 'iteration-end':
            if marks or completed != tests.keys():
                raise ValueError(f'incomplete iteration {iteration + 1}')
            iteration += 1
            active = False
            continue
        label, index = expected[name]
        if index != len(marks) or label in completed or (marks and label != current):
            raise ValueError(f'out-of-order or duplicate mark {name}')
        if not marks:
            rendering = [[None, None], [None, None]]
            raster = [None, None]
            probe_ms = [None, None]
            timeouts = [0, 0]
        current = label
        marks.append(stamp)
        if index != 3:
            continue
        suite, test = tests[label]
        for i, phase in enumerate(('Sync', 'Async')):
            start, end = marks[2 * i:2 * i + 2]
            elapsed, cpu, total = [(b - a) / 1000 for a, b in zip(start[:3], end[:3])]
            counts = [b - a for a, b in zip(start[3:], end[3:])]
            if counts and counts[2] + counts[3] > counts[1]:
                raise ValueError(f'more declaration hits than lookups in {label}')
            if len(counts) >= 7 and counts[6] > counts[3]:
                raise ValueError(f'more direct SVG hits than partial hits in {label}')
            if len(counts) >= 11:
                counts[8] /= 1_000_000
            if len(counts) >= 16:
                if counts[12] > counts[11]:
                    raise ValueError(f'more invalidation triggers than queries in {label}')
                if counts[14] > counts[13]:
                    raise ValueError(f'more direct SVG updates than partial style updates in {label}')
            other = None if start[2] < 0 or end[2] < 0 else total - cpu
            measured = metrics[f'{suite}/{test}/{phase}']['values'][iteration]
            rows.append(Step(iteration + 1, suite, test, phase, measured, elapsed, cpu, elapsed - cpu, other,
                             int(pid), start[0], end[0], *rendering[i], *(raster[i] or (None,) * 5),
                             probe_ms[i], timeouts[i], *counts))
        completed.add(label)
        marks = []
    if not source:
        raise ValueError('no matching marks, check SUMMIT_MARK_CPU_TRACE=1 and the engine revision')
    if active or iteration != count:
        raise ValueError(f'expected {count} complete iterations, found {iteration}')
    return rows


def cpu_shares(rows):
    # Speedometer uses a geometric mean across suites. A millisecond in
    # a short suite matters more than a millisecond in a long one.
    elapsed = defaultdict(float)
    for row in rows:
        elapsed[row.iteration, row.suite] += row.wall_ms
    shares = defaultdict(float)
    for row in rows:
        total = elapsed[row.iteration, row.suite]
        if total <= 0:
            raise ValueError(f'zero elapsed time for {row.suite}')
        shares[row.phase, row.test] += 100 * row.thread_ms / total / len(elapsed)
    return shares


def report(rows):
    print('Diagnostic only. Mean ms per iteration inside the marked steps.')
    print(f'{"Group":45} {"Bench":>9} {"Wall":>9} {"Main CPU":>9} {"Off CPU":>9} {"Other CPU":>10}')

    def show(name, group):
        n = len({row.iteration for row in group})
        values = [f'{sum(column) / n:.2f}' if None not in column else 'n/a'
                  for column in zip(*(row[4:9] for row in group))]
        print(f'{name:45} ' + ' '.join(f'{v:>9}' for v in values[:-1]) + f' {values[-1]:>10}')

    show('All steps', rows)
    show('First iteration', [r for r in rows if r.iteration == 1])
    later = [r for r in rows if r.iteration > 1]
    if later:
        show('Later iterations', later)
    for phase in ('Sync', 'Async'):
        group = [r for r in rows if r.phase == phase]
        show(phase, group)
        suites = defaultdict(list)
        for row in group:
            suites[row.suite].append(row)
        for name in sorted(suites, key=lambda s: -sum(r.thread_ms for r in suites[s])):
            show('  ' + name, suites[name])
    print('Main CPU as a share of suite wall time, weighting each suite equally and grouping by test name')
    for (phase, test), share in sorted(cpu_shares(rows).items(), key=lambda item: -item[1])[:8]:
        print(f'{share:6.2f}%  {phase} {test}')
    if any(r.max_style_ms is not None or r.max_layout_ms is not None for r in rows):
        print('Steps with a style or layout call of at least 5 ms ending inside the interval')
        groups = defaultdict(list)
        for r in rows:
            groups[r.phase, r.test].append(r)
        for (phase, test), group in groups.items():
            style = sum((r.max_style_ms or 0) >= 5 for r in group)
            layout = sum((r.max_layout_ms or 0) >= 5 for r in group)
            if style or layout:
                print(f'  {phase} {test}: style {style}/{len(group)}, layout {layout}/{len(group)}')
    if rows[0].element_resolutions is not None:
        print('Rendering work per iteration inside marks, including subframes')
        groups = defaultdict(list)
        for row in rows:
            groups[row.phase, row.test].append(row)
        for (phase, test), group in sorted(groups.items()):
            n = len({r.iteration for r in group})
            elements = sum(r.element_resolutions for r in group)
            lookups = sum(r.declaration_lookups for r in group)
            full = sum(r.full_hits for r in group)
            partial = sum(r.partial_hits for r in group)
            blocks = sum(r.block_layouts for r in group)
            repeats = sum(r.repeated_child_layouts for r in group)
            if not (elements or lookups or blocks or repeats):
                continue
            rate = f'{100 * full / lookups:.1f}%' if lookups else 'n/a'
            direct = ''
            if group[0].direct_svg_hits is not None:
                direct = f' (direct SVG {sum(r.direct_svg_hits for r in group)/n:.0f})'
            print(f'  {phase} {test}: elements {elements/n:.0f}, declaration lookups {lookups/n:.0f},'
                  f' full hits {rate}, partial {partial/n:.0f}{direct}, block layouts {blocks/n:.0f},'
                  f' repeated child layouts {repeats/n:.0f}')
    by_suite = defaultdict(list)
    if rows[0].bounding_rect_reads is not None or rows[0].invalidation_queries is not None:
        for row in rows:
            by_suite[row.suite].append(row)
    if rows[0].bounding_rect_reads is not None:
        print('Bounding rectangle reads and document updates per iteration, included in main CPU')
        for suite, group in sorted(by_suite.items(), key=lambda item: -sum(r.bounding_rect_update_ms for r in item[1])):
            n = len({r.iteration for r in group})
            reads = sum(r.bounding_rect_reads for r in group)
            cpu = sum(r.bounding_rect_update_ms for r in group)
            elements = sum(r.bounding_rect_elements for r in group)
            blocks = sum(r.bounding_rect_blocks for r in group)
            if reads or cpu:
                print(f'  {suite} reads {reads/n:.1f}, update CPU {cpu/n:.2f} ms,'
                      f' elements {elements/n:.1f}, block layouts {blocks/n:.1f}')
    if rows[0].invalidation_queries is not None:
        print('Selector invalidation, cached style updates and inline continuations per iteration')
        for suite, group in sorted(by_suite.items()):
            n = len({r.iteration for r in group})
            queries = sum(r.invalidation_queries for r in group)
            triggers = sum(r.invalidation_triggers for r in group)
            partial = sum(r.partial_style_updates for r in group)
            direct = sum(r.direct_svg_updates for r in group)
            continued = sum(r.continued_inline_boxes for r in group)
            if queries or partial or continued:
                print(f'  {suite} invalidation queries {queries/n:.1f}, triggers {triggers/n:.1f},'
                      f' partial updates {partial/n:.1f}, direct SVG updates {direct/n:.1f},'
                      f' continued boxes {continued/n:.1f}')
    waits = [r for r in rows if r.max_raster_sync_ms]
    if waits:
        print('Longest synchronous canvas raster calls in ms, at most one per step')
        for r in sorted(waits, key=lambda r: -r.max_raster_sync_ms)[:5]:
            print(f'  {r.iteration} {r.suite}/{r.test}/{r.phase} {r.max_raster_sync_ms:.2f}'
                  f'  queue {r.queue_ms:.2f}  context {r.context_ms:.2f}  task {r.task_ms:.2f}  resume {r.resume_ms:.2f}')
    probes = [r for r in rows if r.max_raster_probe_ms is not None]
    if probes:
        print('Longest canvas allocation probes in ms and CPU fallbacks per step')
        for r in sorted(probes, key=lambda r: -r.max_raster_probe_ms)[:5]:
            print(f'  {r.iteration} {r.suite}/{r.test}/{r.phase} {r.max_raster_probe_ms:.2f}  fallbacks {r.raster_timeouts}')
    print('Off CPU = wall minus main CPU, including waits and scheduling delays.')
    print('Other CPU = web process CPU minus main CPU. It can overlap the main thread.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('result', type=Path)
    parser.add_argument('log', type=Path)
    parser.add_argument('--csv', type=Path)
    args = parser.parse_args()
    try:
        with args.log.open(encoding='utf-8', errors='replace') as log:
            rows = steps(json.loads(args.result.read_text()), log)
        if args.csv:
            with args.csv.open('w', newline='') as output:
                writer = csv.writer(output)
                writer.writerow(Step._fields)
                writer.writerows(rows)
        report(rows)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
