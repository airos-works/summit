# The GPU process (#475, #524)

What runs where on the GPU, what the GPU process does today, and the design
for taking compositing out of the web process. Measured on 18 December 2026
unless a line says otherwise. The aim is a web process that needs no GPU
device. The GPU process still runs driver code on behalf of pages.
Moving it out of the web process lets the kernel restriction call
(#523, air/OS) and bubblewrap (#486, Linux) deny web processes access
to GPU device nodes once all local GPU work has moved.

## Where the GPU is used today

| Work | air/OS x86-64 | air/OS ARM64 | Linux |
| --- | --- | --- | --- |
| WebGL commands | GPU process (default) | web process, command thread (#405); GPU process opt-in | GPU process on GBM displays |
| WebGPU (opt-in, #456) | GPU process | GPU process | not built |
| Tile painting | web process: Skia on the GPU on NVK, on the CPU elsewhere (#198) | web process, CPU | web process, Skia on the GPU |
| 2D canvas | web process, Skia on the GPU | web process, Skia on the GPU | web process, Skia on the GPU |
| Compositing (TextureMapper, threaded compositor) | web process | web process | web process |
| Presenting | web process: direct present into app_server's frame buffer, a shared target, or a read-back bitmap | same | web process: DMA-BUF the interface imports |
| Video decoding | web process (FFmpeg, VA-API, NVDEC, Cedar) | web process | web process (GStreamer, VA-API, NVDEC, V4L2) |

Android has its own GPU service (opt-in, `android.md`), left to the Android
work. On every platform the web process still opens the GPU driver: for
compositing, presenting, GPU tile painting, accelerated 2D canvases and
hardware video decoding. Moving WebGL alone does not let a sandbox close the
device.

## WebGL and WebGPU in the GPU process by default

On air/OS x86-64 both already default to the GPU process when the engine is
built with `ENABLE_GPU_PROCESS` (CI builds are): WebGL unless
`SUMMIT_GPU_PROCESS_WEBGL=0` (`SummitWebPagePreferences.cpp`), WebGPU unless
`SUMMIT_GPU_PROCESS_WEBGPU=0` (`Navigator.cpp`). Both switches need
`--testing` in an installed Summit. WebGPU itself stays opt-in
(`SUMMIT_WEBGPU=1`, the owner's decision in #456). ARM64 keeps the command
thread: on the ROCK 5 the bitmap round trip halves Aquarium at 5,000 fish
(19 against 38 fps, [WebGL](webgl.md)). Android is decided separately.

Re-checked in a QEMU VM (llvmpipe, 6 cores, CI 20261217.0529): a
`GPUProcess` team starts with the first WebGL page, and
`webgl-process.html` (53 checks), `webgl-packing.html` (45) and
`webgl-recovery.html` pass. After the GPU process was killed, the recovery page
logged `lost` and then `restored` in the same web process and document, and a
new GPU process started. The X399 was not available for a new measurement:
it runs an older air/OS (hrev 2966) that cannot run current builds. Its
16 December numbers are in [WebGL](webgl.md): both paths reached the
display's 60 fps.

The 400-cube scene of `tools/bench/pages/webgl.html` in that VM, four runs
of each in ABBA order (VM numbers, software GL):

| WebGL commands | Runs (fps) | Median |
| --- | --- | ---: |
| GPU process | 21.5, 22.0, 22.3, 23.4 | 22.2 fps |
| Command thread in the web process | 30.9, 32.7, 36.2, 39.3 | 34.4 fps |

With llvmpipe the GPU process's read-back into a shared bitmap and the
compositor's upload are CPU copies that compete with drawing. This is the
same frame transfer that costs the ROCK 5, and the compositing design below
removes it: the compositor would use the WebGL texture where it was drawn.
The default stays as it is: the GPU process on x86-64, the command thread on
ARM64.

## Testing the GPU process on air/OS

Use a fresh `--testing` instance for each comparison. Start with
`SUMMIT_GPU_PROCESS_COMPOSITING=1` and `SUMMIT_GPU_DISPLAY_TRACE=1`.
On x86-64 this runs the compositor and WebGL in the GPU process.
WebGPU also needs `SUMMIT_WEBGPU=1`. The
[display checker](../tools/haiku-vm/test-gpu-display.py) connects to that instance
through `MCP_URL` and `MCP_TOKEN`.

| What to check | Additional setting or test |
| --- | --- |
| [A web process without graphics devices](#testing-without-device-access) | Use the restriction self-test, software video decoding and CPU canvases. Check the selected tab with `--no-gpu-devices`. |
| [Draw rate, delivered frames and CPU](#measuring-webgl-and-webgpu-on-airos) | Use `--measure-display webgl` or `--measure-display webgpu` with the matching benchmark. |
| [WebGL bitmap reuse](#reusing-webgl-display-bitmaps) | Set `SUMMIT_WEBGL_REUSE_BITMAP=1`. This keeps extra storage for released frames. |
| [WebGL textures](#sharing-a-webgl-texture-with-the-compositor) | Set `SUMMIT_WEBGL_SHARED_IMAGE=1`. For [workers](#worker-textures-on-airos), add `SUMMIT_WORKER_WEBGL_TEXTURE=1`. Test recovery as well as speed. |
| [WebGPU bitmap reuse](#reusing-webgpu-display-storage) | Set `SUMMIT_WEBGPU_REUSE_BITMAP=1`. The [display path](#webgpu-presentation) still reads back the texture. |
| [Video planes](#video-pictures-as-planes) | Use generated frames or clips. Check the decoder separately from where the picture is composited. |
| [Recovery](#a-gl-context-lost-in-a-gpu-process-that-lives-on) | Check context loss, process exit and [a stalled frame](#keeping-page-timers-running-during-a-stalled-gpu-frame) separately. |

With remote compositing, bitmap reuse and shared WebGL textures are
opt-in. Test them separately to distinguish the cost of allocating
storage from the cost of reading pixels. The [accelerated 2D canvas experiment](../engine/experiments/475-remote-canvas/README.md)
requires a separate build. See
[what remains before changing the default](#what-remains-before-enabling-remote-compositing-by-default).

## Measurements for the compositing design

Two costs decide where compositing and painting should go: painting tiles on
the CPU instead of the GPU, and what crosses between processes each frame.

**GPU against CPU tile painting.**

- X399, GTX 1070 through NVK, MotionMark 1.3.1: 444 with GPU tiles against
  397 with CPU tiles when they were first measured
  ([performance](performance.md)). After the GL fence fixes of 10 November
  2026 (70a32df and two Mesa changes), the scores were 619 against 457. That
  is why GPU tiles are on for NVK alone. The ROCK 5's Panfrost gained
  nothing, so every other air/OS GPU already paints on the CPU.
- Tesla P4 on NVIDIA's 580 driver, Linux: Summit GNOME in an Ubuntu 26.04
  container with 8 cores, under headless weston drawing on the GPU at about
  40 Hz. Painting on the CPU (`WEBKIT_SKIA_ENABLE_CPU_RENDERING=1`, which
  moves both tiles and 2D canvases) was not slower than painting on the GPU:

  | Painting | MotionMark runs | Median | Scroll page, median |
  | --- | --- | ---: | ---: |
  | GPU (default) | 951, 1002, 1041, 1590, 1704 | 1041 | 37.8 fps |
  | CPU | 1122, 1445, 1871, 1985, 2123 | 1871 | 39.2 fps |

  The CPU run scored higher in each of the five GPU/CPU pairs, which were run
  one after the other. The test medians were:

  | Test | GPU | CPU |
  | --- | ---: | ---: |
  | Multiply | 258 | 558 |
  | Canvas Arcs | 3791 | 4141 |
  | Leaves | 819 | 798 |
  | Paths | 5860 | 9149 |
  | Canvas Lines | 12354 | 24824 |
  | Design | 151 | 181 |
  | Suits | 333 | 1174 |

  The build server was busy with other builds (load 16 to 39 on 56 threads),
  so single runs vary a lot. MotionMark is WebKit/MotionMark main, served
  locally. The test interval was 15 s, and the target was fixed at 30 fps
  because the frame-rate detection switched between 30 and 45 at 40 Hz.
  Images was left out in both modes: with GPU painting it hangs the web
  process's main thread in NVIDIA's driver, waiting on GPU work (#687). With
  CPU painting it completes. Each run also scrolled
  `tools/bench/pages/scroll.html` 600 frames, 40 px a frame (the idle rate
  was about 40 fps).

**What a composited frame carries.** The compositor timing trace
(`SUMMIT_COMPOSITOR_TIMING_TRACE=1`) in the VM, per composition:

| Page | Tiles uploaded | Tile megapixels | Draws | Read-back to the UI process |
| --- | --- | --- | --- | --- |
| `scroll.html`, 400 frames, 60 fps | median 3, 95th percentile 8 | 0.08, 0.36 | 19, 24 | 5.9 ms, 7.6 ms |
| MotionMark, 9,641 frames | median 12, 95th percentile 123 | 0.51, 0.89 | 12, 173 | 4.2 ms, 8.5 ms |

The layer properties that change in a frame are small next to the tiles. If
the tiles are painted into shared memory, a compositor in another process
reads the same pixels that today's compositor thread uploads. Moving them
needs no extra copy. The read-back, or the direct present that replaces it
on real GPUs, moves with the compositor.

## Options

**A. The GPU process paints.** The web process records display lists and
the GPU process plays them (`RemoteRenderingBackend`, Cocoa's
`UseGPUProcessForDOMRendering`). In the pinned engine (d36e87a2) this exists
for Skia only as CPU painting: `allocateImageBufferInternal` in
`RemoteRenderingBackend.cpp` makes `ImageBufferShareableBitmapBackend`
buffers except where IOSurface exists. `DrawingArea::supportsGPUProcessRendering()`
is false for coordinated graphics. Only the Windows port uses it
(`USE(GRAPHICS_LAYER_WC)`, DOM rendering in the GPU process by default).
On air/OS and Linux it would add a serialization of every painting command
to CPU painting that the web process already does. It gains speed only with a
Skia GPU (Ganesh) backend for remote image buffers, which does not exist.

**B. The web process paints on the CPU; the GPU process composites.** Tiles
go into shared memory, and the layer tree's changes go to the GPU process
each frame. The GPU process composites and presents. Upstream, the Windows
port works this way: `RemoteWCLayerTreeHost` and `WCScene` in
`GPUProcess/graphics/wc` keep a `TextureMapperLayer` tree in the GPU
process, and tiles arrive as `ShareableBitmap`s.

**C. The compositor stays in the web process, and its GL calls go to the
GPU process** (Chrome's command buffer before its display compositor moved to
the GPU process). Rejected: TextureMapper calls GL directly (about 150 calls in
`texmap/`). Every call would need rewriting in upstream code that changes with
each engine update. Fences and read-backs become round trips. Tile textures,
GPU tiles and video frames would still need a way across, so it solves less
than B.

## Decision: B, on Summit's coordinated graphics

B, keeping the coordinated-graphics layer model rather than switching to the
Windows port's `GraphicsLayerWC`. The Haiku and WPE ports depend on the
threaded compositor for scrolling, compositor animations and damage. Summit's
occlusion, filter and backdrop caches, and direct present, live in
`TextureMapperLayer` and `AcceleratedSurface`. All of that moves with the
compositor unchanged. Upstream already commits layer changes at one point
that can be serialized: `CoordinatedPlatformLayer::commitPendingRenderingUpdateProperties()`
on the main thread, applied on the compositor thread by
`CoordinatedSceneState::flushCompositingState()` (layers added and
removed, per-layer `RenderingUpdateProperties`, scrolling positions, tile
updates).

What B costs and gains, from the numbers above:

- GPU tile painting is lost where it is on. On NVK on air/OS that costs
  MotionMark 619 to 457 on the X399. Every other air/OS GPU already paints on
  the CPU and loses nothing. On Linux on the Tesla P4, CPU painting scored
  higher than GPU painting (the runs above). A later step
  can paint tiles on the GPU in the GPU process (tile display lists played
  into Ganesh, Chrome's out-of-process rasterization), where that measures
  faster.
- WebGL, WebGPU and, later, video frames are composited where they are
  drawn, without the bitmap round trip (22 to about 34 fps in the VM, 19 to
  38 on the ROCK 5 at 5,000 fish).
- Each frame sends one message with the changed layers and tile handles,
  which adds one hop between the web process and the screen. Its latency is
  not measured yet: step 2 below measures it.

## Design

**Web process.** Layout, style and painting as now. `SkiaPaintingEngine`
paints tiles on the CPU into shared-memory buffers (areas on air/OS,
memfds on Linux), with no GL context. The scrolling thread moves layers as
now. In place of `ThreadedCompositor` rendering with TextureMapper, a
compositor proxy encodes each composition into one stream message:

- layers added and removed;
- changed layer properties;
- scrolling positions;
- tile updates, with buffer handles and dirty rectangles;
- contents changes: image buffers, video frames, WebGL and WebGPU display
  buffers by identifier, scrollbar buffers.

The proxy keeps every tile buffer and the layer state. After a GPU process
exit it sends the whole scene again.

**GPU process.** One remote compositor per drawing area, built from the code
that runs in the web process today:

- the `TextureMapperLayer` tree and `CoordinatedBackingStore`;
- animations (`TextureMapperAnimation`);
- occlusion and the filter and backdrop caches;
- damage;
- the render targets of `AcceleratedSurface`, including direct present
  (`DirectPresentHaiku.h`) and shared targets on air/OS, and the DMA-BUF
  swap chain on Linux.

The remote compositor tells the web process when a frame is done (frame
pacing) and hands the frame to the UI process. The UI process's
`AcceleratedBackingStore` messages then come from the GPU process.
WebGL and WebGPU frames are textures in the same process. The compositor
samples them directly instead of reading them back.

**2D canvas.** Accelerated canvases leave with the GL context. The two
candidates are WebKit's remote canvas (`UseGPUProcessForCanvasRendering`,
available on Haiku, CPU-backed upstream) and CPU canvases in the web process.
On the P4, CPU canvases were not slower: Canvas Arcs 4141 against 3791,
Canvas Lines 24824 against 12354. Measure on air/OS's GPUs too before
choosing.

**Video (#524).** First, decoded frames go to the GPU process in shared
memory, as tiles do. Then decoding moves to the GPU process
(`RemoteMediaPlayerProxy`, as on Cocoa), which takes VA-API, NVDEC and Cedar
out of the web process. On Linux upstream `UseGPUProcessForMediaEnabled`
is not offered with GStreamer. That part is new work for both ports.

**Fonts (#524).** Not affected by compositing: layout needs fonts in the web
process. Open them read-only before the restriction (#523) or have the UI
process hand them over.

**Switch.** `SUMMIT_GPU_PROCESS_COMPOSITING=1`, a testing switch, until it
is the default where it is not slower. Then `=0` keeps the web-process
compositor for comparisons.

**What web processes no longer need**, once compositing, canvas and video
have moved:

- air/OS: the GPU and video devices leave the per-team allow-list of the
  restriction call (#523). The devfs GPU nodes kept at 666 for web processes
  can be tightened.
- Linux: the DRM render nodes and `/dev/nvidia*` leave the web process's
  bubblewrap binds. `/dev/nvidia-uvm` leaves when decoding does.

## Steps

Each step lands on its own, behind the switch, tested with scrolling, video,
WebGL, WebGPU when on, capture, and recovery after the GPU process exits.

1. Serialize the commit inside the web process (the encoder and the applier
   run back to back in one process), with the same pixels. This shows that
   the boundary is complete and measures the encoding cost.
2. A remote compositor in the air/OS GPU process that renders the scene and
   presents through a shared target. The web process paints CPU tiles into
   areas. Measure the latency that the extra hop adds.
3. Direct present from the GPU process, and frame pacing.
4. WebGL and WebGPU display buffers composited by identifier, without the
   bitmap transfer.
5. 2D canvas, then video frames, then decoding in the GPU process (#524).
6. Default on air/OS where it is not slower; then the same on Linux
   (DMA-BUF targets, memfd tiles).
7. GPU tile painting in the GPU process where it measures faster (NVK).

As of 30 December 2026, steps 1 through 4, damage and tiles that follow
an animation run behind the switch on air/OS. Frame identifiers avoid
sending the same pixels back to the compositor. Only eligible WebGL
textures can avoid readback altogether. Step 5 includes video planes and
CPU canvas layers. Accelerated 2D canvas in the GPU process requires
the [experimental patch](../engine/experiments/475-remote-canvas/README.md).
Normal builds ignore that patch. Hardware decoding, the default switch,
Linux compositing and remote GPU tile painting remain open.

## Steps 1 and 2: what is in

**The switch.** `SUMMIT_GPU_PROCESS_COMPOSITING`, read once per web process:

| Value | Frames |
| --- | --- |
| unset or `0` | composited in the web process as before |
| `in-process` | step 1: each frame's layer changes are encoded, decoded and applied in the web process, then composited there |
| `1` | step 2: composited in the GPU process; `in-process` when the web process gets no GPU process |

On air/OS with `1`, neither a spare nor its first composited page needs a
local EGL display. The compositor opens its stream to the GPU process and
sends CPU tiles. Remote WebGL, including workers, and opt-in remote WebGPU
can draw without a local GL context. An image bitmap or a WebGL readback uses
a CPU buffer if the process has no display yet. An accelerated 2D canvas,
local WebGL or fallback to local compositing still opens the display. A
local texture then gets a context in its share group on the compositor
thread before the first frame that reads it. `SUMMIT_EAGER_GPU_DISPLAY=1`
still requests a display at startup.

**Device check, 29 December 2026.** Serve
[`deferred-display.html`](../tests/fixtures/gpu/deferred-display.html) over
HTTP. Start a fresh Summit with that page, `--testing`,
`SUMMIT_GPU_PROCESS_COMPOSITING=1` and `SUMMIT_GPU_DISPLAY_TRACE=1`. Set
`MCP_URL` and `MCP_TOKEN` for Summit and run
[`python3 tools/haiku-vm/test-gpu-display.py`](../tools/haiku-vm/test-gpu-display.py)
with Pillow installed. It checks the trace, the frame presented to the
view and the web process's compositor report. The first two rectangles
are green and blue, with no local GL renderer. The button adds a yellow
one. Only then should the web process make its display and report a GL
renderer, vendor and version. These fields describe the local context.
They also update when restoring a hidden page or falling back to local
compositing after a GPU process failure.

For driver comparisons add `--require-renderer zink` or
`--require-renderer "Mesa Intel"` on the Detachable. The check uses the
start of the **GPU process** GL renderer name. The name for Zink also
contains “Intel” and “Iris”. Start a fresh Summit per driver so that the
trace only describes the current run. With `--frame-wait software` the
prefix applies to the initial renderer before the switch to software.

On an Intel Iris Xe Detachable running air/OS hrev60207+5087, the previous
build (063a60672) opened `/dev/dri/renderD128` twice in the first web
process before the button. With the change, `fdinfo` showed no graphics
device there and `listimage` showed neither Mesa's EGL driver nor Intel's
Vulkan driver until the button. The spare stayed clear, including when it
took a tab with animated CSS. The plain page and the 14-canvas test picture
matched the old build pixel for pixel with the switch off and on, comparing
each mode against itself.

- In six fresh launches (three per setting, ordered off/on/on/off/off/on
  for `SUMMIT_EAGER_GPU_DISPLAY`), the first web process of a plain page
  with a fixed layer had a median 52.2 MiB allocated with deferred EGL and
  88.3 MiB with eager EGL. These are sums of the `alloc.` column of
  `listarea` two seconds after launch. They include shared areas.
- The WebGL process and packing fixtures passed 53 and 45 checks. Ending
  the GPU process delivered loss and restoration in the same web process.
  The WebGPU fixture passed before and after a restart with a
  `willReadFrequently` sampling canvas.
- Losing the remote compositor's GL context before or after drawing frame
  seven recovered in about 40 ms without local EGL. Repeated loss or
  refusal fell back to local compositing in about 1.1 s. All four runs
  returned to 60 fps.
- The hardware decoder still opened the render device while playing a
  1080p clip. With `SUMMIT_HARDWARE_VIDEO=0` the web process held no graphics
  descriptors and the clip played at 30 fps. The web process still has
  permission to open the device.

<a id="testing-without-device-access"></a>
**Testing without device access.** On air/OS with `restrict_team()`, repeat
the test above with these extra settings and pass `--no-gpu-devices` to
the script.

```sh
export SUMMIT_TEAM_RESTRICTIONS=test SUMMIT_TEST_WEB_NO_GPU=1
export SUMMIT_CANVAS_ACCELERATION=0 SUMMIT_HARDWARE_VIDEO=0
```

The first line removes the web process's grants for graphics and decoder
devices, Mesa's cache and driver settings in the restriction self-test only.
It also checks that opening the device nodes fails with access denied. The
second line selects CPU canvases and software video decoding. All three
rectangles should be visible without opening a local display. The test
requires access denied on at least one graphics node under `/dev/dri/`,
`/dev/graphics/` or `/dev/nvidia*`. The probe must pass in the web
process displaying the page. A decoder device alone or a successful
test in the spare process is insufficient.

You can combine `--no-gpu-devices` with another fixture. For example,
add it to `--webgl-history` or `--webgpu-history`. The script checks
the selected page's process, the kernel self-test result, the local
display trace and the process's renderer report. Use
`--require-renderer` to check the GPU process too. With the remote
canvas experiment, keep accelerated canvas enabled when checking
its drawing and recovery.

On the Detachable, both the page and the spare got access denied for
`/dev/dri/renderD128`, `/dev/dri/card0` and `/dev/graphics/framebuffer`.
The GPU process held the graphics descriptors. The 98 WebGL checks, the
WebGPU test and 1080p playback still worked, including after ending the GPU
process. The denial check failed as expected with the normal policy,
`=log`, and `=test` without the extra switch. On both Iris and Zink,
20 history tests and 20 more with translucent pixels passed with
graphics devices denied, including held images across a GPU process
restart.

<a id="measuring-webgl-and-webgpu-on-airos"></a>
**Measuring WebGL and WebGPU on air/OS.** Serve the corresponding
[WebGL](../tools/bench/pages/webgl-display.html) or
[WebGPU](../tools/bench/pages/webgpu-display.html) page. Open one
visible tab in a fresh test instance with the environment described
under **Testing without device access**. Use localhost or HTTPS and
`SUMMIT_WEBGPU=1` for WebGPU. For example, open
`webgl-display.html?height=1440&worker` with `SUMMIT_WEBGL_REUSE_BITMAP=1`
and `SUMMIT_WEBGL_SHARED_IMAGE=0`. Set `MCP_URL` and `MCP_TOKEN` for
that instance.

```sh
tools/haiku-vm/test-gpu-display.py --measure-display webgl --seconds 4 \
    --require-renderer 'Mesa Intel' --no-gpu-devices --require-reused-mapping
```

For `webgpu-display.html?height=1080&latency`, use
`--measure-display webgpu`. Change the renderer prefix to match the
driver being tested. It identifies the GL compositor. A WebGPU adapter
can use a different driver. Omit the mapping requirement when testing
new handles or textures. Each invocation waits two seconds, then
samples for 1–10 seconds (default 5). Only the JSON result goes to
standard output.

- `fps` counts canvas draws, including those a worker finishes between
  frames. `viewFps` counts frames delivered to the page view over the
  last sample window. The two intervals can differ by the time spent
  issuing the measurement commands. Neither counts physical scanouts.
- `webPercent` and `gpuPercent` use 100% for one CPU core. Multiplying their
  sum by 10 and dividing by the relevant frame rate gives
  `cpuMsPerFrame` for draws and `cpuMsPerViewFrame` for delivered frames.
  Keep the viewport, refresh rate and scale fixed when comparing runs.
- `viewGapP95Ms` measures gaps between delivered frames. With `&latency`
  on the WebGPU page, `taskDelay` also describes how soon a queued
  script task ran after submission. A lost context or a change of tab
  or process invalidates the sample.

Two-second samples on the Detachable illustrate the distinction. A
1080p worker drew 66.6 frames/s on each driver. The view received
59.5 frames/s on Iris and 60 on Zink. On Iris that was 5.56 CPU ms
per draw and 6.22 per delivered frame. Across both drivers the tool
accepted twelve WebGL and WebGPU samples. It rejected four controls
that lacked the requested bitmap reuse or graphics device denial.

**A reset between frames.** An unrelated offscreen read can be the first
work to notice that the raster thread has replaced its context. The queue
tells the page and workers about the reset without waiting for another
frame. An idle 2D canvas can then send `contextlost` and `contextrestored`
(#867). If a saved copy survived (#933), the canvas instead gives its layer
a fresh texture. Reading a pixel from the saved copy does not check what
the layer displayed.

An idle worker may hold only the context. The JavaScript bindings for
`OffscreenCanvas` and its 2D context must keep each other reachable through
the same `CanvasBase` address. Otherwise garbage collection can discard
the canvas wrapper and its listeners before a reset. Open
[offscreen-listeners.html](../tests/fixtures/gpu/offscreen-listeners.html)
to check both directions and listener delivery on the page and in a worker.
Look for `PASS` with `collected` true in both results. If collection did
not run, repeat the test.

Repeat the device check with `SUMMIT_CANVAS_RASTER_LOSE_AFTER=40` in a
fresh process for each case, with local 2D acceleration enabled.

- Use [canvas-recovery.html](../tests/fixtures/gpu/canvas-recovery.html) and
  `--raster-loss`. The page and a worker each restore an idle canvas.
  Also try the check after 25 seconds idle to allow garbage collection.
  A second canvas cancels restoration. The three rectangles should change
  from red, red and blue to green, the page background and blue.
  Repeat with `--raster-loss --require-cpu-layer` and
  `SUMMIT_CANVAS_CPU_LAYER=1 SUMMIT_CANVAS_READ_LOG=1`. The CPU canvas
  still owns its blue pixels after a reset, but its layer also needs a
  new texture. This case used to report success in script and show the
  page background in place of blue.
- Set `SUMMIT_KEEP_STILL_CANVASES=1` and use
  [canvas-still-loss.html](../tests/fixtures/canvas-still-loss.html) with
  `--still-canvas`. The script checks the forced reset and samples the red
  picture in the presented frame. The page checks readback and no events.

On the Detachable, 063a60672 left the first page waiting until another
repaint. On the second, a pixel read red but the picture disappeared.
Both tests passed with the fix, with remote compositing off and on.

**Two reads and a repaint.** The display can combine drawing changes
until the next frame. A protected pixel read can consume the work for
fingerprinting protection earlier. Keep the two areas separate so a new
draw within the old display damage still gets processed on the next
read. A small update after a full read should leave distant pixels alone.

Open [canvas-repaint.html](../tests/fixtures/gpu/canvas-repaint.html)
with normal fingerprinting protection. It checks two sizes in one task,
including a repeated read, an identical repaint, a clear and repaint,
`putImageData()` and a partial repaint. Repeat with `?cpu`, `?worker`
and `?worker&cpu`. With `SUMMIT_FINGERPRINTING_PROTECTION=0` add
`unprotected` to the query to require the original bytes. The title
should be `PASS` in each case.

**Reading flat colours.** With fingerprinting protection on, each pixel
is compared with nearby pixels before any colour is adjusted. The seven
interior pixels of nine identical RGBA pixels always keep their values.
Compare two overlapping spans in the current row, including any earlier
change to the left neighbour. Process the ends and all other pixels
individually. This also preserves whether the caller needs to write the
result back into the canvas.

Open [canvas-read-patterns.html](../tests/fixtures/gpu/canvas-read-patterns.html)
with the normal protection setting. Try `?solid`, `?bars`, `?gradient` and
`?detail`. Each checks repeated reads and an identical repaint of 800×480
pixels. Add `&cpu` to request a CPU canvas. After the title becomes
`PASS`, call `begin()`, wait four seconds, then call `result()`.

On the Detachable with Iris, median script time per frame over three
four-second runs fell from 5.46 to 2.51 ms for a solid colour and
from 7.11 to 4.39 ms for bars. The gradient took 7.71 and 6.78 ms
and the detailed pattern took 25.88 and 25.40 ms. The earlier build
needed `SUMMIT_CANVAS_DAMAGE_COALESCING=0` to pass the repaint check.
With coalescing off on both builds, a separate trial gave 2.29 ms
and 4.32 ms for the first two patterns with the faster scan.

For a horizontal gradient, eight adjacent pixels can each match the
pixels immediately above and below. Check both rows against the current
row before skipping these columns. The check uses the live pixels, so
a change on the preceding row still counts.

On SSE2, after the first writeback request, compare the four opposing
pairs of neighbours at once for interior pixels. Select the bounds
in the original order, preserving strict comparisons on every channel.
The first and last rows, the ends of each row and other CPUs use the
scalar search. The salt, hash and clamping rules are unchanged.

Repeating the same three four-second measurements with the normal
protection and damage settings gave these medians in ms per frame.

| Pattern | Horizontal runs | With columns and paired comparisons |
| --- | ---: | ---: |
| Solid | 2.51 | 2.33 |
| Bars | 4.39 | 3.61 |
| Gradient | 6.78 | 2.45 |
| Detail | 25.40 | 21.98 |

Detail went from 39.0 to 44.5 fps. The other three stayed near 60.
The device passed the repaint checks on the page and worker with
the local and remote compositors. The engine test also compares the
paired search against a scalar reference on 240,000 neighbourhoods.
A separate device check ran the complete pixel loop with WebKit's
hash on 30,842,966 pixels. The output bytes and the decision to
write them back matched the original scalar loop in every case.

For longer runs, compare another 64 bytes at a time, leaving the last
matching pixel as a neighbour. When the first eight columns of a row
match above and below, check the rest of the row. A sequence of identical
rows needs the usual pixel checks only at its two ends. Compare with the
live row above and keep the same writeback decision even when a row starts
with transparent pixels.

On the Detachable a separate comparison against the previous loop using
WebKit's hash matched all bytes and writeback decisions on 41,465,166
pixels in 29,000 buffers. The engine test changes individual bytes and
checks truncated buffers. For 800×480 images the median time inside the
pixel loop over three runs fell from 0.111 to 0.042 ms for solid grey,
0.281 to 0.117 ms for a horizontal gradient and 0.106 to 0.068 ms for
transparent pixels.
Random RGBA data took 9.07 and 8.95 ms. All four browser patterns passed
on both Iris and Zink with local and remote compositing.

**A reset during a pixel read.** The raster task that notices a lost
context can itself be a read. If the context cannot be made current or
Skia fails to copy the requested rows, clear the entire destination.
The allocation can be uninitialized. Clearing every row also prevents a
partial read from looking like a complete frame.

Open [canvas-read-reset.html](../tests/fixtures/gpu/canvas-read-reset.html)
with `SUMMIT_FINGERPRINTING_PROTECTION=0` for byte comparisons. The page
checks solid fills, clipped reads, an entirely outside read and one pixel.
Repeat in a fresh instance with `?reset` and
`SUMMIT_CANVAS_RASTER_LOSE_AFTER=20`. Run
`tools/haiku-vm/test-gpu-display.py --read-reset` to check a transparent
interrupted read, both events and the restored red canvas on screen.

**Reading a worker canvas.** With Skia and TextureMapper, a worker could
show its last frame while the first `drawImage()` from the page still read
transparent black. The page only requested a copy from the worker on that
first read. The layer and the canvas element now use the same snapshot.
If the page is busy, the next task takes only the latest complete frame,
including its size and origin-clean flag.

Run the device check with
[worker-placeholder.html](../tests/fixtures/gpu/worker-placeholder.html)
and `--worker-canvas`. The worker stops on green. The first and second copies
and the worker's own canvas must all show green. Try the plain URL,
`?small`, `?cpu`, `?small&cpu`, `?busy` and `?busy&cpu`. The last two hold
the page for 600 ms while the worker draws.

The Detachable passed all six cases with local compositing, remote
compositing and remote compositing with graphics devices denied and CPU
canvases. Before the fix the first copy was blank in both compositing
modes. In a separate 1920 × 1080 CPU canvas animation, keeping a copy for
each queued frame grew the web process from 82 to 380 MiB of allocated
areas during the pause. With one pending frame it stayed near 74 MiB.
These are `listarea` samples, including shared areas.

**WebGL in a worker.** With Skia and TextureMapper, the GPU process
already returns an immutable picture to the worker. The page can use
the same pixels for the layer, the first `drawImage()` and PNG export,
even when the worker has exited. With remote compositing on air/OS the
reply also identifies that frame to the compositor. The page only makes
an image buffer if it needs one, for example when attaching a layer
after drawing stops. Set `SUMMIT_WORKER_GPU_BITMAP=0` for comparison.

Use [worker-gpu.html](../tests/fixtures/gpu/worker-gpu.html) and
`--worker-gpu --require-worker-bitmap` with `SUMMIT_GPU_DISPLAY_TRACE=1`
and fingerprinting protection off for exact pixels. The upper row shows
three resized canvases with opaque, straight and premultiplied alpha.
The lower row shows their first copies. Try `?stop`, `?hidden&stop` and
`?busy`. With the worker still running, end the test GPU process once.
Add `--after-gpu-restart` to verify the new colours after restoration.

On the Detachable the 36 checks passed, including worker exit, delayed
layer attachment and GPU process loss. These are medians
of three alternating five-second runs of
[webgl-display.html](../tools/bench/pages/webgl-display.html) with
`?worker&height=1080` and the other heights below. Remote compositing
was on, with Iris. The rate counts presented frames. CPU is the web and
GPU processes together in percent of one core.

| Drawing buffer | Display fps, copy → reuse | CPU, copy → reuse |
| --- | ---: | ---: |
| 1280 × 720 | 60 → 60 | 66.0% → 35.4% |
| 1920 × 1080 | 60 → 60 | 125.0% → 64.3% |
| 2560 × 1440 | 42 → 60 | 127.1% → 105.4% |

**Worker exit during a busy task.** An identifier can outlive its GPU
context. If the worker closes before the page can present the last
frame, the page may still show an older frame even when a script reads
the right pixels. After delivering the last queued frame, the page
submits its immutable bitmap again without the identifier and asks the
renderer to flush the layer.

Open [worker-held.html](../tests/fixtures/gpu/worker-held.html) with
`?close` and run `tools/haiku-vm/test-gpu-display.py --worker-held`.
Use remote compositing and disable fingerprinting protection in the
test profile. The page keeps one task busy for 180 ms while the worker
draws ten more frames. The first read still has to see frame 17. After
the task ends, the canvas and its copy must both show frame 27. Repeat
with `?resize&close`, `?v1&resize`, `?straight&preserve&close` and
`?opaque&close`. With `?stop` the worker is terminated on frame 17.

On the Detachable, the final frame had stayed at 17 in 11 consecutive
runs with `?close`, even though the copy showed 27. After the fix all
142 runs passed, including 96 closes and 16 GPU process restarts after
the worker had stopped drawing.

<a id="worker-textures-on-airos"></a>
**Worker textures on air/OS.** To try this with remote compositing, set
`SUMMIT_WEBGL_SHARED_IMAGE=1` and `SUMMIT_WORKER_WEBGL_TEXTURE=1`.
The two switches are off by default. An eligible worker can publish a
texture while the page keeps a reference to that exact frame. A page
that needs the pixels can read the frame even after a resize, further
draws or worker exit. The GPU process reads any outstanding versions
before releasing their drawing buffers. The connection that created a
frame owns it. Closing that connection drops all of its versions.

The GPU process retains up to three frames per context, 16 megapixels
per frame, 32 per web process and 64 in all, with at most 256 frames
across the process. The pixel limits use multiples of 1,048,576.
A frame that does not fit takes the bitmap path. The first frame and
periodic recovery frames still include pixels. The page requests a
snapshot after the frame stops changing. A GPU process exit before
that copy completes can lose recent texture-only pixels.

For the same worker test, set `SUMMIT_GPU_DISPLAY_TRACE=1` and add
`--require-shared-texture`. With `?single` and `?single&delay` the
worker must still be able to publish frame 18 after a script read or
a snapshot. With `?idle`, wait one second after “Awaiting read”, end
the test GPU process and add `--after-gpu-restart`.

[worker-many.html](../tests/fixtures/gpu/worker-many.html) uses three
workers and nine WebGL canvases. The middle worker closes while the
page is busy. Run `tools/haiku-vm/test-gpu-display.py --worker-many`
on the plain URL and with `?width=1619` and `?width=2051`. The page
makes 108 checks. The display test samples 54 places after the middle
worker exits. All 18 runs passed on Iris and Zink with shared textures,
the bitmap path alone and shared images disabled.

The table compares the worker texture switch off and on, both with
shared images enabled. These are medians of three alternating five-second
runs of the worker display benchmark above, on the Detachable with Iris.
The 18 captures had the expected colours and marker positions.

| Drawing buffer | Display fps, bitmap → texture | Combined CPU, bitmap → texture |
| --- | ---: | ---: |
| 1280 × 720 | 60 → 60 | 34.0% → 15.8% |
| 1920 × 1080 | 60 → 60 | 66.4% → 17.8% |
| 2560 × 1440 | 60 → 60 | 104.3% → 27.6% |

Use `?contexts=2d` or `?contexts=mixed` to repeat the nine-canvas
test with 2D or a mixture of all three contexts in each worker. Add
`&width=1619` or `&width=2051` to change the drawing buffer widths.

**A worker ending just before the GPU process exits.** Stopping the
worker releases its placeholder source. If a delivery is queued, it keeps
the source alive until the page has taken the last frame. For a texture
without pixels the page requests the final bitmap straight away. Only
one asynchronous copy can be outstanding. A reply for an older frame
cannot replace a newer frame.

With the two texture switches and tracing on, try
[worker-held.html](../tests/fixtures/gpu/worker-held.html) with
`?stop&idle` and `?exit&idle`. The first ends the worker from the page.
In the second the worker calls `close()` itself. Add `&large` for
1920 × 1080. Wait for **Awaiting read**, end only the test instance's
GPU process, then run the following command.

```sh
python3 tools/haiku-vm/test-gpu-display.py --worker-held --after-gpu-restart --require-shared-texture
```

The first read after the restart must see frame 17. The original and
the copy must both display that frame in the same web process. The
trace must show that the page copied the texture. For the ordinary
bitmap path omit `--require-shared-texture`.

A kill can still race the final read. In a new series at 1080p the test
requested termination 0, 6 or 30 ms after observing **Awaiting read**.
All 24 runs passed across Iris and Zink with both `?stop` and `?exit`.
An immediate request lost the last frame in an earlier trial. Allow
time for the copy to complete when checking the steady state.

A quiet worker may still be alive. The page waits for a gap in its
frames, allowing for recent slow frames, before requesting a backup.
This delay ranges from 25 to 100 ms. On the Detachable the live worker
test (`?idle&large`) used four trials at each of four delays.
The test requested GPU termination 0, 30, 60 or 120 ms after
observing **Awaiting read**. The previous 100 ms polling loop preserved
the frame only at 120 ms, in 4 of 16 trials. The new delay preserved it
in 14. Both misses were with no additional wait. This still
leaves a window before the copy completes.

**WebGPU in a dedicated worker.** With Dawn, a dedicated worker can
request WebGPU through its own connection to the GPU process. A nested
worker uses its own dispatcher too. This requires a secure context, an
enabled WebGPU setting and the remote backend. Asking an OffscreenCanvas
for the context before reading `navigator.gpu` must satisfy the same
checks. There is no fallback to a local driver on a worker thread.

Serve [worker-webgpu-access.html](../tests/fixtures/gpu/worker-webgpu-access.html)
on localhost with `SUMMIT_WEBGPU=1`. With normal protection the test
checks for hidden adapter and device information, changed bytes from
a texture and exact bytes from a computation buffer. Test
`?unprotected` with `SUMMIT_FINGERPRINTING_PROTECTION=0`. Test `?off`
separately with WebGPU disabled, with `SUMMIT_GPU_PROCESS_WEBGPU=0` and
over ordinary HTTP away from localhost. Add `nested` to run inside a
second worker and `repeat` to request and destroy ten devices. Each
case should report `PASS`.

For display and recovery open
[worker-gpu.html?webgpu](../tests/fixtures/gpu/worker-gpu.html?webgpu)
on localhost with protection off. Run the same worker display check
as for WebGL above. Use `&stop`, `&hidden&stop` and `&busy`. The worker
draws BGRA8, RGBA8 and half-float RGBA. After device loss, it requests
another adapter and device and configures the three canvases again.

On the Detachable, the access checks passed for workers and nested
workers, including ten successive devices in one worker. With Iris
or Zink and GPU device access denied to the web processes, a GPU
process restart produced a device loss and a second set of 21 passing
checks in the original tab. This also worked with drawing in progress.
After a 25-second suspension, resuming the GPU process let the worker
draw again without reporting a spurious loss.

**Displaying a CPU canvas.** The web process can hand a CPU canvas to
the compositor at canvas resolution. Skia shares a
snapshot until the next write. This saves repainting the canvas into page
tiles at the display scale. Script still draws and reads locally. Try
`SUMMIT_CANVAS_CPU_LAYER=0` to compare with tile painting.

Both compositors can keep a layer when repeated reads move an HTML canvas
to the CPU (#798). See [the measurements](performance.md#keeping-a-layer-when-a-canvas-moves).
The remote compositor also uses a layer for `willReadFrequently`. Set
`SUMMIT_CANVAS_CPU_LAYER=1` to try this locally too. The canvas has to meet the acceleration
area threshold and fit in 4096 pixels on a side and 4 megapixels in all
(16 MiB at four bytes per pixel). It must be 8-bit sRGB at scale 1. The
page painter handles explicit image scaling modes such as `pixelated`,
transforms, masks, clip paths, rounded corners, blending and filters.

Run [cpu-presentation.html](../tests/fixtures/gpu/cpu-presentation.html)
with `SUMMIT_GPU_PROCESS_COMPOSITING=1 SUMMIT_CANVAS_READ_LOG=1` and run
the device check with `--cpu-canvas`. It checks the move to the CPU and
both layer choices in the trace, changes the contents and scaling mode,
and checks the displayed colours and one-pixel stripes.

On the Detachable with the native Intel driver, both the local and remote
checks passed. A separate check with device access denied to the web process
kept the displayed pixels and script reads correct across a GPU process
restart. In eight pictures with different CSS, seven matched tile painting
exactly. In the plain scaled picture 270 pixels differed by at most two
levels per channel.

The table gives medians of three alternating five-second runs of the
800 × 480 [cost.html](../engine/experiments/475-remote-canvas/cost.html) workload,
with native Intel graphics, 150% display scale and remote compositing.
CPU is the combined web and GPU processes as a percentage of one core.
The first canvas starts accelerated and moves to the CPU. The others
request `willReadFrequently`.

| Work per frame | Tiles, CPU | Own layer, CPU | Tiles, fps | Own layer, fps |
| --- | ---: | ---: | ---: | ---: |
| 100 one-pixel reads | 91.8% | 21.7% | 58.4 | 59.9 |
| 100 one-pixel reads from a CPU canvas | 88.9% | 22.0% | 58.8 | 59.9 |
| 12 whole reads | 145.9% | 81.9% | 58.9 | 59.9 |
| 8 whole reads and writes | 137.0% | 70.3% | 58.9 | 59.8 |

**Small animated canvases.** With CPU layers enabled, try
`SUMMIT_CANVAS_SMALL_CPU_LAYER=1` to give a small CPU canvas its own layer
after it changes in three different rendering updates at most 100 ms apart.
This is off by default. It applies below the acceleration threshold, from
8,192 through 32,768 pixels, with the same format and CSS limits as above.
A web process can reserve 32 such layers. That bounds the extra snapshots
to 4 MiB. Transport buffers and compositor textures take additional space.
Changing the canvas size, clearing its layer or destroying its context
releases the reservation.

Open [small-grid.html](../tests/fixtures/gpu/small-grid.html) with remote
compositing, the small canvas switch and `SUMMIT_CANVAS_READ_LOG=1`. Run
the device check with `--small-canvas`. It checks 90 points including
transparent areas at each step. Drawing once should create no layers.
Animation should create 30. The check then changes the dimensions and
scaling of some canvases and restores them.

On the Detachable, 30 animated 150 × 100 canvases in `cost.html` used
46.9% of one core in tiles and 31.0% with layers. With the heavier workload
the figures were 49.2% and 32.7%. All four stayed near 60 fps (same
measurement as above). In the grid check, combined allocations reported by
`listarea` after animation grew from 98.7 to 103.5 MiB, including shared
areas. With 360 canvases the trace showed 32 promotions.

For more canvases, try `SUMMIT_CANVAS_SMALL_CPU_LAYER=2`. This lowers the
minimum to 2,048 pixels and charges one unit per 4,096 backing pixels,
rounded up. A web process gets 256 units. This keeps the same 4 MiB
limit on snapshots. A canvas with an identity transform such as
`translateZ(0)` can also use a layer it already has. A non-identity
transform, a clip path or a change to nearest-neighbour sampling still
prevents use of the snapshot.

Open [tiny-grid.html](../tests/fixtures/gpu/tiny-grid.html) with a fresh
log and a view at least 960 × 512 CSS pixels. With remote compositing,
mode 2 and `SUMMIT_CANVAS_READ_LOG=1`, run
`tools/haiku-vm/test-gpu-display.py --tiny-canvases --require-layer-budget`.
The count should start at zero, reach 256 after animation at 50 × 50,
then reach 64 at 128 × 128. The seven steps cover 320 canvases including
those painted into tiles after the budget fills. Repeat with `?identity`
for the identity transform. For a local compositor or other settings,
omit `--require-layer-budget`. Use `?tall` for a manual scrolling check.

On the Detachable with remote compositing, 240 pictures in
[canvas-small.html](../tools/bench/pages/canvas-small.html) used 119.9% of
one core at 57.6 fps with small layers off and 56.5% at 59.9 fps with
mode 2. With `?count=240&hidden` the same reads and writes took 18.0% and
18.1%. These are four seconds of web and GPU process CPU time on Iris.
With MotionMark Images held at 240 pictures the change was 116.1% to
95.8% and at 320 pictures, 161.0% to 135.2%. Both stayed near 60 fps
(medians of three four-second samples).

With `SUMMIT_REQUIRE_WEB_USER` set, the renderer also leaves Media Kit
add-on discovery to the first media type query. Check the spare before
and after `video.canPlayType("audio/mp4")`. The first query can now pay
the enumeration cost. Playback, font access and device restrictions remain
open in #524.

`SUMMIT_GPU_PROCESS_COMPOSITING_TRACE=1` prints once a second what the
encoding and the frames cost.

**The commit.** `CoordinatedPlatformLayer::takeCommitHaiku()` takes what a
layer changed since its last commit (`CoordinatedLayerCommitHaiku.h`):
values (geometry, transforms, opacity, filters, masks, clips, children,
animations with their keyframes, damage, scrolling positions) and handles
(backing store, tile buffers, the contents buffer).
`CoordinatedLayerCommitCoderHaiku` encodes the values with WebKit's IPC
encoder; handles become indexes into a table that travels beside them.
`CoordinatedPlatformLayer::applyCommitHaiku()` applies a decoded commit to a
`TextureMapperLayer`, which is all the compositor reads. Filters have no IPC
coder with coordinated graphics, so the coder writes the kinds the
compositor draws (color matrix, component transfer, blur, drop shadow) and
refuses the others.

**The GPU process (step 2).** `RemoteCompositorHaiku` (one per page, on a
thread of its own, `GPUProcess/graphics/`) keeps the page's layer tree,
backing stores and contents, and draws each frame with TextureMapper into
a framebuffer that it reads into an area. The web process
(`RemoteCompositorProxyHaiku`) talks to it over a stream connection, from
the compositing thread:

- `CreateTarget` names the area for each target of the swap chain. The web
  process makes it and names it to the UI process as a shared target, since
  the UI process takes only areas of the web process's own team (#476). The
  GPU process maps it, after checking that it is that web process's (the UI
  process says which team that is, `GPUProcessConnectionParameters`). Until
  22 December the GPU process made the area and the web process cloned it,
  which a restricted web process (`restrict_team()`, #523) may not do: with
  the restriction on, a page with `=1` stayed blank.
- `Composite` (synchronous) carries the frame: the layers removed, the
  encoded commits, a table of their handles, and one piece of shared memory
  with the pixels of the tiles painted since the last frame and of contents
  that changed. The GPU process answers when the frame is in the area, and
  the web process tells the UI process as before.

When the GPU process exits, the compositor recovers as it does from a lost
GL context: every layer is repainted and sent in full to a compositor in a
new GPU process. Contents that nothing would make again, such as the last frame of
a WebGL canvas that does not handle `webglcontextrestored`, are kept in the
web process and sent again, as when a hidden page is shown
(`releaseCommittedLayersWhileHiddenHaiku()`). The full repaint configures
every canvas's layer again, which takes the contents from one whose context
is lost. With `=1` such a context keeps its layer's display delegate, so the
picture stays (`WebGLRenderingContextBase::layerContentsDisplayDelegate()`).
With the switch off the picture stays only until something configures the
layer again, such as a change of the canvas's style or a zoom.

The process can be gone before the web process hears of it. The first
replacement then went over the old connection and failed with it, and only the
second one held (4 of 13 kills in a VM). The replacement now drops a connection
whose compositor has just gone (`RemoteCompositorProxyHaiku::create()`): the
first one held in all of 18 kills, back after 0.57 to 1.24 s.

With `=1` the web process paints its tiles on the CPU. Pictures and WebGL
frames (shared bitmaps from the GPU process) are copied as they are.
An accelerated 2D canvas still needs the GPU device for drawing and
readback in the web process. Video pictures go as planes, see below.

Damage, direct present (step 3), WebGL frames by identifier (step 4) and
tiles that follow an animation came next; see the section after the
measurements.

**Measured** in the air/OS VM (llvmpipe, a 1121x538 frame at 100 %), 19
December 2026:

- Pixels, compared with the switch off (`page_frame`, at load and after
  scrolling the window by 300 px and an overflow scroller by 200 px), on
  `composite.html` (3D, opacity, filter, mask, blend, clip-path,
  reflection, rounded clip, backdrop filter, overflow scroller, SVG, 2D
  canvas, fixed element) and `composited-filters.html`: `in-process`
  differs by at most 1 pixel by 1 level; `1` is identical at load and
  differs in 466 pixels (0.08 %) by 1 level after the scroll.
- Encoding (step 1, `composite.html`, 20 layer commits a frame, 2.2 KB and
  40 handles): per frame 98 us to take, 50 us to encode, 60 us to decode,
  11 us to apply (at most 0.35 ms together); the first frame of a page
  0.5 to 0.6 ms.
- The hop (step 2): the round trip of `Composite` less the time the GPU
  process takes for it is 0.9 ms a frame (0.9 to 1.3 ms on WebGL, 2D canvas
  and video pages), and the web process spends 0.2 to 0.4 ms encoding a
  frame and copying its new pixels into shared memory. A whole frame, from
  flush to sent, has a median of 15.5 ms against 15.0 ms with the switch
  off (90th percentile 17.2 against 17.3 ms); llvmpipe's drawing is most of
  both.
- A WebGL `requestAnimationFrame` loop and a 2D canvas loop draw 60 frames
  a second and update; an MP4 video plays; a page left idle for 30 s stays
  up.
- `kill -9` of the GPU process: the next frame reports the loss, the scene
  is rebuilt and sent to the new GPU process, and the page keeps drawing
  (frames update again within 0.25 s). A WebGL context is lost with the
  GPU process as before (the same with the switch off).

Found on the way: a frame with no layer changes (a composition only to
draw again) carried no commit encoder, and the GPU process refused it,
which ended the web process a few seconds after a page went idle. The GPU
process now draws such frames, and logs which check refused a frame
(`Summit GPU compositor: refused a frame ...`), since release logging is
off on air/OS.

## Damage, step 3, step 4 and animated tiles: what is in

**Damage.** The GPU process's layers propagate damage as the web
process's do (`setDamagePropagationEnabled`, one damage in global
coordinates for the page), and `Composite` says whether to collect it
(`RemoteCompositeOptionHaiku`). The GPU process collects each frame's
damage with `TextureMapperLayer::collectDamage`, keeps for each target what
changed since its framebuffer was drawn and since its area was written,
draws only within the first (the same clip and `TextureMapper::setDamage`
as `ThreadedCompositor::paintToTextureMapper`), reads back only the rows and
rectangles of the second, and sends the frame's damage back. The web
process records it as its own, so the UI process copies only that, and a
frame that changed nothing draws, reads and copies nothing.
`SUMMIT_GPU_PROCESS_DAMAGE=0` sends whole frames as in step 2.

**Reading a frame into shared memory.** When app_server needs the
pixels, group overlapping or nearby rectangles. Keep sparse damage
separate when the gap would cost more than both rectangles and
sixteen reads suffice. Only widen a single remaining band.
On a GL 3 context, a stride in whole pixels lets GL put the rows in
place in one pass. With no usable stride, a narrow rectangle or a padded
full-width target still needs a row copy. The padding belongs to the
destination and must stay untouched.

For the old grouping set `SUMMIT_GPU_PROCESS_READBACK_RECTS=0`. To test
the copy path independently use `SUMMIT_GPU_PROCESS_READBACK_ROWS=0`.
With `SUMMIT_PRESENT_STATS=1`, the GPU process reports pixels read per
frame. The frame trace also reports damage, which can include the same
region more than once.

Open [readback-rects.html](../tests/fixtures/gpu/readback-rects.html)
with `SUMMIT_GPU_PROCESS_COMPOSITING=1`, `SUMMIT_GPU_PROCESS_DIRECT_PRESENT=0`
and `SUMMIT_GPU_DISPLAY_TRACE=1`. Run
`tools/haiku-vm/test-gpu-display.py --readback-rects --require-strided-read`.
Omit `--require-strided-read` for controls and older GL contexts. Repeat
with `SUMMIT_READBACK_BAND_KB=256` to split tall reads across calls.

A separate GL comparison on the Detachable used arbitrary target
strides. The old path first differed at byte 132 on a 17-pixel target
with four bytes of padding. Both Iris and Zink passed all 360 cases
with packing enabled and again with the row-copy fallback. The page
test passed all seven updates to 180 cells, including the compositor
loss, band size and row-copy controls.

To measure repeated damage, serve
[readback-motion.html](../tools/bench/pages/readback-motion.html)
with the same switches and `SUMMIT_PRESENT_STATS=1`. Use `?small`,
`?wide`, `?middle`, `?thin`, `?diagonal` and `?full`. Call `begin()`
and after five seconds read `result()`. Sample process CPU time
over the same interval.

On the Detachable with remote compositing, the old control had both
readback switches off. The medians below are from three five-second
runs per setting, in alternating or rotating order. CPU includes the web
and GPU processes as a percentage of one core. Both drivers used the
same Intel GPU. The Zink runs used the bundled Mesa vendor file and
confirmed the renderer in the GPU process log. The page clock showed
59.7–60.1 fps.

| Changed area | Iris CPU, old / new | Zink CPU, old / new | Iris read time, ms, old / new | Zink read time, ms, old / new |
| --- | ---: | ---: | ---: | ---: |
| Wide | 19.1 / 9.3 | 18.8 / 9.5 | 2.36 / 0.98 | 3.82 / 1.28 |
| Thin strips | 9.4 / 9.2 | 10.3 / 7.9 | 2.51 / 1.43 | 4.38 / 1.83 |
| Opposite corners | 8.1 / 8.0 | 8.8 / 7.6 | 2.66 / 1.28 | 3.09 / 1.65 |
| Almost full | 30.2 / 11.3 | 31.3 / 11.3 | 3.55 / 1.34 | 6.08 / 1.61 |

In the last case several rectangles covered the same pixels. Reads fell
from 4.94 to 1.29 megapixels per frame. With the local compositor the
same workload cost 10.0% on Iris.

**When to widen a band.** On Intel Iris Xe, the local and remote
compositors now consider reading complete rows only if the band covers
at least 70% of the width or GL needs a scratch buffer. The existing
cost test still applies. Other renderers keep that test alone. Use
`SUMMIT_READBACK_BANDS=1` for the old rule or `SUMMIT_READBACK_BANDS=0`
to disable widening.

A separate GL test on the Detachable made 2,070 reads per driver. At
71% of the width, a strided read was faster at all five target sizes
on Iris and Zink. That did not always save CPU on a page drawing
1,500 arcs each frame, so the new rule keeps widening that update.
Its median GPU process read time on Iris remained 1.10 ms.

For the wide update above, the new rule reduced the read from 0.98 to
0.66 megapixels per frame. Time in the GPU process fell from 1.01 to
0.90 ms on Iris and 1.36 to 1.13 ms on Zink. With local compositing
on Iris it fell from 0.76 to 0.61 ms. These are medians of four
four-second runs per setting with the order alternated. Both settings
held about 60 fps.

**Direct present and pacing (step 3).** The web process still decides,
frame by frame, whether a frame goes into the screen or through
app_server (`AcceleratedSurface::frameGoesThroughAppServerHaiku`), now
before the frame is drawn, and asks the GPU process to present it. The GPU
process presents from its own framebuffer with the web process's presenter
(`createDirectPresenterHaiku` and `presentDirectlyHaiku` in
`AcceleratedSurface.cpp`), into the UI process's state area, which it takes
only from its parent team and only with the state's magic in it. Frames
presented that way do not write the target's area; the next frame through
app_server waits for their copies and reads back everything they changed.
`SUMMIT_GPU_PROCESS_DIRECT_PRESENT=0` sends every frame through app_server.

- **Format.** The framebuffers are stored as `GL_BGRA8_EXT` where
  `GL_EXT_texture_format_BGRA8888` and `GL_EXT_read_format_bgra` are there,
  else, or when that fails, as `GL_RGBA8_OES`, as `AcceleratedSurface` does
  for its own (`SUMMIT_BGRA_TARGET=0` keeps RGBA). zink presents only BGRA
  images (`zink_haiku_present` returns -2 for others).
- **Completion.** The reply to `Composite` does not wait for the copy. It
  carries the copy's number, the web process asks to be told when that one
  is done (`WaitForDirectCopy`, an asynchronous reply), and sends
  `DirectFrame`, which paces the page, then. With a Mesa without deferred
  presents there is no number, and the frame is reported at once, as for
  frames the web process presents itself.
- **Scan timing.** The GPU process has no `BApplication`, so it cannot ask
  app_server where the screen's scan is. The web process asks, about once a
  second while the page presents, on a thread of its own (the answer can
  wait for a blank), and sends it (`SetScanTiming`). The presenter times its
  copies with that answer (`ScanTimingHaiku::createSupplied()`) for up to
  5 s. `SUMMIT_TEST_SCAN_PERIOD_US` makes one up, for machines whose display
  driver has no blanks.

**WebGL frames by identifier (step 4).** `PrepareForDisplayAsync` returns
a version with the frame's bitmap. While the web process has a compositor
in the GPU process, `RemoteGraphicsContextGL` keeps the last two frames of
each context there (`RemoteCompositorHaiku::addDisplay`), and the web
process names the frame it shows by context and version instead of
sending its pixels (`CoordinatedPlatformLayerBuffer::remoteDisplaySummit`).
The compositor can wrap the bitmap without copying it (or take the newer
one, if the named one is gone). The name says which connection to a GPU
process it belongs to: a frame named by a GPU process that has gone since is
sent as pixels, which the web process has too. A frame is kept until its
context goes. That can be before a compositor asks for it: a GPU process
that hangs for a while loses contexts and lives on. So a compositor gets the
first frame of each layer as pixels, and when a named frame has gone, the
layer keeps the one before. By default WebGL still reads the framebuffer
into a bitmap. WebGPU is opt-in on air/OS.

For sRGB WebGL canvases the GPU process can turn GL's bottom-up RGBA
rows into a top-down BGRA bitmap in one pass. Opaque canvases set alpha
to 255 and straight-alpha canvases premultiply the three colour channels
during the row swap. The read still goes through ANGLE's robust readback
with the page's pixel pack buffer unbound. Other colour spaces keep the
native image conversion. Set
`SUMMIT_WEBGL_READ_INTO_BITMAP=0` to compare on air/OS. Android keeps its
own buffer and bitmap paths.

On the Detachable (Iris Xe, 1920×1280 at 60 Hz, 29 December 2026) the
combined web and GPU process CPU time fell at each size. Medians of
three alternating five-second samples of
[`webgl-display.html`](../tools/bench/pages/webgl-display.html) with
`SUMMIT_GPU_PROCESS_COMPOSITING=1`, in percent of one core. Use
`?height=1080` to vary the drawing buffer while the CSS size stays fixed.
Both paths presented at about 60 fps.

| Drawing buffer | Native image | One pass |
| --- | ---: | ---: |
| 1280×720 | 39.5 | 33.1 |
| 1920×1080 | 75.4 | 60.0 |
| 2560×1440 | 125.3 | 97.3 |

For `?height=1080&straight` (two five-second samples per setting) the
rate rose from 54.3 to 60.0 fps and CPU fell from 112.1% to 90.3%.
At 1440p it rose from 33.4 to 47.6 fps at 110.1% and 113.6% CPU.
With `&opaque` both settings reached 60 fps at 1080p, at 75.4% and
70.4% CPU. In a view at least 1024 × 512 CSS pixels, open
[webgl-color-grid.html](../tests/fixtures/gpu/webgl-color-grid.html).
Run `tools/haiku-vm/test-gpu-display.py --webgl-colors` to check
131,072 pixels against all combinations of source byte and alpha.
Both Iris and Zink matched the reference and the control screenshots.

With `SUMMIT_GPU_DISPLAY_TRACE=1`, open
[`webgl-packing.html`](../tests/fixtures/webgl-packing.html) in a fresh test
instance. Run `tools/haiku-vm/test-gpu-display.py --webgl-packing --require-bitmap-conversion`
to check the trace, 45 pack state checks and displayed pixels for three
alpha modes. Use `--webgl-packing` alone for the control. For repeated
resizes, cycling through the swap chain, and stopped WebGL 1 and 2 frames,
open [`webgl-frames.html`](../tests/fixtures/gpu/webgl-frames.html) and run
the same tool with `--webgl-frames`. Repeat with the compositor loss
settings below. Ending the GPU process should restore all three canvases
in the same web process.

**Converting alpha when writing an 8-bit canvas.** On x86-64 with
GCC or Clang, WebGL can convert eight pixels at a time for straight
alpha and opaque sRGB canvases. Straight alpha still rounds to the
nearest byte for every combination of colour and alpha. This requires
AVX2. Other CPUs and the end of a row use the ordinary loop. Set
`SUMMIT_CANVAS_ALPHA_VECTOR=0` to use that loop throughout.

The Detachable matched all 1,572,864 samples across twelve colour
grids. Four GPU process restarts each restored all three WebGL
canvases.

Medians of three four-second runs on the Detachable, 30 December
2026, in CPU milliseconds per frame for the web and GPU processes
together. For WebGL the figures are **ordinary loop / AVX2 / AVX2
with bitmap and mapping reuse**. The first two use a new bitmap.
Both drivers use the same Intel GPU.

| Canvas | Iris | Zink |
| --- | ---: | ---: |
| WebGL, straight alpha, 1080p | 12.07 / 9.31 / 6.59 | 13.21 / 10.68 / 7.52 |
| WebGL, straight alpha, 1440p | 19.42 / 16.64 / 10.35 | 20.82 / 16.82 / 11.47 |
| WebGL, opaque, 1080p | 12.21 / 9.69 / 6.48 | 12.03 / 9.88 / 6.44 |
| WebGL, opaque, 1440p | 19.00 / 15.45 / 10.32 | 19.20 / 16.27 / 11.63 |

With straight alpha at 1440p the earlier code in the next table
took 29.70 ms on Iris and 32.37 ms on Zink for a new bitmap.
The new ordinary loop itself ran faster on this build. With AVX2
enabled, the median frame rates were 59.83 and 59.76 fps.

The same experiment on opaque RGBA8 WebGPU canvases showed no
consistent gain. At 1440p the ordinary loop and AVX2 used 9.42 and
9.45 ms on Iris and 9.90 and 10.25 ms on Zink. WebGPU keeps its
existing 8-bit conversion.

<a id="reusing-webgl-display-bitmaps"></a>
**Reusing WebGL display bitmaps.** On air/OS the GPU process can
reuse storage when WebGL reads sRGB pixels directly into a shared
bitmap. With local compositing this is on by default for main-thread
canvases. Set `SUMMIT_WEBGL_REUSE_BITMAP=0` to disable it. All three
bitmaps count against the budget because there is no remote registry.
The version identifies a release only and never goes to the compositor.
See [Aquarium measurements](webgl.md#webgl-aquarium-on-airos-2-january-2027).

With remote compositing set `SUMMIT_WEBGL_REUSE_BITMAP=1` to try reuse
for both pages and workers. The compositor already keeps the two latest
frames, so only additional storage counts. For a page canvas each
process can offer the third bitmap once its own layers and images have
released it. With a worker the page often still holds that bitmap when
the worker submits the next frame. Both processes wait one more frame
before offering a bitmap for reuse. The worker reserves space for two
extra bitmaps under the same shared budget.
The GPU process checks that the versions match for this context and that
the size is unchanged. It writes every pixel before publishing a new
version. If either process still needs the old image, the next frame
gets fresh storage. A texture-only frame or resize clears the history.

The web process can also keep the read-only mapping for that particular
request. A reply with a new handle replaces it. A reply for a texture
has no handle and is marked ineligible for reuse. Set
`SUMMIT_WEBGL_REUSE_MAPPING=0` to request fresh handles for comparison.
WebGL and WebGPU share a 64 MiB limit per process for the extra bitmaps.
Each counts for at least 256 KiB and can be at most 16 MiB. The storage
can live as long as the context. Other live images and the remote
compositor's two frames still use memory.

For device checks use `SUMMIT_GPU_PROCESS_COMPOSITING=1`,
`SUMMIT_WEBGL_SHARED_IMAGE=0`, `SUMMIT_WEBGL_REUSE_BITMAP=1` and
`SUMMIT_GPU_DISPLAY_TRACE=1`. Turn off fingerprinting protection only
in the test profile. Use a fresh process per case.

- Open [the history fixture](../tests/fixtures/gpu/webgpu-history.html)
  with `?gl` in a view at least 780 × 341 CSS pixels. Run
  `tools/haiku-vm/test-gpu-display.py --webgl-history --require-reused-mapping`.
  Repeat with `&webgl1`, `&straight`, `&opaque` and `&worker`.
  For WebGL and WebGPU add `&translucent` to exercise one-third,
  two-thirds and full alpha. The test checks the saved pixels and
  how they look over black, including after a resize or reconfiguration.
  A canvas configured as opaque should ignore the written alpha.
  For `&hold`, end the GPU process at **Holding pictures**, then run the
  check with `--after-gpu-restart`. Each case compares 72 live frames
  and 18 saved images. The page cases also check 162 displayed pixels.
  Use `&immediate` without requiring reuse for reads before presentation.
- Add `SUMMIT_WEBGPU=1` and `SUMMIT_WEBGPU_REUSE_BITMAP=1`. Serve
  [the budget fixture](../tests/fixtures/gpu/webgpu-budget.html) on
  localhost or HTTPS with `?gl&many`. Four WebGPU canvases reserve the
  full budget. At **Waiting for space** there should be no WebGL reuse
  message. Click **Release space**. Expect PASS and the trace
  `Summit WebGL: reused a released display bitmap`. Repeat with
  `?gl` to cross the single-bitmap size limit.
- `?three` leaves 16 MiB for a 2048 × 2048 WebGL canvas. It can reuse
  a bitmap immediately. In `?three&worker`, the worker needs 32 MiB.
  Only after **Release space** should the WebGL reuse message appear.
  Both runs check 351 pixels.

On the Detachable, Iris and Zink together passed 20 WebGL history tests,
12 WebGPU history tests and 12 budget checks, including the controls.
The retained images survived a GPU process restart. The mixed tests
checked WebGL and WebGPU in the same tab, nine canvases on three workers,
and three tabs in separate web processes. Seven-second suspensions
resumed in the same GPU process. At 25 seconds the frame timeout
had already replaced it. The longest gap in a 40 ms page timer
was 119 ms across the four tests. A repeat on 30 December with the
alpha conversion enabled passed the same checks plus 20 translucent
history cases. During the longer suspensions both drivers replaced the
GPU process after 15 seconds. The longest timer gap on that run was 94 ms.

For throughput use [webgl-display.html](../tools/bench/pages/webgl-display.html)
with `?height=1080` or `?height=1440`, adding `&worker` or `&straight` as
needed. Measure the web and GPU processes over the same interval as
`begin()` and `measurement()`. In each cell the three figures are
**new bitmap / reused bitmap with a new handle / reused bitmap and
mapping**. These are medians of three four-second runs per setting,
rotating the order. Shared textures were off. Both drivers ran on
the same Intel GPU. The table gives CPU milliseconds per frame drawn.

| Canvas | Iris | Zink |
| --- | ---: | ---: |
| Page, 1080p | 9.84 / 6.88 / 6.29 | 10.54 / 6.82 / 6.48 |
| Page, 1440p | 15.65 / 11.13 / 10.53 | 16.69 / 12.18 / 11.78 |
| Worker, 1080p | 9.45 / 6.42 / 6.15 | 9.66 / 6.85 / 6.28 |
| Worker, 1440p | 14.83 / 9.57 / 13.44 | 15.20 / 9.75 / 13.84 |
| Page, straight alpha, 1080p | 17.67 / 15.12 / 15.00 | 19.07 / 15.35 / 14.98 |
| Page, straight alpha, 1440p | 29.70 / 24.20 / 23.81 | 32.37 / 26.79 / 26.46 |

With premultiplied alpha the page held about 60 fps. The worker drew
about 66 frames/s for a 60 Hz display. The 1440p worker varied between
runs. A reference held by either process rules out reusing that bitmap.
Six more runs at 1440p with a new handle / the same mapping took
14.95 / 12.07 ms on Iris and 15.54 / 15.49 ms on Zink. With temporary
counters, fast runs offered 284 or 285 of 288 worker frames for reuse
and slower runs offered 119 to 124. The GPU process accepted all but
at most one offer per run. Keeping the mapping alone cannot recover
the cost of allocating those extra bitmaps.

Waiting one more frame in a worker raised the number of reused 1440p
bitmaps from 2,117 to 3,795 of 3,840 submissions in a follow-up with
temporary counters. The mapping was kept on every reuse. With the order
rotated across five runs per driver and setting, median web and GPU CPU
time per frame drawn fell from 14.52 to 8.89 ms on Iris and from 13.64
to 9.39 ms on Zink. At 1080p it was 6.16 to 6.19 ms and 6.66 to 6.64 ms
respectively. All four cases still displayed 60 frames/s.

With straight alpha at 1440p, the page drew 36.79 / 46.15 / 47.24
frames/s on Iris and 35.41 / 44.12 / 45.93 on Zink. The straight-alpha
measurements used scalar conversion.

<a id="sharing-a-webgl-texture-with-the-compositor"></a>
**Sharing a WebGL texture with the compositor.** For an air/OS test build
with the GPU process handling WebGL and compositing, set
`SUMMIT_GPU_PROCESS_COMPOSITING=1 SUMMIT_WEBGL_SHARED_IMAGE=1`. This
second switch is off by default. ANGLE wraps a native context on its own
queue. Its offscreen textures and the compositor's textures belong to
one share group. The compositor copies the frame into a texture it owns
before the drawing buffer can be reused. The GL names stay in the GPU
process. The web process only gets a frame identifier and recovery pixels.

- New and resized canvases start with pixels. After a successful texture
  copy at that size, the GPU process can skip the readback on subsequent
  frames. `SUMMIT_WEBGL_TEXTURE_FRAMES=0` keeps a bitmap on every frame
  for comparison. Workers, other colour spaces and drivers without a
  suitable native sharing context keep the bitmap path.
- For straight alpha the compositor premultiplies each texel as it copies
  it, before scaling or filtering. It rounds to the nearest byte in the
  shader. Rounding first to half precision and then to a byte changed
  166 of the 65,536 colour and alpha combinations by one level.
- With `SUMMIT_WEBGL_TEXTURE_FENCES=1`, GL sync objects order the writes,
  the copy and the reuse of the drawing buffer. This needs native GL sync
  support. With fences off, the producer completes the writes and retires
  a texture after the compositor queues a copy. `SUMMIT_GL_FENCE=0`
  also disables this use of fences.
- Capture can request the current display pixels without swapping. During
  animation the GPU process also sends a recovery bitmap on the next frame
  after 100 ms. After drawing stops, a delayed request saves the last
  frame. A reply for a superseded frame is discarded. A GPU process killed
  during animation can leave an older frame visible until drawing resumes.
  On the Detachable the six canvases were one to six frames behind in two
  such tests. A canvas left still for a second retained the exact frame.

On [webgl-frames.html](../tests/fixtures/gpu/webgl-frames.html), use
`SUMMIT_GPU_DISPLAY_TRACE=1` and run the device check with
`--webgl-frames --require-shared-texture`. This requires both the copy and
a frame without readback. Repeat with
[webgl-color-grid.html](../tests/fixtures/gpu/webgl-color-grid.html)
and `--webgl-colors --require-shared-texture`. With `?edges` use
`--webgl-edges --require-shared-texture`. At a fractional scale the
green of fully transparent texels must disappear on the right, while
the opaque canvas on the left must show red and green.

On [webgl-retained.html](../tests/fixtures/gpu/webgl-retained.html), run
`--webgl-retained`, wait a second, end the test instance's GPU process,
then run `--webgl-retained --after-gpu-restart`. It checks the colour and
frame number on six canvases at frame 120, after restoration and again at
frame 240. Use a view at least 768 × 288 CSS pixels.

When drawing stops on the page, the backup request now waits for a gap
of 25 to 100 ms, as on a worker. A long interval increases the wait
immediately. Several shorter intervals bring it down again. Include
periodic recovery bitmaps in those intervals so an ordinary copy does
not appear to be a dropped frame. Only one delayed request or read can
be pending for the canvas. A late reply for an older picture gives the
latest texture another chance to be saved.

To exercise the race, watch `window.retained.frame` on each animation
frame. When it reaches 120, record `performance.now()` and signal the
test harness. End just that test GPU process 0, 35, 75 or 150 ms after
observing the signal. Run the after-restart check. On the Detachable,
two trials per delay on each of Iris and Zink gave these counts. Each
trial required all six frame numbers to be correct.

| Extra wait, ms | Previous timer | Adaptive timer |
| ---: | ---: | ---: |
| 0 | 0/4 | 2/4 |
| 35 | 0/4 | 4/4 |
| 75 | 0/4 | 4/4 |
| 150 | 4/4 | 4/4 |

Even without an extra wait, requesting termination took 30 to 51 ms
from the last update. A GPU process can still end before the backup
arrives. The ordinary bitmap control passed at the shortest delay.

At 1080p on the same machine, the trace showed no idle backup while
drawing continuously at 10, 15, 20, 24, 30, 40 or 60 frames per second
on either driver. In a second run, drawing stopped and the test ended
the GPU process after 180 ms. A moving stripe appeared at its last
position in all 14 cases.

On the Detachable with Iris and remote compositing, the WebGL display
test above gave the following medians of three alternating five-second
runs with `SUMMIT_WEBGL_TEXTURE_FENCES=1`. CPU is the web and GPU
processes together, in percent of one core. Both held about 60 fps.

| Drawing buffer | Bitmap | Shared texture |
| --- | ---: | ---: |
| 1280 × 720 | 33.2% | 15.8% |
| 1920 × 1080 | 60.1% | 19.2% |
| 2560 × 1440 | 97.3% | 25.0% |

With `&straight` added to the same display test, 1920 × 1080 took
84.6% with bitmaps and 22.8% with shared textures, both near 60 fps.
At 2560 × 1440 the page went from 49.0 to 59.9 fps and CPU fell from
114.5% to 30.9%. The colour grid matched the expected bytes on both
Iris and Zink. In the separate scaled-edge test, filtered values differed
from bitmap sampling by at most one level. No green leaked through on
the straight-alpha side.

The [400-cube scene](../tools/bench/pages/webgl.html) cost 41.8% and
28.4% respectively. After ending the GPU process with the test tab hidden,
both Iris and Zink retained frame 120 and reached 240 in the original tab.
A 25-second suspension of the GPU process also recovered on the three-canvas
page. These tests used one Intel GPU. They do not simulate a hardware reset.

<a id="webgpu-presentation"></a>
**WebGPU presentation.** WebGPU still requires `SUMMIT_WEBGPU=1`.
Dawn reads the display texture through a mapped buffer. For a GPU process
presenting an opaque or premultiplied canvas, it can now convert the
padded rows straight into a shared bitmap. The web process maps it
read-only for snapshots and recovery. With remote compositing on air/OS,
the compositor can take the same bitmap by identifier. The registry keeps
at most two versions per context. The key includes the web process and the API, so
equal WebGL and WebGPU numbers cannot name each other's frames. A new
compositor starts with pixels. This path still reads back the GPU texture
and uploads pixels to the compositor.

The preferred premultiplied BGRA8 format keeps the row copy. For RGBA8
the conversion exchanges red and blue. Opaque canvases set alpha as
each row is written. For RGBA16Float the conversion rounds to the nearest
byte, clamps out-of-range values and treats NaN as zero. This applies
to the 8-bit display bitmap only. On x86-64, builds with GCC or Clang
check for AVX2 at runtime and convert eight pixels at a time. Short
tails and other CPUs use a 64 KiB table indexed by the binary16 bits.
Set `SUMMIT_WEBGPU_HALF_VECTOR=0` to use the table for every pixel.

Serve [webgpu-pixels.html](../tests/fixtures/gpu/webgpu-pixels.html)
on localhost or HTTPS with `SUMMIT_WEBGPU=1` and
`SUMMIT_FINGERPRINTING_PROTECTION=0` in a test profile. Run
`tools/haiku-vm/test-gpu-display.py --webgpu-pixels`. It compares
3,151,872 channels after `drawImage`, including every binary16 bit
pattern, at widths 257 and 256 to test padded and packed rows. Both
Iris and Zink passed, as did the local and extra-copy controls.

Set `SUMMIT_WEBGPU_READ_INTO_BITMAP=0` to restore the extra image copy
or `SUMMIT_WEBGPU_DISPLAY_IDS=0` to send pixels back to the compositor.
Serve [webgpu-frames.html](../tests/fixtures/gpu/webgpu-frames.html) on
localhost or HTTPS with remote compositing and `SUMMIT_GPU_DISPLAY_TRACE=1`.
Run the device check with `--webgpu-frames --require-bitmap-conversion
--require-webgpu-identifier`. It checks six canvases, odd widths, resizes,
both alpha modes and all three display formats. Add `?mixed` for three
WebGL canvases too. End just the test instance's GPU process and repeat
with `--after-gpu-restart`. The page must acquire a new device and draw
the sequence again in the same web process.

The Detachable ran [webgpu-display.html](../tools/bench/pages/webgpu-display.html)
at `?height=720`, `?height=1080` and `?height=1440`, with remote compositing,
graphics devices denied to the web process and the preferred canvas
format. These are medians of four five-second runs in rotating order. CPU
is the sum of web and GPU processes in percent of one core.

| Drawing buffer | Extra copy and resend | Direct bitmap only | Identifier only | Both |
| --- | ---: | ---: | ---: | ---: |
| 1280 × 720 | 52.0% | 42.6% | 45.2% | 34.9% |
| 1920 × 1080 | 93.5% | 76.1% | 77.2% | 62.4% |
| 2560 × 1440 | 118.6% | 121.3% | 102.1% | 87.5% |
| 2560 × 1440, fps | 46.8 | 58.5 | 51.3 | 59.9 |

All settings stayed close to 60 fps at the two lower resolutions.
The mixed test passed on Iris and Zink before and after a GPU process
restart.

For the conversion comparison, alternate builds with the previous and
new row conversions at 1080p on the same Detachable. Use
`?height=1080&format=rgba16float` or `&format=rgba8unorm&opaque`.
These are medians of four five-second runs per build and format, with
both the direct bitmap and identifier enabled.

| Format | Frames/s before | Frames/s after | CPU before | CPU after |
| --- | ---: | ---: | ---: | ---: |
| Premultiplied BGRA8 | 59.9 | 59.8 | 61.4% | 61.7% |
| Opaque RGBA8 | 59.9 | 59.9 | 73.3% | 60.6% |
| Premultiplied RGBA16Float | 20.2 | 56.0 | 102.6% | 77.9% |

**Converting RGBA16Float in batches.** On the Detachable, converting
a 1920×1080 picture with four repeated channel values took 2.53 ms
with the table and 1.64 ms with AVX2, including the red and blue swap.
With random binary16 bits the figures were 2.88 and 1.63 ms. These are
medians of three runs of 20 conversions with premultiplied alpha.

For the full display path, alternate the table and AVX2 in fresh
processes with the remote compositor on Iris. Use the same page with
`format=rgba16float`, change `height` and add `opaque` for the opaque
runs. The figures are medians of three four-second runs per setting.
CPU adds the web and GPU processes as a percentage of one core.

| Size | Alpha | Table fps | AVX2 fps | Table CPU | AVX2 CPU |
| --- | --- | ---: | ---: | ---: | ---: |
| 720p | Premultiplied | 59.9 | 59.8 | 44.9% | 38.1% |
| 720p | Opaque | 59.8 | 60.0 | 45.8% | 41.7% |
| 1080p | Premultiplied | 52.0 | 56.0 | 76.2% | 74.6% |
| 1080p | Opaque | 51.3 | 53.8 | 77.2% | 72.8% |
| 1440p | Premultiplied | 23.6 | 23.7 | 69.0% | 60.8% |
| 1440p | Opaque | 24.3 | 24.3 | 66.8% | 62.5% |

**WebGPU canvas texture usage.** Dawn needs to copy a canvas to present
it. Adding `COPY_SRC` to the texture's public usage also let page and
worker commands copy a canvas configured for rendering alone. Where
Dawn supports internal usages, the presentation encoder now requests
that copy privately. An application that requests `COPY_SRC` still
gets it. Older Dawn headers and adapters without the feature retain
the previous presentation path.

Serve [webgpu-usage.html](../tests/fixtures/gpu/webgpu-usage.html)
over localhost or HTTPS with `SUMMIT_WEBGPU=1` and
`SUMMIT_FINGERPRINTING_PROTECTION=0` in a test profile. Run
`tools/haiku-vm/test-gpu-display.py --webgpu-usage` and repeat with
`?worker`. For three formats the test checks rendering with and without
copy and binding usage. It compares validation against an ordinary
texture and reads the displayed colour. Before the change, six of the
96 checks failed each time on the Detachable.
After the change all 672 checks passed across the page and worker
tests with the remote compositor on Iris and Zink, the local compositor
on Iris and a page with WebGPU in the web process.

**Replacing a WebGPU canvas buffer.** A resize to the same size or a
second transfer of an OffscreenCanvas could return the previous picture.
A fresh canvas could also leave the destination of a copy unchanged.
The GPU process and the page now discard the old image on replacement.
The compositor gets a solid texel for an empty buffer, and a read gets
an image of the requested size with the configured alpha mode.

Serve [webgpu-reset.html](../tests/fixtures/gpu/webgpu-reset.html) on
localhost or HTTPS with WebGPU enabled and
`SUMMIT_FINGERPRINTING_PROTECTION=0` in a test profile.
Run `tools/haiku-vm/test-gpu-display.py --webgpu-reset`, then repeat
with `?worker`. The page makes 270 pixel checks in three formats and
two alpha modes. The device test samples the centres and corners before
and after the reset and after drawing again. The worker makes 324 checks,
including both transferred bitmaps. The test covers the first use,
repeated unconfiguration, a change of alpha mode, and resizing before
and after display.

In the original reproducer 108 of 180 page checks and
126 of 234 worker checks failed on the Detachable. All six canvases
showed the old red frame.

<a id="asynchronous-webgpu-display"></a>
**Asynchronous WebGPU display.** With both `SUMMIT_WEBGPU=1` and
`SUMMIT_GPU_PROCESS_COMPOSITING=1`, the page can continue while
the GPU process reads the next image. The first frame after a resize
or a device change is synchronous. Set `SUMMIT_WEBGPU_ASYNC_DISPLAY=0`
to make every frame synchronous, or `=1` to try asynchronous display
with local compositing. Workers keep their synchronous path.

There is at most one outstanding reply per canvas. An immediate script
read or another presentation waits for it. Its completion schedules a
layer update even when the page makes no further changes. Timeouts and
replacement of the drawing buffer invalidate late replies. The GPU
process still waits for Dawn to map the pixels.

Run `--webgpu-frames --require-async-webgpu` on the fixture above with
`?reuse` and display tracing. Repeat with `?reuse&immediate` for script
reads and `?reuse&immediate&burst` for queued frames, size changes and
reconfiguration. The Detachable passed 31 cases with 24,696 pixel checks
including 15 GPU process restarts. During continuous drawing, a 25-second
pause resumed on Iris and Zink. Ending the GPU process reported device
loss. Both drivers drew again on a new device in the same web process.

Repeat the [frame wait test](../tests/fixtures/gpu/frame-wait.html)
with `?gpu` and `?gpu&solo` on localhost or HTTPS. Use
`--frame-wait pause` after a seven-second GPU process suspension and
`--frame-wait restart` after a 25-second suspension. All eight tests
passed on Iris and Zink. The longest gap in the 40 ms page timer
ranged from 44 to 132 ms. With `?gpu&resize` and a 25-second pause,
the replacement sent the first resized frame 99 ms after the timeout
on Iris and 114 ms after it on Zink. A page requesting the pixels
synchronously can still block.

For two visible windows sharing one GPU process, use `?gpu&solo` in
one and `?gl` in the other. Repeat with `?v1&solo` and `?cpu`. On the
Detachable with Iris, each pair recovered after a seven-second pause,
a 25-second pause and immediate termination in separate runs. Both
web processes stayed alive in all six runs. All 12 pages displayed
the expected colours. The longest page timer gap was 107 ms.

For task delay, use `webgpu-display.html?height=1080&latency`. Add
`&format=rgba16float` for the half-float case. The page posts a message
through a MessageChannel after each submission. Call `begin()`, then
`measurement()` six seconds later. The delay is the time until the
callback runs on the page. It excludes display scanout.

These are medians of three trials in alternating order on the Detachable
with Iris, remote compositing and graphics devices denied to the web
process. Figures compare synchronous → asynchronous display. CPU
includes both processes at 100% per core.

| Buffer | Format | Page frames/s | CPU | 95th percentile delay |
| --- | --- | ---: | ---: | ---: |
| 1920 × 1080 | BGRA8 | 59.90 → 59.86 | 62.4% → 63.0% | 8 → 1 ms |
| 2560 × 1440 | BGRA8 | 59.20 → 59.88 | 87.5% → 91.9% | 17 → 1 ms |
| 1920 × 1080 | RGBA16Float | 59.76 → 59.56 | 67.1% → 67.8% | 21 → 6 ms |
| 2560 × 1440 | RGBA16Float | 28.85 → 28.79 | 57.4% → 61.2% | 63 → 63 ms |

The extra handoff can cost CPU. At 1440p latency varied between runs.
An earlier five-run comparison for BGRA8 gave 17 → 9 ms at the 95th
percentile, and a shorter one gave 14 → 21 ms. At 1440p in RGBA16Float
the next frame often caught up with the previous readback.

<a id="reusing-webgpu-display-storage"></a>
**Reusing WebGPU display storage.** With remote compositing on air/OS,
`SUMMIT_WEBGPU_REUSE_BITMAP=1` lets Dawn fill a retired display bitmap
instead of allocating one for every frame. The compositor still knows
only the newest two versions. On the next presentation the web process
can release the older, third version if no image still refers to it.
The GPU process checks the version against the history of this exact
context and checks its own references independently. A busy image,
a missing reply, a change of size or a new configuration breaks reuse.
Dawn writes every pixel before publishing the new version.

This keeps up to one additional frame per context, including when
drawing stops. It is off by default. Each process reserves at most
64 MiB for extra frames across all of its WebGL and WebGPU contexts. A frame over
16 MiB is ineligible and one below 256 KiB counts as 256 KiB. These
limits cover the extra display storage. The two published versions,
other live images, Dawn textures and the readback buffer still use
memory. Turning off direct bitmap conversion or display identifiers
also disables reuse.

For device checks set `SUMMIT_WEBGPU=1`, `SUMMIT_GPU_PROCESS_COMPOSITING=1`,
`SUMMIT_WEBGPU_REUSE_BITMAP=1` and `SUMMIT_GPU_DISPLAY_TRACE=1`. Use
`SUMMIT_FINGERPRINTING_PROTECTION=0` in a fresh test profile for the
exact pixel comparisons. Serve the fixtures from localhost or HTTPS.

- Open [webgpu-history.html](../tests/fixtures/gpu/webgpu-history.html)
  with a view at least 780 × 341 CSS pixels. Run
  `test-gpu-display.py --webgpu-history --require-reused-bitmap`.
  Repeat with `?immediate` and `?worker`. For `?hold`, end the GPU
  process when the title says **Holding pictures** and run the same
  check with `--after-gpu-restart`. Each test checks 72 live frames
  and 18 retained images across the three formats, two alpha modes
  and two sizes. Page cases also sample 162 displayed pixels.
- Open [webgpu-budget.html](../tests/fixtures/gpu/webgpu-budget.html)
  in a new process. At **Waiting for space** the log should still have
  no `reused a released display bitmap` line. Click **Release space**.
  The line should appear and the title should change to PASS. This
  shrinks a 2049 × 2048 surface to 2048 × 2048. Repeat with `?many`
  in another fresh process. Four 16 MiB surfaces reserve all the slots
  that size. Unconfiguring one leaves room for the fifth canvas.

On 30 December the Detachable passed all 16 history cases on Iris and
Zink, including negative controls for the reuse check, with 12,960
pixel checks across 288 retained images and the corresponding live
frames. All four budget tests passed. WebGPU and WebGL passed 31 frame
tests including 15 GPU process restarts. With reuse enabled, both
drivers resumed after a seven-second suspension and replaced the GPU
process during a 25-second suspension. Page timers kept running in the
same web process. The longest timer gap was 122 ms.

Repeat the asynchronous display measurement above, alternating
`SUMMIT_WEBGPU_REUSE_BITMAP=0` and `1` in fresh profiles. Set
`SUMMIT_WEBGPU_REUSE_MAPPING=0` to reproduce these runs. The table
gives medians of three four-second samples per setting, off → on. The
two drivers use the same Iris Xe GPU. CPU covers the web and GPU
processes together. The delay is for the page task after submission.

| GL renderer | Height | WebGPU format | Frames/s | CPU | 95th percentile delay |
| --- | ---: | --- | ---: | ---: | ---: |
| Iris | 1080 | BGRA8 | 59.82 → 59.79 | 60.5% → 39.4% | 1 → 1 ms |
| Iris | 1440 | BGRA8 | 59.85 → 59.80 | 97.1% → 55.6% | 8 → 2 ms |
| Iris | 1080 | RGBA16Float | 59.65 → 59.54 | 76.2% → 52.9% | 8 → 3 ms |
| Iris | 1440 | RGBA16Float | 28.20 → 29.56 | 63.3% → 48.1% | 64 → 61 ms |
| Zink | 1080 | BGRA8 | 59.76 → 59.90 | 62.0% → 42.6% | 1 → 1 ms |
| Zink | 1440 | BGRA8 | 58.01 → 59.80 | 101.5% → 58.6% | 14 → 2 ms |
| Zink | 1080 | RGBA16Float | 59.16 → 59.51 | 80.3% → 55.6% | 20 → 3 ms |
| Zink | 1440 | RGBA16Float | 28.08 → 29.75 | 61.6% → 48.7% | 65 → 62 ms |

Reusing the output reduces CPU time for all eight combinations here.
At 1440p in RGBA16Float, frames still take about two refresh intervals.
Dawn still reads back eight bytes per pixel and converts them to four
for display.

**Keeping the WebGPU display mapping.** With bitmap reuse enabled,
the web process keeps the read-only mapping of the offered bitmap
until the matching reply arrives. When Dawn wrote the new frame into
that bitmap and published a new identifier, the reply can omit the
handle. The web process creates a fresh image with the existing
mapping. A timeout or reconfiguration discards the offer. If Dawn
allocated another bitmap, the reply still needs a handle.

Set `SUMMIT_WEBGPU_REUSE_MAPPING=0` to send a new handle every time.
Leave that variable unset and add `--require-reused-mapping` to the
history check to verify both reuse steps. Repeat with the variable set
to zero. The mapping check should fail and the bitmap check should pass.

To measure a page that also reads the display image, open
`webgpu-display.html?height=1440&format=bgra8unorm&latency&read`. The
page draws the submitted frame to a second canvas on the CPU and checks
a pixel each time. Run again without `&read` for presentation alone.
With bitmap reuse on, alternate new handles → retained mappings. These
are medians of four four-second samples on the Detachable. CPU covers
both processes, with one core at 100%.

| GL renderer | Height | Present only, CPU | Copy, frames/s | Copy, CPU | Copy, 95th percentile task delay |
| --- | ---: | ---: | ---: | ---: | ---: |
| Iris | 1080 | 39.6% → 37.95% | 59.79 → 59.89 | 56.85% → 44.0% | 7.5 → 5.0 ms |
| Iris | 1440 | 55.15% → 52.9% | 54.41 → 59.12 | 75.5% → 65.6% | 23.5 → 20.0 ms |
| Zink | 1080 | 41.8% → 40.1% | 59.84 → 59.84 | 58.05% → 45.45% | 7.0 → 5.0 ms |
| Zink | 1440 | 56.35% → 55.2% | 52.84 → 59.02 | 75.05% → 65.4% | 23.5 → 19.0 ms |

The updated page also checked one pixel per frame for 3,953 frames in
24 runs with both renderers, both sizes and all three WebGPU formats.
Each run used a fresh page. All 12 history checks with the mapping
requirement gave the expected result, including two negative controls
that sent new handles. All four budget checks and 31 frame tests passed,
including 15 GPU process restarts. Both seven-second suspensions resumed
and both 25-second suspensions recovered in a new GPU process. The
longest page timer gap was 71 ms.

**Scripted transforms with colour changes.** A moving layer can reuse
its content until that content changes. If a script changes its transform
and its text or background colour in the same update, the web process
may repaint and transfer all of its tiles. Overlapping layers multiply
that cost.

With remote compositing, two such colour changes within 250 ms pause
automatic promotion for 250 ms. Further changes while paused extend the
hold to three seconds, covering the nearly constant colours at each end
of a gradient. A single hover change leaves promotion alone. Explicit
compositing reasons such as `will-change` still apply. Set
`SUMMIT_SKIP_REPAINTED_TRANSFORMS=0` to use the old policy, or `=1`
to try the pause with local compositing.

Serve [transform-paint.html](../tests/fixtures/gpu/transform-paint.html)
with remote compositing and `SUMMIT_GPU_DISPLAY_TRACE=1`. Run
`tools/haiku-vm/test-gpu-display.py --transform-paint --require-transform-pause`
in a fresh process. The test samples 16 cards through six phases and
checks that automatic promotion pauses and resumes. Omit the last
option for the control.

On the Detachable with Iris, MotionMark 1.3.1 Design alone scored
4.9 → 21.5 with remote compositing. With local compositing this change
reduced the score from 23.2 to 8.1, so that setting retains the existing
policy. These are medians of three 20-second ramp tests per setting.

For a fixed load, set the Design stage to the indicated number of
elements and advance it by 16 ms on each animation frame. These medians
of three five-second samples compare automatic promotion → pausing on
repeated colour changes with remote compositing and CPU-painted tiles.
CPU includes the web and GPU processes at 100% per core. The pixel
traffic is from `SUMMIT_PRESENT_STATS=1`.

| Elements | Frames/s | MB per frame | CPU |
| ---: | ---: | ---: | ---: |
| 4 | 54.0 → 56.6 | 8.37 → 4.18 | 96.3% → 83.2% |
| 10 | 22.0 → 56.2 | 26.55 → 4.35 | 147.2% → 163.6% |
| 24 | 35.4 → 34.9 | 4.42 → 4.42 | 183.2% → 183.1% |
| 40 | 23.8 → 23.3 | 4.45 → 4.45 | 184.7% → 184.0% |

At ten elements CPU time per completed frame fell from about 67 ms to
29 ms. At higher counts fewer layers could be promoted to begin with.

**Sending a frame without new handles.** Frames that reuse the pixel and
video buffers, or have no pixels to send, can travel entirely over the
compositor's 2 MiB IPC stream. The separate message
`CompositeWithoutHandles` omits the two optional handles. Even an empty
optional handle in the original message required sending the whole frame
over the ordinary connection. Both messages use the same decoder, checks,
renderer and reply. A frame too large for the stream still goes over the
ordinary connection, as does the first frame with a new shared buffer.
Set `SUMMIT_GPU_PROCESS_FRAME_STREAM=0` to use the original message for all
frames.

With `SUMMIT_GPU_PROCESS_COMPOSITING_TRACE=1`, the reported hop is the
round trip less the time spent composing in the GPU process. On the
Detachable with Iris, the medians of the one-second averages in three
six-second runs at each setting were as follows. The test ran with the
web process denied GPU access and the order of the two settings alternated.
All seven workloads stayed at 59–60 frames/s.

| Workload | Original message, ms | Stream when possible, ms |
| --- | ---: | ---: |
| Transform only | 0.34 | 0.12 |
| Small repaint | 0.35 | 0.10 |
| Small repaint and occasional resize | 0.43 | 0.14 |
| Large repaint | 0.21 | 0.07 |
| Shared WebGL image at 1080p | 0.37 | 0.07 |
| Repeated canvas reads | 0.44 | 0.14 |
| Canvas text | 0.42 | 0.12 |

For the first four rows use `tests/fixtures/gpu/frame-transport.html`
with `?motion`, `?small`, `?resize` or `?large`. For a pixel check use
`?check`, `SUMMIT_GPU_DISPLAY_TRACE=1` and
`tools/haiku-vm/test-gpu-display.py --frame-transport --require-frame-stream`.
Repeat in the same tab after restarting the GPU process. The test checks
the colours at both ends of the moving and resizing layers and the
background they uncover. Omit `--require-frame-stream` for the control.

**Tiles that follow an animation.** In the GPU process each layer with a
`CoordinatedAnimatedBackingStoreClient` gets a client that only records
the layer's transform (`createRecordingSummit`). The reply carries those
transforms, and the web process hands them to the layer's own client,
which asks for the tiles the animation will need, as in one process.

**Measured** with the switch off and on (`=1`), 19 December 2026. In the
air/OS VM (llvmpipe, a 1121x538 frame) and on the X399 (air/OS, GTX 1070
on NVK and zink, 1920x1080, the same frame size):

| | VM | X399 |
| --- | --- | --- |
| Pixels against the switch off (composite, composited-filters, a damage page) | 0 to 1 px, 1 level | at most 758 px, 1 level (6 levels on 3 px) |
| Damage drawn and read back per frame (canvas, WebGL, idle pages) | 0.00 to 0.04 Mpx (was 0.60) | 0.06 to 0.07 Mpx (was 0.60) |
| Frames presented directly from the GPU process | none (see below) | 0 (fell back; RGBA then) |
| Round trip a frame, GPU process time | 0.96 ms, 0.18 ms (frames that changed nothing) | 2.6 ms, 2.5 ms |
| Compositor total median, load / scroll / WebGL / canvas, off | | 0.6 / 0.1 / 0.3 / 0.3 ms |
| The same, `=1` | | 3.9 / 2.9 / 2.1 / 3.7 ms (step 2: 3.9 / 2.4 / 3.2 / 3.7) |
| rAF scroll, 4 s | | 16.0 ms median, p90 18.0, the same off and on |
| Animated band column unpainted at 7 s (`anim.html`) | | 0.8 % (step 2: 100 %; off: 0.6 %) |

Idle (20 to 30 s), video (`currentTime` advancing, frames changing) and
WebGL (counter and colour moving) behave the same off and on, on both. On
the VM's WebGL page, 60 frames carried 0.1 MB of pixels into the GPU
process: WebGL frames go by identifier.

This table first said that the VM presented 60 of 60 frames directly. It
cannot: Mesa's present works on zink alone, and the VM has llvmpipe. The
counter took frames that changed nothing for presented ones, without asking
the presenter. It asks now, which also presents the page in full when its
window has moved and nothing else changed.

**Measured on 22 December 2026** in the air/OS VM (llvmpipe, 6 cores, a
1121x538 frame, team restrictions on), one build with the switch off and on
in alternating order. Each value is the median of 3 or 4 runs of 8 s; CPU
is in percent of one core.

| Page (animates every frame) | fps off, on | 99th percentile interval off, on | CPU off: web + GPU process | CPU on: web + GPU process |
| --- | --- | --- | --- | --- |
| Scrolling text | 59.9, 60.0 | 20, 20 ms | 137 + 0 | 21 + 114 |
| 12 transformed layers | 59.9, 59.9 | 19, 20 ms | 163 + 0 | 24 + 135 |
| WebGL, 200 draws | 60.0, 59.9 | 18, 21 ms | 159 + 160 | 15 + 314 |
| 2D canvas, 300 arcs | 60.0, 60.0 | 18, 20 ms | 144 + 0 | 89 + 95 |

The round trip has a median of 8.0 ms a frame, 0.9 ms of it the hop. The 2D
canvas costs 27 % more CPU with the switch on: it is drawn in the web
process, read back and uploaded again (step 5).

Direct present was exercised in the VM with a stand-in for Mesa's present
calls that copies with the CPU and, as zink, takes only BGRA. This tests
Summit's side of it, not zink:

- 56 to 59 of 60 frames a second are presented from the GPU process; with
  `SUMMIT_BGRA_TARGET=0` none (-2).
- With a copy that takes 8 ms, the round trip stays at 5 ms and the page at
  60 fps.
- With a made-up scan of 16.7 ms, 6 of 282 copies waited for it, 3.5 ms on
  average (the page covered a small part of the screen).
- An idle page is presented in full after its window moves.

**Measured on 23 December 2026** on a computer with a GTX 1070 (air/OS, NVK
and zink, 1920x1080 at 60 Hz, a 1121x538 frame). Two runs of 8 s for each
page, one of them for RGBA frames (`SUMMIT_BGRA_TARGET=0`); CPU is in percent
of one core, web process + GPU process.

| Page | Off | `=1` | `=1`, RGBA frames |
| --- | --- | --- | --- |
| Scrolling text | 7 + 0 | 5 + 5 to 6 | 5 + 8 |
| Transformed layers | 8 + 0 | 6 + 5 | 6 + 14 |
| WebGL | 10 to 11 + 14 | 5 + 21 to 22 | 5 + 26 |
| 2D canvas | 9 + 0 | 17 to 18 + 7 to 8 | 19 + 11 |
| H.264 video, 30 fps | 10 to 13 + 0 | 42 to 44 + 29 to 30 | not measured |

- Every animated page holds 60.0 fps in all three modes, with no interval
  over 25 ms; the video plays at 30 fps with no frame dropped.
- The GPU process presents 94 % of the frames of the animated pages directly.
  The rest go through app_server on purpose, to keep its copy of the page
  current. RGBA frames are never presented (-2) and cost app_server 4 %
  instead of 1 %.
- Copies wait for the scan as they do with the switch off.
- After the GPU process was killed, and after it was stopped for 25 s, a page
  with four WebGL canvases came back complete (one try each).
- Speedometer 3.1, one run each from a local copy: 13.9 +- 0.70 off,
  14.2 +- 0.79 on. That is no difference.
- Video frames that a decoder hands out as planes crashed the web process with
  `=1`: their buffers said they were native images. They have a type of their
  own now.

A video cost six to seven times the CPU because each picture was converted and
read back in the web process (14 ms), sent as 8 MB of pixels and uploaded
again. The next sections replace that, and with them the same computer, with
the same air/OS (hrev60207+4608) for both modes, measured later that day (two
runs of 8 s for each page, web process + GPU process):

| Page | Off | `=1` |
| --- | --- | --- |
| H.264 video, 1920x1080, 30 fps (NVDEC) | 12, 12 | 11 + 4, 13 + 4 |
| 2D canvas | 9, 9 | 14 + 4, 15 + 5 |

- The video plays at 30.0 frames a second in both modes, none dropped, and the
  canvas page at 60.0. Preparing a frame of the canvas page takes the web
  process 1.7 to 1.9 ms, which is mostly reading the canvas back.
- After the GPU process was killed during the video, the picture was back
  after 0.53 s; the video went on and no frame was dropped.
- After a made-up loss of the GL context (see below) it was back after 0.06 s
  during the video, and after 0.06, 0.50 and 1.04 s for three losses in a row
  on the canvas page, the last one in the web process.

<a id="video-pictures-as-planes"></a>
**Video pictures as planes.** NV12 and I420 pictures from decoders and
MediaStreams go to the GPU process in their original plane layout. At
1920 × 1080 this takes about 3 MB per picture, compared with 8 MB in RGB.
NV12 keeps luma separate and interleaves the two chroma components. The
compositor can upload these as two textures. Only a GL context without
two-channel textures needs to split the chroma plane for display.
The GPU process converts the pictures with the web compositor's code
(`CoordinatedPlatformLayerBufferVideoPlanesHaiku::upload()`), so the colours
are the same as with the switch off.

- The web process packs the rows of a frame's pictures into one shared memory
  and keeps it for the next frame. It waits for the answer to a frame before
  it writes the next, so one frame is in flight at most and a slow GPU process
  cannot make memory pile up. The first frame that comes after 5 s without a
  picture lets both processes give it up.
- The GPU process maps it read-only. From the web process it takes only the
  size (8192 at most on a side), format, colour matrix, sample range and
  where a picture starts. It works out the planes and rows itself and
  checks them against the mapped memory. A picture that does not fit
  ends the web process. It uploads before replying and keeps no pointer
  into the memory.
- A frame that finds no shared memory counts as a lost compositor, and the
  page is sent again.

Checked in the air/OS VM (llvmpipe) with a test decoder that hands out fixed
pictures in padded rows:

- Pictures are identical to the last pixel to the switch off and to the engine
  before: I420 at 641x361, 321x241, 1281x721 and 1920x1080, NV12 at 640x360,
  640x361 and 1280x720 (BT.601 below 720 lines, BT.709 from there), each
  plain, turned by 90 degrees, mirrored, and with round corners and opacity.
  The same for made-up camera pictures (`VideoTrackGenerator`) in BT.601 and
  BT.709. In that build both compositors treated full range as limited.
  A WebRTC call from the page to itself plays.
- A 1920x1080 video at 30 fps costs 89 to 90 + 153 to 164 % CPU, 236 to 255 %
  with the switch off (llvmpipe converts on the CPU in both). The web process
  prepares a frame in 0.9 ms. No frame is dropped.
- After the GPU process was killed, and after it was stopped for 25 s, a
  playing video went on and four paused ones came back unchanged.

On the Detachable (29 December), with hardware decoding off, five
1280 × 720 clips played at 30 fps. They used 8-bit H.264 and 10-bit
H.264, HEVC, VP9 and AV1. They test 10-bit input through software
decoders. A later test on the same machine also enabled hardware
decoding. See the checks below.

[Video planes](../tests/fixtures/gpu/video-planes.html) also generates
synthetic camera frames from padded rows, without opening a device.
Serve it over HTTPS or localhost at a viewport of at least 800 × 480
CSS pixels. Use the default 641 × 361 I420, then `?even` for
1280 × 720, `?full` for full range or `?nv12&even` for interleaved
chroma. For clips, run
`tools/haiku-vm/make-gpu-test-videos.sh /tmp/pictures` with FFmpeg,
copy the fixture into that directory and serve it. Use
`?file=avc8.mp4`, `?file=avc10.mp4`, `?file=hevc10.mp4`,
`?file=vp910.webm` and `?file=av110.mp4`. The pictures are stationary
so that different playback times agree.

Run the first command with local compositing and the second with
`SUMMIT_GPU_PROCESS_COMPOSITING=1`. Keep the same window size, scale,
driver and URL for each pair.

```sh
python3 tools/haiku-vm/test-gpu-display.py --video-planes --save-video local.png
python3 tools/haiku-vm/test-gpu-display.py --video-planes --compare-video local.png
```

Each run checks the original picture, a translucent mirror image and
a 90-degree rotation. For generated frames add `?grid` to check the
colours independently of the other compositor. Try `?grid&nv12&full&bt709`
and `?grid&even&bt601` to override the usual matrix for each size.

Both compositors now honour the full-range flag of a MediaStream
VideoFrame. The test compares 128 patches against the BT.601 or BT.709
equations before comparing the two pictures. On the Detachable on 30
December, 3,024 of 3,072 full-range patches previously missed by more
than one level, some by 20. With the fix all were within one level.
The 3,072 video-range samples were exact. These counts cover local Iris,
remote Iris and remote Zink, both matrices, I420 and NV12 at both sizes.
All 96 remote pictures including the transforms matched local Iris.
The test used generated frames, with hardware decoding disabled and the
remote page processes denied access to graphics devices.

In the earlier test without the colour grid, all 54 comparisons against
the local Iris compositor were identical on the Detachable (nine sources,
three transforms, Iris and Zink). After
ending the GPU process with a clip paused or generated frames playing,
the four tested pictures returned unchanged in the original web process.

**Uploading the planes.** GL counts unpack row length in pixels. NV12
stores two bytes per chroma sample, so a stride of 643 bytes cannot be
expressed that way. Summit packs rows with these strides before uploading
them. It still sends representable strides directly. On the Detachable,
a test build added one byte to each NV12 chroma row. All 96 remote
captures matched local compositing, including the mirrored and rotated
pictures. Six GPU process exits also left the displayed picture unchanged.

On Mesa Intel, a texture update larger than 512 KiB and no larger than
1 MiB took considerably more CPU than the same transfer in two calls.
The effect was present for one, two and four bytes per pixel. A 720p
luma plane and a 1080p interleaved chroma plane are both in this interval.
Larger transfers, including the 4K planes, were already fast. Summit
splits just the affected uploads into whole rows of at most 512 KiB per
call. Set `SUMMIT_TEXTURE_UPLOAD_BANDS=0` to compare. The decision uses
the current GL renderer, so Zink on the same Intel card keeps one call.

On the Detachable with Mesa 25.3.6, the mean of the 40 affected native
tests fell from 440 to 67 µs of CPU time and from 1,141 to 731 µs elapsed
per upload. A separate readback check with padded and tightly packed
sources gave the same bytes on both drivers for 288 images each.

The following measurements used the remote compositor with Iris and
generated 30 fps frames. Use `?grid&even`, `?grid&1080p` and `?grid&2160p`
with the fixture above, each with and without `&nv12`. Each entry is the
median of four runs of four seconds, alternating the order. CPU is the
GPU process alone as a percentage of one core. The page creates video
frames from JavaScript and its CPU use varied by several points even
on Zink.

| Picture | Format | One upload per plane | Split where applicable |
| --- | --- | ---: | ---: |
| 1280 × 720 | I420 | 4.68 | 2.25 |
| 1280 × 720 | NV12 | 4.59 | 2.23 |
| 1920 × 1080 | I420 | 2.62 | 2.63 |
| 1920 × 1080 | NV12 | 4.65 | 2.62 |
| 3840 × 2160 | I420 | 6.05 | 6.03 |
| 3840 × 2160 | NV12 | 6.64 | 6.87 |

Across both drivers, the 96 runs delivered 11,389 video frame callbacks.
The players reported no additional dropped frames. Every sampled patch
matched the colour grid exactly. The 4K frames played at about 29 fps.
On the same build the moving tile and scrolling tests still ran at
about 60 fps. The eight paired scroll captures were identical.

**Checking the decoded format.** For a clip, add
`--require-video-decoder VA-API --require-video-format NV12` to both
commands above. A software fallback can otherwise give a matching
picture. The tool checks the player for the selected URL in its web
process, including a nonzero decoded frame count. Use a normal window
so the media report includes the URL. To check RGB output from the
same hardware decoder on this machine, set `SUMMIT_AMD_NV12=0` and
require `BGRA`.

On 30 December the Detachable used the amduvd Media Kit add-on, backed
by Intel's VA-API driver, for 8-bit H.264 and 10-bit HEVC, VP9 and AV1.
The player reported NV12 for these clips and BGRA with the RGB override.
10-bit H.264 used software decoding and BGRA. These checks cover the
output handed to Summit. They do not inspect the decoder's internal
surfaces. Hardware decoding still needs access to graphics devices in
the web process. With hardware decoding disabled, all five clips also
played with the remote page denied those devices.

With the same decoder output and driver for each pair, all 57 remote
captures matched local compositing. Comparing Zink with Iris instead
changed one channel by one level at one pixel on the rounded edge of
the mirrored HEVC, VP9 and AV1 pictures. After each of 24 GPU process
exits with the video paused, the last picture was unchanged. Playback
resumed in the same web process with a new GPU process and no additional
dropped frames. The test compared the resumed picture with the original.

**Decoded video colour.** A file and a Media Source track can use
different players. On air/OS the NV12 format supplied by the decoder
does not say which range or colour matrix to use. Both players now look
for this information in the first sequence parameter set in the AVC or
HEVC decoder configuration. The compositor and the CPU path used by
`drawImage()` share that choice. The CPU conversion also keeps an extra
bit of precision when scaling luma. A missing range still means limited.
An unknown matrix still selects BT.601 below 720 lines and BT.709 from
720 lines up. This handles the initial configuration. It does not track
changes signalled only inside later frames or add HDR conversion.

To test, use an empty directory and FFmpeg with libx264 and libx265.
The [generator](../tools/haiku-vm/make-gpu-color-videos.py) prints
the URLs and verifies the encoded patch centres with FFmpeg.

```sh
python3 tools/haiku-vm/make-gpu-color-videos.py /tmp/video-grid
cp tests/fixtures/gpu/video-planes.html /tmp/video-grid/
```

Serve that directory. For example, compare
`video-planes.html?grid&file=avc-720-full-601.mp4` with
`video-planes.html?grid&file=mse-avc-720-full-601.mp4`. The latter
appends the same video in a fragmented MP4 to a Media Source.
On the Detachable use `SUMMIT_HARDWARE_VIDEO=1` and, for this test,
`SUMMIT_HARDWARE_VIDEO_MIN_PIXELS=0`. Otherwise the 480p clips use a
software decoder on this machine. Apply both decoder checks above.
For Media Source the tool requires the MSE player and presented frames.

On 30 December on the Detachable, the earlier NV12 path missed
1,444 of 2,048 displayed patches across 16 H.264 and HEVC clips
on Iris. The clips cover 480p and 720p, full and limited range, and
both matrices. The old CPU readback missed 1,604 of 2,048 patches.

The fixed build also ran a longer 1080p H.264 clip. With both players,
both drivers and both local and remote compositing, all 136 NV12 cases
passed. All 204 remote pictures matched the local reference on the same
driver across the three transforms. The 16 shorter files also passed
with BGRA output on Iris. Across all 152 cases, each of the 19,456
displayed samples and 19,456 canvas samples agreed with the equations
within one level per colour channel.

In 13 completed recovery checks the paused and resumed pictures matched, playback
resumed in the same web process and the GPU process changed. Three
Media Source checks each recorded one dropped frame during restart.
In a separate attempt a third exit in 30 seconds ended the web process
as expected. Use fresh sessions to test recovery from individual exits.

With the 1080p clip on the remote compositor, median combined web and
GPU process CPU fell from 16.28% to 13.78% of one core on Iris when
splitting the uploads. Zink used 14.80% and 14.65% with the switch off
and on. Its upload pattern was unchanged. Five nine-second samples per
setting alternated the order. All 20 samples stayed near 30 fps with
no dropped frames.

[MediaStream frame callbacks](../tests/fixtures/media-stream-frames.html)
also exercises a local WebRTC call with a generated video track. Run
`testRemoteStreamFrameCallbacks()` for the two peers and
`testStreamFrameCallbacks()` for the local preview. On the Detachable
all seven calls and five preview tests passed, including a GPU process
exit during a call on each driver. A physical camera remains untested.

**Whole pictures.** A decoder that hands out RGB (FFmpeg on the CPU) and any
other contents that replace earlier ones, such as a canvas, use the same
memory: one copy into it, and the GPU process uploads from there. Before, 8 MB
were copied four times in memory made anew for each frame. The 1920x1080 video
costs 76 to 103 + 74 to 96 % CPU (103 to 119 + 126 to 129 % before, 148 to
161 % with the switch off), and a frame's round trip is 8 to 9 ms instead of
26 to 34. Canvases and composited images, with and without alpha, are identical to
the last pixel to the switch off.

**Text in a recorded drawing.** Skia can cache glyphs for a drawing
context with a platform canvas. A recording context can only send
drawing commands. Reusing a text blob from the first context in the
second could end the web process during a repaint. Both lookups in the
glyph cache now distinguish the contexts. Direct drawing and replay of
an existing blob also check for a platform canvas. The shared engine
patch includes these checks on Windows and air/OS.

Open [svg-text.html](../tests/windows/svg-text.html) in a view at
least 520 by 320 CSS pixels. Run
`tools/haiku-vm/test-gpu-display.py --svg-text`. One SVG is used as
a canvas pattern before the page draws it. Compare the background
and both lines in each image before and after a repaint. Try local
compositing, remote compositing and the experimental GPU tile recorder.
For the recorder also switch between CPU and GPU painting in the same
page to exercise reuse of cached text.

**Drawing canvas labels.** On Skia the width and glyphs for a
left-to-right Latin-1 run can come from one layout. The result lives
only for the draw. Existing cached runs, expansion and text requiring
reordering keep their usual paths. The same code runs for page and
worker canvases, before sending any drawing commands to a GPU process.

[Text metrics](../tests/fixtures/gpu/text-metrics.html) draws 576
labels with different fonts, spacing, widths and alignment. Compare
the pixels with a previous build using the same fonts and display
settings, also with `?worker`, `?cpu` and `?worker&cpu`. The four
screenshots matched on the Detachable. A separate comparison of
12,000 draws with varied widths also matched.

For 400 labels a frame, combined CPU with local drawing went from
36.6% to 34.0% of one core at 59.9 fps. With 4,800 labels, the rate
rose from 18.0 to 22.7 fps and the time in script fell from 54.8 to
43.4 ms per frame. These are medians of three five-second runs.

**Solid fills and strokes.** Skia can keep the same paint when just the
colour or stroke width changes. Byte colours with a global alpha of 1
need only the usual sRGB byte-to-float conversion. Set
`SUMMIT_CANVAS_SOLID_PAINT=0` to compare with rebuilding the paint.

[Solid paint](../tests/fixtures/gpu/solid-paint.html) compares eight
drawings with and without other paints between strokes and fills. Check
for PASS and compare the results with the previous build on the same
device. Include `?cpu`, `?worker` and `?worker&cpu`. All eight matched in
each configuration with local and remote compositing on both Iris and
Zink on the Detachable.

For 4,000 rectangles per frame with local drawing, time in script fell
from 2.12 to 1.83 ms and CPU from 39.4% to 36.7% of one core. With the
compositor in the GPU process it fell from 2.26 to 1.94 ms and combined
CPU from 46.2% to 43.3%. All four held 60 fps (medians of three
five-second runs). With 32,000 rectangles and local drawing, script
time fell from 23.49 to 20.07 ms but throughput stayed at 35 fps
(four runs each).

**Small paths in Skia.** WebKit asked Ganesh to generate a distance
field for every small path. In a profile of rotating sectors on the
Detachable, generating the fields accounted for about two thirds of the
GPU process samples. Summit now lets the desktop renderer choose bitmap
masks for small shapes. Larger masks and perspective transforms still use
distance fields. This applies where Summit builds that Skia renderer,
including 2D canvases drawn in the web process. Skia's Android policy for
small paths stays in effect.

On the Intel Iris Xe with the native Intel driver in both processes,
MotionMark 1.3.1 gave the following scores. These are averages of two
20-second ramp runs per test and configuration, in alternating order.
The remote column uses the separate step 5 experiment, so it includes
both remote drawing and remote compositing.

| Test | Local, forced fields | Local, Skia choice | Remote, forced fields | Remote, Skia choice |
| --- | ---: | ---: | ---: | ---: |
| Canvas Arcs | 742 | 3312 | 752 | 3245 |
| Paths | 571 | 1768 | 548 | 1782 |
| Canvas Lines | 15766 | 14516 | 17011 | 15834 |
| Images | 331 | 340 | 247 | 249 |

Lines varied between runs. Four more Lines runs in isolation averaged
13,764 and 13,933 locally and 16,965 and 15,994 remotely. A counter in
`SmallPathOp` recorded no calls with 14,000 or 20,000 individual lines,
and did record calls with arcs and connected paths. In a single diagnostic
build with the choice switched at runtime, 6500 arcs went from 8.3 to
27.7 fps remotely and 1500 connected path elements from 20.4 to 57.1 fps.
In the same build 14,000, 18,000 and 24,000 individual lines gave 56.0,
44.0 and 37.9 fps with forced fields and 55.2, 44.0 and 38.4 fps without
them (medians of three alternating five-second runs).

Open [canvas-paths.html](../tests/fixtures/gpu/canvas-paths.html) with
`SUMMIT_FINGERPRINTING_PROTECTION=0`. It compares 384 rotated or scaled
shapes on the default canvas against a `willReadFrequently` reference.
The sum of absolute alpha errors divided by total reference alpha fell
from 2.17% to 0.016% on the Detachable. The separate 14-canvas test
picture matched the old settings pixel for pixel, and 1600 uses of
one fixed or rescaled `Path2D` per frame still held 60 fps.

**Repeated tile uploads.** With remote compositing, the web process can
reuse a tile mapping after a synchronous reply. The first paint stands
alone. Starting with the second consecutive update of at most 8 MiB,
the two processes can keep the mapping and send a new handle only when
it changes. An update that no longer fits or needs less than half the
space drops the old mapping, as does a frame without tile data or closing
the compositor. A page that stops producing frames can retain up to
8 MiB until then. Pictures and video have a separate mapping.

The GPU process maps the pixels read-only. Offsets and dimensions come
from the IPC message and are checked against the mapping before use.
The upload reads from that mapping on the compositor thread. On every
exit from `applyFrame()`, any unconsumed tile still needed by a later
paint gets its own copy before the web process can send the next frame.
`SUMMIT_GPU_PROCESS_TILE_REUSE=0` disables reuse.
`SUMMIT_GPU_PROCESS_TILE_UPLOAD=0` copies each incoming tile first.

Run [tile-reuse.html](../tests/fixtures/gpu/tile-reuse.html) with
`SUMMIT_GPU_PROCESS_COMPOSITING=1` in a viewport of at least 864 × 384
CSS pixels and pass `--tiles` to the device check. It samples 96 canvas
centres after each of five sequences of full and partial repaints and
transparent clears. The Detachable passed with local and remote compositing,
with reuse disabled, with device access denied, after ending the GPU
process, and with the four compositor failures below.

On the same machine, [scroll.html](../tools/bench/pages/scroll.html)
with 400 cards and 241 scroll frames of 40 CSS pixels took 26.6 and
26.8% of one core for the web and GPU processes together. With mapping
reuse alone it took 24.7 and 24.3%, and with direct upload too it took
23.6 and 24.2%. All six runs stayed above 59.7 fps. The screenshots at
the same scroll position matched pixel for pixel.

**Uploading tile edges.** A tile can use part of a larger texture to
avoid allocating a new texture on every resize. Bilinear filtering
then needs the last visible row, column and corner repeated just beyond
the edge. For a small update, copy these pixels and the visible part
into a single rectangle and upload it once. Each compositor thread reuses a
buffer for up to 64 KiB of pixels. Large updates keep the separate
uploads. Set `SUMMIT_TILE_UPLOAD_EDGES=0` to compare.

Open [tile-edges.html](../tests/fixtures/gpu/tile-edges.html) in a view
at least 768 × 384 CSS pixels with `SUMMIT_GPU_DISPLAY_TRACE=1`.
Run `tools/haiku-vm/test-gpu-display.py --tile-edges --require-combined-upload`.
It checks 72 fractionally scaled tiles across seven updates including
individual edges, cleared corners and resizes. Omit the trace
requirement for the control. With `?animate` the page instead animates
240 layers. Call `begin()`, wait five seconds, then call `result()` for
the count, frames per second and script milliseconds per frame.

On the Detachable with remote compositing, the fixture and the
separate-upload control produced identical images on Iris and Zink.
That included a GPU process restart and a forced compositor loss. A
separate comparison read back 1,680 uploads on each driver. The
54,814,656 bytes on each matched the reference, including the repeated
texels next to a partial update.

At 240 animated layers both versions held about 60 fps. Medians of
three alternating five-second runs, as a percentage of one CPU core,
were as follows.

| Driver | GPU process, separate / combined | Web and GPU processes, separate / combined |
| --- | ---: | ---: |
| Iris | 60.3 / 29.3 | 101.4 / 68.1 |
| Zink | 74.0 / 27.8 | 114.8 / 62.9 |

With MotionMark 1.3.1 Images held at 320 canvases, the median display
rate rose from 53 to 60 fps on Iris and from 52 to 60 fps on Zink.
These are three four-second runs per setting at fixed complexity,
on the same Intel GPU. The Zink measurements were repeated with
the bundled EGL vendor selected explicitly and the GL renderer
confirmed in the compositor trace. Automatic selection on this
computer uses Iris.

**Restart with three tabs.** Enable the remote compositor, shared
WebGL textures and fences, worker WebGPU and display tracing. Deny
GPU device access to web processes as in the restriction test. Set
`SUMMIT_CANVAS_ACCELERATION=0` and turn off fingerprinting protection
for these pixel comparisons. Keep the tabs in separate web processes.

1. In the first tab, stop [webgl-retained.html](../tests/fixtures/gpu/webgl-retained.html)
   at frame 120 with `--webgl-retained`.
2. In a second tab, serve [worker-gpu.html?webgpu](../tests/fixtures/gpu/worker-gpu.html?webgpu)
   on localhost. Run `--worker-gpu --require-worker-bitmap`.
3. Open the tile fixture in a third tab. After `Edges 0`, end the
   test instance's GPU process. Run `--tile-edges --require-combined-upload`
   in that tab.
4. Select the second tab and run `--worker-gpu --after-gpu-restart`.
   In the first, run `--webgl-retained --after-gpu-restart`.

On Iris and Zink the three original web processes survived. The worker
drew its second frame, the tile test passed and the WebGL canvases
kept frame 120 and reached frame 240. The replacement GPU process
had the graphics device access. The spare web process also passed
all eight restriction checks.

**Empty tile data.** When Skia has checked that every byte is zero, two
tiles in the same frame can share a read-only range. A smaller tile can
take the prefix of a larger empty tile even when their strides differ.
Each update still has its own size, offset and transparency flag. A
partial clear can still erase old content.

Serve [tile-clear.html](../tests/fixtures/gpu/tile-clear.html) with
`SUMMIT_GPU_PROCESS_COMPOSITING=1 SUMMIT_CANVAS_CPU_LAYER=0
SUMMIT_EMPTY_TILE_TRACE=1` in a view at least 864 × 512 CSS pixels.
Run the device check with `--empty-tiles`. It checks the trace and
144 positions at each of four stops, including previously painted areas.
On the Detachable, the 44 updates that shared data saved 8.9 MiB of
copies on Iris. Both Iris and Zink cleared the right pixels
after ending the GPU process. With `SUMMIT_SKIP_EMPTY_TILES=0` the trace
check should fail. The benefit here is fewer bytes copied. Both builds
used about 21% of one core at 60 fps during continuous updates.

<a id="a-gl-context-lost-in-a-gpu-process-that-lives-on"></a>
**A GL context lost in a GPU process that lives on.** The answer to a frame
says whether it was drawn. When a compositor in the GPU process finds its
context lost, before or after it drew, the web process replaces it with
another one, which gets a context in a new share group, and sends the page
again. A frame that was not drawn is not shown; before, the window got the
target with an older frame in it.

- If the next compositor loses its context too, or gets none, within 5 s, the
  driver's device is gone for that process. The GPU process then asks to be
  ended, which does not count as a crash, and the pages go on with a new one.
- The third try composites in the web process, as with the switch off, until
  the page gets another web process. If that fails too, the page gets one.
- `SUMMIT_TEST_GPU_COMPOSITOR_LOSS_AFTER_FRAMES=N` loses the contexts at a
  compositor's Nth frame, `SUMMIT_TEST_GPU_COMPOSITOR_LOSS_MODE` says how
  (`painted`, `repeat`, `refuse` or `hardware`, otherwise once).

In the air/OS VM the original four modes end with every pixel matching,
with canvases and images and with four paused videos: about 0.3 s after one
loss, and in the web process after three. WebGL pages go on, and so do a kill,
a freeze of 25 s and hidden tabs. A real reset of a GPU is not tested: the
test marks the context as lost.

**Retrying the compositor with software GL.** With
`SUMMIT_GPU_PROCESS_SOFTWARE_RETRY=1` on air/OS, a GPU process that
cannot recover its compositor requests software rendering for its
replacement. The browser passes `LIBGL_ALWAYS_SOFTWARE=1` only to
the next GPU process launched within five seconds. It leaves the
browser and web processes alone. The choice applies to Mesa GL for
that whole GPU process, including WebGL. It does not switch Dawn's
Vulkan device. Some Mesa builds may lack a software driver. A further
compositor failure can still lead to composition in the web process.

Use a fresh test instance on a hardware driver, enable
`SUMMIT_GPU_PROCESS_COMPOSITING=1` and `SUMMIT_GPU_DISPLAY_TRACE=1`,
then add these settings.

```sh
export SUMMIT_GPU_PROCESS_SOFTWARE_RETRY=1
export SUMMIT_TEST_GPU_COMPOSITOR_LOSS_AFTER_FRAMES=50
export SUMMIT_TEST_GPU_COMPOSITOR_LOSS_MODE=hardware
```

Open [frame-wait.html](../tests/fixtures/gpu/frame-wait.html) in a
visible tab, leave it animating and run
`tools/haiku-vm/test-gpu-display.py --frame-wait software`.
The test mode marks hardware contexts lost and spares software
contexts. The check requires a hardware renderer followed by a
software renderer, no local GL display, matching losses and restores,
responsive timers and the final green and yellow pictures. Repeat with
`?v1`, `?cpu` and, on localhost or HTTPS with `SUMMIT_WEBGPU=1`, `?gpu`.

To verify the driver, check `Summit GPU compositor: GL renderer` in
the trace. Summit can select Iris on i915 automatically. For the
bundled Zink driver on the Detachable set this before launch.

```sh
export __EGL_VENDOR_LIBRARY_FILENAMES=/boot/system/lib/summit-webkit/mesa/egl_vendor.d/50_mesa.json
```

On the Intel Detachable the eight cases on Iris and Zink passed
with graphics device access denied to the web processes. The
replacement used llvmpipe. The original web process kept drawing
without loading Mesa. The longest frame gaps were 251–267 ms.
Ending that replacement in a separate test brought back the original
hardware driver. A single context loss stayed in the original GPU
process. With `repeat` or `refuse` the forced failure also affects
software GL, exercising the existing fallback to the web process.
These tests simulate context loss.

<a id="keeping-page-timers-running-during-a-stalled-gpu-frame"></a>
**Keeping page timers running during a stalled GPU frame**

With the remote compositor, a page can wait for a frame while the
compositor thread waits for an IPC reply. The watchdog used to start
another rendering update after four seconds. Presenting a second canvas
could then block the page's main thread on that same GPU process.

After the page submits a WebGL or WebGPU display, Summit waits for
composition before starting the next rendering update on that page.
The page can still run script. Updates without such a submission
can still overlap composition. The watchdog leaves the remote frame
pending. A short pause can finish on the original GPU process.
If the frame reaches the IPC timeout
(normally 15 seconds), Summit reports the unresponsive connection to
the UI process before requesting a replacement. A failed draw, a closed
connection or a GL context loss alone does not trigger this timeout
report. The watchdog can still resume page updates after 20 seconds even
when a debugger disables IPC timeouts. Use
`SUMMIT_GPU_PROCESS_WAIT_FOR_FRAME=0` to compare the earlier watchdog.
A script that explicitly requests pixels can still wait for a reply.

To reproduce, open [frame-wait.html](../tests/fixtures/gpu/frame-wait.html)
in a visible test window at least 610 × 236 CSS pixels. Enable
`SUMMIT_GPU_PROCESS_COMPOSITING=1` and `SUMMIT_GPU_DISPLAY_TRACE=1`.
Use a fresh profile per interruption. Wait for the title **Timing frames**.
Suspend only that instance's GPU process for seven seconds, resume it,
then run the command below with the test instance's MCP settings.

```sh
python3 tools/haiku-vm/test-gpu-display.py --frame-wait pause
```

Repeat with a 25-second suspension and `--frame-wait restart`. The old
process should have exited by then. Repeat both with `?cpu` and with
`SUMMIT_WEBGL_SHARED_IMAGE=1` on the plain URL. The check requires a
pause of at least four seconds between animation frames and no gap over
one second in a 40 ms page timer. It checks that both resume in the same
web process, checks WebGL loss and restoration counts, and looks for
the final green canvas and yellow layer in a new frame.

For a resize, use `?cpu&resize` or `?gl&resize`. Let the animation stop
and suspend the test GPU process. Change the window size once during
the pause. Keep the viewport above the minimum size. The first frame
at the new size needs a new drawing target. A timeout while requesting
it has the same consequences as one while sending a frame.

On the Detachable, the normal animation checks passed 14 times with
Iris and Zink. The longest timer gaps were 44–138 ms. The two runs
with the old watchdog failed the timer check at 2.9 and 7.0 seconds.

Resizing a paused WebGL window used to block the timer for 1.9 seconds
in the short test and 15 seconds in the long one. The CPU canvas timer
continued to run. In all four long tests the compositor reconnected to
the same suspended GPU process and waited another nine seconds to send
a picture. With the fix all eight resize tests passed. The short tests
kept their GPU process. In the long tests the replacement sent a frame
88–105 ms after the timeout. Timer gaps stayed within 91 ms. The same
web process displayed the expected colours at the new size each time.

## What remains before enabling remote compositing by default

- Check RADV, Panfrost and V3D. Iris and Zink on the Detachable share a GPU.
- In normal builds accelerated 2D canvas still draws and reads back in
  the web process (step 5).
  Accelerated 2D canvas is 2.3 times faster than a CPU canvas on the X399
  (59.9 against 26.3 fps with 1,500 arcs and 3,000 lines). The remote canvas
  experiment still needs to match local drawing speed and CPU use on
  ordinary pages as well as the heaviest tests. Check for
  [duplicate loss and restoration events](../engine/experiments/475-remote-canvas/README.md#four-canvas-recovery)
  after a GPU process exit.
- Shared WebGL textures need testing on more drivers, including recovery
  from a real GPU reset. An exit during animation can leave the last
  saved picture one to six frames behind. Bitmaps remain the default.
- Hardware video decoding can still open a graphics device in the web
  process. Track removal of that access separately in #524.
- Tiles are painted on the CPU, which costs MotionMark 619 to 457 on NVK
  (step 7).
- Mesa lets two presents be in flight for each process, which all pages in
  the GPU process share.
