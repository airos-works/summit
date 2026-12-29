#!/usr/bin/env python3
"""Measure cost.html or canvas-upload.html in a Summit test instance on air/OS.

Use MCP_URL and MCP_TOKEN for Summit. Each line is a sample in JSON. CPU
percentages are per core, for the page and GPU processes only.
"""
import argparse
import json
import math
import os
from pathlib import Path
import sys
import time
from urllib.parse import urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools/interop2026'))
from mcp import Client, text_of


WORKLOADS = ('arcs', 'rects', 'text', 'sprites', 'small', 'readall', 'readmany', 'readwrite')


def measure(options):
    client = Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **args):
        result = client.call(tool, args, timeout=20)
        if result.get('isError'):
            raise RuntimeError(text_of(result))
        return json.loads(text_of(result))

    def selected(wait=False):
        tabs = [tab for window in call('tabs')['windows'] for tab in window['tabs']
                if tab['selected'] and urlsplit(tab['url']).path.endswith(('/cost.html', '/canvas-upload.html'))]
        if wait and (not tabs or (len(tabs) == 1 and tabs[0]['loading'])):
            return None
        if len(tabs) != 1 or tabs[0]['loading'] or tabs[0]['view']['hidden']:
            raise SystemExit('Open cost.html or canvas-upload.html in one visible test window')
        return tabs[0]

    tab = selected()
    page = urlsplit(tab['url'])

    def evaluate(expression):
        return call('evaluate', tab=tab['id'], expression=expression).get('value')

    def teams():
        gpu = [p['team'] for p in call('summit_info')['processes'] if p['role'] == 'gpu']
        if len(gpu) > 1:
            raise SystemExit('Use a fresh instance with a single test tab')
        return tab['webProcess'], gpu[0] if gpu else None

    def open_workload(kind):
        nonlocal tab, page
        current = selected()
        if current['id'] != tab['id'] or current['url'] != tab['url']:
            raise SystemExit('The selected test tab changed')
        query = kind + ('&stress' if options.suite == 'stress' else '')
        page = page._replace(query=query, fragment='')
        call('navigate', tab=tab['id'], url=page.geturl())
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            time.sleep(.1)
            current = selected(wait=True)
            if current and current['id'] == tab['id'] and current['url'] == page.geturl():
                tab = current
                return
        raise SystemExit(f'Could not load cost.html?{query}')

    def sample(run, kind=None):
        web, gpu = teams()
        if evaluate('begin()') != 1:
            raise SystemExit('The benchmark did not start')
        processes = call('processes', sample_ms=1000 * options.seconds)['processes']
        result = evaluate('measurement()')
        current = selected()
        if (any(current[key] != tab[key] for key in ('id', 'url', 'webProcess'))
                or (web, gpu) != teams()):
            raise SystemExit('The tab or a process changed during the sample')
        if (not isinstance(result, dict) or result.get('frames', 0) < 1
                or not all(math.isfinite(result.get(key) or math.nan) and result[key] > 0
                           for key in ('fps', 'elapsed'))):
            raise SystemExit('No complete frames')
        if kind and (result.get('kind') != kind or result.get('stress') != (options.suite == 'stress')):
            raise SystemExit('A different workload was running')
        cpu = {p['team']: round(100 * p['cores'], 1) for p in processes}
        if web not in cpu or (gpu and gpu not in cpu):
            raise SystemExit('Missing CPU sample')
        total = round(cpu[web] + cpu.get(gpu, 0), 1)
        print(json.dumps(dict(result, run=run, query=page.query,
                              webPercent=cpu[web], gpuPercent=cpu.get(gpu, 0),
                              totalPercent=total, cpuMsPerFrame=round(10 * total / result['fps'], 2)),
                         allow_nan=False), flush=True)

    if options.suite:
        if not page.path.endswith('/cost.html'):
            raise SystemExit('--suite needs cost.html in the selected tab')
        for run in range(1, options.samples + 1):
            start = ((run - 1) * 3 + options.offset) % len(WORKLOADS)
            for kind in WORKLOADS[start:] + WORKLOADS[:start]:
                open_workload(kind)
                time.sleep(2)
                sample(run, kind)
    else:
        time.sleep(2)
        for run in range(1, options.samples + 1):
            sample(run)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seconds', type=int, choices=range(1, 11), default=5)
    parser.add_argument('--samples', type=int, default=3)
    parser.add_argument('--suite', choices=('normal', 'stress'),
                        help='navigate the selected cost.html tab through all eight workloads for each sample')
    parser.add_argument('--offset', type=int, choices=range(len(WORKLOADS)), default=0,
                        help='rotate the first suite by this many workloads')
    options = parser.parse_args()
    if options.offset and not options.suite:
        parser.error('--offset needs --suite')
    if options.samples < 1:
        parser.error('--samples must be positive')
    measure(options)
