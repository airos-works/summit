# WebGL

Added 30 September 2026 for [issue #3](https://github.com/jmgasper/summit/issues/3).
Summit had no WebGL: the Haiku port built WebKit with `ENABLE_WEBGL=OFF`, so
`canvas.getContext("webgl")` returned null and WebGL pages (the target was
[WebGL Aquarium](https://webglsamples.org/aquarium/aquarium.html)) showed
their "no WebGL" message.

## How it works

On the X399 workstation, WebGL uses the same graphics stack as the
compositor. The two processes open their own displays.

```
page (WebGL 1/2)
  -> Web process records commands in WebKit's shared stream
  -> GPUProcess decodes the stream (RemoteGraphicsContextGL)
  -> WebCore GraphicsContextGLANGLE (validation, the WebGL API)
  -> ANGLE, GL back-end on the system EGL  (Source/ThirdParty/ANGLE)
  -> libEGL.so.1 = the private Mesa 25.3 (glvnd, zink)
  -> Vulkan -> NVK -> the GeForce
```

- **Build.** `OptionsHaiku.cmake` enables WebGL by default whenever GL
  compositing is built (`USE_HAIKU_GL_COMPOSITING` with Skia, the
  coordinated layer tree) and sets `USE_ANGLE`. ANGLE's
  `PlatformHaiku.cmake` compiles its OpenGL back-end on EGL (CMake counts
  Haiku as UNIX, so ANGLE takes its Linux sources; `system_utils_linux.cpp`
  handles Haiku's missing `/proc` and `CLOCK_MONOTONIC_RAW`). No X11, Wayland
  or GBM.
- **Display.** `PlatformDisplayHaiku` gives ANGLE the native platform 0 and
  `EGL_DEFAULT_DISPLAY`, so ANGLE's EGL back-end opens the same display as the
  compositor with `eglGetDisplay`, not `eglGetPlatformDisplay` (which hangs in
  zink with a surfaceless platform, see [workstation.md](workstation.md)).
- **Frames.** On air/OS the GPU process swaps the drawing buffer and
  reads the completed surface into a read-only shared bitmap. The page's
  compositor uploads it as a native image. The GL names and fences stay
  in the process that created them. Main-thread WebGL can have one such
  transfer in flight, with a repaint when the last frame arrives. A
  resize, capture or subsequent frame first waits for the previous
  transfer. A worker needs the frame immediately for its placeholder.
- **Headers.** Haiku's libepoxy declares the Khronos types itself, which
  collided with ANGLE's headers; `GLContext.h` now declares the native window
  type without EGL headers when ANGLE's came first (only WebGL's own
  translation units).
- **EGL.** The workstation launcher sets up the private Mesa libraries.
  QEMU can use llvmpipe. If either process cannot open an EGL display,
  `getContext()` returns null.
- **Back/forward cache (#641).** A page whose WebGL, WebGPU and
  accelerated 2D canvases hold more than 128 MB of GPU memory is not kept
  in the back/forward cache when the user leaves it: Back loads it again
  instead of keeping a map or a 3D scene's buffers alive while the user is
  elsewhere. `canCachePage` (`BackForwardCache.cpp`, `USE(SUMMIT)`, every
  port) adds up `CanvasRenderingContext::memoryCost()` of the page's
  contexts on the main thread (WebGL's includes the drawing buffer and
  ANGLE's own count of textures and buffers; workers' offscreen canvases are
  not counted) and refuses the page above the limit, logging "Summit
  back/forward cache: not keeping a page whose canvases hold N MB of GPU
  memory" (the MCP server's `logs`) and the diagnostic key `gpuMemory`.
  `SUMMIT_BFCACHE_GPU_LIMIT_MB` (in the web process's environment) changes
  the limit; 0 turns the rule off. In a QEMU VM (llvmpipe, so the "GPU"
  memory is the GPU process's RAM; VM numbers) a page with 200 MB of
  textures kept the GPU process at 332 MiB after the user went to another
  page; with the rule it fell to 97 MiB (its size with no WebGL page) and
  Back loaded the page again. A page with 40 MB of textures stayed cached
  (Back showed it at once, `pageshow` with `persisted`).

## Checking it

The air/OS build uses `ENABLE_GPU_PROCESS=ON`. The engine package must
include the matching `GPUProcess` beside `WebProcess` and `NetworkProcess`.
On x86-64 the GPU process handles WebGL by default. On ARM64 the
in-process command thread (#405) remains the default because of the
frame transfer cost measured below. Compare the two with
`SUMMIT_GPU_PROCESS_WEBGL=1` (GPU process) and `SUMMIT_GPU_PROCESS_WEBGL=0`
(command thread). Use `--testing` for this switch on installed copies.
Hardened pages disable WebGL either way. Even when the GPU process
executes page-supplied GL commands, TextureMapper and the page compositor
still use the driver from the web process ([GPU process](gpu-process.md)
has the plan for moving them out). See [Linux](linux.md#webgl-in-the-gpu-process-475)
for the GBM path and [Android](android.md) for its hardware-buffer
and command-thread paths.

Use a separate test profile. For exact byte comparisons turn off
fingerprinting protection for the test origin, since the protection adds
noise to pixels returned to scripts. Serve the fixtures on localhost.

```sh
python3 -m http.server --bind 127.0.0.1 --directory tests/fixtures
```

* `webgl-process.html` checks resizing, orientation, copies, snapshots
  and an offscreen worker. Expect 53 checks and no errors. The final
  screen should show two pairs of red and green stripes. Repeat the
  navigation to exercise cleanup of the old contexts while a new page
  starts.
* `webgl-float-uniforms.html` checks WebGL 1 and 2 uniform ordering,
  source array reuse, overflow, program changes, queries, errors and
  pixels from both indexed and non-indexed draws. Expect 88 checks and
  no errors.
* `webgl-packing.html` checks that presenting odd-width canvases leaves
  pixel pack buffers and row settings intact. Expect 45 checks. The
  three canvases have red, half-red and half-red tops over black and
  solid blue bottoms.
* `webgl-stream-capture.html` checks the video pixels from changing
  canvases, including changes of size and opacity.
* `webgl-recovery.html` should keep painting after terminating only the
  test browser's GPU helper. Check for one lost/restored pair, a new
  GPU process and the same web process and document. The button
  simulates context loss within the process.
* On Android with the GPU service enabled, also run
  `webgl-process.html?alpha` and `webgl-recovery.html?alpha`. These
  canvases allow hardware buffers on supported devices. Expect the same
  pixels and recovery as for the opaque canvases.
* Restart the Android debug build with both
  `SUMMIT_GPU_PROCESS_WEBGL=1` and
  `SUMMIT_TEST_CONTEXT_LOSS_AFTER_FRAMES=80` in `files/summit.env`.
  Open `webgl-recovery.html?alpha` as the first page. Once logcat reports
  a new compositor context, check the screen for alternating red and
  yellow. The GPU process and its buffers survive this reset, but the
  compositor needs new imports. Reading the WebGL pixels alone misses a
  blank layer.

`tools/bench/pages/webgl.html` makes WebGL 1 and 2 contexts, prints what
renders them, draws a triangle and reads its pixels back, and times an
animated scene of 400 lit cubes:

```sh
SUMMIT_BENCH_HOST=workstation python3 tools/bench/run-probe.py \
    --bundle /boot/home/summit/build-modern-browser/bundle-XXXX --page webgl.html \
    --env SUMMIT_LIBRARY_PATH_PREFIX=/boot/home/summit-mesa/prefix-20260930/lib \
    --env __EGL_VENDOR_LIBRARY_FILENAMES=/boot/home/summit-mesa/prefix-20260930/data/glvnd/egl_vendor.d/50_mesa.json
```

## WebGL Aquarium command submission (2 January 2027)

One frame with 15,000 fish issued 15,119 indexed draws, 30,042
`uniform3fv` calls and 30,266 `uniform1f` calls. For the common sequence
of four uniform updates and one draw, Summit now sends one message to
the GPU process. The page, shaders, draw count and resolution stay the
same.

Each remote WebGL context copies up to eight consecutive float uniforms
of one to four components. A single vector counts as one uniform. The
next `drawArrays` or `drawElements` carries the pending values in order.
The GPU process checks the count and widths and calls the corresponding
GL setters before drawing. Overflow, longer arrays, queries and other
commands send the pending values first. `SUMMIT_WEBGL_BATCH_UNIFORMS=0`
disables this grouping for diagnosis.

Both draws also use WebKit's existing `StreamBatched` notification policy.
A query, flush or presentation still wakes the receiver. Grouping uniforms
alone caused intermittent pauses at 10,000 fish on both machines. On the
X12 that version averaged 44 FPS with a 95 ms p95 interval. Grouping draw
notifications brought the interval back to 18 ms.

The table compares `cc66f6083` with both changes enabled. Both builds
reuse display bitmaps. Follow the [Aquarium procedure below](#webgl-aquarium-on-airos-2-january-2027)
with those two builds in place of the reuse switch. The
[individual trials](webgl-aquarium-commands-2027-01-02.csv) use the same
viewport, canvas, hardware, four-second warmup and eight-second sample.
Each cell shows the mean before → after. CPU time includes the web and
GPU processes. FPS and p95 measure animation callbacks.

| Machine | Fish | FPS | CPU ms/frame | p95 interval (ms) |
| --- | ---: | ---: | ---: | ---: |
| X12 | 500 | 59.86 → 59.86 | 6.92 → 6.46 | 18.00 → 18.00 |
| X12 | 10,000 | 59.62 → 59.83 | 32.46 → 24.65 | 18.00 → 18.00 |
| X12 | 15,000 | 44.45 → 50.95 | 48.70 → 41.97 | 24.50 → 24.00 |
| X12 | 30,000 | 25.64 → 30.46 | 84.47 → 70.53 | 43.00 → 36.50 |
| Framework Desktop | 500 | 60.00 → 59.99 | 6.08 → 6.17 | 18.00 → 18.00 |
| Framework Desktop | 10,000 | 60.00 → 60.00 | 16.37 → 13.89 | 20.00 → 18.00 |
| Framework Desktop | 30,000 | 48.42 → 59.99 | 43.32 → 31.87 | 26.50 → 19.50 |

At 15,000 and 30,000 fish the X12 gained 15% and 19% in FPS.
At 10,000 it stayed near the display limit while using 24% less CPU
time per frame. The Framework Desktop reached the 60 Hz limit at
30,000 fish with 26% less CPU time. At 500 fish its mean CPU time rose
by 0.09 ms, within the range of control runs (5.73–6.63 ms).

Each machine ran four trials per build and fish count. We reversed
the fish order on even trials and used fresh profiles. The first two
X12 runs with batching started at 10,000 fish or higher. The two
500-fish measurements marked `extra` were run separately. Trials are
listed in measurement order within each machine. The CSV excludes
experimental builds that stalled.

In separate ten-second checks, the longest interval between callbacks
on the X12 was 32 ms at 500 fish, 30 ms at 5,000, 20 ms at 10,000
and 34 ms at 15,000. On the Framework Desktop it was 18 ms at 500 and
10,000 and 20 ms at 30,000.

## WebGL Aquarium on air/OS (2 January 2027)

With local compositing, main-thread WebGL now reuses released display
bitmaps and their read-only mappings. Aquarium used to allocate and map a
new 4 MiB buffer for every frame. Two buffers were insufficient on the
X12 because a layer could still hold the previous frame. Three kept the
same mappings in use over hundreds of frames. The [release checks and
memory limit](gpu-process.md#reusing-webgl-display-bitmaps) still apply.

Each cell shows the mean with reuse off → on, over four trials per
setting on the X12 and two on the Framework Desktop. CPU time sums the
web and GPU processes, so it can exceed the frame interval. FPS measures
animation callbacks and p95 is the 95th percentile interval between
callbacks in each run. Both displays ran at 60 Hz.

| Machine | Fish | FPS | CPU ms/frame | p95 interval (ms) |
| --- | ---: | ---: | ---: | ---: |
| X12 | 500 | 59.86 → 59.86 | 9.55 → 6.92 | 18.00 → 18.00 |
| X12 | 5,000 | 59.24 → 59.55 | 19.35 → 16.75 | 18.00 → 18.00 |
| X12 | 10,000 | 56.49 → 58.44 | 36.06 → 36.98 | 22.50 → 18.50 |
| X12 | 15,000 | 42.34 → 44.16 | 50.41 → 48.93 | 27.50 → 25.00 |
| Framework Desktop | 500 | 59.89 → 59.87 | 10.55 → 6.62 | 18.00 → 18.00 |
| Framework Desktop | 10,000 | 59.92 → 59.93 | 20.13 → 16.70 | 18.00 → 18.00 |
| Framework Desktop | 30,000 | 53.35 → 54.13 | 41.30 → 38.45 | 24.00 → 24.00 |

At 500 fish, reuse cut CPU time per frame by 27% on the X12 and 37%
on the Framework Desktop. At 10,000 fish on the X12 the slow frames got
shorter but mean CPU time rose by 2.5%. The four control runs ranged
from 27.40 to 39.42 CPU ms/frame, so the CPU result at this load is
inconclusive. At 15,000 fish each X12 run with reuse had a 95th percentile
interval of at most 26 ms. Three of the four controls reached 28 ms.

To reproduce the [individual runs](webgl-aquarium-2027-01-02.csv), use the x86-64 GPU process
with local compositing, `SUMMIT_PRESENT_STATS=1` and a fresh test
profile per trial. Compare
`SUMMIT_WEBGL_REUSE_BITMAP=0` (off) with the default (on) in the same
build. We used the 229b255 bundle with the WebGL changes, an X12 with
Intel Iris Xe (air/OS 5087) and a Framework Desktop with Radeon 8060S
(Zink over RADV, air/OS 5104).

1. Open [Aquarium](https://webglsamples.org/aquarium/aquarium.html)
   in a visible 1121 × 536 CSS pixel viewport. Leave the WebGL 2 canvas
   at its default 1024 × 1024, with antialiasing off. Wait for the
   animation and the content blocker to finish starting.
2. Evaluate [aquarium.js](../tools/bench/aquarium.js) in the page.
   Call `startAquariumRun(500, 4000, 8000)` for four seconds of warmup
   and eight of measurement. Read `aquariumResult` once it is non-null.
   It includes the 95th percentile frame interval and one reading per
   second from the page's own counter.
3. At the end of warmup run `summitctl sample 8000`. Sum the CPU cores
   used by this instance's WebProcess and GPUProcess, multiply by 1000
   and divide by measured FPS. Repeat for each fish count on that machine.
4. Run off, on, on, off. Repeat in the opposite order on the X12.
   For each setting, use ascending fish counts on odd trials and
   descending counts on even trials. A file transfer overlapped the
   fourth X12 trial with reuse on. The CSV includes that trial as
   `4-transfer`. The means use its full rerun, labelled `4`.

## WebGL command costs (28 December 2026)

Summit checks the texture unit and binding that WebGL already tracks
before sending a command. Repeating an active unit or a non-null binding
on the same unit and target does no driver or IPC work. The usual
validation runs first. Unbinding still reaches GL, since a texture that
WebGL has deleted can still be attached to a framebuffer.

On Android's command thread, the reader now keeps its position on its
own stack. The writer publishes each command with a release store for
the reader's acquire load. A flush, full block or wake still uses
sequential consistency so a reader going to sleep cannot miss the wake.
The wake interval stays at 32 KiB. Letting the faster writer run ahead
with the old queue raised median peak web process RSS by 4 MiB in the
uniform test. The queue now drains at four 256 KiB blocks instead of
sixteen 1 MiB blocks. A larger upload gets its own block.

### Measurement

Serve [webgl-commands.html](../tools/bench/pages/webgl-commands.html)
with `tools/bench/run-probe.py --page webgl-commands.html` or open
the page directly. The default mode sends a matrix and a color.
`?mode=changing` switches texture units and changes the binding on each
pair. `?mode=repeated` issues each pair four times. Each batch ends with
a synchronous query that checks the resulting state and includes replay
in the elapsed time.

On the shared Xeon E5-2650 v4 build server, we relinked the affected
WebCore objects into a Linux WPE development build with software GL.
We ran the binding tests on the normal headless path. To exercise the
Android queue we enabled it in both test builds only and checked the
threaded path ran. We alternated the two builds in groups of four
(ABBA or BAAB). Each row gives the median of eight run medians per
version, with nine timed batches of 50,000 pairs per run after warm-up.
Memory is the median peak RSS of the web process.

| Workload | Before | After | Before MiB | After MiB |
| --- | ---: | ---: | ---: | ---: |
| Repeated bindings | 10.5 ms | 6.5 ms | 231.3 | 231.8 |
| Changing bindings | 9 ms | 9.5 ms | 230.3 | 230.3 |
| Uniforms on the command thread | 35.5 ms | 27.5 ms | 243.7 | 242.2 |

The changing-binding control showed no consistent trend. With the
binding change alone and the run order reversed, its median went from
12 to 10 ms. The improvement for repeated bindings held in both tests
(9.5 to 7 ms with the binding change alone).

The process figures varied between runs. In an earlier test of just
the queue change, uniforms took 43.5 then 37 ms and peak RSS rose
from 243.6 to 246.6 MiB. In the same test, 64 consecutive 512 KiB
buffer uploads and a readback took 7 ms either way.

To isolate the queue's own memory, we counted live block allocations
including recycled blocks in a two-thread test with alternating records
of 48 and 112 bytes. The reader paused 200 µs every 2,000 commands. A burst
of two million commands peaked at 16 MiB before and 1 MiB after, with
5 MiB and 1 MiB respectively left after draining. Oversized uploads can
exceed those figures.

The 400-cube probe passed both triangle checks. In two runs per
version, rates overlapped at 19–21 fps on software GL. The measurements
establish command costs only. Frame rate on a phone still needs a
device run. Both builds passed the 45 packing and 52 main-thread
frame checks. As in the
Android results below, the worker could not create its WebGL 2 context
on the command-thread path.

## Process comparison (16 December 2026, X399, GTX 1070)

With the same engine, driver and 1024 × 1024 Aquarium canvas, both
configurations reached the display's 60 fps limit. The cube rate is
the median of four five-second runs. Each Aquarium rate is the
median of ten readings one second apart after a five-second warm-up.

| WebGL command execution | 400 cubes | 500 fish | 5,000 fish |
| --- | ---: | ---: | ---: |
| In the web process | 59.92 fps | 60 fps | 60 fps |
| In the GPU process | 59.92 fps | 60 fps | 60 fps |

Waiting synchronously for each shared bitmap had reduced the
5,000-fish rate to 51 fps. Pipelining a single frame recovered that
loss. These capped rates do not measure spare capacity. On the
GPU-process path, 35 consecutive loads of the cube page passed both
triangle checks in one web process. After killing the GPU helper,
`webgl-recovery.html` restored the context and passed three more
pixel checks in 1.33 s on X399 and 2.15 s in QEMU.

### ROCK 5 ITX (Mali-G610)

With the same test procedure, transferring a 1024 × 1024 bitmap
between processes is still costly on this board.

| WebGL command execution | 400 cubes | 500 fish | 5,000 fish |
| --- | ---: | ---: | ---: |
| In the web process | 59.86 fps | 60 fps | 38 fps |
| In the GPU process | 59.56 fps | 40 fps | 19 fps |

The GPU process passed the pixel, capture and repeated navigation
tests, including restoration in 1.23 s after the helper exited.
Reducing pixel conversions alone did not recover the lost performance.
The compositor needs a way to import the completed surface directly.

## Android, POCO C95 Pro

On 16 December 2026 we tested one ARM64 debug APK on the physical
POCO C95 Pro (Android 16, 720 × 1600). The first two rows use the same
hardware compositor. The last row also changes the renderer's Android
UID and switches it to software painting. These are separate switches.

| WebGL path | 400 cubes | 500 fish | 5,000 fish |
|---|---:|---:|---:|
| Command thread | 59.11 fps | 60 fps | 21 fps |
| GPU process | 59.52 fps | 60 fps | 18 fps |
| GPU process with isolated renderer, initial build | 38.20 fps | 14–15 fps | 8 fps |

The cube probe uses a 1024 × 600 canvas. Each value is the median of
five five-second runs. Aquarium used a 1024 × 1024 canvas with alpha,
premultiplied alpha and no antialiasing. We sampled the displayed rate
once per second for 15 seconds per setting and took the median of the
last ten samples. Running the configurations in reverse order gave the
same medians except for the range shown. The screen stayed on and
Android reported no thermal throttling. Separate runs with
`SUMMIT_TRACE_FRAMES=1` showed SurfaceFlinger latching about 60 frames
per second in the cube probe on both hardware paths.

Both GPU process modes passed all 53 frame checks with and without
alpha, including a worker context. On the command thread the 52
main-thread checks passed, but the worker could not create a WebGL 2
context. WPE needs the GPU process for that. All modes passed the 45
packing and 38 capture checks. We checked the displayed stripes too.
After two forced GPU process exits per mode the original document got
its context back in 2.13–2.74 seconds. The browser and web processes
stayed up. The command thread is still faster on the heavy scene.

## Verified (30 September–1 October 2026, X399, GTX 1070)

`webgl.html` on the new engine: WebGL 1 ("WebGL 1.0", GLSL ES 1.0) and
WebGL 2 ("WebGL 2.0", GLSL ES 3.00) contexts, 33 and 30 extensions, maximum
texture size 16384; the triangle read back red inside and blue outside for
both; the scene of 400 lit cubes drawn one call each ran at 56 frames/s
(median frame 17 ms). The page showed all three canvases composited in the
window. The renderer strings are WebKit's privacy defaults ("WebKit WebGL",
unmasked "Apple GPU"), as in Safari. Before, `getContext("webgl")` returned
null.

Two things were found on the way. ANGLE's `Display.cpp` created an EGL
display for OpenGL ES only under `ANGLE_PLATFORM_LINUX` (the port had
patched the desktop-GL case alone) and did not advertise the EGL device type
WebKit's display attributes use, so every context failed with "Could not
create a WebGL context". Failures to make ANGLE's display or context are now
logged to standard error (`WebGL: …`), since release builds have no
WebGL log channel.

[WebGL Aquarium](https://webglsamples.org/aquarium/aquarium.html), the page
the issue names, in a 1916x1052 window at 200%: 52 frames/s with 500 fish
and 28 with 5,000 (its own counter, read without screenshots, which pause
drawing on this machine). Firefox 155 on the same machine has no WebGL:
`getContext("webgl")` returns null there and the page shows nothing.

## No context after 4f2a0a6, fixed in ce257e0 (13 October 2026, WX 5100)

4f2a0a6 makes WebKit's compositor contexts on Haiku lose their context on a
GPU reset wherever `EGL_EXT_create_context_robustness` is offered, and
ANGLE's native context shares with them. ANGLE asked for the same with EGL
1.5's `EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY`, which Mesa accepts
for an OpenGL ES context only from an EGL 1.5 display, and Haiku's EGL
driver is 1.4 (`EGL_LOG_LEVEL=debug`: "bad context attribute 0x31bd"); its
fallback without robustness cannot share with a robust context ("share list
notification strategy mismatch"), so every page got "WebGL: ANGLE made no
context (EGL error 0x3001)". `DisplayEGL::initializeContext` now uses the
extension's `EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT` below EGL
1.5.

On the X399's WX 5100 (radeonsi, the system Mesa) with `bundle-ci1631`:
`webgl.html` draws its triangle correctly with WebGL 1 and 2 and runs the
400 cubes at 57.6 frames/s (median frame 17 ms); WebGL Aquarium shows 60
frames/s in a 1024x1024 canvas; `platform.html` reports `webgl=Apple_GPU
webglDraw=ok`.

