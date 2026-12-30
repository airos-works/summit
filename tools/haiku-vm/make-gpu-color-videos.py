#!/usr/bin/env python3
"""Make colour grids for video-planes.html?grid&file=...

Each resolution uses the same I420 samples for every signal. Require that
FFmpeg can decode those patch centres back exactly, so a codec error cannot
pass as a compositor error. Requires libx264 and libx265.
"""

import argparse
import itertools
import os
from pathlib import Path
import subprocess


def frame(width, height):
    # The same levels and chroma pairs as the VideoFrame generator.
    levels = (0, 15, 16, 17, 32, 64, 96, 128, 160, 192, 224, 234, 235, 236, 240, 255)
    chroma = ((128, 80, 176, 128, 128, 64, 192, 112),
              (128, 128, 128, 80, 176, 160, 96, 144))
    pixels = bytes(levels[x * 16 // width] for x in range(width)) * height
    for plane in chroma:
        pixels += b''.join(bytes([plane[y * 8 // (height // 2)]]) * (width // 2)
                           for y in range(height // 2))
    return pixels


def make(directory, size, codec, full, matrix, frames=120):
    width, height = size
    output = directory / f"{codec}-{height}-{'full' if full else 'limited'}-{matrix}.mp4"
    pixels = frame(width, height)
    signal = ['-color_range', 'pc' if full else 'tv', '-colorspace', 'bt709' if matrix == 709 else 'smpte170m',
              '-color_primaries', 'bt709', '-color_trc', 'bt709']
    if codec == 'avc':
        encoder = ['-c:v', 'libx264', '-threads', '3', '-preset', 'veryfast', '-profile:v', 'high',
                   '-g', '30', '-bf', '0']
    else:
        encoder = ['-c:v', 'libx265', '-preset', 'ultrafast', '-x265-params',
                   'log-level=error:pools=3:frame-threads=2:repeat-headers=1', '-tag:v', 'hvc1']
    ffmpeg = [os.environ.get('FFMPEG', 'ffmpeg'), '-nostdin', '-loglevel', 'error']
    subprocess.run([*ffmpeg, '-n', '-f', 'rawvideo', '-pix_fmt', 'yuv420p', '-s', f'{width}x{height}',
                    '-r', '30', *signal, '-i', 'pipe:0', '-an',
                    '-vf', f'loop=loop={frames - 1}:size=1:start=0,setpts=N/30/TB', '-frames:v', str(frames),
                    *encoder, '-qp', '1', *signal, '-movflags', '+faststart', output], input=pixels, check=True)
    data = subprocess.check_output([*ffmpeg, '-i', output, '-frames:v', '1', '-f', 'rawvideo', 'pipe:1'])
    if len(data) != len(pixels):
        raise SystemExit(f'{output}: unexpected decoded frame size')
    for row, col in itertools.product(range(8), range(16)):
        x, y = (2 * col + 1) * width // 32, (2 * row + 1) * height // 16
        cb = width * height + (y // 2) * (width // 2) + x // 2
        for index in (y * width + x, cb, cb + width * height // 4):
            if data[index] != pixels[index]:
                raise SystemExit(f'{output}: patch {col}, {row} changed during encoding')
    # Feed the same bitstream through the Media Source player.
    fragmented = directory / ('mse-' + output.name)
    subprocess.run([*ffmpeg, '-n', '-i', output, '-an', '-c:v', 'copy',
                    '-movflags', '+frag_keyframe+empty_moov+default_base_moof', fragmented], check=True)
    for path in (output, fragmented):
        print(f'video-planes.html?grid&file={path.name}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    directory = parser.parse_args().output
    directory.mkdir(parents=True, exist_ok=True)
    for case in itertools.product(((640, 480), (1280, 720)), ('avc', 'hevc'), (False, True), (601, 709)):
        make(directory, *case)
    # Leave enough time to sample CPU use at steady state without seeking.
    make(directory, (1920, 1080), 'avc', True, 601, frames=480)
