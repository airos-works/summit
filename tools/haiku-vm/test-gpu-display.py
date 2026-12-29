#!/usr/bin/env python3
"""Check the first page of a fresh air/OS Summit process (#475).

Serve tests/fixtures/gpu/deferred-display.html and start Summit with that
URL, --testing, SUMMIT_GPU_PROCESS_COMPOSITING=1 and SUMMIT_GPU_DISPLAY_TRACE=1.
Set MCP_URL and MCP_TOKEN for Summit. Requires Pillow and a window wide
enough for all three rectangles at the default zoom.

For --no-gpu-devices also set SUMMIT_TEAM_RESTRICTIONS=test,
SUMMIT_TEST_WEB_NO_GPU=1, SUMMIT_HARDWARE_VIDEO=0 and SUMMIT_CANVAS_ACCELERATION=0.

For --raster-loss use tests/fixtures/gpu/canvas-recovery.html and
SUMMIT_CANVAS_RASTER_LOSE_AFTER=40. For --still-canvas use the same forced
reset with tests/fixtures/canvas-still-loss.html and SUMMIT_KEEP_STILL_CANVASES=1.

For --worker-canvas use tests/fixtures/gpu/worker-placeholder.html. Repeat
with ?small and ?cpu for the smaller and CPU canvases. Add &busy to
hold up the page while the worker draws.
"""
import argparse
import base64
import io
import json
import os
from pathlib import Path
import sys
import time
from urllib.parse import urlsplit

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'interop2026'))
from mcp import Client, text_of


def check(options):
    fixture = 'deferred-display.html'
    if options.still_canvas:
        fixture = 'canvas-still-loss.html'
    elif options.raster_loss:
        fixture = 'canvas-recovery.html'
    elif options.worker_canvas:
        fixture = 'worker-placeholder.html'
    client = Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **args):
        result = client.call(tool, args, timeout=20)
        if result.get('isError'):
            raise SystemExit(text_of(result))
        return result

    def wait_for(title, expected):
        deadline = time.monotonic() + 25
        actual = []
        while time.monotonic() < deadline:
            tabs = json.loads(text_of(call('tabs')))
            matches = [t for w in tabs['windows'] for t in w['tabs'] if t['selected']
                       and urlsplit(t['url']).path.endswith('/' + fixture)]
            if len(matches) != 1:
                raise SystemExit(f'Open {fixture} in a fresh Summit window')
            tab = matches[0]
            if tab['title'].startswith('FAIL') or tab.get('loadOutcome') in ('failed', 'process-exited'):
                raise SystemExit(f"Fixture failed in web process {tab['webProcess']}")
            if tab['title'] == title and not tab['loading']:
                frame = call('page_frame', tab=tab['id'])['content'][0]
                image = Image.open(io.BytesIO(base64.b64decode(frame['data']))).convert('RGB')
                scale = image.width / tab['view']['width']
                actual = [image.getpixel((round(x * scale), round(y * scale))) for x, y in positions]
                if actual == expected:
                    return tab
            time.sleep(0.2)
        raise SystemExit(f'Expected {title} with {expected}, got {tab["title"]} with {actual}')

    def check_display(team, count):
        trace = text_of(call('logs', filter='GPU display'))
        prefix = f'Summit GPU display: web process {team} '
        if prefix + 'starts' not in trace:
            raise SystemExit(f'Missing startup trace for web process {team}')
        if 'EGL is unavailable' in text_of(call('logs', filter='EGL is unavailable')):
            raise SystemExit('The driver failed to create a display')
        actual = trace.count(prefix + 'made its display')
        if actual != count:
            raise SystemExit(f'Expected {count} local display creations in {team}, saw {actual}')

    def check_reset():
        marker = "marking the raster thread's GL context lost"
        if marker not in text_of(call('logs', filter=marker)):
            raise SystemExit('Missing the forced raster context loss')

    red = (255, 0, 0)
    if options.still_canvas:
        positions = [(80, 62), (320, 62), (80, 300), (320, 300)]
        page = wait_for('PASS', [red] * len(positions))
        check_reset()
        print(f"Web process {page['webProcess']} displayed the retained canvas after the reset")
        return

    positions = [(80, 62), (320, 62), (560, 62)]
    green, blue, background, yellow = (0, 255, 0), (0, 0, 255), (17, 34, 51), (255, 255, 0)
    if options.worker_canvas:
        page = wait_for('PASS', [green] * len(positions))
        print(f"Web process {page['webProcess']} displayed the worker frame and both copies")
        return
    before = [red, red, blue] if options.raster_loss else [green, blue, background]
    after = [green, background, blue] if options.raster_loss else [green, blue, yellow]
    first = wait_for('Ready', before)
    team = first['webProcess']
    if not options.raster_loss:
        check_display(team, 0)
        if 'frames are stored' not in text_of(call('logs', filter='GPU compositor')):
            raise SystemExit('Missing GPU compositor frame trace')
    call('evaluate', tab=first['id'], expression='document.querySelector("button").click()')
    second = wait_for('PASS', after)
    if (second['id'], second['webProcess']) != (first['id'], team):
        raise SystemExit('The tab or web process changed')
    if options.raster_loss:
        check_reset()
        print(f'Web process {team} handled the reset on the page and in the worker')
        return
    if options.no_gpu_devices:
        check_display(team, 0)
        prefix = f'Summit team restrictions: web process {team}: '
        trace = text_of(call('logs', filter=prefix))
        if prefix + 'passed (' not in trace or prefix + 'ok: cannot open /dev/' not in trace:
            raise SystemExit(f'Missing a successful graphics device denial test for {team}')
        print(f'Web process {team} presented all three rectangles with graphics devices denied')
        return
    check_display(team, 1)
    print(f'Web process {team} presented WebGL and CPU 2D before opening EGL for accelerated 2D')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--no-gpu-devices', action='store_true',
                       help='require a successful kernel denial test and no local EGL')
    group.add_argument('--raster-loss', action='store_true',
                       help='check idle canvas events, cancellation and the next frame')
    group.add_argument('--still-canvas', action='store_true',
                       help='verify the restored pixels on screen after a raster reset')
    group.add_argument('--worker-canvas', action='store_true',
                       help='check the worker canvas and the first and second drawImage copies')
    check(parser.parse_args())
