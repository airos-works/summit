#!/usr/bin/env python3
"""Check a moving OffscreenCanvas in worker-snapshot.html?sequence.

Start with a fresh page. This checks frame numbers and colours on the
screen, stops the worker and compares the last display with drawImage
and ImageBitmap. Use --held in the same tab after a GPU process restart.
Requires Pillow and the test instance's MCP_URL and MCP_TOKEN.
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


COLOURS = ((255, 0, 0), (0, 255, 0), (0, 0, 255),
           (255, 255, 0), (0, 255, 255), (255, 0, 255))


def read_frame(image, width, position, latest, offset=0):
    scale = image.width / width

    def pixel(x, y):
        return image.getpixel((round((position * 280 + x) * scale), round((y + offset) * scale)))

    def word(y):
        bits = 0
        for bit in range(16):
            value = pixel((bit + .5) * 280 / 16, y)
            if value == (255, 255, 255):
                bits |= 1 << bit
            elif value != (0, 0, 0):
                raise ValueError(f'Unexpected bit colour at {bit}, {y} in canvas {position + 1}, got {value}')
        return bits

    top, bottom = word(31), word(115)
    if top != bottom:
        raise ValueError(f'Frame numbers differ in canvas {position + 1}, got {top} and {bottom}')
    # A frame can be visible before the worker message reaches the page.
    frame = top + 65536 * round((latest - top) / 65536)
    for half, y in enumerate((12, 145)):
        colour = COLOURS[(frame + half) % len(COLOURS)]
        for x in (20, 139, 258):
            value = pixel(x, y)
            if any(abs(a - b / (half + 1)) > 1 for a, b in zip(value, colour)):
                raise ValueError(f'Frame {frame} at {x}, {y} in canvas {position + 1} has colour {value}')
    return frame


def check(options):
    client = Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **args):
        reply = client.call(tool, args, timeout=20)
        if reply.get('isError'):
            raise SystemExit(text_of(reply))
        return reply

    def selected():
        tabs = [t for w in json.loads(text_of(call('tabs')))['windows'] for t in w['tabs']
                if t['selected'] and urlsplit(t['url']).path.endswith('/worker-snapshot.html')]
        if len(tabs) != 1 or tabs[0]['view']['hidden']:
            raise SystemExit('Open one visible worker-snapshot.html?sequence in a fresh window')
        tab = tabs[0]
        if 'sequence' not in parse_qs(urlsplit(tab['url']).query, keep_blank_values=True):
            raise SystemExit('Add ?sequence to the fixture URL')
        if tab['view']['width'] < 840 or tab['view']['height'] < 200:
            raise SystemExit('Use at least 840 by 200 CSS pixels')
        return tab

    first = selected()

    def page():
        tab = selected()
        if any(tab[key] != first[key] for key in ('id', 'webProcess', 'url')):
            raise SystemExit('The tab, URL or web process changed')
        if tab['title'] == 'FAIL':
            raise SystemExit('The worker fixture reported a failure')
        return tab

    def evaluate(expression):
        return json.loads(text_of(call('evaluate', tab=first['id'], expression=expression)))['value']

    def picture():
        data = call('page_frame', tab=first['id'], max_width=0)['content'][0]['data']
        return Image.open(io.BytesIO(base64.b64decode(data))).convert('RGB')

    offset = 0
    if not options.held:
        if first['title'] != 'Running':
            raise SystemExit('Start with a fresh worker animation and wait for Running')
        frames = []
        max_distance = 0
        for _ in range(24):
            time.sleep(.035)
            tab = page()
            image = picture()
            latest = evaluate('last.index')
            frame = read_frame(image, tab['view']['width'], 0, latest)
            if frame < 0 or abs(frame - latest) > 120 or (frames and frame < frames[-1]):
                raise SystemExit(f'Unexpected display order {frames[-1:]}, {frame} for worker frame {latest}')
            max_distance = max(max_distance, abs(frame - latest))
            frames.append(frame)
        if len(set(frames)) < 12:
            raise SystemExit(f'Too few distinct worker frames in {frames}')
        print(f'Checked 24 captures, {len(set(frames))} distinct frames from {frames[0]} to {frames[-1]}, '
              f'up to {max_distance} frames from the worker')
        evaluate('stopSequence(); 1')
    else:
        if not first['title'].startswith('Held '):
            raise SystemExit('Stop the sequence with the first check before using --held')
        # Require a fresh presentation. A screenshot of the old front
        # buffer could still have every expected pixel after a crash.
        offset = evaluate("""(() => {
            const row = document.querySelector('canvas');
            const offset = row.getBoundingClientRect().top < 16 ? 32 : 0;
            document.body.style.paddingTop = offset + 'px';
            return offset;
        })()""")
        if offset not in (0, 32):
            raise SystemExit('Could not move the canvases')

    limit = time.monotonic() + 10
    error = 'Waiting for the last frame'
    while time.monotonic() < limit:
        time.sleep(.16)
        tab = page()
        if not tab['title'].startswith('Held '):
            continue
        expected = int(tab['title'].split()[1])
        if not options.held and expected <= frames[-1]:
            raise SystemExit('Missing final worker draw')
        if evaluate('window.snapshot') != {'checks': 12, 'frames': expected + 1}:
            raise SystemExit('Incomplete comparison on the page')
        image = picture()
        try:
            frames_on_screen = [read_frame(image, tab['view']['width'], i, expected, offset) for i in range(3)]
        except ValueError as exception:
            # The compositor may still be showing the previous layout.
            error = str(exception)
            continue
        if frames_on_screen == [expected] * 3:
            if options.require_texture:
                marker = 'retained a worker 2D canvas texture'
                if marker not in text_of(call('logs', filter=marker)):
                    raise SystemExit('Missing worker texture trace')
            print(f"Web process {tab['webProcess']} displayed frame {expected} and both copies at y={offset}")
            return
        error = f'Expected {expected} on all three canvases, got {frames_on_screen}'
    raise SystemExit(error)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--held', action='store_true', help='check all copies again after the worker stopped')
    parser.add_argument('--require-texture', action='store_true', help='require the worker texture trace')
    try:
        check(parser.parse_args())
    except ValueError as error:
        raise SystemExit(str(error))
