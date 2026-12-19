# Upstream WebKit update, 19 December 2026

Summit's engine moved from upstream WebKit `d36e87a2` (4 December 2026) to
`0a0eae4697` (18 December 2026, the newest upstream commit when the move was
made), 2,181 upstream commits later. The port patch
(`engine/patches/0001-haiku-port.patch`) and the arm64 patch were rebuilt on
the new base; `engine/sources.lock.json` records both. The back-port of
WebKit 31b710a896 (Web Audio decoding, #598) is part of the new base, so its
record in `patch.backports` was removed.

## How the port was moved

As in [December's first update](engine-upstream-2026-12-05.md), the Haiku port
at the old pin was committed on `d36e87a2` and merged with upstream `main` as a
three-way merge, so every Summit change met upstream's own edits of the same
code. The first merge went to `b3c4bafe`; a second merge took the 47 commits
upstream landed while the first one was being built. Summit engine changes
that landed on `main` during the move (#620, the GPU-process damage work, the
WebRTC changes for Windows, the colours of Summit's own pages, straight-alpha
WebGL canvases and the `rw_lock` hand-back for new Haiku nightlies) were
brought across the same way.

The patch touches 2,739 files against the new base (2,744 before).

## What the port had to adapt to

- **Strings.** Upstream is moving WTF and the URL, JSON, file system,
  language, UUID and Base64 code from `String` to `RefPtr<StringImpl>`:
  `URL` is no longer built from a `String` (`URL { string.impl() }`),
  `URL::string()` returns a `StringImpl*`, the JSON setters and getters take
  and return `RefPtr<StringImpl>`, and `URL::isolatedCopy()` is gone. About
  200 Summit-only files (the extension APIs, the curl network code, the Haiku
  UI process, the privacy work) were moved to the new types.
- **Frame information.** `FrameInfoData` no longer carries the request. The
  Haiku UI-process code reads a frame's address from its `WebFrameProxy`
  (`UIProcess/haiku/FrameInfoHaiku.h`).
- **Cross-thread types.** Many networking, media and service-worker types are
  shareable between threads now and lost `isolatedCopy()`; the Haiku capture,
  WebCodecs and worker code moves them instead. `WorkerInitializationData`
  keeps Summit's fingerprinting salt (#538).
- **Website policies.** Applying a page's website policies moved from
  `Shared/` to the web process (`WebsitePoliciesDataWebProcess.cpp`), with
  Summit's per-site noise salt (#322).
- **Rendering.** `RenderLayerBacking` and `RenderLayerScrollableArea` hold
  their layer weakly; `Pattern` tiles an `Image`; cursors carry their size
  instead of a scale factor; `ComputedStyle` is reached through a checked
  reference.
- **Headers and APIs.** Upstream stopped installing private headers that no
  upstream file includes; the JavaScriptCore and WebCore headers Summit uses
  are listed again. `ContentType` became `MIMEType`,
  `DeferredPromise::resolveWithCallback` is gone (Web Bluetooth resolves with
  a value), JavaScriptCore identifiers are `JSC::Identifiers::…Atom()`, and
  `processDidTerminate` and the geolocation permission request gained
  arguments.
- **Found by the WPE builds.** The Linux and Android engine builds found
  four more: the content blocker's and fingerprinting's WPE files and the
  network session's site list (code only those engines compile) built a
  `URL` from a `String`, and `SkiaHarfBuzzFont.cpp` needs `SkFontTypes.h`
  for `SkFontHinting`, which the Haiku build reached through other headers.
- **OpenSSL in WTF.** WTF's SHA-1 uses OpenSSL now (upstream f1c66716e0), so
  JavaScriptCore links OpenSSL too: a build must find Summit's OpenSSL 4 (as
  CI does), not the image's OpenSSL 3, or the engine loads both and the
  network process crashes in its first TLS handshake.

## Verified

- The patch applies to `0a0eae4697` as CI applies it and reproduces the merged
  tree. The x86_64 and arm64 Haiku engines were built in full from it.
- On the X399 (GTX 1070, air/OS): webkit.org, Wikipedia, GitHub, Reddit and
  the single-page HTML standard load and render; YouTube Media Source video
  played 479 frames in 16 s with none dropped, presented at the video's
  30 fps.
- The Linux and Android front ends built their WPE engines from the same patch
  in CI (Linux x86_64 and arm64, Android arm64-v8a and x86_64), on the branch
  before it landed. The fixes they needed are listed above.

## Performance

The x86_64 PGO profile was trained again on the new engine (20 December, the
X399, the shared workload of [pgo.md](pgo.md)). Every segment's capture passed
`check-capture.py`. Two of the three Speedometer runs finished inside the
segment's time limit, so that segment was weighted 9 rather than 6.
The merged profile covers 829 of WebCore's 909 objects with code and 188 of
JavaScriptCore's 194.

Speedometer 3.1 on the X399: each run had a fresh profile and started a minute
after launch, and builds were alternated.

| Engine | Runs |
|---|---|
| `0a0eae46`, new profile | 13.8, 13.8, 13.6 |
| `d36e87a2` (CI's R1/beta6 build) | 13.7, 13.5, 13.8, 13.4, 13.6, 13.6 |

A single run varies by about ±0.8, so the two engines are level. The old engine
was CI's R1/beta6 build, because CI's air/OS packages need a newer nightly than
the X399 runs.

Air/OS's `accessibility_server` was stopped for these runs. While it runs, every
Summit window mirrors its page's accessibility tree, and the same engine scored
11.2 to 11.6 with about 37% more work on the page's main thread. The R1/beta6
build has no accessibility bridge, so it never pays for this. The cost is older
than this update and is filed as #698.

One upstream change needed a Haiku fix: the opportunistic task scheduler (idle
sweeping, collection and node deletion between frames) now expects a repeating
run-loop observer to call it again on the next turn. Haiku's observer fires once
per `schedule()`, so the scheduler asks for the next turn itself again, as it
did before upstream 1614e2d19c.

## Known problems

The hang of impressedrecordings.com (a Shopify theme whose nested grids make
upstream's grid layout compute intrinsic widths at every level) is the same
on the new engine: upstream has not changed that code yet.

## Not verified here

- The R1/beta6 and arm64 PGO profiles were not trained again. CI builds those
  engines with the profiles of `d36e87a2`. GCC uses the functions that still
  match and warns about the rest.
- The arm64 engine was built but not run on a board.
- The Linux and Android builds were not run on a desktop or a phone.
- The engine tests (`tests/Engine*Tests.cpp`) were not built against the new
  tree, and the WPT and Interop runs were not repeated.
