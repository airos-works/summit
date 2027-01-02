# Upstream WebKit merge, 2 January 2027

The candidate pin [`c226cd548e`](https://github.com/WebKit/WebKit/commit/c226cd548e325129644d89a699ec173b9da3a672)
was the head of upstream WebKit at the start of the merge. It adds 829
commits since [the December update](engine-upstream-2026-12-19.md).
The three-way merge used `0a0eae46` as its base and Summit's port at
`878bd26af` as the local side. There were 138 conflicting files.

## Port changes

- JavaScriptCore split generator resumption across the built-ins and C++.
  Summit's delegated yield path now handles `next`, `return` and `throw`.
- WebKit moved font measurement from layout to `rendering/text`. The
  repeated-character check now lives in `FontCascade`. Upstream supplies
  the glyph cache fix, grid item measurement cache, Adwaita switch control,
  worker WebSocket fix and paint timestamp rounding.
- TextureMapper still transfers ownership of worker frames. The other
  coordinated graphics backend now shares reference-counted buffers. The
  port keeps the two paths separate.
- Bluetooth service wrappers stay alive while the device is connected to
  the same GATT session. Events follow WebKit's event parent chain through
  the service, device and Bluetooth object.
- The extension bindings use WebKit's shared JavaScript string helpers.
  Storage checks account for the previous storage size. The compiled
  content rule list version is unchanged.
- The Haiku browser still receives the page background and sampled top
  colors after a rendering update. WebKit moved those notifications to
  Cocoa. Windows and Haiku audio providers now implement the reference
  counting interface required by Web Audio.
- The fingerprinting ledger handles a null script URL and still attributes
  inline code to the document.
- Summit uses main-frame load notifications to report changes to the tab
  even if the extension only subscribes to `tabs.onUpdated`. The new
  upstream check for `webNavigation` listeners still skips subframe events
  when there are no listeners. Without the main-frame exception both Linux
  interfaces timed out waiting for the test extension to see `complete`.
- The WebTransport session closes the QUIC connection from the new
  cancellation hook. Linux keeps the mapped network cache data alive
  using its GLib buffer.

- WebKit now parses a generated `QuirkTable.jsonl`, one row per line, instead
  of `QuirkTable.json` (upstream `a698f9ecc0`). The Haiku port still compiled
  in the old file, which the parser rejects with only a log line, so every site
  quirk was off. The generator now reads the new file and stops the build on
  any other form. The Windows build asks for the target that stages the file,
  and packaging stops if the file is missing.

## Validation

The port patch applied to the pin reproduces the merged source tree. The
ARM64 overlay applied on top. The port checksum and all 58 Windows
overlays passed `tools/check-engine-patches.py`. The host core suite passed
375 tests and the sanitizer build passed 374.

The Linux workflow only accepts a published SDK on a topic branch. Its
initial run stopped before compilation because no matching SDK existed.
Private builds from the merged source built and installed WPE and linked
both GNOME and KDE on x86_64 and ARM64. On x86_64 all 126 tests in
`tools/linux/test-web.sh` passed. Each interface passed
`tools/linux/start-test.sh`, including 44 website checks, pixel and repaint
checks, extension scripts and styles in permitted frames, session restore
and cleanup of closed tabs. The restored tab loaded in three seconds in
each interface. Both returned to four web processes after closing the
twelve extra tabs.

All 39 standalone engine tests passed in [the sanitizer workflow](https://github.com/airos-works/summit/actions/runs/53250797687).
Two issues showed up there. The Yarr test helpers still expected the old
string types. Also, ASan can put a local variable on its fake stack, so
the stack check in WTF's `Borrow` now checks for a live ASan frame as well.

The [Windows workflow](https://github.com/airos-works/summit/actions/runs/53250630941)
built the installer and passed installation, launch, rendering, restart,
uninstall, sync and update checks. The branch build skipped publishing.

## Haiku and air/OS

GCC crashed in `branch_prob` when compiling `ScalableImageDecoderFrame.cpp`
with December's air/OS x86_64 and ARM64 profiles and the Haiku R1/beta6
profile. The air/OS x86_64 profile also crashed the compiler on
`UnifiedSource-platform-10.cpp`. The Haiku build disables profile use for
each affected file only when the SHA-256 of its counter matches a known
bad counter. CMake checks covered all three profiles, changed counters
and an empty profile. The R1/beta6 check used individual translation units
and the air/OS x86_64 cross compiler.

### Browser checks

The 1 January air/OS release ran first in an x86_64 VM. The candidate
used a copy of the profile populated by that run. Both copies of the
release application used a relative library path in the VM so the UI,
network and web processes all loaded the engine under test.

The candidate reused the ten compiled content filters (45,104,958 bytes)
with blocking active. Both engines loaded example.org, webkit.org,
Wikipedia, GitHub and the single-page HTML standard. Both passed local
checks for delegated yield, grid layout, canvas, WebAssembly, workers,
storage, image decoding and audio. Local MP4 playback advanced by 121
frames over four seconds with zero drops on each engine. A separate
Media Source Extensions check appended an initialization segment and
ten H.264 fragments at 720p and 30 fps. Both engines played to the end.
Of 600 frames, the release dropped three and the candidate dropped one.

### Site quirks

The checks above ran before the quirk table was corrected and did not notice
the fault. WebKit's row for Facebook hides one class of element, so an
element of that class added to the page shows whether quirks apply. The
release hid it. The first candidate did not. Neither changed it on
example.org, which has no such row.

### ARM64

The ARM64 engine was built in full and ran in an emulated ARM64 air/OS VM
(nightly 5251), before the quirk table was corrected. It compiled the content
filters, passed the same eight local checks, played video and loaded
example.org, webkit.org, Wikipedia, GitHub and the HTML standard. The release
engine was not run there for comparison, and the candidate has not run on an
ARM64 board.

### Lines missing from the new port patch

Lines of December's patch that the new one lacks were compared file by file.
Every significant one that was read is now upstream or has moved with the
code it belongs to. This compared source, not behavior.

### Interop 2026

The candidate passed all eight December regression tests. Both engines
ran the same 1,705 URLs from the [December Interop set](interop-2023-2026-2026-12-28.md)
at WPT revision `4ad746aa5690`. Their per-URL scores matched on the first
pass (99.85 overall) and after one retry of each of the same four
incomplete tests (99.92 overall). The hidden-page transition and popover
tests passed on retry. Each engine still failed one subtest in
`anchor-name-in-shadow.html` and one in
`color-valid-contrast-color-function.html`.

### Speedometer 3.1

Each run used a fresh profile and a 1,121 × 536 viewport after the
content blocker was active. The second set reversed the order of the
first. The VM used four virtual CPUs and software rendering.

| Engine | First set (ABBA) | Second set (BAAB) | Mean |
|---|---|---|---|
| A · 1 January release | 5.80, 5.95 | 5.91, 5.91 | 5.89 |
| B · January merge | 5.89, 5.70 | 5.66, 5.65 | 5.73 |

The candidate averaged 2.8% lower. Both builds used December's profile.
The X399 workstation was unreachable, so the GPU check, retraining the
air/OS x86_64 profile and repeating this comparison on hardware remain
open. The VM runs do not isolate the cause of the difference.
