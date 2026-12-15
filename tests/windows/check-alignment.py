#!/usr/bin/env python3
"""Compare alignment.html video paints in a lossless screen capture (Pillow)."""
import argparse
from PIL import Image


def check(image, fit):
    background = (30, 52, 69)
    marker = (17, 243, 199)
    bars = (251, 99, 64)
    # The 8 CSS pixel square marks the viewport in a full desktop capture.
    pixels = image.load()
    start = image.tobytes().find(bytes(marker) * 8)
    if start < 0 or start % 3:
        raise SystemExit('Missing the top left corner of alignment.html')
    y, x = divmod(start // 3, image.width)
    side = 8
    while x + side < image.width and pixels[x + side, y] == marker:
        side += 1
    if side not in (8, 10, 12, 14, 16):
        raise SystemExit('Use 100%, 125%, 150%, 175% or 200% with page zoom reset')
    left, right, top = x + 4 * side, x + 56 * side, y + 6 * side
    width = 48 * side
    height = (27 if fit == 'fill' else 18) * side
    if right + width + 2 > image.width or top + height + 2 > image.height:
        raise SystemExit('Both videos must be fully visible')
    colors = set()
    mismatches = 0
    for j in range(-2, height + 2):
        for i in range(-2, width + 2):
            a, b = pixels[left + i, top + j], pixels[right + i, top + j]
            if not (0 <= i < width and 0 <= j < height):
                if a != background or b != background:
                    raise SystemExit('Video painted outside its box')
                continue
            colors.add(a)
            mismatches += a != b
    if len(colors) < 256 or pixels[left, top + height - 1] == background:
        raise SystemExit('Missing test grid or incorrect video size')
    if (pixels[left, top] == bars) != (fit == 'contain'):
        raise SystemExit('Expected the test grid with the requested fit mode')
    if mismatches:
        raise SystemExit(f'{mismatches} differing pixels in {fit} mode')
    print(f'{fit} at {side * 100 // 8}% matched all {width * height} pixels and borders')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('screenshot')
    parser.add_argument('fit', choices=('fill', 'cover', 'contain'))
    args = parser.parse_args()
    with Image.open(args.screenshot) as screen:
        check(screen.convert('RGB'), args.fit)
