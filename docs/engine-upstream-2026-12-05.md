# Upstream WebKit update, December 2026

Summit's engine moved from upstream WebKit `fb054d09` (October 7, 2026) to
`d36e87a2` (December 4, 2026), 5,896 upstream commits later. The port patch
(`engine/patches/0001-haiku-port.patch`) and the arm64 patch were rebuilt on
the new base; `engine/sources.lock.json` records both.

## How the port was moved

The Haiku port at the old pin was committed on `fb054d09` and merged with
upstream `main` as a three-way merge, so every Summit change met upstream's own
edits of the same code. Where upstream had fixed the same bug as a Summit
backport, upstream's code was kept and the backport dropped. Summit engine
changes that landed while the merge was in progress (the privacy work for
#409, #412-#415, #422, #424-#426, #428, #432, #434, #437, #440 and #462, and
the Android WebGL thread, #405) were brought across the same way and adapted
to upstream's API (string conversions are free functions now; the network
process is a singleton).

The patch touches 2,384 files against the new base (2,467 before).

## What the port had to adapt to

- **Relocations.** Upstream now links with `-z pack-relative-relocs`
  (DT_RELR). Haiku's runtime_loader cannot apply those relocations, so the
  first static initializer jumped to an unrelocated address. The option is
  off on Haiku (`Source/cmake/OptionsCommon.cmake`).
- **IPC.** `IPC::Connection` gained per-platform send hooks
  (`platformCreateOutgoingMessages`, `platformSendOutgoingMessage`,
  `platformHasMessageInFlight`); Haiku implements them like the GLib ports.
  URLs from the web process arrive as `IPC::Untrusted<URL>`.
- **Frame information.** `FrameInfoData` no longer carries the security origin,
  top origin or page identifier. The Haiku UI-process code (JavaScript dialogs,
  geolocation, WebAuthn, extension frame targets) reads them from the UI
  process's own `WebFrameProxy`.
- **Quirks.** The site-quirk table is loaded per port; Haiku compiles
  `QuirkTable.json` into WebCore (`Tools/Scripts/generate-quirk-table-haiku.py`).
- **Fonts.** Upstream's system font database is per thread and owned by the
  font cache; Summit's own per-thread copy was removed in its favour.
- **Compositing.** Upstream removed TextureMapper damage tracking and added a
  Skia compositor. Haiku keeps TextureMapper with Summit's damage tracking, so
  the damage preferences stay available where `ENABLE(DAMAGE_TRACKING)` is on,
  and the Skia compositor is not built on Haiku.
- **Allocator.** libpas is always built now (the JIT heap); Haiku has its lock,
  monotonic-time and committed-page hooks.
- **API changes** in drag images, downloads, icons, navigation identifiers,
  network load checks, image drawing (extension icons, cursors), WebAuthn and
  WebGL video uploads were followed in the Haiku and Summit code.
- **Digital Credentials** and the mock HID service moved to Cocoa upstream; the
  mock HID service stays on Haiku for WebAuthn tests, and Digital Credentials
  requests now end with `NotSupportedError`.

## Verified

- The patch applies to `d36e87a2` as CI applies it and reproduces the merged
  tree. The x86_64 and arm64 Haiku engines were built in full from it; the
  privacy changes ported last were compiled file by file.
- On the X399 (GTX 1070): webkit.org, Wikipedia, GitHub and YouTube load and
  render; YouTube MSE video played 362 frames with none dropped; direct
  present ran at 60 fps; WebGPU (adapter, device, shader module, buffer
  mapping), WebGL 2, WebCodecs, OffscreenCanvas, view transitions, Temporal and
  URLPattern are present; uBlock Origin 1.77.4 installs and blocks.

## Performance

The x86_64 PGO profile was retrained on the new engine (`engine/pgo.json`,
`summit-pgo-x86_64-20261205`): the old one still covered most objects but not
the functions upstream changed. The new profile has counters for 822 of 899
WebCore objects (791 with the old profile) and 188 of 194 JavaScriptCore
objects.

Speedometer 3.1 on the X399, interleaved, fresh profiles: the new engine with
the new profile 12.33 (12.1, 12.1, 12.8); the CI engine of December 5 (old
pin, November 10 profile) 11.07 (11.0, 11.2, 11.0), about 11 % faster. The
first pair ran one browser at a time (12.1 against 11.0); in the two later
rounds the earlier test browsers stayed open, idle.

The arm64 profile (`summit-pgo-arm64-20261110`, trained on the ROCK 5) has not
been retrained for the new engine yet: arm64 builds use it for the functions
that did not change.

## Not verified here

The Linux and Android builds share the patch (WPE, soup and GStreamer code
from Summit's Tor and media work, and the WebGL thread) but were not built
before landing: the shared CI runner was hours behind. Their CI builds of this
commit are the first.
