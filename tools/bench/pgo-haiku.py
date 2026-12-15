#!/usr/bin/env python3
"""Train or measure one already running, fresh Summit on Haiku (#280).

Set MCP_URL and MCP_TOKEN for the test instance. Forward the guest's loopback
--guest-port to the runner's loopback --port. Use the same viewport, engine
revision and default renderer for both halves of each comparison.
"""

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time
from urllib.parse import urlsplit

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'interop2026'))
import mcp  # noqa: E402

MDN = 'https://developer.mozilla.org/en-US/docs/Web/CSS/grid'
PYTHON = 'https://docs.python.org/3/library/asyncio.html'
SITES = (
    'https://en.wikipedia.org/wiki/Mount_Everest',
    'https://www.bbc.com/news',
    'https://github.com/WebKit/WebKit',
    'https://www.reddit.com/r/haiku/',
    'https://news.ycombinator.com/',
    MDN,
    'https://www.theguardian.com/international',
    'https://www.youtube.com/',
    'https://stackoverflow.com/questions',
    'https://www.amazon.com/',
    PYTHON,
    'https://www.nytimes.com/',
    'https://browserbench.org/MotionMark1.3.1/',
    'https://maps.google.com/',
)
EXAMPLES = (MDN, PYTHON)


def check_result(data):
    runs = data['measuredValuesList']
    env = data['environment']
    if (data['benchmark'] != 'Speedometer 3.1' or data['instrumented']
            or data['displayed']['valid'] != 'valid' or not data['score']['mean'] > 0
            or data['params']['suites'] or len(runs) != 10
            or any(len(run['tests']) != 20 for run in runs)
            or env['visibilityState'] != 'visible' or not env['crossOriginIsolated']):
        raise ValueError('Incomplete or nonstandard Speedometer 3.1 run')
    return dict(score=data['score']['mean'], displayed=data['displayed'], environment=env)


def speedometer(call, args, directory):
    directory.mkdir()
    command = [sys.executable, str(HERE / 'serve-speedometer.py'),
               '--source', str(args.source), '--port', str(args.port), '--out-dir', str(directory)]
    with (directory / 'server.log').open('w') as log:
        server = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + args.timeout
            while '[serve-speedometer]' not in (directory / 'server.log').read_text():
                if server.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError(f'Speedometer server did not start, see {log.name}')
                time.sleep(0.1)
            call('navigate', url=f'http://127.0.0.1:{args.guest_port}/?startAutomatically=true')
            # Leave the page alone until the normal collector has a result.
            while time.monotonic() < deadline:
                if server.poll() is not None or (directory / 'error.json').exists():
                    raise RuntimeError(f'Speedometer failed, see {directory}')
                result = directory / 'result.json'
                if result.exists():
                    return check_result(json.loads(result.read_text())['payload'])
                time.sleep(2)
            raise TimeoutError(f'Speedometer timed out, see {directory}')
        finally:
            server.terminate()
            server.wait()


def visit(call, url, training):
    call('navigate', url=url)
    time.sleep(10)
    info = call('evaluate', expression="""({
        host: location.hostname, type: document.contentType, ready: document.readyState,
        title: document.title.slice(0, 120),
        height: document.scrollingElement?.scrollHeight, viewport: innerHeight, y: scrollY,
        loadMs: performance.getEntriesByType('navigation')[0]?.loadEventEnd
    })""")['value']
    if training:
        for step, dy in enumerate((5, 5, 5, 5, 5, 5, -10, -10, -10), 1):
            call('scroll', dy=dy)
            time.sleep(0.7)
            if step == 6:
                info['distance'] = call('evaluate', expression='scrollY')['value'] - info['y']
    else:
        # A burst of 60 wheel messages at 16 ms intervals. Use frame delivery
        # times at the view, so an idle page does not count as fast scrolling.
        if (info['host'] != urlsplit(url).hostname or info['ready'] != 'complete'
                or info['type'] != 'text/html' or (info.get('height') or 0) <= info['viewport']):
            raise ValueError(f'Example did not load as a scrollable page, got {info}')
        frames = call('frame_stats', scroll=True, delta=0.5)['frames']
        info['distance'] = call('evaluate', expression='scrollY')['value'] - info['y']
        if info['distance'] <= 0 or frames['frames'] < 2:
            raise ValueError('No measured scroll')
        info['frames'] = frames
    return info


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=['train', 'measure'])
    parser.add_argument('out', type=Path, help='new directory for this run')
    parser.add_argument('--source', type=Path, default=HERE.parents[1] / '.cache/speedometer-3.1')
    parser.add_argument('--port', type=int, default=8931)
    parser.add_argument('--guest-port', type=int, default=8931)
    parser.add_argument('--timeout', type=int, default=3600, help='seconds per Speedometer run')
    parser.add_argument('--sites-only', action='store_true', help='check the site workload on its own')
    args = parser.parse_args()
    if not (os.getenv('MCP_URL') and os.getenv('MCP_TOKEN')):
        parser.error('Set MCP_URL and MCP_TOKEN for the test browser')
    client = mcp.Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **kwargs):
        result = client.call(tool, {'tab': '1.1', **kwargs}, timeout=120)
        if result.get('isError'):
            raise RuntimeError(mcp.text_of(result))
        return json.loads(mcp.text_of(result))

    args.out.mkdir(parents=True)
    training = args.mode == 'train'
    report = dict(mode=args.mode, graphics=call('graphics'), runs=[], sites={})
    if not args.sites_only:
        for index in range(2 if training else 1):
            run = speedometer(call, args, args.out / f'speedometer-{index + 1}')
            report['runs'].append(run)
            print('Speedometer 3.1', run['displayed']['score'], flush=True)
    for url in SITES if training else EXAMPLES:
        try:
            page = visit(call, url, training)
        except (OSError, RuntimeError, KeyError, ValueError) as error:
            page = dict(error=str(error))
        report['sites'][url] = page
        print(url, page.get('error', page.get('height')), flush=True)
        (args.out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    if all('error' in site for site in report['sites'].values()):
        sys.exit('No successful site visits, see report.json')
    if not training and any('error' in site for site in report['sites'].values()):
        sys.exit('Incomplete interaction data, see report.json')


if __name__ == '__main__':
    main()
