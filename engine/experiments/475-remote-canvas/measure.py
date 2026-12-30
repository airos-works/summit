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

    def renderer(web, gpu):
        # Check outside the timed interval. Zink's renderer can include the
        # GPU model and the name of another driver, so match the start.
        if options.require_renderer is not None:
            prefix = options.require_renderer
            source = 'gpu'
            if gpu is None:
                raise SystemExit('Expected a remote compositor in the GPU process')
            marker = 'Summit GPU compositor: GL renderer '
            result = client.call('logs', {'filter': marker}, timeout=20)
            if result.get('isError'):
                raise RuntimeError(text_of(result))
            names = {line.split(marker, 1)[1].strip() for line in text_of(result).splitlines() if marker in line}
        elif options.require_local_renderer is not None:
            prefix = options.require_local_renderer
            source = 'web'
            report = call('engine_report', team=web, topics=['compositor'])
            name = report.get('compositor', {}).get('glRenderer')
            names = {name} if isinstance(name, str) else set()
        else:
            return {}
        name = next(iter(names)) if len(names) == 1 else None
        if not name or not name.casefold().startswith(prefix.strip().casefold()):
            raise SystemExit(f'Expected a single {source} renderer beginning with {prefix!r}, got {names}')
        return dict(renderer=name, rendererProcess=source)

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
                              totalPercent=total, cpuMsPerFrame=round(10 * total / result['fps'], 2),
                              **renderer(web, gpu)),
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
    driver = parser.add_mutually_exclusive_group()
    driver.add_argument('--require-renderer', metavar='PREFIX',
                        help='check the GPU compositor renderer with SUMMIT_GPU_DISPLAY_TRACE=1 and include it in each sample')
    driver.add_argument('--require-local-renderer', metavar='PREFIX',
                        help='check and include the renderer reported by the local web process')
    options = parser.parse_args()
    if any(value is not None and not value.strip() for value in (options.require_renderer, options.require_local_renderer)):
        parser.error('the renderer prefix must not be empty')
    if options.offset and not options.suite:
        parser.error('--offset needs --suite')
    if options.samples < 1:
        parser.error('--samples must be positive')
    measure(options)
