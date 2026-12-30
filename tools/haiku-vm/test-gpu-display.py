#!/usr/bin/env python3
"""Check the first page of a fresh air/OS Summit process (#475).

Serve tests/fixtures/gpu/deferred-display.html and start Summit with that
URL, --testing, SUMMIT_GPU_PROCESS_COMPOSITING=1 and SUMMIT_GPU_DISPLAY_TRACE=1.
Set MCP_URL and MCP_TOKEN for Summit. Requires Pillow and a window wide
enough for all three rectangles at the default zoom.

Add --require-renderer PREFIX to check the remote compositor's GL renderer
before testing. Compare a prefix because the Zink renderer name includes
the underlying GPU model. Use a fresh process for each driver. With
--frame-wait software the prefix checks the initial hardware renderer.

For --no-gpu-devices also set SUMMIT_TEAM_RESTRICTIONS=test,
SUMMIT_TEST_WEB_NO_GPU=1, SUMMIT_HARDWARE_VIDEO=0 and SUMMIT_CANVAS_ACCELERATION=0.
Use it alone for the three rectangles or alongside another fixture check.
The remote canvas experiment can also run it with SUMMIT_CANVAS_ACCELERATION=1.

For --measure-display webgl or webgpu, open the corresponding
tools/bench/pages/webgl-display.html or webgpu-display.html in a fresh
instance. Use localhost or HTTPS and SUMMIT_WEBGPU=1 for WebGPU.
After two seconds to warm up, print a single JSON record on stdout.
The page counts draws. The view counts frames delivered to its window.
CPU covers the web and GPU processes, in percent of one core.

For --raster-loss use tests/fixtures/gpu/canvas-recovery.html and
SUMMIT_CANVAS_RASTER_LOSE_AFTER=40. For --still-canvas use the same forced
reset with tests/fixtures/canvas-still-loss.html and SUMMIT_KEEP_STILL_CANVASES=1.
To cover a CPU canvas with its own display layer, add --require-cpu-layer
to --raster-loss with SUMMIT_CANVAS_CPU_LAYER=1 and SUMMIT_CANVAS_READ_LOG=1.

For --read-reset use tests/fixtures/gpu/canvas-read-reset.html?reset
with SUMMIT_CANVAS_RASTER_LOSE_AFTER=20 and SUMMIT_FINGERPRINTING_PROTECTION=0.
For --worker-gpu, use tests/fixtures/gpu/worker-gpu.html in a view at
least 720 × 320 CSS pixels. Use ?webgpu from localhost or HTTPS for WebGPU.
Repeat with ?stop, ?hidden&stop and ?busy. For live workers, terminate the
GPU process once, then use --after-gpu-restart. Disable fingerprinting
protection for the pixel checks. Set SUMMIT_GPU_DISPLAY_TRACE=1 for
--require-worker-bitmap.
For --worker-held, open tests/fixtures/gpu/worker-held.html, also with
?close, ?resize&close, ?v1&resize or ?stop. Use a view at least 720 by
200 CSS pixels. For ?idle wait a second after "Awaiting read", terminate
just the test GPU process and use --after-gpu-restart. To check retained
textures, use --require-shared-texture with SUMMIT_WEBGL_SHARED_IMAGE=1,
SUMMIT_WORKER_WEBGL_TEXTURE=1 and SUMMIT_GPU_DISPLAY_TRACE=1.
With ?single or ?single&delay the worker draws once more after a read.
Add &2d for a 2D canvas, &large for 1080p. Use ?2d&stop&idle for the
picture left by an exited worker. Try ?exit&idle to have the worker
close itself. For both cases also end the GPU process as soon as
"Awaiting read" appears. A live remote 2D canvas can check context loss
with ?2d&idle&reset or ?2d&idle&redraw. With the remote canvas experiment,
SUMMIT_WORKER_CANVAS_TEXTURE=1 and display tracing, add --require-shared-texture.
For --worker-many, use tests/fixtures/gpu/worker-many.html in a view at
least 900 by 486 CSS pixels. Repeat with ?width=1619 and ?width=2051.
Add &contexts=2d or &contexts=mixed to include worker 2D canvases.
For --video-planes, serve tests/fixtures/gpu/video-planes.html over HTTPS
or localhost. Use a view at least 800 by 480 CSS pixels. Pass a PNG path
to --save-video for the control or --compare-video to check the same
fixture, scale and driver with the compositor in the GPU process.
For generated video add ?grid to check the displayed RGB values against
the signal. Combine with &nv12, &full, &even, &1080p, &2160p, &bt601 or &bt709.
For ?file= clips, use --require-video-format NV12 to reject an RGB
fallback. Use --require-video-decoder TEXT to check the decoder name.
For the clips from make-gpu-color-videos.py, add &grid to the URL to
verify all 128 patches against the range and matrix in the filename.
For --worker-canvas use tests/fixtures/gpu/worker-placeholder.html. Repeat
with ?small and ?cpu for the smaller and CPU canvases. Add &busy to
hold up the page while the worker draws.

For --webgl-packing, open tests/fixtures/webgl-packing.html. Start a fresh
instance with SUMMIT_GPU_DISPLAY_TRACE=1 for --require-bitmap-conversion.
For --webgl-colors, open tests/fixtures/gpu/webgl-color-grid.html in a
view at least 1024 by 512 CSS pixels. The two canvases
require WebGL 2. Use SUMMIT_GPU_DISPLAY_TRACE=1 for --require-bitmap-conversion.
For --webgl-edges, use the same page with ?edges to check filtering of
transparent pixels. Both checks can also use --require-shared-texture.
For --webgpu-pixels, serve tests/fixtures/gpu/webgpu-pixels.html from
localhost or HTTPS. Enable WebGPU and disable fingerprinting protection
for the exact comparisons against the 2D readback of each format.
For --webgpu-usage, use those settings with webgpu-usage.html to check
the declared texture usage, copies, bindings and presentation. Repeat
with ?worker for OffscreenCanvas.
For --webgpu-reset, serve tests/fixtures/gpu/webgpu-reset.html from
localhost or HTTPS. Set SUMMIT_WEBGPU=1 and SUMMIT_FINGERPRINTING_PROTECTION=0
in a fresh test profile. Use a 768 by 170 CSS pixel view or larger. Repeat
with ?worker for OffscreenCanvas transfers and retained bitmaps.
For --webgpu-history, serve tests/fixtures/gpu/webgpu-history.html from
localhost or HTTPS with SUMMIT_WEBGPU=1 and SUMMIT_FINGERPRINTING_PROTECTION=0
in a fresh test profile. Use a view at least 780 by 341 CSS pixels.
Repeat with ?immediate, ?worker and ?hold. Also add translucent to vary
the alpha of live and saved images. For ?hold end the GPU process
after "Holding pictures" and run with --after-gpu-restart. With remote
compositing, SUMMIT_WEBGPU_REUSE_BITMAP=1 and SUMMIT_GPU_DISPLAY_TRACE=1,
use --require-reused-bitmap to verify reuse in a fresh process. Add
--require-reused-mapping to check the web process kept its read-only mapping.
Use --webgl-history with the same fixture and ?gl for WebGL 2, or
?gl&webgl1. Add worker, immediate, straight, opaque or hold as needed.
Use SUMMIT_WEBGL_REUSE_BITMAP=1 and --require-reused-bitmap to verify
WebGL bitmap reuse with SUMMIT_WEBGL_SHARED_IMAGE=0. Use
--require-reused-mapping to check the read-only mapping as well.
For --webgpu-frames, serve tests/fixtures/gpu/webgpu-frames.html from
localhost or HTTPS and enable SUMMIT_WEBGPU=1. Add ?mixed to include
WebGL in the same GPU process. Use a viewport at least 768 by 384. After
terminating the GPU process, repeat with --after-gpu-restart in the same
tab. Use SUMMIT_GPU_DISPLAY_TRACE=1 for --require-bitmap-conversion.
Also use SUMMIT_GPU_PROCESS_COMPOSITING=1 for --require-webgpu-identifier.
Use ?reuse and --require-async-webgpu with remote compositing or with
SUMMIT_WEBGPU_ASYNC_DISPLAY=1. Use =0 for the synchronous control.
Add &immediate to read every canvas both before and after presentation.
For --webgl-retained, open tests/fixtures/gpu/webgl-retained.html in a
view at least 768 by 288 CSS pixels. After the first check, leave the
page idle for a second, terminate just that instance's GPU process and
repeat with --after-gpu-restart.
For --webgl-frames, open tests/fixtures/gpu/webgl-frames.html in a fresh
window at least 480 by 303. Both WebGL frame fixtures require WebGL 2.
For --require-shared-texture, also set SUMMIT_GPU_DISPLAY_TRACE=1,
SUMMIT_GPU_PROCESS_COMPOSITING=1 and SUMMIT_WEBGL_SHARED_IMAGE=1.
For --tiny-canvases, use tests/fixtures/gpu/tiny-grid.html (optionally
with ?identity) and a view at least 960 by 512 CSS pixels. To check the
layer limit add --require-layer-budget, SUMMIT_GPU_PROCESS_COMPOSITING=1,
SUMMIT_CANVAS_SMALL_CPU_LAYER=2 and SUMMIT_CANVAS_READ_LOG=1.

For --small-canvas, open tests/fixtures/gpu/small-grid.html with
SUMMIT_CANVAS_SMALL_CPU_LAYER=1 and SUMMIT_CANVAS_READ_LOG=1. Make the
view at least 920 by 520 CSS pixels.
For --read-frames open tests/fixtures/gpu/canvas-read-frames.html in a
fresh process with SUMMIT_CANVAS_READ_LOG=1 and accelerated canvases.
Keep the window visible for 1,020 frames (17 seconds at 60 Hz). Repeat
with ?worker for a dedicated worker. Add --require-cpu-layer to this
or --whole-reads to check the display layer after each move. Workers
must never allocate an HTML canvas layer.
For --whole-reads open tests/fixtures/gpu/canvas-whole-reads.html in a
fresh process with SUMMIT_CANVAS_READ_LOG=1, accelerated canvases and
the default canvas noise protection.
For --readback-rects, open tests/fixtures/gpu/readback-rects.html with
SUMMIT_GPU_PROCESS_COMPOSITING=1 and SUMMIT_GPU_PROCESS_DIRECT_PRESENT=0.
Use a view at least 864 × 420 CSS pixels. With SUMMIT_GPU_DISPLAY_TRACE=1
add --require-strided-read for direct reads into the destination rows.
For --svg-text, open tests/windows/svg-text.html with a viewport at
least 520 by 320 CSS pixels to check SVG and HTML text in an image
also used as a canvas pattern.
For --frame-wait, open tests/fixtures/gpu/frame-wait.html with remote
compositing and SUMMIT_GPU_DISPLAY_TRACE=1. Wait for Timing frames.
Pause only the test GPU process for 7 seconds and resume it, then use
--frame-wait pause. Repeat on a fresh profile for 25 seconds with
--frame-wait restart. Repeat with ?cpu or ?v1. For ?gpu, enable
SUMMIT_WEBGPU=1 and serve from localhost or HTTPS. Try &solo to
animate just the canvas. With &resize, let the picture stop moving.
Pause the GPU process and resize the window once during the pause.
Keep at least 610 by 236 CSS pixels. With the remote canvas experiment, use ?2d
for an accelerated canvas. Each run needs a fresh test instance.
For --frame-wait software, enable SUMMIT_GPU_PROCESS_SOFTWARE_RETRY=1,
SUMMIT_TEST_GPU_COMPOSITOR_LOSS_AFTER_FRAMES=50 and
SUMMIT_TEST_GPU_COMPOSITOR_LOSS_MODE=hardware. Start the same visible
page on a hardware driver and leave it drawing. Omit &resize.
For --frame-transport, open tests/fixtures/gpu/frame-transport.html?check
in a view at least 630 by 470 CSS pixels. With remote compositing and
SUMMIT_GPU_DISPLAY_TRACE=1, add --require-frame-stream. Repeat in
the same tab after restarting just the GPU process.
For --transform-paint, open tests/fixtures/gpu/transform-paint.html in a
view at least 768 by 352. With SUMMIT_GPU_DISPLAY_TRACE=1 add
--require-transform-pause to check that promotion pauses and resumes.
For --tile-edges, open tests/fixtures/gpu/tile-edges.html in a view at
least 768 × 384 CSS pixels. With SUMMIT_GPU_DISPLAY_TRACE=1, add
--require-combined-upload to check that the edge pixels travelled with the tile.
For --empty-tiles, open tests/fixtures/gpu/tile-clear.html with
SUMMIT_GPU_PROCESS_COMPOSITING=1, SUMMIT_CANVAS_CPU_LAYER=0 and
SUMMIT_EMPTY_TILE_TRACE=1. Use a view at least 864 by 512.
For --tiles, open tests/fixtures/gpu/tile-reuse.html with
SUMMIT_GPU_PROCESS_COMPOSITING=1. Use a viewport at least 864 x 384.
For --cpu-canvas use tests/fixtures/gpu/cpu-presentation.html with
SUMMIT_CANVAS_READ_LOG=1 and SUMMIT_GPU_PROCESS_COMPOSITING=1.
"""
import argparse
import base64
import io
import json
import math
import os
import re
from pathlib import Path
import sys
import time
from urllib.parse import parse_qs, urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'interop2026'))
from mcp import Client, text_of


def video_grid_signal(params):
    if 'file' in params:
        match = re.fullmatch(r'(?:mse-)?(?:(?:avc|hevc)-(?:480|720)|avc-1080)-(full|limited)-(601|709)\.mp4', params['file'][0])
        if not match:
            raise SystemExit('Use a clip from make-gpu-color-videos.py with ?grid&file=')
        return match[1] == 'full', match[2] == '709'
    hd = any(key in params for key in ('even', '1080p', '2160p'))
    return 'full' in params, 'bt709' in params or (hd and 'bt601' not in params)


def check_video_grid(picture, params):
    # video-planes.html fills 752 x 426 CSS pixels centred in an 800 x
    # 480 box. Sample inside each patch, away from chroma interpolation.
    luma = (0, 15, 16, 17, 32, 64, 96, 128, 160, 192, 224, 234, 235, 236, 240, 255)
    chroma = ((128, 128), (80, 128), (176, 128), (128, 80),
              (128, 176), (64, 160), (192, 96), (112, 144))
    full, hd = video_grid_signal(params)
    kr, kb = (0.2126, 0.0722) if hd else (0.299, 0.114)
    scale = 1 if full else 255 / 224
    for row, (cb, cr) in enumerate(chroma):
        y = round((27 + (row + 0.5) * 426 / len(chroma)) * picture.height / 480)
        for col, level in enumerate(luma):
            x = round((24 + (col + 0.5) * 752 / len(luma)) * picture.width / 800)
            grey = level if full else (level - 16) * 255 / 219
            red = grey + (cr - 128) * scale * 2 * (1 - kr)
            blue = grey + (cb - 128) * scale * 2 * (1 - kb)
            green = (grey - kr * red - kb * blue) / (1 - kr - kb)
            expected = tuple(max(0, min(255, round(c))) for c in (red, green, blue))
            actual = picture.getpixel((x, y))
            if any(abs(a - b) > 1 for a, b in zip(actual, expected)):
                raise SystemExit(f'Video patch YCbCr {level, cb, cr} gave RGB {actual}, expected {expected}')
    print('Verified all 128 video colour patches')


def check_video_player(page, report, pixel_format, decoder):
    players = [element.get('player') for process in report.get('processes', [])
               if process.get('team') == page['webProcess']
               for element in process.get('media', {}).get('elements', [])
               if element.get('document') == page['url'] and element.get('kind') == 'video'
               and element.get('connected')]
    if len(players) != 1 or not isinstance(players[0], dict):
        raise SystemExit('Expected one connected video player in the selected fixture')
    player = players[0]
    filename = parse_qs(urlsplit(page['url']).query).get('file', [''])[0]
    if filename.startswith('mse-'):
        if player.get('engine') != 'Haiku MSE' or not isinstance(player.get('video'), dict):
            raise SystemExit('Expected a Media Source video player')
        video = player['video']
        actual = video.get('pixelFormat')
        name = video.get('decoder', '')
        frames = video.get('presentedFrames')
    else:
        actual = player.get('pixelFormat')
        name = player.get('videoDecoder', '')
        frames = player.get('decodedFrames')
    if not actual or not name or not frames:
        raise SystemExit('Missing decoder details or decoded frames for this video')
    if pixel_format and actual != pixel_format:
        raise SystemExit(f'Expected video format {pixel_format}, saw {actual} from {name}')
    if decoder and decoder.casefold() not in name.casefold():
        raise SystemExit(f'Expected video decoder containing {decoder!r}, saw {name}')
    print(f'Video decoder {name} produced {actual}')


def check(options):
    fixture = 'deferred-display.html'
    if options.measure_display:
        fixture = options.measure_display + '-display.html'
    elif options.still_canvas:
        fixture = 'canvas-still-loss.html'
    elif options.raster_loss:
        fixture = 'canvas-recovery.html'
    elif options.read_reset:
        fixture = 'canvas-read-reset.html'
    elif options.worker_many:
        fixture = 'worker-many.html'
    elif options.worker_gpu:
        fixture = 'worker-gpu.html'
    elif options.worker_held:
        fixture = 'worker-held.html'
    elif options.video_planes:
        fixture = 'video-planes.html'
    elif options.worker_canvas:
        fixture = 'worker-placeholder.html'
    elif options.webgpu_pixels:
        fixture = 'webgpu-pixels.html'
    elif options.webgpu_usage:
        fixture = 'webgpu-usage.html'
    elif options.webgpu_reset:
        fixture = 'webgpu-reset.html'
    elif options.webgpu_history or options.webgl_history:
        fixture = 'webgpu-history.html'
    elif options.webgpu_frames:
        fixture = 'webgpu-frames.html'
    elif options.webgl_retained:
        fixture = 'webgl-retained.html'
    elif options.webgl_frames:
        fixture = 'webgl-frames.html'
    elif options.webgl_colors or options.webgl_edges:
        fixture = 'webgl-color-grid.html'
    elif options.webgl_packing:
        fixture = 'webgl-packing.html'
    elif options.tiny_canvases:
        fixture = 'tiny-grid.html'
    elif options.small_canvas:
        fixture = 'small-grid.html'
    elif options.read_frames:
        fixture = 'canvas-read-frames.html'
    elif options.whole_reads:
        fixture = 'canvas-whole-reads.html'
    elif options.readback_rects:
        fixture = 'readback-rects.html'
    elif options.svg_text:
        fixture = 'svg-text.html'
    elif options.frame_wait:
        fixture = 'frame-wait.html'
    elif options.frame_transport:
        fixture = 'frame-transport.html'
    elif options.transform_paint:
        fixture = 'transform-paint.html'
    elif options.tile_edges:
        fixture = 'tile-edges.html'
    elif options.empty_tiles:
        fixture = 'tile-clear.html'
    elif options.tiles:
        fixture = 'tile-reuse.html'
    elif options.cpu_canvas:
        fixture = 'cpu-presentation.html'
    client = Client(os.environ['MCP_URL'], os.environ['MCP_TOKEN']).init()

    def call(tool, **args):
        result = client.call(tool, args, timeout=20)
        if result.get('isError'):
            raise SystemExit(text_of(result))
        return result

    def compositor_renderers():
        marker = 'Summit GPU compositor: GL renderer '
        trace = text_of(call('logs', filter=marker))
        return [line.split(marker, 1)[1].strip() for line in trace.splitlines() if marker in line]

    status = sys.stderr if options.measure_display else sys.stdout
    if options.require_renderer:
        deadline = time.monotonic() + 5
        while not (renderers := compositor_renderers()):
            if time.monotonic() >= deadline:
                raise SystemExit('Missing GPU compositor renderer trace. Set SUMMIT_GPU_DISPLAY_TRACE=1')
            time.sleep(0.1)
        expected = options.require_renderer.strip().casefold()
        names = renderers[:1] if options.frame_wait == 'software' else renderers
        if any(not name.casefold().startswith(expected) for name in names):
            raise SystemExit(f'Expected compositor renderer prefix {options.require_renderer!r}, saw {renderers}')
        print(f'GPU compositor uses {names[0]}', file=status)

    def check_canvas_moves(page, first, last, expected):
        trace = text_of(call('logs', filter='is drawn on the CPU now'))
        if options.require_cpu_layer:
            worker = 'worker' in parse_qs(urlsplit(page['url']).query, keep_blank_values=True)
            layers = text_of(call('logs', filter='a CPU canvas of'))
        for width in range(first, last + 1):
            message = f'a canvas of {width} x 480 that is read often is drawn on the CPU now'
            count = trace.count(message)
            if count != int(width in expected):
                raise SystemExit(f'Expected {int(width in expected)} moves for {width} x 480, saw {count}')
            if options.require_cpu_layer:
                message = f'a CPU canvas of {width} x 480 has its own layer'
                wanted = width in expected and not worker
                if (message in layers) != wanted:
                    raise SystemExit(f'Unexpected layer choice for {width} x 480, expected layer={wanted}')

    restricted = set()

    def checked_tab(tab):
        if not options.no_gpu_devices:
            return tab
        team = tab['webProcess']
        check_display(team, 0)
        if team not in restricted:
            # A spare can pass the same test. Check the page's own team
            # and require a graphics node even on a system with decoders.
            prefix = f'Summit team restrictions: web process {team}: '
            trace = text_of(call('logs', filter=prefix))
            graphics = ('/dev/dri/', '/dev/graphics/', '/dev/nvidia')
            denied = any(prefix + 'ok: cannot open ' + path in trace for path in graphics)
            passed = any(prefix + 'passed (' in line and ' checks, 0 failed)' in line
                         for line in trace.splitlines())
            if not denied or not passed or prefix + 'FAILED' in trace:
                raise SystemExit(f'Missing a successful graphics device denial test for {team}')
            restricted.add(team)
            print(f'Web process {team} passed the graphics device denial test', file=status)
        return tab

    def wait_for(title, expected, stripes=None, native_grid=False):
        titles = (title,) if isinstance(title, str) else title
        deadline = time.monotonic() + (90 if options.read_frames else 25)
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
            if tab['title'] in titles and not tab['loading']:
                if expected is None:
                    return checked_tab(tab)
                if native_grid and (tab['view']['width'] < 1024 or tab['view']['height'] < 512):
                    raise SystemExit('Use a viewport at least 1024 by 512 CSS pixels')
                from PIL import Image
                limit = 0 if stripes is not None or native_grid else 1600
                frame = call('page_frame', tab=tab['id'], max_width=limit)['content'][0]
                image = Image.open(io.BytesIO(base64.b64decode(frame['data']))).convert('RGB')
                scale = image.width / tab['view']['width']
                offset = 0.5 if native_grid else 0
                actual = [image.getpixel((round(x * scale - offset), round(y * scale - offset)))
                          for x, y in positions]
                if options.svg_text:
                    # Check both the pale image and dark ink in each line.
                    # Exclude the border and the other row, even at a
                    # fractional device scale or with font substitution.
                    for top in (53, 183):
                        for start, end in ((4, 47), (52, 103)):
                            rect = (5, top + start, 440, top + end)
                            line = image.crop(tuple(round(v * scale) for v in rect))
                            ink = sum(line.convert('L').histogram()[:128])
                            actual.append(80 <= ink < line.width * line.height // 2)
                if options.webgl_edges:
                    # Both halves must contain red. Only the opaque canvas
                    # should show the green of fully transparent texels.
                    actual = []
                    for left in (12, 463):
                        bounds = (left, 15, left + 426, 424)
                        area = image.crop(tuple(round(v * scale) for v in bounds))
                        actual.extend(maximum > 0 for _, maximum in area.getextrema()[:2])
                if stripes is not None:
                    # A one-pixel blue and white pattern should still have
                    # exactly those two colours when the CSS scales it up.
                    left = round((240 * stripes + 30) * scale)
                    right = round((240 * stripes + 210) * scale)
                    row = image.crop((left, 80, right, 81))
                    colors = row.getcolors()
                    if not colors or {rgb for count, rgb in colors} != {(0, 0, 255), (255, 255, 255)}:
                        actual.append('blurred or missing stripes')
                if actual == expected:
                    return checked_tab(tab)
            time.sleep(0.2)
        if native_grid and not options.webgl_edges:
            for position, wanted, got in zip(positions, expected, actual):
                if wanted != got:
                    raise SystemExit(f'At {position} expected {wanted}, got {got}')
            raise SystemExit(f'Expected {title}, got {tab["title"]}')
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
        report = json.loads(text_of(call('engine_report', team=team, topics=['compositor'])))
        fields = ['glRenderer', 'glVendor', 'glVersion']
        details = [report['compositor'][key] for key in fields]
        if count and not all(details):
            raise SystemExit(f'Missing GL details after opening the local display in {team}: {details}')
        if not count and any(details):
            raise SystemExit(f'Unexpected local renderer in {team}: {details}')

    def check_reset():
        marker = "marking the raster thread's GL context lost"
        if marker not in text_of(call('logs', filter=marker)):
            raise SystemExit('Missing the forced raster context loss')

    def check_reuse(api):
        if options.require_reused_bitmap or options.require_reused_mapping:
            marker = f'Summit {api}: reused a released display bitmap'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit(f'No {api} display bitmap was reused')
        if options.require_reused_mapping:
            marker = f'Summit {api}: kept the read-only display mapping'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit(f'No {api} display mapping was reused')

    if options.measure_display:
        api = 'WebGL' if options.measure_display == 'webgl' else 'WebGPU'
        title = 'WebGL display throughput' if api == 'WebGL' else 'Running'
        seconds = options.seconds or 5
        page = wait_for(title, None)
        if page['view']['hidden']:
            raise SystemExit('Keep the test tab visible')

        def gpu_team():
            info = json.loads(text_of(call('summit_info')))
            teams = [p['team'] for p in info['processes'] if p['role'] == 'gpu']
            if len(teams) != 1:
                raise SystemExit('Expected a single GPU process')
            return teams[0]

        def evaluate(expression):
            reply = call('evaluate', tab=page['id'], expression=expression)
            return json.loads(text_of(reply)).get('value')

        time.sleep(2)
        web, gpu = page['webProcess'], gpu_team()
        if evaluate('begin()') != 1:
            raise SystemExit('The display benchmark did not start')
        sample = json.loads(text_of(call('processes', sample_ms=1000 * seconds)))
        result = evaluate('measurement()')
        # The worker can draw faster than the compositor presents. Ask
        # for the full sample window instead of tabs' last second.
        view = json.loads(text_of(call('frame_stats', tab=page['id'], seconds=seconds)))['frames']
        shown = wait_for(title, None)
        if gpu_team() != gpu or any(page[key] != shown[key] for key in ('id', 'webProcess', 'url', 'view')):
            raise SystemExit('The tab, view or a process changed during the sample')
        if (not isinstance(result, dict) or result.get('lost') is not False
                or not all(type(result.get(key)) in (int, float) and math.isfinite(result[key])
                           and result[key] > 0 for key in ('frames', 'fps', 'elapsed', 'width', 'height'))):
            raise SystemExit('Missing canvas frames or a lost context')
        if not view.get('frames'):
            raise SystemExit('No frames delivered to the view')
        if view['frames'] >= 1024:
            raise SystemExit('Full frame history. Try a shorter sample')
        if (sample.get('sampleMs') != seconds * 1000 or view.get('windowSeconds') != seconds
                or not seconds - 0.1 <= result['elapsed'] <= seconds + 1
                or not math.isclose(result['frames'], result['fps'] * result['elapsed'])
                or not math.isclose(view['frames'], view['fps'] * seconds)):
            raise SystemExit('Inconsistent measurement intervals')
        cpu = {p['team']: round(100 * p['cores'], 1) for p in sample['processes']}
        if web not in cpu or gpu not in cpu:
            raise SystemExit('Missing web or GPU process CPU sample')
        total = round(cpu[web] + cpu[gpu], 1)
        check_reuse(api)
        if options.require_renderer:
            if set(compositor_renderers()) != {names[0]}:
                raise SystemExit('The compositor renderer changed during the sample')
            result['renderer'] = names[0]
        print(json.dumps(dict(result, api=api, query=urlsplit(page['url']).query,
                              viewFrames=view['frames'], viewFps=view['fps'],
                              viewGapP95Ms=view.get('gapP95Ms'), webPercent=cpu[web],
                              gpuPercent=cpu[gpu], totalPercent=total,
                              cpuMsPerFrame=round(10 * total / result['fps'], 2),
                              cpuMsPerViewFrame=round(10 * total / view['fps'], 2)), allow_nan=False))
        return

    red = (255, 0, 0)
    if options.read_reset:
        positions = [(32, 32), (250, 120), (490, 249)]
        page = wait_for('PASS', [red] * len(positions))
        check_reset()
        print(f"Web process {page['webProcess']} cleared the interrupted read and drew after restoration")
        return
    if options.still_canvas:
        positions = [(80, 62), (320, 62), (80, 300), (320, 300)]
        page = wait_for('PASS', [red] * len(positions))
        check_reset()
        print(f"Web process {page['webProcess']} displayed the retained canvas after the reset")
        return

    positions = [(80, 62), (320, 62), (560, 62)]
    green, blue, background, yellow = (0, 255, 0), (0, 0, 255), (17, 34, 51), (255, 255, 0)
    if options.worker_held:
        if options.after_gpu_restart:
            held = wait_for('Awaiting read', None)
            call('evaluate', tab=held['id'], expression='readHeld()')
        page = wait_for('PASS', None)
        if options.after_gpu_restart and (held['id'], held['webProcess']) != (page['id'], page['webProcess']):
            raise SystemExit('The tab or web process changed during the first read')
        if page['view']['width'] < 720 or page['view']['height'] < 200:
            raise SystemExit('Use a viewport at least 720 by 200 CSS pixels')
        params = parse_qs(urlsplit(page['url']).query, keep_blank_values=True)
        if 'reset' in params:
            serial = 0
        elif 'single' in params or 'redraw' in params:
            serial = 18
        elif 'stop' in params or 'exit' in params or 'idle' in params:
            serial = 17
        else:
            serial = 27
        colors = [(serial * 31 & 255, serial * 83 & 255, 212), (35, 220, serial)] if serial else [(0, 0, 0)] * 2
        positions = [(left + x, y) for left in (0, 360) for y in (50, 150) for x in (38, 217, 318)]
        shown = wait_for('PASS', [color for color in colors for _ in range(3)] * 2)
        if (shown['id'], shown['webProcess']) != (page['id'], page['webProcess']):
            raise SystemExit('The tab or web process changed')
        if options.require_shared_texture:
            if '2d' in params:
                marker = 'retained a worker 2D canvas texture'
                if marker not in text_of(call('logs', filter=marker)):
                    raise SystemExit('Missing the retained worker 2D texture')
            else:
                logs = text_of(call('logs', filter='Summit WebGL:'))
                if 'retained a worker texture' not in logs or 'copied a shared GL texture' not in logs:
                    raise SystemExit('Missing the worker texture or its import by the compositor')
            if options.after_gpu_restart and ('exit' in params or 'stop' in params):
                marker = 'copied an exact worker frame to the placeholder'
                if marker not in text_of(call('logs', filter=marker)):
                    raise SystemExit('Missing the snapshot of the final worker texture')
        print(f"Web process {page['webProcess']} displayed worker frame {serial} and its exact copy")
        return
    if options.video_planes:
        from PIL import Image, ImageChops
        page = wait_for('Playing', None)
        if page['view']['width'] < 800 or page['view']['height'] < 480:
            raise SystemExit('Use a viewport at least 800 by 480 CSS pixels')
        params = parse_qs(urlsplit(page['url']).query, keep_blank_values=True)
        if options.require_video_format or options.require_video_decoder:
            if 'file' not in params:
                raise SystemExit('Decoder checks need a video-planes.html?file= clip')
            report = json.loads(text_of(call('media', tab=page['id'])))
            check_video_player(page, report, options.require_video_format, options.require_video_decoder)
        pictures = []
        for phase in range(3):
            call('evaluate', tab=page['id'], expression=f'showFrame({phase})')
            shown = wait_for(f'Picture {phase}', None)
            if (shown['id'], shown['webProcess']) != (page['id'], page['webProcess']):
                raise SystemExit('The tab or web process changed')
            data = call('page_frame', tab=page['id'], max_width=0)['content'][0]
            image = Image.open(io.BytesIO(base64.b64decode(data['data']))).convert('RGB')
            scale = image.width / shown['view']['width']
            picture = image.crop((0, 0, round(800 * scale), round(480 * scale)))
            if picture.getcolors(32) is not None or (pictures and not ImageChops.difference(pictures[-1], picture).getbbox()):
                raise SystemExit(f'Missing video or transform in picture {phase}')
            if not phase and 'grid' in params:
                check_video_grid(picture, params)
            pictures.append(picture)
        call('evaluate', tab=page['id'], expression='showFrame(-1)')
        w, h = pictures[0].size
        strip = Image.new('RGB', (w, 3 * h))
        for i, picture in enumerate(pictures):
            strip.paste(picture, (0, i * h))
        if options.save_video:
            strip.save(options.save_video, format='PNG')
        if options.compare_video:
            expected = Image.open(options.compare_video).convert('RGB')
            if expected.size != strip.size:
                raise SystemExit(f'Video reference size {expected.size} differs from {strip.size}')
            bounds = ImageChops.difference(strip, expected).getbbox()
            if bounds:
                raise SystemExit(f'Video pixels changed within {bounds}')
        print(f"Web process {page['webProcess']} displayed all three video transforms")
        return
    if options.webgpu_pixels:
        page = wait_for('PASS', None)
        print(f"Web process {page['webProcess']} verified WebGPU channels with and without row padding")
        return
    if options.webgpu_usage:
        page = wait_for('PASS', None)
        print(f"Web process {page['webProcess']} passed 96 WebGPU texture usage and display checks")
        return
    if options.webgpu_reset:
        page = wait_for(('Red', 'PASS'), None)
        if 'worker' in parse_qs(urlsplit(page['url']).query, keep_blank_values=True):
            if page['title'] != 'PASS':
                raise SystemExit('The worker did not complete its transfers')
            print(f"Web process {page['webProcess']} checked WebGPU worker resets and transfers")
            return
        if page['title'] != 'Red':
            raise SystemExit('Reload webgpu-reset.html to start with the red frame')
        if page['view']['width'] < 768 or page['view']['height'] < 170:
            raise SystemExit('Use a viewport at least 768 by 170 CSS pixels')
        probes = [(6, 6), (121, 6), (64, 64), (6, 121), (121, 121)]
        positions = [(128 * index + x, y) for index in range(6) for x, y in probes]
        background, black = (255, 0, 255), (0, 0, 0)
        cleared = [background, black, background, black, background, background]
        for title, colours in [('Red', [red] * 6), ('Cleared', cleared), ('PASS', [green] * 6)]:
            shown = wait_for(title, [colour for colour in colours for _ in probes])
            if (page['id'], page['webProcess']) != (shown['id'], shown['webProcess']):
                raise SystemExit('The tab or web process changed')
            if title != 'PASS':
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        print(f"Web process {page['webProcess']} displayed six WebGPU canvases before and after reset")
        return
    if options.webgpu_history or options.webgl_history:
        api = 'WebGL' if options.webgl_history else 'WebGPU'
        page = wait_for('Holding pictures' if options.after_gpu_restart else ('PASS', 'Holding pictures'), None)
        if page['title'] == 'Holding pictures':
            if not options.after_gpu_restart:
                raise SystemExit('End the GPU process and repeat the history check with --after-gpu-restart')
            call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        query = parse_qs(urlsplit(page['url']).query, keep_blank_values=True)
        if ('gl' in query) != bool(options.webgl_history):
            raise SystemExit(f'Expected the {api} history fixture')
        worker = 'worker' in query
        colours = None
        if not worker:
            if page['view']['width'] < 780 or page['view']['height'] < 341:
                raise SystemExit('Use a viewport at least 780 by 341 CSS pixels')
            positions, colours = [], []
            for i in range(18):
                frame = 12 * (i // 3) + 5 * (i % 3)
                colour = ((43 * frame + 21) % 256, (37 * frame + 61) % 256, (89 * frame + 82) % 256)
                if 'translucent' in query:
                    opaque = 'opaque' in query if options.webgl_history else frame // 12 % 2
                    factor = 3 if opaque else 1 + frame % 3
                    colour = tuple(channel // 3 * factor for channel in colour)
                for dx in (10, 65, 120):
                    for dy in (13, 40, 66):
                        positions.append((130 * (i % 6) + dx, 101 + 80 * (i // 6) + dy))
                        colours.append(colour)
        shown = wait_for('PASS', colours)
        if (page['id'], page['webProcess']) != (shown['id'], shown['webProcess']):
            raise SystemExit('The tab or web process changed')
        result = json.loads(text_of(call('evaluate', tab=page['id'], expression='window.historyResult')))['value']
        if result != dict(checks=810, images=18, lost=int(options.after_gpu_restart), errors=[]):
            raise SystemExit(f'Unexpected {api} history result {result}')
        check_reuse(api)
        print(f"Web process {page['webProcess']} verified 72 live frames and 18 retained {api} images")
        return
    if options.webgpu_frames:
        positions = [(256 * (i % 3) + x, 128 * (i // 3) + y)
                     for i in range(6) for y in (32, 96) for x in (5, 126, 247)]
        palette = [red, green, blue, yellow, (0, 255, 255), (255, 0, 255)]
        page = wait_for('Lost' if options.after_gpu_restart else 'Frame 0', None)
        previous = page['id'], page['webProcess']
        mixed = 'mixed' in parse_qs(urlsplit(page['url']).query, keep_blank_values=True)
        if mixed:
            positions.extend((256 * i + x, 256 + y)
                             for i in range(3) for y in (32, 96) for x in (5, 126, 247))

        def frame_colors(phase):
            expected = []
            for i in range(6):
                for band in (0, 1):
                    color = palette[(i + phase + band) % len(palette)]
                    if i >= 3:
                        color = tuple(128 if channel else 0 for channel in color)
                    expected.extend([color] * 3)
            if mixed:
                for i in range(3):
                    expected.extend([palette[(i + phase + 3) % len(palette)]] * 6)
            return expected

        if options.after_gpu_restart:
            # Check the retained pixels before asking the page to draw again.
            page = wait_for('Lost', frame_colors(5))
            call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        for phase in range(6):
            page = wait_for(f'Frame {phase}', frame_colors(phase))
            current = page['id'], page['webProcess']
            if previous != current:
                raise SystemExit('The tab or web process changed')
            if phase != 5:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        if options.require_bitmap_conversion or options.require_webgpu_identifier or options.require_async_webgpu:
            logs = text_of(call('logs', filter='Summit WebGPU:'))
            if options.require_bitmap_conversion and 'read the frame directly into a shared bitmap' not in logs:
                raise SystemExit('Missing the direct WebGPU bitmap read')
            if options.require_webgpu_identifier and 'composited the frame by identifier' not in logs:
                raise SystemExit('Missing the WebGPU frame identifier')
            if options.require_async_webgpu and 'asynchronous page display' not in logs:
                raise SystemExit('Missing asynchronous WebGPU display')
        extra = ' alongside WebGL' if mixed else ''
        print(f"Web process {page['webProcess']} presented six frames in all three WebGPU formats{extra}")
        return
    if options.webgl_retained:
        def check_frame(title, number):
            positions.clear()
            expected = []
            for i, marker in enumerate([red, green, blue, yellow, (0, 255, 255), (255, 0, 255)]):
                x, y = (i % 3) * 256, (i // 3) * 144
                positions.append((x + 123, y + 24))
                expected.append(marker)
                for bit in range(8):
                    middle = x + 16 + 32 * bit
                    positions.extend([(middle, y + 72), (middle, y + 120)])
                    one = (number + i * 11) & (1 << bit)
                    expected.extend([red, green] if one else [green, red])
            return wait_for(f'{title} {number}', expected)

        page = check_frame('Restored' if options.after_gpu_restart else 'Frame', 120)
        if options.after_gpu_restart:
            call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
            later = check_frame('Frame', 240)
            if (page['id'], page['webProcess']) != (later['id'], later['webProcess']):
                raise SystemExit('The tab or web process changed')
            print(f"Web process {page['webProcess']} retained WebGL frame 120 and advanced to 240")
        else:
            print(f"Web process {page['webProcess']} displayed frame 120 on all six WebGL canvases")
        return
    if options.webgl_frames:
        positions = [(160 * i + 80, y) for i in range(3) for y in (28, 84)]
        palette = [red, green, blue, yellow]
        previous = None
        for phase in range(6):
            expected = []
            for i in range(3):
                color = palette[(phase + i) % 4]
                if i != 1:
                    color = tuple(128 if channel else 0 for channel in color)
                expected.extend([color, palette[(phase + i + 1) % 4]])
            page = wait_for(f'Frame {phase}', expected)
            current = page['id'], page['webProcess']
            if previous is not None and previous != current:
                raise SystemExit('The tab or web process changed')
            previous = current
            if phase != 5:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        if options.require_shared_texture:
            logs = text_of(call('logs', filter='Summit WebGL:'))
            if 'copied a shared GL texture' not in logs:
                raise SystemExit('Missing the shared WebGL texture import')
            if 'presented a texture without readback' not in logs:
                raise SystemExit('Missing the WebGL frame without bitmap readback')
        print(f"Web process {page['webProcess']} presented six sequences on all three WebGL canvases")
        return
    if options.webgl_colors or options.webgl_edges:
        positions = []
        expected = []
        if options.webgl_edges:
            page = wait_for('Colour edges', [True, True, True, False], native_grid=True)
        else:
            for offset in (0, 512):
                for alpha in range(256):
                    for level in range(256):
                        positions.append((offset + 2 * level + 1, 2 * alpha + 1))
                        color = (level, level ^ 85, 255 - level)
                        expected.append(tuple((v * alpha + 127) // 255 for v in color) if offset else color)
            page = wait_for('Colour grid', expected, native_grid=True)
        if options.require_bitmap_conversion:
            marker = 'read the display buffer into a shared bitmap'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit('Missing the direct WebGL bitmap conversion')
        if options.require_shared_texture:
            logs = text_of(call('logs', filter='Summit WebGL:'))
            if 'premultiplied a shared GL texture' not in logs:
                raise SystemExit('Missing the straight-alpha WebGL texture conversion')
            if 'presented a texture without readback' not in logs:
                raise SystemExit('Missing the WebGL frame without bitmap readback')
        if options.webgl_edges:
            print(f"Web process {page['webProcess']} filtered the straight-alpha texture without colour bleed")
        else:
            print(f"Web process {page['webProcess']} displayed all 131072 opaque and straight-alpha pixels")
        return
    if options.webgl_packing:
        # Odd dimensions, a pixel pack buffer and non-default row length.
        # Check the final on-screen frame in addition to the page's GL state.
        positions = [(60, 101 * i + y) for i in range(3) for y in (24, 75)]
        half_red = (128, 0, 0)
        page = wait_for('PASS', [red, blue, half_red, blue, half_red, blue])
        if options.require_bitmap_conversion:
            marker = 'read the display buffer into a shared bitmap'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit('Missing the single-pass WebGL bitmap conversion')
        print(f"Web process {page['webProcess']} displayed all three alpha modes and kept the pack state")
        return
    if options.tiny_canvases:
        page = wait_for('Tiny 0', None)
        if page['view']['width'] < 960 or page['view']['height'] < 512:
            raise SystemExit('Use a viewport at least 960 by 512 CSS pixels')
        positions = [(44 * (i % 20) + 20, 32 * (i // 20) + 14) for i in range(320)]
        palette = [red, green, blue, yellow]
        for phase in range(7):
            current = wait_for(f'Tiny {phase}', [palette[(i + phase) % 4] for i in range(320)])
            if page['id'] != current['id'] or page['webProcess'] != current['webProcess']:
                raise SystemExit('The tab or web process changed')
            if options.require_layer_budget and phase in (0, 1, 4):
                size, wanted = {0: (50, 0), 1: (50, 256), 4: (128, 64)}[phase]
                marker = f'a CPU canvas of {size} x {size} has its own layer'
                count = text_of(call('logs', filter=marker, limit=1000)).count(marker)
                if count != wanted:
                    raise SystemExit(f'Expected {wanted} layers at {size} by {size}, saw {count}')
            if phase < 6:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        print(f"Web process {page['webProcess']} displayed seven updates to 320 canvases")
        return
    if options.small_canvas:
        positions = [(154 * (i % 6) + x, 104 * (i // 6) + 48)
                     for i in range(30) for x in (24, 75, 126)]
        palette = [red, green, blue, yellow]
        previous = None
        for phase in range(4):
            expected = []
            for i in range(30):
                color = palette[(i + phase) % 4]
                expected.extend([color, background, color])
            page = wait_for(f'Grid {phase}', expected)
            current = page['id'], page['webProcess']
            if previous is not None and previous != current:
                raise SystemExit('The tab or web process changed')
            previous = current
            if phase < 2:
                message = 'a CPU canvas of 150 x 100 has its own layer'
                count = text_of(call('logs', filter=message)).count(message)
                if count != 30 * phase:
                    raise SystemExit(f'Expected {30 * phase} small CPU canvas layers, saw {count}')
            if phase != 3:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        print(f"Web process {page['webProcess']} presented 30 small animated canvases through two resizes")
        return
    if options.read_frames:
        page = wait_for('PASS', None)
        check_canvas_moves(page, 780, 785, (782, 783, 785))
        print(f"Web process {page['webProcess']} passed {fixture}")
        return
    if options.whole_reads:
        page = wait_for('PASS', None)
        check_canvas_moves(page, 800, 807, (802, 803))
        print(f"Web process {page['webProcess']} passed {fixture}")
        return
    if options.readback_rects:
        positions = [(48 * col + x, 42 * row + y) for row in range(10) for col in range(18)
                     for x, y in [(24, 21), (32, 39)]]
        previous = None
        for phase in range(7):
            cells = {(phase * 5 % 17, phase * 3 % 4): red,
                     (0 if phase < 2 else phase * 7 % 18, 4): green,
                     (17 if phase < 2 else phase * 9 % 18, 9): blue}
            for col in range(1, 17):
                cells[col, 5 + (0 if phase < 3 else phase % 4)] = yellow
            expected = []
            for row in range(10):
                for col in range(18):
                    expected.extend([cells.get((col, row), background), background])
            page = wait_for(f'Rects {phase}', expected)
            current = page['id'], page['webProcess']
            if previous is not None and current != previous:
                raise SystemExit('The tab or web process changed')
            previous = current
            if phase != 6:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        if options.require_strided_read:
            marker = 'read a rectangle directly into the shared rows'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit('No strided GPU process readback was recorded')
        print(f"Web process {page['webProcess']} displayed seven updates across 180 cells")
        return
    if options.svg_text:
        page = wait_for('SVG text ready', None)
        if page['view']['width'] < 520 or page['view']['height'] < 320:
            raise SystemExit('Use a viewport at least 520 by 320 CSS pixels')
        positions = [(475, 80), (475, 210)]
        shown = wait_for('SVG text ready', [(221, 238, 255)] * 2 + [True] * 4)
        if (page['id'], page['webProcess']) != (shown['id'], shown['webProcess']):
            raise SystemExit('The tab or web process changed')
        print(f"Web process {page['webProcess']} displayed four lines of SVG and HTML text")
        return
    if options.frame_wait:
        page = wait_for('Timing frames', None)
        if page['view']['width'] < 610 or page['view']['height'] < 236 or page['view']['hidden']:
            raise SystemExit('Use a visible view at least 610 by 236 CSS pixels')

        def stats(expression):
            reply = call('evaluate', tab=page['id'], expression=expression)
            return json.loads(text_of(reply))['value']

        software = options.frame_wait == 'software'
        if software:
            deadline = time.monotonic() + 15

            def is_software(name):
                return any(driver in name for driver in ('llvmpipe', 'softpipe', 'swrast'))

            while True:
                renderers = compositor_renderers()
                if len(renderers) >= 2 and not is_software(renderers[0]) and is_software(renderers[-1]):
                    break
                if time.monotonic() >= deadline:
                    raise SystemExit(f'Expected hardware and then software GL, saw {renderers}')
                time.sleep(.2)
            if not options.no_gpu_devices:
                check_display(page['webProcess'], 0)
        before = stats('window.timing')
        time.sleep(.65)
        after = stats('finish()')
        if after['frames'] <= before['frames'] or after['ticks'] <= before['ticks']:
            raise SystemExit(f'Animation and timers must resume, got {after}')
        if after['timerGap'] > 1000 or (not software and after['frameGap'] < 4000):
            raise SystemExit(f'Unexpected timer or frame gap in {options.frame_wait} test, got {after}')
        params = parse_qs(urlsplit(page['url']).query, keep_blank_values=True)
        if 'resize' in params and not after['resized']:
            raise SystemExit('Resize the test window while the GPU process is paused')
        restart = options.frame_wait == 'restart'
        expected_losses = (int(restart and 'cpu' not in params),)
        if software and 'cpu' not in params:
            # A second context can be created between the first reset and
            # the exit of the GPU process. It also needs a matching restore.
            expected_losses = (1, 2)
        if after['lost'] != after['restored'] or after['lost'] not in expected_losses:
            raise SystemExit(f'Unexpected GPU loss and restore counts, got {after}')
        positions = [(left + x, y) for left in (12, 314) for x in (18, 123, 247) for y in (39, 118, 201)]
        shown = wait_for('Timing complete', [(0, 255, 0)] * 9 + [(255, 255, 0)] * 9)
        if (shown['id'], shown['webProcess']) != (page['id'], page['webProcess']):
            raise SystemExit('The tab or web process changed')
        markers = [('deferred a rendering update', True), ('timed out waiting for a GPU frame', restart)]
        if software:
            markers = [('trying software GL in the replacement GPU process', True),
                       ('compositing in the web process from now on', False)]
        for marker, expected in markers:
            found = marker in text_of(call('logs', filter=marker))
            if found != expected:
                raise SystemExit(f'Expected {marker!r} in the GPU trace to be {expected}')
        print(f"Web process {page['webProcess']} resumed drawing, longest timer gap "
              f"{after['timerGap']:.0f} ms and frame gap {after['frameGap']:.0f} ms")
        return
    if options.frame_transport:
        page = wait_for(('Transport 0', 'Transport 81'), None)
        if page['view']['width'] < 630 or page['view']['height'] < 470:
            raise SystemExit('Use a viewport at least 630 by 470 CSS pixels')
        positions = [(7, 7), (40, 62), (104, 62), (245, 62), (134, 277), (520, 277)]
        # Check both ends of each layer. Moving and shrinking them
        # must uncover the background, including after a GPU restart.
        initial = int(page['title'].split()[1])
        for index, step in enumerate((initial, 1, 40, 41, 80, 81)):
            if index:
                call('evaluate', tab=page['id'], expression=f'stopAt({step})')
            right = step in (40, 41)
            small, large = (red, blue) if step % 2 else (green, yellow)
            expected = [background, background if right else small, small,
                        small if right else background, large, large if right else background]
            current = wait_for(f'Transport {step}', expected)
            if (page['id'], page['webProcess']) != (current['id'], current['webProcess']):
                raise SystemExit('The tab or web process changed')
        if options.require_frame_stream:
            marker = 'sent a frame without handles'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit('Missing frame stream trace')
        print(f"Web process {page['webProcess']} checked motion, repaints and uncovered pixels after resize")
        return
    if options.transform_paint:
        page = wait_for('Cards 0', None)
        if page['view']['width'] < 768 or page['view']['height'] < 352:
            raise SystemExit('Use a viewport at least 768 by 352 CSS pixels')
        palette = [red, green, blue, yellow]
        positions = [(96 * (i % 8) + 24 + 48 * side, 30 + 150 * (i // 8))
                     for i in range(16) for side in range(2)]
        for phase in range(6):
            colors = [palette[(i + phase) % 4] if (i + phase) % 2 == side else background
                      for i in range(16) for side in range(2)]
            current = wait_for(f'Cards {phase}', colors)
            if (page['id'], page['webProcess']) != (current['id'], current['webProcess']):
                raise SystemExit('The tab or web process changed')
            if phase < 5:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        if options.require_transform_pause:
            for marker in ('skipped a transform with changing colours', 'resumed transform promotion after colour changes'):
                if marker not in text_of(call('logs', filter=marker)):
                    raise SystemExit(f'Missing transform trace for "{marker}"')
        print(f"Web process {page['webProcess']} displayed six phases of moving and recolouring 16 cards")
        return
    if options.tile_edges:
        positions = [(64 * (i % 12) + x, 64 * (i // 12) + y) for i in range(72)
                     for x, y in [(12, 12), (51, 12), (12, 51), (51, 51), (61, 61)]]
        palette = [red, green, blue, yellow]
        # Each entry names the last draw that touched a probe. A clear,
        # or shrinking past a probe on resize, shows the page background.
        phases = [(0, 0, 0, 0), (0, 1, 0, 1), (0, 1, 2, 2), (0, 1, 2, None),
                  (4, None, None, None), (None, None, None, None), (6, 6, 6, 6)]
        previous = None
        for phase, draws in enumerate(phases):
            expected = []
            for i in range(72):
                expected.extend(background if step is None else palette[(i + step) % 4] for step in draws)
                expected.append(background)
            page = wait_for(f'Edges {phase}', expected)
            current = page['id'], page['webProcess']
            if previous is not None and current != previous:
                raise SystemExit('The tab or web process changed')
            previous = current
            if phase + 1 < len(phases):
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        if options.require_combined_upload:
            marker = 'uploaded a tile with its edge pixels'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit('Missing the combined tile upload')
        print(f"Web process {page['webProcess']} displayed seven updates to 72 scaled tiles")
        return
    if options.empty_tiles:
        positions = [(96 * x + u, 64 * y + v) for x in range(9) for y in range(8)
                     for u, v in [(26, 24), (81, 54)]]
        palette = [red, green, blue, yellow]
        previous = None
        for phase in range(4):
            cells = {((i * 7 + phase) % 9, (i + phase) % 8): palette[(i + phase) % 4] for i in range(6)}
            expected = []
            for x in range(9):
                for y in range(8):
                    expected.extend([cells.get((x, y), background), background])
            page = wait_for(f'Clear {phase}', expected)
            current = page['id'], page['webProcess']
            if previous is not None and current != previous:
                raise SystemExit('The tab or web process changed')
            previous = current
            if phase != 3:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        if 'empty bytes' not in text_of(call('logs', filter='tile bytes, shared')):
            raise SystemExit('Missing the trace of shared transparent tiles')
        print(f"Web process {page['webProcess']} cleared and reused transparent tiles")
        return
    if options.tiles:
        positions = [(72 * (i % 12) + 36, 48 * (i // 12) + 24) for i in range(96)]
        palette = [red, green, blue, yellow, background]
        # The last three frames touch 96, 72, then 24 cells.
        last_frames = [35] * 24 + [34] * 48 + [33] * 24
        previous = None
        for phase in range(5):
            expected = [palette[(phase + i + frame) % 5] for i, frame in enumerate(last_frames)]
            page = wait_for(f'Grid {phase}', expected)
            current = page['id'], page['webProcess']
            if previous is not None and previous != current:
                raise SystemExit('The tab or web process changed')
            previous = current
            if phase != 4:
                call('evaluate', tab=page['id'], expression='document.querySelector("button").click()')
        print(f"Web process {page['webProcess']} presented five sequences of partial tile updates")
        return
    if options.worker_many:
        page = wait_for('PASS', None)
        if page['view']['width'] < 900 or page['view']['height'] < 486:
            raise SystemExit('Use a viewport at least 900 by 486 CSS pixels')
        positions = []
        expected = []
        for i in range(9):
            top = ((24 * 13 + 27 * i) & 255, (i * 33 + 17) & 255, (24 * 44 + 110) & 255)
            bottom = ((i * 21 + 179) & 255, (24 * 19 + 39) & 255, (i * 13 + 88) & 255)
            for row, color in enumerate((top, bottom)):
                for x in (30, 150, 275):
                    positions.append((i % 3 * 300 + x, i // 3 * 162 + 40 + 81 * row))
                    expected.append(color)
        shown = wait_for('PASS', expected)
        if (shown['id'], shown['webProcess']) != (page['id'], page['webProcess']):
            raise SystemExit('The tab or web process changed')
        print(f"Web process {page['webProcess']} displayed frame 24 from all nine worker canvases")
        return
    if options.worker_gpu:
        phase = int(options.after_gpu_restart)
        positions = []
        expected = []
        for row in (0, 160):
            for i in range(3):
                top = [0, 0, 0]
                top[(i + phase) % 3] = 128 if i else 255
                for x in (10, 110, 220):
                    positions.extend([(240 * i + x, row + 32), (240 * i + x, row + 123)])
                    expected.extend([tuple(top), (0, 255, 255)])
        page = wait_for(f'Frame {phase}', expected)
        if options.require_worker_bitmap:
            marker = 'reused worker bitmap'
            if marker not in text_of(call('logs', filter=marker)):
                raise SystemExit('Missing the worker bitmap delivery')
        print(f"Web process {page['webProcess']} displayed three worker frames and first copies, and checked their PNG exports")
        return
    if options.worker_canvas:
        page = wait_for('PASS', [green] * len(positions))
        print(f"Web process {page['webProcess']} displayed the worker frame and both copies")
        return
    if options.cpu_canvas:
        positions = [(80, 62), (320, 62)]
        first = wait_for('Ready', [red, green], stripes=2)
        trace = text_of(call('logs', filter='canvas of'))
        for message in ('a canvas of 720 x 480 that is read often is drawn on the CPU now',
                        'a CPU canvas of 720 x 480 has its own layer',
                        'a CPU canvas of 180 x 120 has its own layer'):
            if message not in trace:
                raise SystemExit(f'Missing canvas trace: {message}')
        call('evaluate', tab=first['id'], expression='document.querySelector("button").click()')
        positions = [(80, 62), (560, 62)]
        second = wait_for('PASS', [yellow, green], stripes=1)
        if (second['id'], second['webProcess']) != (first['id'], first['webProcess']):
            raise SystemExit('The tab or web process changed')
        print(f"Web process {first['webProcess']} presented CPU canvases and kept the stripes sharp")
        return
    before = [red, red, blue] if options.raster_loss else [green, blue, background]
    after = [green, background, blue] if options.raster_loss else [green, blue, yellow]
    first = wait_for('Ready', before)
    team = first['webProcess']
    if options.require_cpu_layer:
        trace = text_of(call('logs', filter='a CPU canvas of'))
        if 'a CPU canvas of 720 x 480 has its own layer' not in trace:
            raise SystemExit('The CPU canvas did not get a layer before the reset')
    if not options.raster_loss:
        if not options.no_gpu_devices:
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
        print(f'Web process {team} presented all three rectangles with graphics devices denied')
        return
    check_display(team, 1)
    print(f'Web process {team} presented WebGL and CPU 2D before opening EGL for accelerated 2D')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--measure-display', choices=('webgl', 'webgpu'),
                       help='measure canvas draws, frames delivered to the view and process CPU')
    parser.add_argument('--seconds', type=int, choices=range(1, 11), metavar='N',
                        help='measure for 1 to 10 seconds with --measure-display (default 5)')
    group.add_argument('--raster-loss', action='store_true',
                       help='check idle canvas events, cancellation and the next frame')
    group.add_argument('--read-reset', action='store_true',
                       help='check clipped and interrupted pixel reads and the restored canvas')
    group.add_argument('--still-canvas', action='store_true',
                       help='verify the restored pixels on screen after a raster reset')
    group.add_argument('--worker-many', action='store_true',
                       help='check nine canvases after one of the three workers has closed')
    group.add_argument('--worker-gpu', action='store_true',
                       help='verify worker GPU frames, placeholder copies and PNG exports')
    group.add_argument('--worker-held', action='store_true',
                       help='check the worker picture and its first copy after advancing, stopping or restarting the GPU')
    group.add_argument('--video-planes', action='store_true',
                       help='capture plain, mirrored and rotated video pictures')
    group.add_argument('--worker-canvas', action='store_true',
                       help='check the worker canvas and the first and second drawImage copies')
    group.add_argument('--webgpu-pixels', action='store_true',
                       help='verify byte and half-float WebGPU readback with and without padding')
    group.add_argument('--webgpu-usage', action='store_true',
                        help='check WebGPU canvas texture usage and presentation')
    group.add_argument('--webgpu-reset', action='store_true',
                       help='verify WebGPU buffer replacement and OffscreenCanvas transfers')
    group.add_argument('--webgl-history', action='store_true',
                       help='check retained WebGL images across display and resizing')
    group.add_argument('--webgpu-history', action='store_true',
                       help='check live and retained images across WebGPU display, resizing and reconfiguration')
    group.add_argument('--webgpu-frames', action='store_true',
                       help='verify WebGPU formats, alpha modes and resize')
    group.add_argument('--webgl-retained', action='store_true',
                       help='check the last frame on six stopped WebGL canvases')
    group.add_argument('--webgl-frames', action='store_true',
                       help='check multiple WebGL frames, resizes and preserved drawing buffers')
    group.add_argument('--webgl-colors', action='store_true',
                       help='check every channel and alpha value after WebGL presentation')
    group.add_argument('--webgl-edges', action='store_true',
                       help='check transparent WebGL pixels with fractional scaling')
    group.add_argument('--webgl-packing', action='store_true',
                       help='check WebGL display orientation, alpha and pixel pack state')
    group.add_argument('--tiny-canvases', action='store_true',
                       help='check 320 canvases through resizes and changes of style')
    group.add_argument('--small-canvas', action='store_true',
                       help='check layer promotion on a page of small animated canvases')
    group.add_argument('--read-frames', action='store_true',
                       help='check that reads are counted per rendering update')
    group.add_argument('--whole-reads', action='store_true',
                       help='check the switch to CPU drawing after repeated full canvas reads')
    group.add_argument('--readback-rects', action='store_true',
                       help='check the old and new positions of layers read back in rectangles')
    group.add_argument('--svg-text', action='store_true',
                       help='check text in SVG images after drawing one as a pattern')
    group.add_argument('--frame-wait', choices=('pause', 'restart', 'software'),
                       help='check timers, context recovery and display after a GPU interruption')
    group.add_argument('--frame-transport', action='store_true',
                       help='check moving layers, repaints and reuse of resized pixel buffers')
    group.add_argument('--transform-paint', action='store_true',
                       help='check moving cards during and after colour animation')
    group.add_argument('--tile-edges', action='store_true',
                       help='check scaled tiles, edge updates, resizes and clears')
    group.add_argument('--empty-tiles', action='store_true',
                       help='check tile clears and sharing of empty tile storage')
    group.add_argument('--tiles', action='store_true',
                       help='check repeated tile updates, clears and changing dirty areas')
    group.add_argument('--cpu-canvas', action='store_true',
                       help='check migration, direct presentation and pixelated scaling')
    parser.add_argument('--no-gpu-devices', action='store_true',
                        help='require a successful kernel graphics denial test and no local EGL for the selected fixture')
    parser.add_argument('--require-renderer', metavar='PREFIX',
                        help='require the GL renderer in the GPU compositor trace to begin with PREFIX')
    parser.add_argument('--require-cpu-layer', action='store_true',
                        help='check CPU layers with --raster-loss, --read-frames or --whole-reads')
    parser.add_argument('--require-bitmap-conversion', action='store_true',
                        help='require direct WebGL or WebGPU bitmap conversion')
    parser.add_argument('--after-gpu-restart', action='store_true',
                        help='verify restored WebGL, WebGPU or GPU worker frames')
    parser.add_argument('--require-reused-bitmap', action='store_true',
                        help='verify use of a released display bitmap in a history or display measurement')
    parser.add_argument('--require-reused-mapping', action='store_true',
                        help='require the original read-only mapping in a history or display measurement')
    parser.add_argument('--require-webgpu-identifier', action='store_true',
                        help='with --webgpu-frames, require compositing by frame identifier')
    parser.add_argument('--require-async-webgpu', action='store_true',
                        help='with --webgpu-frames, require asynchronous WebGPU display')
    parser.add_argument('--require-worker-bitmap', action='store_true',
                        help='with --worker-gpu, require delivery of the original worker bitmap')
    parser.add_argument('--require-shared-texture', action='store_true',
                        help='require GPU texture sharing for the displayed canvas')
    parser.add_argument('--require-strided-read', action='store_true',
                        help='with --readback-rects, require GL to read directly into shared rows')
    parser.add_argument('--require-frame-stream', action='store_true',
                        help='with --frame-transport, require a frame sent without handles')
    parser.add_argument('--require-transform-pause', action='store_true',
                        help='with --transform-paint, require a pause and resumption of promotion')
    parser.add_argument('--require-combined-upload', action='store_true',
                        help='with --tile-edges, require one upload for a tile and its edges')
    parser.add_argument('--require-layer-budget', action='store_true',
                        help='with --tiny-canvases, require the expected layer counts')
    parser.add_argument('--require-video-format', choices=('NV12', 'I420', 'BGRA'),
                        help='with --video-planes and ?file=, require this decoded format')
    parser.add_argument('--require-video-decoder', metavar='TEXT',
                        help='with --video-planes and ?file=, require this text in the decoder name')
    reference = parser.add_mutually_exclusive_group()
    reference.add_argument('--save-video', type=Path, help='write a reference PNG with --video-planes')
    reference.add_argument('--compare-video', type=Path, help='check a reference PNG with --video-planes')
    options = parser.parse_args()
    if options.require_renderer is not None and not options.require_renderer.strip():
        parser.error('--require-renderer needs a nonempty prefix')
    if options.require_video_decoder is not None and not options.require_video_decoder.strip():
        parser.error('--require-video-decoder needs a nonempty name')
    if (options.save_video or options.compare_video or options.require_video_format
            or options.require_video_decoder) and not options.video_planes:
        parser.error('Video comparisons and decoder checks need --video-planes')
    if options.require_strided_read and not options.readback_rects:
        parser.error('--require-strided-read needs --readback-rects')
    if options.require_frame_stream and not options.frame_transport:
        parser.error('--require-frame-stream needs --frame-transport')
    if options.require_transform_pause and not options.transform_paint:
        parser.error('--require-transform-pause needs --transform-paint')
    if options.require_combined_upload and not options.tile_edges:
        parser.error('--require-combined-upload needs --tile-edges')
    if options.require_layer_budget and not options.tiny_canvases:
        parser.error('--require-layer-budget needs --tiny-canvases')
    if options.after_gpu_restart and not (options.webgl_retained or options.webgpu_frames or options.webgpu_history or options.webgl_history or options.worker_gpu or options.worker_held):
        parser.error('--after-gpu-restart needs --webgl-retained, --webgpu-frames, --webgpu-history, --webgl-history, --worker-gpu or --worker-held')
    if options.seconds is not None and not options.measure_display:
        parser.error('--seconds needs --measure-display')
    if (options.require_reused_bitmap or options.require_reused_mapping) and not (
            options.webgpu_history or options.webgl_history or options.measure_display):
        parser.error('Checking bitmap reuse requires --webgpu-history, --webgl-history or --measure-display')
    if options.require_async_webgpu and not options.webgpu_frames:
        parser.error('--require-async-webgpu needs --webgpu-frames')
    if options.require_webgpu_identifier and not options.webgpu_frames:
        parser.error('--require-webgpu-identifier needs --webgpu-frames')
    if options.require_worker_bitmap and not options.worker_gpu:
        parser.error('--require-worker-bitmap needs --worker-gpu')
    if options.require_shared_texture and not (options.webgl_frames or options.webgl_colors or options.webgl_edges or options.worker_held):
        parser.error('--require-shared-texture needs --webgl-frames, --webgl-colors, --webgl-edges or --worker-held')
    if options.require_bitmap_conversion and not (options.webgl_packing or options.webgl_colors or options.webgl_edges or options.webgpu_frames):
        parser.error('--require-bitmap-conversion needs --webgl-packing, --webgl-colors, --webgl-edges or --webgpu-frames')
    if options.require_cpu_layer and not (options.raster_loss or options.read_frames or options.whole_reads):
        parser.error('--require-cpu-layer needs --raster-loss, --read-frames or --whole-reads')
    check(options)
