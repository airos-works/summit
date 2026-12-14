#!/usr/bin/env python3
"""Build an offline test page from the pinned WebKit checkout's Test262 Math tests."""
import argparse
import json
from pathlib import Path


# This experiment changes Math only inside the test page. Use a method so it
# is non-constructible like the original. Keep the native special cases.
SCRIPT = r"""
const orig = Math.tanh;
const tanh = {
    tanh(x) {
        x = +x;
        if (!(Math.abs(x) <= 1)) return orig(x);
        const y = x*x;
        let denominator = 21;
        for (let k = 19; k > 0; k -= 2) denominator = k + y/denominator;
        return x/denominator;
    }
}.tanh;
const results = [];
for (const fn of [orig, tanh]) {
    Math.tanh = fn;
    const failures = [];
    for (const [name, body] of Object.entries(tests)) {
        // Some tests delete global Math. Give each file a fresh realm.
        const frame = document.createElement('iframe');
        document.body.appendChild(frame);
        try {
            const w = frame.contentWindow;
            if (fn !== orig) w.eval('const orig=Math.tanh; Math.tanh=({'+tanh.toString()+'}).tanh');
            w.Function(prelude+'\n'+body)();
        } catch (e) {
            failures.push([name, String(e).slice(0,120)]);
        }
        frame.remove();
    }
    const values = Array.from({length:2049}, (_,i)=>fn((i-1024)/1024));
    let sum = 0;
    const runs = [];
    for (let repeat=0; repeat<8; ++repeat) {
        const start = performance.now();
        for (let i=0; i<500000; ++i) sum += Math.tanh((i%2048-1024)/1024);
        runs.push(performance.now()-start);
    }
    results.push({total:Object.keys(tests).length, failures, values, runs, sum});
}
Math.tanh = orig;
document.title = 'Done';
document.querySelector('pre').textContent = JSON.stringify({results});
const id = new URLSearchParams(location.search).get('record');
if (id && /^[a-z0-9-]+$/.test(id))
    fetch('/record/'+id, {method:'POST', body:JSON.stringify({results})});
"""


def generate(webkit):
    root = webkit / 'JSTests/test262'
    directory = root / 'test/built-ins/Math'
    files = sorted(directory.rglob('*.js'))
    if not files:
        raise SystemExit(f"No Math tests under {directory}")
    tests = {str(f.relative_to(directory)): f.read_text() for f in files}
    includes = ['sta.js', 'assert.js', 'propertyHelper.js', 'isConstructor.js', 'byteConversionValues.js']
    harness = '\n'.join((root / 'harness' / name).read_text() for name in includes)
    data = json.dumps([harness, tests]).replace('<', r'\u003c')
    print('<!doctype html><meta charset="utf-8"><title>Running</title><pre></pre><script>')
    print(f'const [prelude, tests] = {data};')
    print(SCRIPT, '</script>')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('webkit', type=Path)
    generate(parser.parse_args().webkit)
