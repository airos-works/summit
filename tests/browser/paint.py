"""Check the displayed grid before and after activating its top left button."""
import re
import time


def ppm(data):
    # QEMU screendump and ImageMagick's 8-bit PPM output.
    header = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    if not header:
        raise ValueError('Expected an RGB screen capture')
    width, height = map(int, header.groups())
    rgb = data[header.end():]
    if len(rgb) != width * height * 3:
        raise ValueError('Incomplete screen capture')
    return width, height, rgb


def samples(width, height, rgb, pressed):
    # Find the button without assuming a window position, toolbar height
    # or device scale. Ignore text, antialiased edges and the pointer.
    button = bytes.fromhex('f0b020' if pressed else 'd82850')
    rows = []
    stride = 3 * width
    for y in range(height):
        left = rgb.find(button * 20, y * stride, (y + 1) * stride)
        if left != -1:
            rows.append((y, (left % stride) // 3))
    if not rows:
        raise ValueError('No solid ' + ('yellow' if pressed else 'red') + ' button on screen')
    x = min(left for _, left in rows)
    top = rows[0][0]
    scale = (rows[-1][0] - top + 1) / 60
    # CSS pixel centres inside the button, SVG, canvas, its translated
    # stripe, the clipped area, and the tile that moved after hit testing.
    left, right = ('304060', '006080') if pressed else ('006080', '304060')
    overlay = 'f8c858' if pressed else '888868'
    for dx, dy, color in [(25, 20, button.hex()), (150, 30, '1464c8'), (50, 90, '18ac60'),
                          (95, 90, 'e08040'), (105, 90, 'ffffff'), (150, 90, '9030c0'), (195, 90, '9030c0'),
                          (10, 150, left), (50, 150, 'dda030'), (90, 150, right),
                          (105, 150, '184878'), (120, 150, overlay), (180, 150, overlay), (195, 150, '184878')]:
        px, py = x + round(dx * scale), top + round(dy * scale)
        offset = py * stride + px * 3
        actual = rgb[offset:offset + 3]
        if px >= width or py >= height or any(abs(a - b) > 4 for a, b in zip(actual, bytes.fromhex(color))):
            raise ValueError(f'At ({px}, {py}) expected #{color}, saw #{actual.hex()}')
    return x + round(50 * scale), top + round(30 * scale)


def check(capture, activate):
    for pressed in (False, True):
        deadline = time.monotonic() + 15
        while True:
            width, height, rgb = capture()
            try:
                x, y = samples(width, height, rgb, pressed)
                break
            except ValueError:
                # The page can have reported before its frame was presented.
                if time.monotonic() >= deadline:
                    raise
                time.sleep(0.25)
        if not pressed:
            activate(x, y, width, height)
    print('PASS displayed pixels and repaint after activation', flush=True)
