#!/usr/bin/env python3
"""Merge the segments' captures with workload.json's weights (docs/pgo.md, #612).

    merge.py clang OUT.profdata DIR [SEGMENT[=WEIGHT]...]
    merge.py gcc OUT_DIR DIR [SEGMENT[=WEIGHT]...]

DIR holds one capture per segment: SEGMENT.profdata (Clang: llvm-profdata
merge of the segment's .profraw files) or a directory SEGMENT/ of .gcda files
(GCC). Without segments, the training segments of workload.json with their
weights. A weight multiplies a capture's counts, so a segment's share of the
profile does not depend on how long it ran.

clang: llvm-profdata merge -weighted-input=WEIGHT,FILE ... (LLVM_PROFDATA).
gcc: merged here, not with gcov-tool: Haiku's gcov-tool (GCC 13.3) stops with
an internal compiler error on the files' value-profile (top-N) counters in
both merge and rewrite. The files' format is GCC 12 to 14's (record lengths
in bytes). Counts are merged as libgcov merges a second run into a file, each
capture's scaled by its weight: execution counts are added; the values seen
at indirect calls and other top-N sites are added per value (the 32 commonest
kept); time profiles keep the earliest first run; summaries add runs and
sum_max, scaled. Functions must match in both checksums, else the file is not
from the same build: the merge stops.
"""
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent


def main():
    if len(sys.argv) < 4 or sys.argv[1] not in ('clang', 'gcc'):
        sys.exit(__doc__)
    compiler, out, directory = sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
    workload = json.loads((HERE / 'workload.json').read_text())
    inputs = []
    for item in sys.argv[4:] or workload['train']:
        name, _, weight = item.partition('=')
        weight = int(weight or workload['segments'][name]['weight'])
        path = directory / (f'{name}.profdata' if compiler == 'clang' else name)
        if not path.exists():
            sys.exit(f'no capture {path}')
        inputs.append((name, weight, path))
    print('merging ' + ', '.join(f'{name} x{weight}' for name, weight, _ in inputs))
    if compiler == 'clang':
        command = [os.environ.get('LLVM_PROFDATA', 'llvm-profdata'), 'merge', '-o', str(out)]
        command += [f'-weighted-input={weight},{path}' for _, weight, path in inputs]
        subprocess.run(command, check=True)
        return
    merge_gcda(out, inputs)


# libgcov's tags (gcov-io.h).
FUNCTION, SUMMARY = 0x01000000, 0xa1000000
TOPN = (0x01a70000, 0x01a90000)  # topn, indirect_call
TIME_PROFILE, IOR = 0x01af0000, 0x01ad0000
TRACKED_VALUES = 32  # GCOV_TOPN_MAXIMUM_TRACKED_VALUES


def read_gcda(path):
    """header, summary [runs, sum_max], [(function key, {tag: counters})]"""
    data = path.read_bytes()
    if data[:4] != b'adcg':
        sys.exit(f'{path}: not a GCC counter file')
    summary, functions, offset = None, [], 16
    while offset + 8 <= len(data):
        tag, length = struct.unpack_from('<Ii', data, offset)
        offset += 8
        if not tag:
            break
        if tag == SUMMARY:
            summary = list(struct.unpack_from('<II', data, offset))
        elif tag == FUNCTION:
            functions.append((data[offset:offset + length], {}))
        elif tag in TOPN:
            end, sites = offset + length, []
            while offset < end:
                total, count = struct.unpack_from('<qq', data, offset)
                pairs = struct.unpack_from(f'<{2 * count}q', data, offset + 16)
                sites.append([total, dict(zip(pairs[::2], pairs[1::2]))])
                offset += 16 + 16 * count
            functions[-1][1][tag] = sites
            continue
        elif length < 0:  # all zero, not stored
            functions[-1][1][tag] = [0] * (-length // 8)
            continue
        else:
            functions[-1][1][tag] = list(struct.unpack_from(f'<{length // 8}q', data, offset))
        offset += length
    return data[:16], summary, functions


def write_gcda(path, header, summary, functions):
    out = bytearray(header)
    out += struct.pack('<IiII', SUMMARY, 8, *summary)
    for key, counters in functions:
        out += struct.pack('<Ii', FUNCTION, len(key)) + key
        for tag, values in counters.items():
            if tag in TOPN:
                body = bytearray()
                for total, seen in values:
                    body += struct.pack('<qq', total, len(seen))
                    for value, count in seen.items():
                        body += struct.pack('<qq', value, count)
                out += struct.pack('<Ii', tag, len(body)) + body
            elif any(values):
                out += struct.pack(f'<Ii{len(values)}q', tag, 8 * len(values), *values)
            else:
                out += struct.pack('<Ii', tag, -8 * len(values))
    path.write_bytes(out + struct.pack('<I', 0))


def merge_counters(tag, into, values, weight, where):
    if len(into) != len(values):
        sys.exit(f'{where}: counters differ in number: the captures are not from the same build')
    for index, value in enumerate(values):
        if tag in TOPN:
            total, seen = value
            full = into[index][0] < 0 or total < 0
            merged = into[index][1]
            for target, count in seen.items():
                merged[target] = merged.get(target, 0) + count * weight
            if len(merged) > TRACKED_VALUES:
                full = True
                merged = dict(sorted(merged.items(), key=lambda item: -item[1])[:TRACKED_VALUES])
            total = abs(into[index][0]) + abs(total) * weight
            into[index] = [-total if full else total, merged]
        elif tag == TIME_PROFILE:
            if value and (not into[index] or value < into[index]):
                into[index] = value
        elif tag == IOR:
            into[index] |= value
        else:
            into[index] += value * weight


def merge_gcda(out, inputs):
    """One output file per counter file name in any capture."""
    names = sorted({file.name for _, _, path in inputs for file in path.glob('*.gcda')})
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    for name in names:
        header = summary = None
        functions = {}
        for segment, weight, path in inputs:
            if not (path / name).exists():
                continue
            this_header, this_summary, these = read_gcda(path / name)
            if header is None:
                header, summary = this_header, [0, 0]
            elif this_header[4:12] != header[4:12]:
                sys.exit(f'{path / name}: another compiler version or build than the first capture\'s')
            summary = [summary[0] + this_summary[0] * weight, min(summary[1] + this_summary[1] * weight, 0xffffffff)]
            for key, counters in these:
                ident = key[:4]
                if ident not in functions:
                    functions[ident] = (key, {tag: scale(tag, values, weight) for tag, values in counters.items()})
                    continue
                if functions[ident][0] != key:
                    sys.exit(f'{path / name}: a function\'s checksums differ: the captures are not from the same build')
                for tag, values in counters.items():
                    merge_counters(tag, functions[ident][1].setdefault(tag, zeros(tag, values)), values, weight, path / name)
        write_gcda(out / name, header, summary, list(functions.values()))
    print(f'{out}: {len(names)} counter files')


def zeros(tag, values):
    return [[0, {}] for _ in values] if tag in TOPN else [0] * len(values)


def scale(tag, values, weight):
    if weight == 1 or tag in (TIME_PROFILE, IOR):
        return [[total, dict(seen)] for total, seen in values] if tag in TOPN else list(values)
    if tag in TOPN:
        return [[total * weight, {target: count * weight for target, count in seen.items()}] for total, seen in values]
    return [value * weight for value in values]


if __name__ == '__main__':
    main()
