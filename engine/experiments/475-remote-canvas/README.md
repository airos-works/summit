# Drawing 2D canvases in the GPU process

This is the step 5 experiment for [#475](https://github.com/airos-works/summit/issues/475).
The normal build ignores `webkit.patch`. The experiment uses the air/OS
remote compositor and keeps the usual behaviour until explicitly enabled.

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

Small canvases, `willReadFrequently` canvases and canvases moved to the CPU
by the readback rule stay in the web process. For a remote canvas, a frame
with at least eight complete reads includes the cost of moving all those
pixels in the estimate. A solid, unclipped, untransformed rectangle with
ordinary blending has a lower estimated draw cost. This keeps the usual
ten consecutive heavy frames and the state checks in #798. Set
`SUMMIT_GPU_PROCESS_CANVAS_WHOLE_READS=0` to compare the original estimate.
`SUMMIT_CANVAS_READ_LOG=1` reports moves and CPU canvas layers.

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

## Checks

For byte comparisons use `SUMMIT_FINGERPRINTING_PROTECTION=0` in the test
profile. For the restricted configuration add the following to the third
mode on air/OS with `restrict_team()`. Leave canvas acceleration enabled.

```sh
export SUMMIT_TEAM_RESTRICTIONS=test SUMMIT_TEST_WEB_NO_GPU=1
export SUMMIT_HARDWARE_VIDEO=0 SUMMIT_GPU_DISPLAY_TRACE=1
```

- Open `checks.html` and `checks.html?big` to exercise small and accelerated
  canvases. A disabled feature such as canvas filters is a separate skip.
  Repeat with `SUMMIT_TEST_GPU_PROCESS_CANVAS_LATE_MS=150` to miss the
  compositor's 100 ms deadline. Check the final picture as well as the
  readback results.
- Use `pictures.html` for gradients, paths, compositing and images. Compare
  at identical page scale and device scale. Page tiles and dedicated
  canvas layers can sample fractional edges differently.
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
`arcs`, `wedges`, `fixed`, `scaled`, `text`, `sprites`, `small`, `readall`,
`readmany`, `readwrite`, `wrfall`, `wrfmany` and `wrfwrite`. The last three
ask for a CPU canvas explicitly. Wait for the frame rate to settle, then
use the test instance's Summit MCP endpoint and token.

```sh
python3 engine/experiments/475-remote-canvas/measure.py --seconds 5 --samples 3
```

Each JSON line includes the animation rate, script time per frame and the
CPU cost of the page and GPU process, with 100% equal to one core. Keep the
driver, display scale, power settings and window size fixed. Rotate the mode
order between rounds. To compare how often the drawing stream wakes the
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
