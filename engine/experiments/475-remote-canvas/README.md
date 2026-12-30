# Drawing 2D canvases in the GPU process

This is the step 5 experiment for [#475](https://github.com/airos-works/summit/issues/475).
The normal build ignores `webkit.patch`. The experiment uses the air/OS
remote compositor and keeps the usual behaviour until explicitly enabled.

The patch and fixtures come from the
[remote canvas branch](https://github.com/airos-works/summit/tree/af658e2d8bd1c1d13249d038fed33a32dd9992e7/engine/experiments/475-remote-canvas)
with later batching, timing and recovery checks. The results below are
from development builds on the Detachable. The patch here was refreshed
against Summit `15efed801` and checked with the Windows patches. If a
later engine update no longer applies cleanly, use that port revision to
reproduce the experiment.

**Still open.** Some workloads take more CPU than local drawing.
[Stroke order](#stroke-batch-sizes) has a one-pixel discrepancy at the
largest optional batch size. [Repeated recovery events](#four-canvas-recovery)
need investigation before enabling this path for users.

## Build and run

Use a private WebKit checkout at the upstream commit in
`engine/sources.lock.json`. From the root of the matching Summit checkout,
apply the port patch, then this experiment. Skip the first apply if that
checkout already contains the port patch.

```sh
git -C "$WEBKIT" apply --index "$PWD/engine/patches/0001-haiku-port.patch"
git -C "$WEBKIT" apply --check "$PWD/engine/experiments/475-remote-canvas/webkit.patch"
git -C "$WEBKIT" apply --index "$PWD/engine/experiments/475-remote-canvas/webkit.patch"
```

Build WebKit and the web, network and GPU processes together. The patch
changes IPC messages. Use the matching processes and library in a private
installation. Serve this directory over HTTP and open one fixture at a
time. Use a fresh Summit process and profile for each configuration.

| Mode | `SUMMIT_GPU_PROCESS_COMPOSITING` | `SUMMIT_GPU_PROCESS_CANVAS` |
| --- | ---: | ---: |
| Local | 0 | 0 |
| Remote compositor | 1 | 0 |
| Remote canvas and compositor | 1 | 1 |

In the third mode, a page or worker records drawing operations. The GPU
process replays them on its canvas raster thread. A frame is identified by
the connection, canvas and version. A compositor serving that page takes
the texture directly. It can retry a late frame without asking the page to
draw again. With no remote compositor the pixels have to come back.

For worker 2D canvases the default is an immutable shared bitmap.
See [keeping worker frames on the GPU](#keeping-a-worker-canvas-in-the-gpu-process)
for `SUMMIT_WORKER_CANVAS_TEXTURE=1` and the visual checks.

Small canvases, `willReadFrequently` canvases and canvases moved to the CPU
by the readback rule stay in the web process. The shared engine includes
the cost of moving pixels after eight full reads in one rendering update
when the canvas is remote or has pending fingerprinting protection.
A simple solid fill has a lower estimated draw cost. Set
`SUMMIT_CANVAS_WHOLE_READS=0` to compare the original estimate.
`SUMMIT_CANVAS_READ_LOG=1` reports moves and CPU canvas layers.

Set `SUMMIT_GPU_PROCESS_CANVAS_DIRECT_READ=1` to read pixel data directly
into the shared reply. This applies to RGBA8 and BGRA8 canvas reads
at scale 1. A small read can use the start of a larger mapping. Only
the bytes needed for this read belong to its pixel buffer. The read
finishes on the raster thread before the GPU process replies. An
interrupted read clears the result. Set
`SUMMIT_TEST_GPU_PROCESS_CANVAS_EXACT_READ=1` to use a separate buffer
for a read smaller than the mapping.

Set `SUMMIT_GPU_PROCESS_CANVAS_SHARED_WRITE=1` to let `putImageData()`
reuse the backend's readback mapping. The backend owns one mapping
for all of its canvases. It sends a handle when it creates or grows
the mapping and keeps at most one upload outstanding. The reply or a
subsequent successful read means that the GPU process has finished
using the bytes. While the mapping is busy, the next upload takes the
ordinary ordered path. Each upload has a separate completion flag so
a late reply cannot release the next upload. The mapping expires after
five idle seconds. Shared writes accept 256 KiB to 32 MiB of RGBA8 or
BGRA8 data. Use `SUMMIT_TEST_GPU_PROCESS_CANVAS_WRITE_KB` to vary the
lower limit.

Set `SUMMIT_GPU_PROCESS_CANVAS_FILTER=1` to apply the canvas privacy
filter directly to a scratch buffer in the readback mapping. The web
process keeps the salt and runs the usual filter. It can borrow 256 KiB
to 32 MiB of RGBA8 storage on a scale-1 remote canvas. A synchronous
read follows any pending upload on the same stream. The first read, a
read that needs a larger mapping or one after expiry still uses a fresh
buffer. With shared writes, a modified scratch buffer can go back to the
GPU process without a second copy. The trace then reports
`filtered pixels in the readback mapping`. Every `ImageData` returned to
script still has its own storage.

A small update to a large ImageData can travel on its own. The source
must hold at least 64 KiB and the update can occupy at most half of it,
up to 1 MiB. Contiguous updates use a view of the original bytes. For
a narrower rectangle, Summit copies the affected parts of the rows into
a temporary buffer. The source offset moves into the destination point.
With `SUMMIT_GPU_PROCESS_CANVAS_CROP_WRITE=0` every update sends the
whole source again.

### Drawing batches

A run of up to 64 solid rectangles can carry one color per rectangle.
A run of draws of the same native image can share one immutable snapshot,
source rectangle and drawing options. The GPU process replays each run in
order and leaves the drawing state set for the next operation. A change of
source or options ends an image run. A clip, read, state change that cannot
be carried in the run, or another kind of draw flushes pending operations.
Set `SUMMIT_GPU_PROCESS_CANVAS_RECT_BATCH=0` or
`SUMMIT_GPU_PROCESS_CANVAS_IMAGE_BATCH=0` to turn each improvement off.
These controls change the number of IPC messages. The stream batch size
below controls how often to wake the receiver.

With `SUMMIT_GPU_PROCESS_CANVAS_RECT_MESH=1`, the GPU process can record
a batch of 8 to 64 rectangles as one indexed triangle mesh. Each rectangle
has its own four vertices. The last fill color stays current. This needs
opaque sRGB colors, source-over, integral edges, the identity transform
and no explicit clip. Fractional geometry, shadows, grouped opacity
and other unsupported state use the ordinary draw loop. A rectangular
clip can still cut a triangle along a different edge than Skia uses
for an individual rectangle. Remember a clip across nested saves
until the restore that removes it.

With `SUMMIT_GPU_PROCESS_CANVAS_SPRITES=1`, Skia can use `drawAtlas`
for 8 to 64 draws of the same software image. The source covers the
whole image. Each destination has integral edges and a uniform scale
of ½, 1 or 2. Use the usual image operations for a cropped source,
a texture, an explicit clip, a transform or high-quality sampling.

With `SUMMIT_GPU_PROCESS_CANVAS_TEXT_BATCH=1`, glyph runs can share
one font, smoothing mode and drawing state. Each run retains its own
position, advances and fill colour. Each message carries at most 64
runs and 1,024 glyphs. A run with more than 128 glyphs is sent alone.
The GPU process checks the lengths and replays the runs in order.

With `SUMMIT_GPU_PROCESS_CANVAS_STROKES=1`, Skia reuses one paint when
replaying a batch of lines or arcs. Each stroke keeps its own colour
and width. The cap, join, dash, blend mode and antialiasing come from
the recording context. The last stroke sets the state for the next
draw. The batch must have at least four entries and an sRGB canvas
with global alpha 1 and no shadow. An arc with radius below 1 sends
the whole batch through the ordinary drawing path.

The default is 64 strokes per message. For comparisons set
`SUMMIT_TEST_GPU_PROCESS_CANVAS_STROKES_PER_MESSAGE` to 128, 256
or 512. This affects both replay paths.

The separate `SUMMIT_CANVAS_TEXT_BLOBS=1` option reuses Skia text
blobs in an accelerated canvas, whether local or remote. At the 64th
eligible draw it creates 128 slots for one local horizontal font. It
checks the font, smoothing, antialiasing, glyph IDs and advances and
skips runs over 16 glyphs. This avoids allocating blobs for the same
short labels. It does little for strings that change often.

### Painting page tiles in the GPU process

For step 7, add `SUMMIT_GPU_PROCESS_TILES=1` to the third mode. The page
records drawing for the rectangle enclosing the changed tiles into a
remote canvas. The GPU process copies those parts of the completed
image into the corresponding tiles. The images stay in the GPU process.
The web process still paints sparse updates and mask layers on the CPU.
Switching between CPU and GPU repaints a complete tile because their
channel orders differ.

Each recording covers at least two tiles. The changed pixels must cover
at least a quarter of the enclosing rectangle. A recording has between
65,536 and 4,194,304 pixels, at most 4,096 per side and at most 262,144
per dirty tile on average. A rendering update can record up to 8,388,608
pixels. The compositor must have the requested version of each tile.
If it misses one it asks for a full repaint and uses CPU tiles for
that page. Losing the GL context or GPU process also forces a full
repaint. In those cases the replacement can still paint tiles on the
GPU. The normal fallback after repeated losses is unchanged.

Reusing a Skia glyph display list during remote recording could crash
the web process. The recorder now uses only lists it can replay. A
second problem appeared with text batching. The glyph cache recorded
a fill before the caller supplied its colour, so a layer could lose
all 28 labels. Paint inherited from the caller stays outside the cached
list, and the recorder flushes any pending glyphs before returning it.

## Checks

For byte comparisons use `SUMMIT_FINGERPRINTING_PROTECTION=0` in the test
profile. For the restricted configuration add the following to the third
mode on air/OS with `restrict_team()`. Leave canvas acceleration enabled.

```sh
export SUMMIT_TEAM_RESTRICTIONS=test SUMMIT_TEST_WEB_NO_GPU=1
export SUMMIT_HARDWARE_VIDEO=0 SUMMIT_GPU_DISPLAY_TRACE=1
```

- Open `text-compare.html` and `?worker`. These run the same 12
  tests on two canvases primed with different fonts. Add `&repeat`
  for 12 passes over six of the cases. Try the text batch and blob
  options separately and together. A difference with both disabled
  is worth checking against the redraw test below.
- Use `redraw.html`, `?worker` and `?white` to compare two canvases
  that draw exactly the same text and rectangles. Each run compares
  360 pairs for each of three pictures. After any difference it reads
  both canvases again without drawing. `repeatChanges` counts pixels
  that change on those extra reads. Add `&fixed` to draw just once or
  `&cpu` to request `willReadFrequently`. The page reports counts and
  examples in `window.redraw`.
- Use `upload-check.html` with and without `?worker`. Repeat with
  `?subset` and `?worker&subset` for narrow updates and clipped source
  rectangles. Add `&idle` to outlive the mapping. Each run checks the
  bytes after interleaved uploads, including consecutive calls and
  immediate changes to the source. With `SUMMIT_CANVAS_READ_LOG=1`
  look for `wrote from the readback mapping`, `read into a prefix of
  shared memory` and `sent only the dirty part of the upload`.
- Open `tile-text.html` and `tile-paint.html` one at a time in a viewport
  at least 896 × 448 CSS pixels. Use the Summit MCP connection variables
  and Pillow. First use local painting with `SUMMIT_GPU_TILES=1` and run
  `python3 check-tiles.py --save reference` on each page. Repeat with
  remote tiles and `python3 check-tiles.py --compare reference --require-remote`.
  Keep the viewport and scale fixed. Repeat with text batching enabled
  and with `SUMMIT_GL_FENCE=0`. The checker verifies colours and ink in
  each label even when no reference directory is supplied.

- Open `checks.html` and `checks.html?big` to exercise small and accelerated
  canvases. A disabled feature such as canvas filters is a separate skip.
  Repeat with `SUMMIT_TEST_GPU_PROCESS_CANVAS_LATE_MS=150` to miss the
  compositor's 100 ms deadline. Check the final picture as well as the
  readback results.
- Use `pictures.html` for gradients, paths, compositing and images. Compare
  at identical page scale and device scale. Page tiles and dedicated
  canvas layers can sample fractional edges differently.
- Open `rect-order.html` and `rect-order.html?worker` with fingerprinting
  protection off. Each compares 24 cases against draws separated by
  a save, a translation and a restore. An empty save and restore can
  disappear before reaching the GPU process. Repeat with the mesh
  option, with rectangle batching off and with a CPU fallback. Look for
  `drew a batch of solid rectangles as triangles` with `SUMMIT_CANVAS_READ_LOG=1` on a GPU canvas.
- Repeat both page and worker checks with `sprite-order.html`. Its
  34 cases include transparency, a changing source, clipping, sampling
  and nonuniform scale. With sprites on, look for `drew repeated
  images with drawAtlas`. Try `SUMMIT_GPU_PROCESS_CANVAS_IMAGE_BATCH=0`
  to compare individual draws.
- Run `text-order.html` and `text-order.html?worker` with text batching
  on and off. Each checks 14 cases including long runs, fallback fonts,
  interleaving with shapes, opacity and colour changes. Look for
  `drew a batch of glyph runs` on the accelerated path.
- Run [the interrupted read test](../../../tests/fixtures/gpu/canvas-read-reset.html)
  with `?reset` and `SUMMIT_CANVAS_RASTER_LOSE_AFTER=20`, then 31. Check
  the red picture with `tools/haiku-vm/test-gpu-display.py --read-reset`.
  Repeat with direct reads enabled. Check for `read directly into shared
  memory` in the canvas log. Without the query and forced loss, all 54
  reads should match, including those clipping the edges or missing the
  canvas entirely.
- Open [stroke-order.html](stroke-order.html) and `?worker` with
  fingerprinting protection off in a test profile. Each compares 53
  drawings with a second canvas that splits the batches. Look for PASS,
  7,815,168 pixels and no differences in `window.strokeResult`. Check
  the trace with `SUMMIT_CANVAS_READ_LOG=1` for both lines and arcs.
  Try the four message sizes and repeat with stroke reuse off.
- Open `order.html` and `order.html?worker` for draw order at batch
  boundaries, state changes, clipping, strokes, drawing a canvas into
  itself and consuming a changing second canvas. Each page also tests a
  small software source. Add `native` to the query string to match the
  number of device pixels to the drawing buffer, for example
  `order.html?worker&native`. Try each batch setting above independently
  and both disabled. Compare the final images as well as the 2,070 checks
  on each page.
- `transfer.html` transfers 24 bitmaps between threads. Check the green
  result and the title. To test accounting for CPU copies set
  `SUMMIT_GPU_PROCESS_CANVAS_PROCESS_MB=12` and try
  `SUMMIT_GPU_PROCESS_CANVAS_CPU_PROCESS_MB` values of 4, 2 and 1.
- Open [canvas-recovery.html](../../../tests/fixtures/gpu/canvas-recovery.html)
  and wait for Ready. End just this instance's GPU process. The same web
  process should reach PASS. The page and worker report loss and restoration,
  the canvas that declined restoration stays lost and the CPU canvas stays
  blue. Repeat with the raster reset and compositor loss tests in
  [gpu-process.md](../../../docs/gpu-process.md). Also wait 25 seconds
  after Ready before ending the GPU process. This allows garbage collection
  while the worker keeps only its 2D context. Repeat with a 25-second pause
  of just the GPU process and click the button to request a frame. Resume
  the process afterwards if it has not already been replaced.
- Repeat the WebGL, WebGPU and video checks on the same build. Inspect the
  restriction checks on both the page and spare web processes. This tests
  a configuration with software video decoding.

## Limits

The GPU process charges actual backend sizes. A GPU surface reserves room
for two outstanding frames as well. If it exceeds any GPU limit, try a CPU
surface in the GPU process. If that too fails, the canvas has no storage.
A cross-thread copy of a remote accelerated buffer takes a CPU reservation.
The reservation follows the buffer through transfer and is returned on
release. The limits measure canvas storage. Drivers and other resources can
use additional memory.

| Scope | GPU budget in MiB | CPU fallback budget in MiB |
| --- | ---: | ---: |
| Rendering backend (page or worker) | 512 | 1024 |
| Web process | 768 | 1536 |
| Entire GPU process | 1536 | 3072 |

Use `SUMMIT_GPU_PROCESS_CANVAS_PAGE_MB`, `SUMMIT_GPU_PROCESS_CANVAS_PROCESS_MB`
and `SUMMIT_GPU_PROCESS_CANVAS_TOTAL_MB` for GPU budgets. Insert `CPU_`
before the scope for fallback budgets. In `limits.html?4,512,512`, a GPU
budget of 6 and CPU budget of 1 allow three canvases. A budget of 2 for
each allows two. Call `drop()`, let the page release the surfaces, then
call `run()` again. The same count should succeed each time with zero
wrong colours.

## Measuring

Open `cost.html?rects` or `cost.html?rects&stress`. Other workloads are
`arcs`, `segments`, `sweeps`, `wedges`, `fixed`, `scaled`, `text`, `digits`,
`labels`, `sprites`, `small`, `readall`,
`readmany`, `readwrite`, `wrfall`, `wrfmany` and `wrfwrite`. The last three
ask for a CPU canvas explicitly. To measure uploads, open
`canvas-upload.html?size=1080` instead. Add `&read` to read the
image before each upload or `&partial=box` to update one rectangle.
Wait for the frame rate to settle, then use the test instance's
Summit MCP endpoint and token.

```sh
python3 engine/experiments/475-remote-canvas/measure.py --seconds 5 --samples 3
```

To run the eight workloads below, start on `cost.html?arcs` and keep
the tab visible. The command navigates this tab through all eight pages.
Each page gets two seconds to settle before measurement. For the stress
workloads replace `normal` with `stress`.

```sh
python3 engine/experiments/475-remote-canvas/measure.py --suite normal --seconds 5 --samples 1
```

Each JSON line includes the animation rate, script time per frame and the
CPU cost of the page and GPU process. `totalPercent` sums the two,
with 100% equal to one core. `cpuMsPerFrame` estimates their combined
CPU time for one animation frame. Keep the driver, display scale, power
settings and window size fixed. Rotate the mode order between rounds.
Use `--offset 3` in the second round and `--offset 6` in the third to
rotate the workload order too. With multiple samples the suite advances
the start by three workloads on each pass.

Check the actual GL renderer on the test machine. On the Detachable,
leaving the EGL vendor unspecified selected native Iris. To run Zink
set the following in the test instance before launch.

```sh
export __EGL_VENDOR_LIBRARY_FILENAMES=/boot/system/lib/summit-webkit/mesa/egl_vendor.d/50_mesa.json
export SUMMIT_GPU_DISPLAY_TRACE=1
```

Use `--require-renderer zink` in either remote mode. In local mode use
`--require-local-renderer zink`. For Iris use `"Mesa Intel"` as the
prefix. Zink on this device includes the model name Iris Xe in its
renderer string. The check matches the beginning of the name, and
writes `renderer` and `rendererProcess` into each sample. It runs
outside the timed interval.

To compare how often the drawing stream wakes the
receiver, use `SUMMIT_TEST_GPU_PROCESS_CANVAS_BATCH` with 100, 1024 and
4096 in separate runs. A read or presentation still flushes pending work.

To leave a long frame in flight, open `cost.html?rects&stress&backlog`
(64,000 rectangles) and navigate directly to `cost.html?arcs&stress` in
the same web process. Check the raster probe in `SUMMIT_CANVAS_TRACE=1`
logs. The GPU process's rendering backend allows the probe up to 100 ms
when the raster queue is required for canvases. A burst of new canvases
shares the deadline. The web process and main thread retain the 50 ms
limit. On this machine a timeout left the next canvas on the CPU for its
lifetime, with arcs running at 19–24 fps.

## Detachable results, 29 December 2026

These are medians on the Intel Iris Xe Detachable at 1920×1280, 60 Hz,
150% scale with the packaged Iris driver. Each comparison uses the remote
compositor and remote canvas, three alternating five-second samples per
setting and `&stress`. CPU is combined web and GPU process time in percent
of one core. Each pair shows the control first and the change second.

| Change and work per frame | Frames/s | Script ms/frame | CPU % |
| --- | ---: | ---: | ---: |
| Batch 32,000 rectangles | 31.3 → 32.4 | 25.50 → 17.45 | 221.1 → 182.6 |
| Batch 16,000 draws of a snapshot | 38.4 → 40.6 | 10.16 → 4.87 | 174.7 → 140.0 |
| Count transfer cost for 12 whole reads | 42.7 → 59.9 | 22.89 → 8.20 | 60.3 → 73.8 |
| Count transfer cost for 8 reads and writes | 53.0 → 59.9 | 18.02 → 7.38 | 75.7 → 67.9 |

Moving a read-intensive canvas to the CPU avoids repeated transfers.
Reading the whole canvas 12 times still costs more CPU at the higher frame
rate. The test with a single read per frame did not justify moving such
canvases unconditionally.

The device passed the normal and large check pages in all three modes.
Each ran 36 checks and skipped canvas filters, which were disabled. The
restricted renderer passed the same checks and the 150 ms late-frame
case. After the GPU process was killed, or paused for 25 seconds while
the page requested a frame, both the idle page and its worker received
loss and restoration events in the same web process. The cancelled
context stayed lost. WebGL, WebGPU, worker transfers and software video
playback also ran under the device restrictions.

All 16 native-size draw-order runs passed on the page and worker. GPU
results matched pixel for pixel across both batch controls, local drawing,
remote compositing and a restricted renderer. Forcing CPU fallback changed
115 pixels at a curve's antialiased edge. Five same-process navigations
from 64,000 rectangles to arcs produced no probe timeouts. The arcs ran at
59.8–60.0 fps.

## Comparing all three modes, 30 December 2026

The Detachable ran both suites at 1920 × 1280 and 150% scale with a
1121 × 536 CSS pixel viewport. Iris and Zink use the same Intel GPU.
Each cell lists **local / remote compositor / remote canvas and compositor**.
These are medians of three rounds with a fresh profile for each mode and
suite. The order rotated through 0/1/2, 1/2/0 and 2/0/1, starting one
step later for stress. The workload offsets were 0, 3 and 6. Each of
the 288 samples lasted five seconds. CPU is the sum for the web and GPU
processes, in percent of one core.

All three modes used fingerprinting protection and `SUMMIT_CANVAS_CPU_LAYER=1`.
None of the eight workloads request `willReadFrequently`. The two remote modes
used `SUMMIT_CANVAS_SMALL_CPU_LAYER=2`. The third also ran with these settings.

```sh
export SUMMIT_TEAM_RESTRICTIONS=test SUMMIT_TEST_WEB_NO_GPU=1
export SUMMIT_CANVAS_ACCELERATION=1
export SUMMIT_GPU_PROCESS_CANVAS_DIRECT_READ=1
export SUMMIT_GPU_PROCESS_CANVAS_SHARED_WRITE=1
export SUMMIT_GPU_PROCESS_CANVAS_FILTER=1
export SUMMIT_GPU_PROCESS_CANVAS_RECT_MESH=1
export SUMMIT_GPU_PROCESS_CANVAS_SPRITES=1
export SUMMIT_GPU_PROCESS_CANVAS_TEXT_BATCH=1
export SUMMIT_GPU_PROCESS_CANVAS_STROKES=1
```

Remote tile painting was off. The compositor used the default stream for
frames without handles. The 100 single-pixel reads moved their canvas to
the CPU in both suites. Only the stress suite also moved the whole-read
and read-and-write canvases. Both remote modes gave all 30 small canvases
their own layers.

### Iris, normal load

| Work | Frames/s | Script ms/frame | CPU % |
| --- | ---: | ---: | ---: |
| Arcs | 59.9 / 59.9 / 59.9 | 0.86 / 0.87 / 0.75 | 23.0 / 28.0 / 25.0 |
| Rectangles | 59.9 / 59.9 / 59.9 | 2.02 / 1.99 / 1.67 | 38.0 / 43.0 / 26.0 |
| Text | 59.9 / 59.9 / 59.9 | 3.05 / 3.11 / 2.79 | 34.0 / 39.0 / 36.0 |
| Image draws | 59.9 / 59.9 / 59.9 | 0.80 / 0.74 / 0.45 | 29.0 / 34.0 / 17.0 |
| Small canvases | 59.9 / 59.9 / 59.9 | 0.75 / 0.69 / 0.81 | 35.0 / 23.0 / 23.0 |
| Whole reads | 59.9 / 59.9 / 59.9 | 2.45 / 2.31 / 2.53 | 19.0 / 24.0 / 23.0 |
| Pixel reads | 59.9 / 59.9 / 59.9 | 0.81 / 0.83 / 0.87 | 15.0 / 16.0 / 16.0 |
| Read and write | 59.9 / 59.9 / 59.9 | 2.65 / 2.51 / 2.61 | 21.0 / 26.0 / 25.0 |

### Iris, stress load

| Work | Frames/s | Script ms/frame | CPU % |
| --- | ---: | ---: | ---: |
| Arcs | 59.9 / 59.9 / 59.9 | 7.35 / 7.90 / 7.05 | 122.0 / 135.0 / 137.0 |
| Rectangles | 43.5 / 41.6 / 59.7 | 15.20 / 15.31 / 13.56 | 173.0 / 173.0 / 118.0 |
| Text | 26.1 / 26.6 / 27.4 | 37.65 / 37.03 / 35.81 | 138.0 / 140.0 / 151.0 |
| Image draws | 45.7 / 45.7 / 59.9 | 6.48 / 6.48 / 3.68 | 135.0 / 138.0 / 41.0 |
| Small canvases | 59.9 / 59.9 / 59.9 | 1.07 / 0.89 / 1.06 | 32.0 / 24.0 / 23.0 |
| Whole reads | 59.9 / 59.9 / 59.9 | 12.69 / 12.52 / 12.50 | 111.0 / 110.0 / 112.0 |
| Pixel reads | 59.9 / 59.9 / 59.9 | 0.81 / 0.83 / 0.83 | 15.0 / 16.0 / 16.0 |
| Read and write | 59.9 / 59.9 / 59.9 | 9.38 / 9.52 / 9.49 | 80.0 / 83.0 / 84.0 |

### Zink, normal load

| Work | Frames/s | Script ms/frame | CPU % |
| --- | ---: | ---: | ---: |
| Arcs | 59.9 / 59.9 / 59.9 | 0.89 / 0.93 / 0.77 | 25.0 / 31.0 / 28.0 |
| Rectangles | 59.9 / 59.9 / 59.9 | 2.05 / 2.11 / 1.78 | 40.0 / 46.0 / 29.0 |
| Text | 59.9 / 59.9 / 59.9 | 3.09 / 3.14 / 2.91 | 36.0 / 42.0 / 37.0 |
| Image draws | 59.9 / 59.9 / 59.9 | 0.81 / 0.74 / 0.51 | 29.0 / 36.0 / 19.0 |
| Small canvases | 59.9 / 59.9 / 59.9 | 0.69 / 0.66 / 0.78 | 32.0 / 27.0 / 25.0 |
| Whole reads | 59.9 / 59.9 / 59.9 | 2.69 / 2.47 / 2.65 | 21.0 / 24.0 / 21.0 |
| Pixel reads | 59.9 / 59.9 / 59.9 | 0.85 / 0.81 / 0.85 | 17.0 / 18.0 / 18.0 |
| Read and write | 59.9 / 59.9 / 59.9 | 2.87 / 2.86 / 3.00 | 22.0 / 27.0 / 27.0 |

### Zink, stress load

| Work | Frames/s | Script ms/frame | CPU % |
| --- | ---: | ---: | ---: |
| Arcs | 59.9 / 59.9 / 59.9 | 7.43 / 7.95 / 7.05 | 125.0 / 141.0 / 137.0 |
| Rectangles | 41.4 / 40.2 / 59.7 | 15.47 / 15.94 / 13.53 | 173.0 / 176.0 / 121.0 |
| Text | 26.3 / 26.1 / 27.5 | 37.48 / 37.74 / 35.54 | 136.0 / 140.0 / 149.0 |
| Image draws | 47.7 / 46.9 / 59.9 | 6.39 / 6.27 / 3.77 | 137.0 / 141.0 / 44.0 |
| Small canvases | 59.9 / 59.9 / 59.9 | 1.05 / 0.87 / 1.03 | 34.0 / 26.0 / 26.0 |
| Whole reads | 59.9 / 59.7 / 59.9 | 12.49 / 12.52 / 12.51 | 110.0 / 112.0 / 112.0 |
| Pixel reads | 59.9 / 59.9 / 59.8 | 0.81 / 0.83 / 0.85 | 16.0 / 18.0 / 18.0 |
| Read and write | 59.9 / 59.9 / 59.9 | 9.45 / 9.34 / 9.53 | 81.0 / 82.0 / 85.0 |

Under stress, drawing 32,000 rectangles took 39.5 ms of combined CPU
time per frame locally and 19.8 ms with remote drawing on Iris. On
Zink the times were 41.5 and 20.3 ms. Drawing the same image 16,000
times went from 29.6 to 6.9 ms on Iris and 28.7 to 7.4 ms on Zink.
These are medians of CPU time per frame, calculated for each sample.

The extra work of remote drawing still shows on some pages. For 15,000
arcs the same measure rose from 20.4 to 22.9 ms on Iris and from 20.9
to 22.9 ms on Zink. Text was faster but also used more CPU per frame.
One full read and write per frame cost 4 to 5 points more CPU. Repeated
reads stayed near 60 frames/s after migration to the CPU. Recheck other
GPUs before choosing defaults.

The renderer check in `measure.py` passed 18 checks on this device.
For each of the three modes it accepted the expected renderer and
rejected both the opposite driver and a model name embedded in the
renderer string. Each mode and driver pair used a fresh profile.

### Stroke batch sizes

The stress runs of [cost.html](cost.html) draw 15,000 arcs, 24,000 line
segments or 15,000 arcs with varying sweeps per frame. The four columns
below are the median frames per second at each message limit. Each
driver ran four rounds of four seconds per case with the order rotated.
These tests used the remote canvas and compositor, stroke paint reuse,
fingerprinting protection and no readback migration. The trace confirmed
the selected renderer on every run.

| Driver and workload | 64 | 128 | 256 | 512 |
| --- | ---: | ---: | ---: | ---: |
| Iris arcs | 57.5 | 57.9 | 56.9 | 57.6 |
| Iris lines | 34.9 | 34.3 | 34.5 | 34.5 |
| Iris varying sweeps | 53.3 | 53.3 | 54.8 | 53.9 |
| Zink arcs | 57.7 | 58.1 | 58.8 | 58.2 |
| Zink lines | 35.3 | 34.7 | 35.0 | 35.1 |
| Zink varying sweeps | 55.3 | 54.0 | 55.0 | 55.3 |

There was no consistent benefit from larger messages. The experiment
keeps 64. In the separate [draw order check](stroke-order.html), all
eight Iris runs and seven of eight Zink runs passed. At the 512 limit
one Zink page run differed at a single pixel in the solid 64-arc case.
Each run compared 7,815,168 pixels. The worker passed the same case.

## Earlier Detachable measurements

In the results below, **Iris** selects the packaged native renderer
and **Auto** leaves EGL selection to the system. Earlier notes called
that second setting Zink. The logs did not confirm it, and subsequent
launches with automatic selection reported native Iris. Use the
explicit renderer checks above for comparisons between drivers.

## Direct reads and rectangle meshes

On the same Detachable, compare the third mode with each option off and
then on. Each number is the median of three five-second samples, alternating
the order between rounds. The first two rows keep the normal CPU migration
rule. The next two set `SUMMIT_CANVAS_WHOLE_READS=0` to keep
measuring the GPU path even after repeated full reads.

| Work per frame | Option | Frames/s | Script ms/frame | Combined CPU % |
| --- | --- | ---: | ---: | ---: |
| One whole read | Direct read | 59.9 → 59.9 | 3.96 → 3.71 | 31.7 → 30.7 |
| One read and write | Direct read | 59.9 → 59.8 | 4.09 → 3.93 | 34.1 → 33.5 |
| 12 whole reads | Direct read | 42.1 → 47.4 | 23.30 → 20.55 | 61.2 → 62.7 |
| Eight reads and writes | Direct read | 52.7 → 55.5 | 18.24 → 17.23 | 75.4 → 74.4 |
| 4,000 rectangles | Mesh | 59.9 → 59.8 | 1.73 → 1.69 | 44.6 → 26.5 |
| 32,000 rectangles | Mesh | 32.4 → 56.4 | 17.48 → 16.63 | 183.6 → 135.0 |

Both interrupted reads returned transparent pixels with and without direct
reads. The page then painted red in the same process after restoration.
Both options remain off by default.

## Clipping, repeated images and text

The first rectangle test separated draws with an empty save and restore.
Canvas could skip that pair, so the two sides of the comparison could
both be batched. Adding a translation inside each pair and testing
rectangular, nested and full-canvas clips exposed differences on Iris
and Auto. In the rectangular case 28 pixels differed with triangles
and four with sprites. Those cases now keep the ordinary drawing calls
until the clip is gone.

After that change, each of 14 runs passed 3,538,944 comparisons for
rectangles and 5,013,504 for images. The runs covered page and worker
canvases, local drawing, the two remote modes, both EGL settings, batching
disabled and CPU fallback. The log confirmed the use of triangles and
`drawAtlas` on eligible draws. The text test passed on the page and
worker with batching on and off on both settings. It also passed with
all three drawing options on. Screenshots in the six pairs matched.

The following measurements use the GPU process for drawing and
compositing on the Detachable. Compare the corresponding drawing option
off and on, keeping the other settings fixed. Each number is the median
of three alternating or rotating five-second runs on Iris.

| Work per frame | Option | Frames/s | Script ms/frame | Combined CPU % |
| --- | --- | ---: | ---: | ---: |
| 2,000 image draws | Sprites | 59.9 → 59.9 | 0.47 → 0.41 | 31.6 → 16.3 |
| 16,000 image draws | Sprites | 40.1 → 59.9 | 4.92 → 4.09 | 139.1 → 46.7 |
| 4,800 digits | Text batching | 59.9 → 59.9 | 4.97 → 2.99 | 122.8 → 97.7 |
| 4,800 labels | Text batching | 59.8 → 59.8 | 5.97 → 3.83 | 152.7 → 123.3 |

For comparison, local drawing took 94.0% CPU for the digits and 120.3%
for the labels. The labels and digits use simple repeated strings.
The ordinary text test above changes the string more often.

The blob option took combined CPU from 97.2% to 55.7% for repeated
digits and from 123.1% to 109.3% for short labels with batching.
Local drawing changed from 95.6% to 59.4% and from 119.1% to 100.3%.
All four comparisons stayed at 59.8–59.9 frames/s. For changing text,
remote drawing went from 27.9 to 27.7 frames/s and local from 26.2 to
24.7. These are medians of three alternating five-second runs per
setting. Leave the option off for the regular matrix.

## Large canvas uploads

Serve `canvas-upload.html` and use `?size=boundary`, `?size=720`,
`?size=1080` and `?size=1440`. Add `&read` for a full read before each
upload. Call `begin()` after warmup, then `result()` after four seconds
and sample process CPU over the same interval.

These Detachable runs used Iris, normal fingerprinting protection
and a 2 MiB cutoff for shared writes. Each entry gives local drawing,
remote drawing and remote drawing with shared writes. Both remote modes
used the remote compositor and direct reads. Values are medians of
three rounds, rotating the order of the modes. CPU includes the page
and GPU processes and uses one core as 100%.

| Operation | Frames/s | Script ms/frame | CPU % |
| --- | ---: | ---: | ---: |
| Upload 1024 × 512 | 59.8 / 59.9 / 59.9 | 0.81 / 0.40 / 0.43 | 13.2 / 28.9 / 16.7 |
| Upload 1280 × 720 | 60.0 / 59.9 / 59.8 | 1.00 / 0.72 / 0.72 | 15.3 / 39.1 / 20.8 |
| Upload 1920 × 1080 | 59.8 / 59.9 / 59.9 | 1.58 / 1.65 / 1.49 | 23.9 / 69.1 / 27.5 |
| Upload 2560 × 1440 | 59.8 / 59.9 / 59.7 | 2.28 / 2.76 / 2.72 | 35.6 / 110.2 / 42.9 |
| Read and write 1280 × 720 | 59.8 / 59.9 / 59.8 | 6.01 / 8.90 / 6.77 | 43.1 / 83.0 / 53.2 |
| Read and write 1920 × 1080 | 59.9 / 37.1 / 59.8 | 12.32 / 26.57 / 14.36 | 88.7 / 104.0 / 107.8 |
| Read and write 2560 × 1440 | 45.2 / 23.3 / 37.3 | 21.51 / 42.43 / 26.25 | 110.2 / 103.6 / 109.1 |

The large uploads are much closer to local drawing. The largest read
and write case still costs almost five additional milliseconds in
script per frame. The 1080p case still uses more CPU, even though it
now keeps up with the display. In 26 page and worker runs on Iris and
Auto, 534,660,620 pixels matched the expected bytes. This included
a five-second mapping expiry, CPU fallback and ordinary copies.

### Partial uploads

Use `canvas-upload.html?size=1080&partial=box` and repeat with `pixel`,
`rows` and `strip`. These are medians of three four-second runs at
1920 × 1080 on Iris. Each column gives script time per frame in
milliseconds and CPU as a percentage of one core. All four modes ran
at 59.8–60.0 frames/s. The remote modes used ordinary messages for
the whole source, shared memory for the whole source, or ordinary
messages carrying only the selected rectangle.

| Changed area | Local | Whole source | Shared source | Rectangle only |
| --- | ---: | ---: | ---: | ---: |
| 1 pixel | 0.34 / 9.7 | 0.95 / 55.3 | 0.80 / 15.2 | 0.02 / 11.4 |
| 127 × 89 | 0.33 / 10.4 | 0.90 / 57.9 | 0.83 / 15.9 | 0.04 / 13.1 |
| 1920 × 16 | 0.33 / 10.3 | 0.93 / 57.9 | 0.90 / 15.7 | 0.03 / 13.3 |
| 47 × 1080 | 0.48 / 11.4 | 0.95 / 58.7 | 0.88 / 19.3 | 0.11 / 15.1 |

The subset fixture passed 81 checks on each of 30 page and worker
runs on the Detachable, covering 1,451,093,280 pixels. The runs included
Iris and Auto, a local control, restricted web processes, clipped
updates, changes to the source immediately after the call, CPU drawing
after exhausting the GPU budget and an idle interval longer than the
mapping lifetime.

### Shared uploads below 2 MiB

To exercise smaller uploads, enable shared writes and direct reads.
Compare `SUMMIT_TEST_GPU_PROCESS_CANVAS_WRITE_KB=2048` with `64`
using `canvas-upload.html?size=256k` and the other sizes below. Each
pair gives combined CPU as a percentage of one core, ordinary upload
first, then shared. Each number is the median of three four-second
samples on Iris. Add `&read` for the last column.

| Size argument | Source | Upload | Read and upload |
| --- | --- | ---: | ---: |
| `128k` | 256 × 128 | 13.0 → 11.4 | 18.4 → 16.5 |
| `256k` | 256 × 256 | 15.1 → 11.6 | 19.8 → 17.2 |
| `512k` | 512 × 256 | 17.6 → 13.3 | 21.6 → 21.8 |
| `1m` | 512 × 512 | 22.7 → 17.7 | 39.1 → 39.9 |
| `small` | 800 × 480 | 23.4 → 15.2 | 28.9 → 29.3 |
| `below` | 1024 × 511 | 26.8 → 16.1 | 33.9 → 33.8 |

The experiment uses 256 KiB as the first size where sharing an upload
alone saved more than three percentage points. The read and upload
case changed little from 512 KiB upwards. All uploads held 59.8–60.0
frames/s. The 512 × 512 read and upload ran at 56.2 and 56.4 frames/s.

### Reusing a larger readback mapping

Use `canvas-upload.html?size=1080&read&prime`. The first, oversized
read leaves room for the following reads. Enable direct reads and shared
writes. Compare `SUMMIT_TEST_GPU_PROCESS_CANVAS_EXACT_READ=1` with the
default. A single `read into a prefix of shared memory` message should
appear in the second run. In the table each pair compares the separate
buffer with writing straight into the start of the mapping. These are
medians of three four-second samples on Iris.

| Image | Frames/s | Script ms/frame | Combined CPU % |
| --- | ---: | ---: | ---: |
| 800 × 480 | 59.9 → 59.9 | 3.25 → 3.15 | 27.6 → 27.0 |
| 1280 × 720 | 59.9 → 59.8 | 6.15 → 5.73 | 50.9 → 49.4 |
| 1920 × 1080 | 59.6 → 59.8 | 12.31 → 11.22 | 92.9 → 86.9 |
| 2560 × 1440 | 43.1 → 46.9 | 22.46 → 20.42 | 110.7 → 112.5 |

At 1440p the extra frames cost slightly more CPU in total. Page script
still receives its own copy of the returned pixels.

## Checking remote tile painting on the Detachable

The two tile fixtures passed 144 picture checks in 16 runs with
local GPU painting, remote painting, text batching on and off, and
the fallback without GL fences. Both settings matched their respective
local reference images. Another 64 captures alternated sparse and
full-layer changes. All 28 labels remained visible. Twenty more
pictures of the coloured wall and the translucent overlay matched
the local GPU renderer at every pixel.

With the web process denied graphics devices, both EGL settings
recovered the animation after a GPU process exit, a 25-second pause,
a raster reset, and compositor context loss before or after painting.
All 30 captures matched local GPU painting, the original page process
survived, and the log showed new GPU tile recordings after recovery.
With both canvas budgets at 1 MiB the six captures matched CPU tile
painting. Repeated losses and a refused replacement reached the local
fallback on both settings. Its translucent overlay differed by at most
one channel value from the GPU compositor using CPU tiles. All 12
captures in the fallback matched the local software compositor with
`LIBGL_ALWAYS_SOFTWARE=1` exactly.

Scrolling 400 cards by 40 CSS pixels per frame gave 59.88 and 59.94
frames/s with remote GPU tiles, using 18.9% combined CPU on each
setting. The corresponding CPU tile runs with the remote compositor
used 23.5% and 23.8%. These figures come from a single 241-frame run
per mode and setting. Both final pictures with remote GPU tiles had
two pixels differing by five channel levels from local GPU painting.
No pixel differed by more.

## Repeated text draws on the Detachable

On this Iris Xe device, a pair of independent draws can differ at a
few glyph pixels. Two reads of the same draw always agreed. Comparing
two fixed canvases can therefore count a single drawing difference
360 times. The rectangle and CPU drawing controls agreed throughout.

The table uses the three redraw URLs above, with remote drawing, direct
reads and glyph batching. Each entry covers 955,514,880 pixel pairs.
The last column sets `INTEL_DEBUG=noccs` for just the test session
before starting Summit. This is a Mesa diagnostic that disables Intel
colour compression. Summit leaves the driver settings alone.

| EGL selection | Different pixels | Different with `noccs` |
| --- | ---: | ---: |
| Iris | 35 | 0 |
| Auto | 43 | 0 |

The packaged build at `063a60672` also reproduced the differences on
both settings with local drawing. A separate local test of text alone
compared 849,346,560 pixels per test on each EGL setting. On Iris and Auto
respectively, 60 and 51 differed at the normal settings, 31 and 21 with
fast clears disabled, and zero with `noccs`. These observations apply
to this device. They do not establish which component is responsible.

With `INTEL_DEBUG=noccs`, all 24 comparisons of repeated text also
matched across page and worker canvases on both settings. Each comparison
covered 72 drawings, with text batching and blob reuse varied separately.

## Worker 2D frames and GPU recovery

A remote worker used to transfer each cloned image buffer to the page's
rendering stream. During recovery a page could wait in `FlushContextSync`
for that transfer. In a captured stall the main thread was in
`PlaceholderLayerContents::copyFrame` while the GPU process was idle.
The worker now finishes its own bitmap copy and shares the immutable
pixels with the page. An older queued frame can be discarded without
putting a buffer into the GPU process's transfer heap. The page keeps
the mapping alive for presentation, `drawImage` and `ImageBitmap`.
Other formats and colour spaces keep the transfer path.

Use `SUMMIT_GPU_DISPLAY_TRACE=1` and look for
`shared a worker canvas bitmap`. Set `SUMMIT_WORKER_CANVAS_BITMAP=0` for
the transfer path. With fingerprinting protection off in a test profile,
open [worker-snapshot.html](worker-snapshot.html). Try `?black`, `?cpu`,
`?black&cpu`, `?height=1080` and `?height=1080&black`. The worker draws
16 frames, resizes and holds still while the page checks the new frame
and its snapshot of the previous one. Expect PASS and 192 checks.

For animation use `?rate&height=1080`. Call `begin()`, wait five seconds
and call `measurement()`. This reports frames drawn by the worker, which
can exceed the refresh rate. Use Summit's frame counter for the view.
On the Detachable the following medians are from three rounds on Iris,
rotating local drawing and the two remote modes. Each cell gives view
frames/s and combined web and GPU CPU as a percentage of one core.

| Height | Local | Transfer | Shared bitmap |
| ---: | ---: | ---: | ---: |
| 480 | 60 / 9.8 | 60 / 31.7 | 60 / 27.2 |
| 720 | 60 / 12.7 | 60 / 81.6 | 60 / 61.1 |
| 1080 | 60 / 10.0 | 60 / 159.2 | 60 / 116.3 |
| 1440 | 60 / 16.4 | 44 / 195.4 | 54 / 165.2 |

The shared bitmap removes one copy, but the worker still reads back all
the pixels on every frame. At 1080p this costs more than a full CPU core.

### Keeping a worker canvas in the GPU process

With both remote switches on, try `SUMMIT_WORKER_CANVAS_TEXTURE=1`.
The first frame supplies a bitmap for the layer. For subsequent frames
the GPU process retains the raster snapshot by connection, canvas and
version. Script can ask for that exact snapshot even when the worker
has moved on. A quiet layer requests a copy asynchronously. After the
last copy arrives, the page can repaint it if the GPU process exits.
A crash while the canvas is changing can still leave an older image
until the next successful draw. This option is off by default.

The texture path accepts sRGB BGRA8 canvases up to 4,096 pixels per
side and 4,194,304 pixels overall. This path retains up to three frames per
canvas. Across worker 2D textures the GPU process limits retained frames
to 256, with 32 × 1,048,576 pixels per web process and twice that in total.
Other sizes, unsupported formats and frames that exceed the budget
use the existing copy path. Check for `retained a worker 2D canvas texture`
with `SUMMIT_GPU_DISPLAY_TRACE=1`.

The table uses the same `?rate` test as above. Each cell is view frames/s
and combined CPU as a percentage of one core. The columns are medians of
three rotating five-second runs per EGL setting on the Detachable. The worker
drew up to 67 frames/s on a display refreshing at 60 Hz.

| EGL selection | Height | Local | Shared bitmap | Texture |
| --- | ---: | ---: | ---: | ---: |
| Iris | 480 | 60 / 9.9 | 60 / 27.2 | 59 / 8.6 |
| Iris | 720 | 60 / 14.5 | 60 / 60.8 | 59 / 12.7 |
| Iris | 1080 | 60 / 9.9 | 60 / 115.5 | 60 / 9.0 |
| Iris | 1440 | 60 / 16.5 | 52 / 164.4 | 59 / 14.9 |
| Auto | 480 | 60 / 11.5 | 59 / 26.9 | 60 / 8.7 |
| Auto | 720 | 60 / 11.5 | 60 / 60.1 | 60 / 9.4 |
| Auto | 1080 | 60 / 17.0 | 60 / 120.5 | 60 / 11.5 |
| Auto | 1440 | 60 / 18.2 | 54 / 163.5 | 59 / 15.0 |

For a visual check, use a view at least 840 by 200 CSS pixels with
[worker-snapshot.html?sequence&height=1080](worker-snapshot.html?sequence&height=1080).
Use a fresh test profile with fingerprinting protection off. When the
title reads Running, run the following from this directory with Pillow,
`MCP_URL` and `MCP_TOKEN` for that test instance.

```sh
python3 check-worker.py --require-texture
# End the test instance's GPU process while the same tab stays open.
python3 check-worker.py --held
```

The checker reads two 16-bit frame numbers and six colour samples in
each of 24 captures. It then asks for one last draw, terminates the
worker and compares the placeholder, `drawImage` and `ImageBitmap`.
The second check moves the canvases so the old front buffer cannot
pass it. Repeat at 480, 720 and 1440, and with `&black`. Leave out
`--require-texture` for the bitmap, local and `&cpu` controls.

All 336 captures had consistent frame numbers and colours on Iris and
Auto. Twelve checks after ending the GPU process displayed the final
frame in the new position with a new GPU process. These checks include
both remote controls and the four texture sizes on each setting. The
local control was checked during animation and after stopping the worker.
Separately, 48 snapshot tests with resizing and 24 worker display tests
passed with textures enabled and disabled. The protected snapshot runs
included remote tile painting.

### Pacing worker frames

Set `SUMMIT_WORKER_DISPLAY_RATE=1` to try the document's preferred
rendering rate for worker animation callbacks. The main thread updates
the rate when screen properties change. Workers still use their own
timers and keep drawing when the document is busy. A worker with no
reported rate keeps the usual interval. This is a timer target and
does not synchronise callbacks to the display scan.

On a 60 Hz display open [worker-timing.html?fps=60](worker-timing.html?fps=60).
Repeat with `&2d`, `&nested` and both. The page checks cancellation, two
callbacks on one tick, progress during a busy main thread and recovery
after a long worker task. The final picture should be green over blue.
Use a different `fps` value for a different target.

Open [worker-resume.html?gl](worker-resume.html?gl). Navigate away and
return with Back twice. Check `Drawing 0`, `Drawing 1` and `Drawing 2`.
The top half should turn from red to green and back to red. The bottom
half stays blue. Repeat with `?2d`, `?cpu` and a timer alone (`?clock`).

On the Detachable the eight tests with the rate override ran at 59.99
callbacks per second. The eight controls ran at 66.27 to 66.58. Both
drivers passed all 24 navigation checks between them. The override is
opt-in because the timing change can reduce worker texture throughput.

### Four-canvas recovery

Open [canvas-flush.html](canvas-flush.html) with accelerated remote
canvases. Select Continue at frames 41, 82 and 123. Wait for PASS at
frame 164 with 56 completed checks. This verifies four drawing rates,
resizes and copies of earlier frames. In the test instance end the GPU
process once, then examine `window.flushResult`. The expected result is
one occurrence of each ID from 0 to 3 in each of `lost` and `restored`.
Order can vary. Check the two colours on each canvas against `expected`.

In a development build on Iris, the four canvases sometimes received
two pairs of events each after one GPU process exit. The same test on
Zink reported a single pair per canvas. Count the events even if the
picture looks correct. These runs included a separate experiment with
flush signalling, which is absent from this patch.

### Several GPU surfaces in one tab

Use [mixed-recovery.html](mixed-recovery.html) on localhost or HTTPS
with remote canvas and compositor, GPU tiles and WebGPU. Enable the
following in a fresh test profile.

```sh
export SUMMIT_WEBGPU=1 SUMMIT_GPU_PROCESS_TILES=1
export SUMMIT_WEBGL_SHARED_IMAGE=1 SUMMIT_WORKER_WEBGL_TEXTURE=1
export SUMMIT_WEBGPU_ASYNC_DISPLAY=1 SUMMIT_VIDEO_PLANES=1
export SUMMIT_CANVAS_ACCELERATION=1 SUMMIT_FINGERPRINTING_PROTECTION=0
```

Use `?active` to keep all the canvases drawing between checks. Add
`&still` to leave out the generated NV12 video track. With Pillow,
`MCP_URL` and `MCP_TOKEN` set for the test instance, run
`python3 check-mixed.py --before state.json`. End only the listed GPU
process. Then run `python3 check-mixed.py --after-restart state.json`.
Use `--save directory` on both runs to keep the pictures. Repeat with a
pause and resume of that GPU process. Use `--after-resume state.json` if
the process stayed alive and `--after-restart state.json` if the timeout
replaced it. The helper never signals a process.

The test checks nine positions on each of eight surfaces, including the
last colours before the interruption and two new sets of colours. It
requires the original tab and web process. A restart must lose and restore
each of the two 2D and two WebGL contexts once. WebGPU loses its device
once and the page obtains another on the next draw. A CPU canvas must
keep its context. A resume with the same GPU process must cause no losses.

On the Detachable, 30 snapshot cases and 24 worker display checks
passed across Iris and Auto. The mixed workload passed 20 active GPU
process restarts in fresh profiles, ten per setting. The web process was
denied GPU access. Each run logged one GPU process exit and no page or
compositor stalls. With the page still drawing, a four-second pause
resumed on the same GPU process. A 25-second pause replaced it on both
settings. In these earlier tests,
an active page could block during the pause. An idle page kept the
same GPU process across a 25-second pause on both settings.
A physical GPU reset remains untested.

### Page timers during a GPU process stall

Add `&timing` to the mixed test and set `SUMMIT_WORKER_CANVAS_TEXTURE=1`.
The before check starts a 40 ms interval after verifying phase 1. The
after check requires ticks, includes the time until the last picture
passes, and fails for a gap over one second. Active drawing reports
its longest gap separately. The timer must continue even when no
new picture can reach the screen.

On 30 December 2026 the Detachable ran all four combinations of active
or idle canvases and video present or absent. Each ran with seven- and
25-second suspensions on Iris and on Zink. All 16 checks passed. With
a seven-second suspension the same GPU process resumed. At 25 seconds,
active drawing or a video track caused a frame timeout and replacement.
With `?still&timing`, no new picture was requested during the pause.
The original GPU process resumed after both delays.

The longest timer gap was 84 ms. With active drawing, the longest
gap between draws was 7.04–7.12 seconds for a short pause and 15.02
seconds for a long one. The latter includes the IPC timeout. The
original tab and web process displayed the expected colours again
in every case.

Eight separate runs of the shared `frame-wait.html` test with `?2d`
or `?2d&solo` passed on these drivers. Keep accelerated canvas on and
use `--no-gpu-devices` together with `--frame-wait pause` for seven
seconds or `--frame-wait restart` for 25. The longest page timer gap
was 45 ms. After detecting the timeout the compositor sent a recovered
frame in 95–117 ms. These tests suspend a GPU process and leave the
hardware running.

## Checking the scratch buffer for protected canvas reads

Keep fingerprinting protection on and open
[filter-check.html](filter-check.html) and `?worker`. Repeat with
`?alpha` for translucent pixels, `?peer` to use an accelerated reference
and both together. With the worker, append options as `&alpha` or
`&peer`. The test changes the size of the readback mapping, alternates
between two canvases and checks full, partial, out-of-bounds and
single-pixel reads. It overwrites returned arrays and retains them while
using the canvas again. Changing the array must leave the canvas alone,
and subsequent reads and uploads must leave that array alone.

Each page should report PASS, 48 checks and 10,791,320 pixels. Examine
`window.filterResult`. The number of changed channels can vary with the
salt. Compare independent accelerated canvases for all byte values.
For comparisons with the CPU canvas, the input avoids ties in conversion
to premultiplied colour, where CPU and GPU round differently.

All 120 runs on the Detachable passed, covering 5,760 checks and
1,294,958,400 pixel comparisons. The local control used Iris. Each setting
also ran seven remote configurations. These covered direct reads and
shared writes separately and together, both off, filtering off, a 1 MiB
GPU canvas budget and a test profile without fingerprinting protection.
The trace confirmed use of the mapping with shared writes and protection
enabled on both EGL settings.

On Iris we also timed three rounds of five seconds per setting, with
direct reads, shared writes and protection on throughout. The two columns
show medians with `SUMMIT_GPU_PROCESS_CANVAS_FILTER` off and on. CPU sums
the percentage of one core used by the web and GPU processes.

| Work per frame | Script ms, off / on | CPU %, off / on |
| --- | ---: | ---: |
| One full read | 2.49 / 2.32 | 20.5 / 19.6 |
| One full read and write | 2.70 / 2.47 | 23.8 / 22.7 |
| Solid colour | 2.65 / 2.46 | 22.4 / 21.5 |
| Bars | 4.04 / 3.56 | 29.7 / 25.8 |
| Gradient | 2.76 / 2.55 | 20.8 / 19.5 |
| Detail | 22.42 / 22.52 | 95.9 / 95.7 |

Use `cost.html?readall` and `?readwrite` for the first two and
[canvas-read-patterns.html](../../../tests/fixtures/gpu/canvas-read-patterns.html)
for the rest. The detailed image spent almost all its time in the filter
and showed little change. With `SUMMIT_CANVAS_READ_RULE=0` to keep the
heavy cases on the GPU, twelve reads improved from 19.1 to 20.1 frames/s
and eight reads and writes from 30.4 to 33.5. These cases still benefit
much more from moving the canvas to the CPU.
