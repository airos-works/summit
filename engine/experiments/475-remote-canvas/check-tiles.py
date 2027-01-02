#!/usr/bin/env python3
"""Compare the animation and sparse updates of tile-text.html or tile-paint.html.

Use MCP_URL and MCP_TOKEN for a test instance of Summit. Check the
colours without a reference, or compare every pixel against local GPU
painting at the same window size and scale. Requires Pillow.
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

from PIL import Image, ImageChops

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools/interop2026'))
from mcp import Client, text_of


def check_text(image, scale, step):
    palette = [(187, 17, 17), (0, 68, 102), (0, 119, 51), (17, 34, 102)]
    for index in range(28):
        left, top = (index % 4) * 224, (index // 4) * 64
        rect = (left, top, left + 224, top + 64)
        cell = image.crop(tuple(round(n * scale) for n in rect))
        expected = palette[(index + step % 4 // 2) % 4]
        if index == 0:
            expected = (68, 0, 170) if step % 4 in (1, 2) else palette[0]
        # An antialiased edge can be any mixture of text and background.
        # Look for filled pixels of the expected colour inside each label.
        diff = ImageChops.difference(cell, Image.new('RGB', cell.size, expected))
        red, green, blue = diff.split()
        distance = ImageChops.lighter(red, ImageChops.lighter(green, blue))
        if sum(distance.histogram()[:16]) < 10:
            return f'Missing label {index} in colour {expected}'
    return None


def check_wall(image, scale, step):
    palette = [(238, 51, 17), (0, 187, 34), (17, 51, 255),
               (255, 238, 68), (204, 51, 238), (17, 238, 187)]
    scroll = {4: 112, 5: 354}.get(step, 0)
    for index in range(14 * 16):
        row, column = divmod(index, 14)
        y = row * 56 + 28 - scroll
        if y < 0 or y >= 448:
            continue
        # Steps 6 to 8 cover the middle of the wall with a second layer.
        if 6 <= step <= 8 and column not in (0, 13):
            continue
        x = column * 64 + (16 if not column else 48)
        changed = step
        while changed in (2, 3) and (index % 7 != 3 - changed or row % 2 != changed % 2):
            changed -= 1
        wanted = palette[(index + row + changed) % len(palette)]
        actual = image.getpixel((round(x * scale), round(y * scale)))
        if max(abs(a - b) for a, b in zip(actual, wanted)) > 1:
            return f'Cell {index} has {actual}, expected {wanted}'
    return None


def check(options):
    client = Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **args):
        result = client.call(tool, args, timeout=20)
        if result.get('isError'):
            raise SystemExit(text_of(result))
        return result

    def selected():
        windows = json.loads(text_of(call('tabs')))['windows']
        tabs = [t for w in windows for t in w['tabs'] if t['selected']
                and Path(urlsplit(t['url']).path).name in ('tile-text.html', 'tile-paint.html')]
        if len(tabs) != 1 or tabs[0]['view']['hidden']:
            raise SystemExit('Open one visible tile fixture in a fresh window')
        return tabs[0]

    first = selected()
    name = Path(urlsplit(first['url']).path).stem
    if first['view']['width'] < 896 or first['view']['height'] < 448:
        raise SystemExit('Use a viewport at least 896 by 448 CSS pixels')
    text = name == 'tile-text'
    steps = (0, 1, 2, 3, 4, 64, 124, 184) if text else range(10)
    if options.save:
        options.save.mkdir(parents=True, exist_ok=True)
    previous = 0
    for step in steps:
        if step:
            expression = f'animate({step - previous})' if text else 'document.querySelector("button").click()'
            call('evaluate', tab=first['id'], expression=expression)
        previous = step
        title = f'Done {step}' if text and step else f'Tiles {step}'
        file = f'{name}-{step}.png'
        reference = Image.open(options.compare / file).convert('RGB') if options.compare else None
        error = f'Timed out waiting for {title}'
        deadline = time.monotonic() + 12
        while time.monotonic() < deadline:
            time.sleep(0.1)
            tab = selected()
            if any(tab[field] != first[field] for field in ('id', 'url', 'webProcess')):
                raise SystemExit('The page or its web process changed')
            if tab['title'] != title or tab['loading']:
                continue
            data = call('page_frame', tab=tab['id'], max_width=0)['content'][0]['data']
            view = Image.open(io.BytesIO(base64.b64decode(data))).convert('RGB')
            scale = view.width / tab['view']['width']
            frame = view.crop((0, 0, round(896 * scale), round(448 * scale)))
            error = (check_text if text else check_wall)(frame, scale, step)
            if error:
                continue
            if reference is not None:
                if reference.size != frame.size:
                    raise SystemExit('The reference has a different scale')
                bounds = ImageChops.difference(frame, reference).getbbox()
                if bounds:
                    error = f'Different pixels in {bounds}'
                    continue
            if options.save:
                frame.save(options.save / file)
            break
        else:
            raise SystemExit(f'{file} failed. {error}')
    if options.require_remote:
        logs = text_of(call('logs', filter='remote tiles'))
        if 'painted ' not in logs or 'remote tiles (' not in logs:
            raise SystemExit('No remote tile painting recorded')
    print(f"Web process {first['webProcess']} passed {len(steps)} pictures of {name}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--save', type=Path, help='directory for reference frames')
    group.add_argument('--compare', type=Path, help='directory of reference frames')
    parser.add_argument('--require-remote', action='store_true',
                        help='check for remote tiles with SUMMIT_GPU_DISPLAY_TRACE=1')
    check(parser.parse_args())
