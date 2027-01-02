#!/usr/bin/env python3
"""Check mixed-recovery.html on a test Summit with remote canvases and WebGPU.

Use MCP_URL and MCP_TOKEN. Run --before STATE, interrupt only the listed
GPU process externally, then run --after-restart STATE or --after-resume
STATE on the same tab. Add &timing to the page URL to check a 40 ms timer
across the interruption. Requires Pillow. This script never stops a process.
"""
import argparse
import base64
import io
import json
import os
from pathlib import Path
import sys
import time
from urllib.parse import parse_qs, urlsplit

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools/interop2026'))
from mcp import Client, text_of


SURFACES = ('page2d', 'pageGL', 'gpu', 'cpu', 'worker2d', 'workerGL', 'tile', 'video')
COLOURS = ((255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0),
           (0, 255, 255), (255, 0, 255), (255, 255, 255))
LOST = dict.fromkeys(('page2d', 'pageGL', 'gpu', 'worker2d', 'workerGL'), 1)


def check_pixels(image, width, phase, video):
    scale = image.width / width
    if image.height < round(298 * scale):
        return 'Incomplete screenshot'
    for index, name in enumerate(SURFACES):
        if name == 'video':
            if not video:
                continue
            # BT.709 limited-range NV12 black or white. Allow YUV rounding.
            expected = (0, 0, 0) if phase % 2 else (255, 255, 255)
            tolerance = 3
        else:
            expected = COLOURS[(index + phase) % len(COLOURS)]
            tolerance = 0
        left, top = index % 4 * 220, index // 4 * 168
        for x in (16, 105, 182):
            for y in (20, 65, 107):
                pos = round((left + x) * scale), round((top + y) * scale)
                actual = image.getpixel(pos)
                if max(abs(a - b) for a, b in zip(expected, actual)) > tolerance:
                    return f'{name} at {pos} showed {actual}, expected {expected}'
    return None


def check(options):
    client = Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **args):
        result = client.call(tool, args, timeout=20)
        if result.get('isError'):
            raise SystemExit(text_of(result))
        return result

    def info(tool):
        return json.loads(text_of(call(tool)))

    def selected():
        tabs = [t for w in info('tabs')['windows'] for t in w['tabs'] if t['selected']
                and urlsplit(t['url']).path.endswith('/mixed-recovery.html')]
        if len(tabs) != 1 or tabs[0]['view']['hidden']:
            raise SystemExit('Open one visible mixed-recovery.html in a fresh window')
        tab = tabs[0]
        if tab['view']['width'] < 880 or tab['view']['height'] < 336:
            raise SystemExit('Use at least 880 by 336 CSS pixels')
        return tab

    def gpu():
        teams = [p['team'] for p in info('summit_info')['processes'] if p['role'] == 'gpu']
        if len(teams) != 1:
            raise SystemExit(f'Expected one running GPU process, found {teams}')
        return teams[0]

    def evaluate(expression):
        result = call('evaluate', tab=first['id'], expression=expression)
        return json.loads(text_of(result)).get('value')

    def same_page(tab):
        if any(tab[key] != first[key] for key in first):
            raise SystemExit('The tab, URL or web process changed')

    if options.before:
        tab = selected()
        first = {key: tab[key] for key in ('id', 'url', 'webProcess')}
        team = gpu()
    else:
        saved = json.loads((options.after_restart or options.after_resume).read_text())
        first = saved['page']
        same_page(selected())
        team = gpu()
        if (team != saved['gpu']) != bool(options.after_restart):
            raise SystemExit(f"Unexpected GPU process change from {saved['gpu']} to {team}")

    query = parse_qs(urlsplit(first['url']).query, keep_blank_values=True)
    video = 'still' not in query
    active = 'active' in query
    timing = 'timing' in query
    if options.save:
        options.save.mkdir(parents=True, exist_ok=True)

    def verify(phase, advance=False):
        if advance:
            same_page(selected())
            evaluate('document.querySelector("button").click(); 1')
        limit = time.monotonic() + 10
        error = f'Waiting for phase {phase}'
        ticks = None
        while time.monotonic() < limit:
            time.sleep(.15)
            tab = selected()
            same_page(tab)
            if tab['loading']:
                continue
            state = evaluate('window.mixed')
            if not state or state['errors'] or tab['title'] == 'FAIL':
                raise SystemExit(f'Page failed with {state}')
            if (tab['title'] != f'Mixed {phase}' or state['phase'] != phase
                    or state['worker'] != phase or (video and state['video'] != phase)):
                error = f'Phase {phase} did not finish, page reported {state}'
                continue
            lost = LOST if options.after_restart else {}
            # WebGPU needs a new adapter and device, requested on the next click.
            restored = {k: v for k, v in lost.items() if k != 'gpu' or phase >= 2}
            if state['lost'] != lost or state['restored'] != restored:
                error = f'Unexpected context events in phase {phase}, page reported {state}'
                continue
            if active:
                if ticks is None:
                    ticks = state['ticks']
                if state['ticks'] <= ticks:
                    error = f'Animation stopped in phase {phase}'
                    continue
            data = call('page_frame', tab=first['id'], max_width=0)['content'][0]['data']
            image = Image.open(io.BytesIO(base64.b64decode(data))).convert('RGB')
            if options.save:
                label = 'before' if options.before else 'after'
                image.save(options.save / f'{label}-{phase}.png')
            error = check_pixels(image, tab['view']['width'], phase, video)
            if error:
                continue
            if gpu() != team:
                raise SystemExit('The GPU process changed during verification')
            if time.monotonic() >= limit:
                raise SystemExit(f'Waiting for phase {phase} took at least ten seconds')
            print(f"Phase {phase} passed on web process {first['webProcess']} and GPU process {team}")
            return
        raise SystemExit(error)

    if options.before:
        verify(0)
        verify(1, advance=True)
        if timing and not evaluate('beginTiming()'):
            raise SystemExit('Could not start the page timer')
        options.before.write_text(json.dumps(dict(page=first, gpu=team)) + '\n')
    else:
        verify(1)
        verify(2, advance=True)
        verify(3, advance=True)
        if timing:
            clock = evaluate('endTiming()')
            if not clock or not clock['timers'] or clock['timerGap'] > 1000:
                raise SystemExit(f'The page timer did not keep running, got {clock}')
            print(f"Longest timer gap {clock['timerGap']:.0f} ms in {clock['timers']} ticks")
            if active:
                print(f"Longest drawing gap {clock['frameGap']:.0f} ms")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--before', type=Path, metavar='STATE', help='record the tab and GPU process')
    group.add_argument('--after-restart', type=Path, metavar='STATE', help='require one GPU process restart')
    group.add_argument('--after-resume', type=Path, metavar='STATE', help='require the same GPU process')
    parser.add_argument('--save', type=Path, help='directory for full resolution captures')
    check(parser.parse_args())
