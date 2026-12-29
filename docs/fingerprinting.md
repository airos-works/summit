# Fingerprinting protection (#322, #323)

A page can tell one browser from another without cookies, from what the
browser reports about the machine. A fingerprinting script draws a canvas or
plays a sound and hashes the result, measures text in hundreds of fonts, and
reads the graphics card's name, the processor count, the screen, the language
list and the voices. Summit's fingerprinting protection, on by default, makes
those reads either noisy, so that the same machine gives a different answer to
each site and each session, or the same on every Summit install.

It is Brave's approach for read-back (#322) and Safari's for the plain values
(#323), built on WebKit's own advanced privacy protections.

On Windows, the installed font list uses common Windows families. See
[Windows fingerprinting protection](windows.md#fingerprinting-protection-949) for Blend in and language settings.

## What the user sees

- **Preferences › Privacy › Fingerprinting**: *Protect against fingerprinting*
  (on), and *Sites where it is off* with Add and Remove. A change applies to a
  page when it loads again. The mobile settings page has the same switch.
- The shield panel (#319) can turn it off for the page's site; it sends the
  same message as the list.
- Pages look and work the same. A drawing read back differs by a few pixel
  values in a thousand, and a sound by less than any ear can hear.

Extension pages, Summit's own pages (`summit:`, `file:`) and pages driven by
WebDriver (WPT, Interop) are never protected: only `http:` and `https:`
main-frame navigations are.

## What a protected page gets

### Noise (#322)

Each website data store keeps a random 64-bit salt for each protected
top-level site in memory. The lookup key is the first eight bytes of
HMAC-SHA256(secret, site), where *site* is the registrable domain or host
and *secret* is 32 random bytes unique to the store. The table holds no
host names. The salt is independent of the key, so removing the entry
gives the site fresh noise on its next load.

Removing a site's cookies or device identifiers also removes its salt.
Time-based clearing uses the last time the store supplied the salt.
Cache-only clearing leaves it alone. A running document keeps the salt
it loaded with. Each private session and container has its own store.

- the same site reads the same values in every tab and on every reload until clearing, and
  scripts that hash twice to detect noise see none;
- another site, the next Summit run and a private window read other values;
- frames read with the top-level site's salt, so a third-party script embedded
  on two sites gets two answers.

The salt reaches the engine with the navigation's website policies
(`WebsitePoliciesData::noiseInjectionHashSalt`, then the `DocumentLoader`, then
`Document::noiseInjectionHashSalt()`), and workers get it from their document:
dedicated workers directly, shared workers from the page that starts them
(`WorkerInitializationData::noiseInjectionHashSalt`, #538), service workers
from their clients (#538): each client tells the network process its salt
(`ServiceWorkerClientData::noiseInjectionHashSalt`; a navigation that a service
worker may handle sends it with its load, `NetworkResourceLoadParameters`), and
`SWServer` puts it in the worker's `ServiceWorkerContextData` when it starts the
worker. So the page, its dedicated workers, its shared workers and its service
workers read the same values. Every client of a top-level site has the same
salt, so a service worker shared by several tabs has it by construction; one
started with no client left (a push, a sync) gets the salt last seen for the
site in this session, so a restarted worker reads as before. Only a worker
started before any page of its site was opened in the session (a push right
after launch) gets a random salt of its own, as WebKit gives it.
Salt 0 means "no noise" to the canvas code, so it is never used.

| API | Noise |
| --- | --- |
| 2D canvas `getImageData`, `toDataURL`, `toBlob` | WebKit's noise injection: pixels of the drawn (dirty) area change by ±1 in one channel, chosen by a hash of the salt and the pixel |
| `measureText` | width and the bounding box ± 1 or 2 64ths of a pixel, by the salt, the string and the font size (#536): the same text reads the same on a site, and the ratio of two measurements differs between sites (a factor, as before, cancelled out of a ratio). Whole numbers (emoji, monospaced runs at whole sizes) stay whole, as an engine gives them |
| WebGL `readPixels` of the canvas's own drawing buffer (RGBA, UNSIGNED_BYTE) | one pixel in four (by a hash of salt, position and colour) changes by ±1 in one channel; transparent pixels are left alone. Framebuffers the page made (GPU picking, computed results) read exactly |
| WebGL and WebGPU canvas export | WebKit's full-buffer noise |
| WebGPU buffer read-back (`mapAsync`) after `copyTextureToBuffer` from a texture of any uncompressed format | as `readPixels` (8-bit), low bits (other formats) |
| `OffscreenCanvas` (window and workers) | as the 2D canvas |
| `OfflineAudioContext` result, `AudioBuffer.getChannelData`/`copyFromChannel` | WebKit's multiplicative noise (σ 0.001 per rendered node), from a generator seeded by the salt |
| `AnalyserNode` frequency data | σ 0.25 on the magnitudes, seeded by the salt |
| `AudioWorkletNode` inputs | σ 0.01, seeded by the salt |

WebKit's own noise was random on each read; seeding it is what makes the result
stable per site.

Read-back noise (#464) covers every read, not only the usual one: WebGL
`readPixels` from any framebuffer (the page's own included), with any
`PACK_ROW_LENGTH`, in any format and type (8-, 16- and 32-bit integers, half
and single floats: about one non-zero element in sixteen moves by one step,
the lowest bit of an integer or 1/1024 of a float), through a pixel-pack
buffer (`getBufferSubData`, also after `copyBufferSubData`), and WebGPU
textures of every uncompressed format copied to a buffer (also after
`copyBufferToBuffer`). Only small reads of a framebuffer the page made, at
most 8 × 8 pixels and 1024 pixels a second, come back exact: GPU picking
under the pointer stays exact, and reading a picture a few pixels at a time
takes minutes.

The WebGPU rule (#464): read-backs of **textures** get the site's noise
(`copyTextureToBuffer`, then `mapAsync`, also through `copyBufferToBuffer`;
and a WebGPU canvas read through `toDataURL`, `toBlob` or `drawImage`,
which takes the canvas export path above). **Storage
buffers** written by compute shaders read back exact: the engine does not
know their layout (integers, floats and structures mixed), and noise there
would break machine-learning and other GPU computations. What remains open,
so a fingerprinter can still use it:
- a compute shader that reads a rendered texture (`textureLoad`) and copies
  its texels into a storage buffer gets them exact;
- the results of a computation that depends on the GPU (float rounding of
  `sin`, `exp`, fused multiply-adds) are themselves a fingerprint;
- timing of shaders (and the limits and features, which #465 rounds).
WebGPU is on in Summit's air/OS builds (Dawn over Vulkan) where the system
has a Vulkan driver; Hardened mode turns it off, as it does WebGL.

### Reduced values (#323)

| Value | Protected page sees |
| --- | --- |
| Fonts | Haiku’s system Noto families, Summit’s bundled emoji and three [Liberation families](emoji.md), plus generic families. Arial and Helvetica use Liberation Sans, Times and Times New Roman use Liberation Serif, and Courier and Courier New use Liberation Mono (#532). Other common aliases including Verdana, Tahoma, Georgia, Menlo and Monaco use their Noto generic equivalents (#535). Applies to CSS, `local()`, `document.fonts.check()` and canvas text, including workers. Web fonts continue to work. |
| `navigator.hardwareConcurrency` | 8 |
| `AudioContext.sampleRate` (unless the page asks for a rate) | 48000; the output is resampled to the device's own rate (192 kHz on the X399's card) |
| `screen.*`, `outerWidth/Height`, `screenX/Y`, `availLeft/Top`, `device-width` media queries | the page's window: the screen is the window's size, at 0,0 (WebKit's screen fingerprinting protections), in frames too (#537: WebKit answered a frame with its own size, 0 x 0 in a frame just inserted) |
| System font keywords (`font: menu`, `caption`, ..., unstyled form controls) | a default install's: Noto Sans, 12px (10px for `-webkit-mini-control`), whatever font and size the user chose in Appearance (#535) |
| `navigator.languages`, `Accept-Language` | the first language only (`en-AU,en;q=0.9` for an `en-AU` user). WebKit already reported one language to scripts; the header used to list them all. Private windows send the same: a generic `en-US` would give sites the wrong language and is itself rare outside the US |
| `speechSynthesis.getVoices()` | The default voice if it matches the user's language, plus up to two matching alternatives selected per site. With no matches, only the default voice. Website voice pickers can offer fewer choices. |
| WebGL `VENDOR`/`RENDERER` | "WebKit", "WebKit WebGL". WebGL 1 and 2 omit `WEBGL_debug_renderer_info` from the list and decline explicit requests for it. |
| Performance clocks | A minimum step of 2 ms for `performance.now()`, time origin, frame callbacks and relative event timestamps in protected contexts, including workers. Tor retains its coarser clock. |
| `history.length` | The number of contiguous same-origin entries visible through the Navigation API, at least one. This leaves the actual back and forward list alone. |
| `enumerateDevices()` | No anonymous camera or microphone placeholders before access. A site can still request capture and list permitted devices. |
| Web Audio `baseLatency` | One render quantum at the context's sample rate, independent of the driver's buffer size. |
| Media Capabilities | Encoding and decoding queries retain codec support and smoothness, with `powerEfficient` false to withhold the hardware acceleration hint. |
| WebGL `getSupportedExtensions()` / `getExtension()` | Up to 24 common extensions supported by the GPU. The list order depends on the site's salt. Direct lookups keep the same capabilities. |
| WebGPU `GPUAdapterInfo` | empty vendor, architecture, device and description |
| `navigator.platform`, `navigator.vendor` | the user agent's: a Chrome-on-Windows preset (#123) reports `Win32` and `Google Inc.`, Firefox on macOS `MacIntel` and an empty vendor, Summit's own agent (which says "Macintosh; Intel Haiku") `MacIntel` (#531: `Haiku` contradicted the agent's Mac token) and `Apple Computer, Inc.` (`platform` in workers too, where `vendor` doesn't exist; also without protection, because they must agree with the user agent anyway). On air/OS, Linux and Android (#1176): there the agent is Chrome's, so `Linux armv8l` on every phone, and `Google Inc.`; Desktop Site gives `MacIntel`, and Control arrives as `metaKey` |
| WebGL limits (#465): `MAX_TEXTURE_SIZE`, `MAX_VIEWPORT_DIMS`, uniform and varying vectors, texture units, point and line ranges, WebGL 2's block, sample and component limits | 8192 for 2D textures, cube maps, renderbuffers and viewport dimensions, 256 for 3D textures and array layers, 16 KiB per uniform block with matching combined limits, 4 samples, or the GPU's own where lower |
| `getShaderPrecisionFormat` (#465) | 127/127/23 for floats and 31/30/0 for integers, every precision |
| WebGPU features, limits, subgroup sizes (#465) | 9 common features; each limit rounded down to a power of two but not under its default (Chrome's tiers do the same); alignments 256; subgroups 4 to 128 |
| Generic Sensor API, `devicemotion`, `deviceorientation` | readings rounded as Chromium rounds them: 0.1 m/s², 0.1 °/s, 1 µT, 0.001 of a quaternion, so a sensor's calibration error does not identify the device |

Already so without protection: `screen.colorDepth` and `pixelDepth` are 24,
as in every other browser (#534; the 32-bit screen modes' alpha byte is not
colour), and the speech voices' `voiceURI` is the voice's name, as in Chrome
(#539; it was an address that named Summit).
`navigator.deviceMemory` and `userAgentData`
are not exposed, `enumerateDevices()` gives no labels or ids before a
permission is granted, and gamepads appear only after input.

### Known fingerprinting scripts

A protected page also gets WebKit's script tracking privacy
(`AdvancedPrivacyProtections::ScriptTrackingPrivacy`). A script loaded as a
third party from a site on Summit's list (resources/fingerprinting/
script-sites.txt, given to every web process with
`BWebKitContext::SetFingerprintingScriptHosts`) then gets these, wherever it
calls from:

- canvas read-back returns a fixed image of the page's site;
- `getVoices()` returns nothing;
- the screen and processor count are reduced, as above;
- `document.referrer` is the origin only;
- tracking query parameters are removed from what it reads of the address.

The list holds commercial fingerprinting services by their script's own site
(Fingerprint's CDNs, Adscore). It leaves out anti-fraud and bot defence, which
banks, shops and sign-in pages depend on. Disconnect's and DuckDuckGo's lists
are CC BY-NC-SA and cannot ship with Summit
(resources/fingerprinting/README.md).

Safari restricts listed scripts in all browsing, because WebKit adds
`ScriptTrackingPrivacy` to every navigation while tracking prevention is on
(`WebPageProxy::adjustAdvancedPrivacyProtectionsIfNeeded`). In Summit it comes
only with fingerprinting protection, so the switch and a site's exception
decide it too. WebKit also marks a script as a tracker's when it is fetched,
and the mark stays with the script in the memory cache; Summit marks every
script of a listed site, whatever the page's protections
(`Page::requiresScriptTrackingPrivacyProtections`), and
`ScriptExecutionContext::requiresScriptTrackingPrivacyProtection` checks the
page that runs it. Otherwise a script cached on an excepted site would run
unrestricted on a protected one.

## The access ledger (#471)

Under **Read by scripts**, the shield groups the features read on this page
by the script's site, whether or not protection is on. A row might show
“fp.example — Possible fingerprinting · canvas, WebGL, audio”. The MCP tool
`page_protections` returns `reads` and `fingerprinters` on air/OS and
`fingerprint_readers` on Linux. The Privacy Report's **Fingerprinting
attempts seen** counts each script site once per normal page when it
reaches three different features. Only the daily count is saved.

- **Surfaces**: `canvas` (2D `getImageData`, `toDataURL`, `toBlob`,
  `OffscreenCanvas.convertToBlob`, WebGL `readPixels` of the canvas),
  `webgl` (`UNMASKED_RENDERER_WEBGL` or a protected request for its extension), `audio` (`OfflineAudioContext`
  rendering), `voices` (`getVoices()`), `hardware`
  (`hardwareConcurrency`). Font probing is not counted: it is layout, with
  no read to hook.
- **Engine** (`USE(SUMMIT)`): `noteFingerprintingReadSummit`
  (`page/FingerprintingLedgerSummit.h`, in `ScriptExecutionContext.cpp`)
  is called where WebKit already asks `requiresScriptTrackingPrivacyProtection`
  (canvas, hardware, voices) and at the WebGL and audio reads. The first
  read of each surface by each script host on a document is sent to the
  application as a content rule list notification (`summit-fingerprinting`,
  `summit:read:SURFACE`, with the script's address from the stack; inline
  code counts as the page's). The stack is walked at most 24 times per
  surface and document, and a document's ledger holds 48 entries, so a game
  that reads its canvas every frame costs nothing after the first frames.
  `UIProcess/haiku/WebView.cpp` and WPE's `SummitContentBlockerWPE.cpp`
  turn this into the protection event `read`. The app passes the script
  URL and surface to `PageProtections::AddRead` on all platforms (#545).
- **Possible fingerprinting** is a heuristic. Anti-fraud and bot defence
  scripts can read the same features. The label alone never blocks the
  script or counts it as a stopped request.
- **Test** by serving `tests/fixtures/fingerprinting-ledger.html` over
  HTTP. Check the shield before and after **Read more**. Repeated reads
  keep a single row and a single attempt. Reloading starts a fresh row.
  Private tabs show the reads and leave the report unchanged.

## How it works

- **App** (src/main.cpp): the profile's `fingerprintingProtection` and
  `fingerprintingOff` go to every context as
  `SetSitePermission("fingerprinting", "*", 1/0)` and per site 0 (or 1 / -1).
  The script list is parsed by src/core/Fingerprinting.cpp (shared with
  Android) and given once at start.
- **UI process** (WebKit/UIProcess/haiku): `WebViewContextHaiku::fingerprintingSaltFor(url)`
  decides protection (site entry, else `*`; `SUMMIT_FINGERPRINTING_PROTECTION=0/1`
  forces it for tests) and asks the website data store for its salt. `WebView`'s
  `decidePolicyForNavigationAction` sets `FingerprintingProtections |
  ScriptTrackingPrivacy` and the salt on main-frame `http(s)` navigations not
  controlled by WebDriver.
- **WebCore**, all under `USE(SUMMIT)`:
  - `Document::noiseInjectionHashSalt` (salt from the main frame's loader);
  - CanvasNoiseInjection (`addReadbackNoise`, `measurementNoiseOffset`).
    WebKit's own 2D noise (`postProcessPixelBufferResults`) now skips pixels
    it would leave as they are: those whose bounding neighbours are within 1
    of them, which makes flat areas 6 times cheaper. The output is identical,
    checked on 4000 random images against the upstream loop;
  - WebGL `readPixels` and the extension lists;
  - GPUAdapter / GPUBuffer / GPUCommandEncoder;
  - AudioUtilities `applyNoise(…, salt)` with BaseAudioContext, AudioBuffer, RealtimeAnalyser and AudioWorkletNode;
  - NavigatorBase (`hardwareConcurrency`, `platform`, `vendor`);
  - SpeechSynthesis;
  - FrameLoader and DocumentLoader (`Accept-Language`);
  - SensorController;
  - Page and ScriptExecutionContext (known scripts, above), and in WebKit
    `WebPageProxy::adjustAdvancedPrivacyProtectionsIfNeeded`.
- **Fonts**: on Haiku, `FontDescription::shouldAllowUserInstalledFonts()`
  means "not limited by fingerprinting protection" (WebKit's Cocoa meaning,
  user-installed fonts, does not apply). It is `No` only on protected pages,
  set where WebKit reads the setting (style resolution, `@font-face`,
  `FontFaceSet`, canvas). FontCacheSkia then limits named fonts to the shared
  Noto and bundled Liberation families, with a separate cache key. It opens
  Liberation directly from the profile so an installed copy with the same
  family name cannot change the protected metrics.

## Android (#350)

The Android app has the same protection, from the same engine code: the
noise, the reduced values and the known scripts above are all `USE(SUMMIT)`.

- **What the user sees**: Settings › Privacy › *Fingerprinting*: *Protect
  against fingerprinting* and the sites where it is off, with Add and Remove.
  The page menu has a *Fingerprinting Protection* switch for the page's site,
  which reloads the page. The shield sheet (#346) has the same switch. A
  private tab's switch lasts as long as its private session and is not
  saved; a normal tab's is saved and applies to private tabs too, as on
  air/OS.
- **App** (android/.../browser/Fingerprinting.kt, cpp/FingerprintingJni.cpp):
  each engine context (the normal one and each private session) gets the
  profile's choices when it is made (`SitePolicies` in
  src/core/Fingerprinting.cpp: `"*"` 1 or 0, then 0 for each site it is off
  for, shared with air/OS's shield model), and every change after. The
  known-scripts list is built into libsummit (CMake turns
  resources/fingerprinting/script-sites.txt into a string) and given once.
- **Engine** (WebKit/Platform/summit/SummitFingerprintingWPE.cpp): the GLib
  calls `webkit_summit_fingerprinting_set_site_policy(session, site, value)`,
  `webkit_summit_fingerprinting_set_script_hosts(sites)` and
  `webkit_summit_fingerprinting_get_salt(session, uri)` (0 when the next load
  would not be protected; the page menu's switch reads it). The choices live
  with the `WebKitNetworkSession` and the salts with its website data store.
  `WebKitNavigationClient::decidePolicyForNavigationAction` adds
  `FingerprintingProtections | ScriptTrackingPrivacy` and the salt to the
  policies of main-frame `http(s)` navigations through
  `webkitPolicyDecisionSetSummitPolicies`, whether the application answers
  with `webkit_policy_decision_use` or with policies of its own (autoplay).
  Pages driven by WebDriver and extension pages are never protected. New web
  processes get the known-scripts list in their creation parameters
  (`WebProcessPoolGLib.cpp`); running ones are sent it.
- **Shared with air/OS**: the random salts (never 0 or `INT64_MAX`) and the list's rules are in
  WebKit/Platform/summit/SummitFingerprinting.cpp, which
  `WebViewContextHaiku` uses too.
- **Fonts**: protected pages see only Android's standard families, the names
  of AOSP's fonts.xml (`sans-serif`, `serif`, `monospace`, `serif-monospace`,
  `casual`, `cursive`, `sans-serif-condensed`, the Roboto weights and their
  aliases such as `arial` and `times new roman`) and the system UI font. The
  families a device maker adds (OPPO's `sys-sans-en`, `op-sans-en`,
  Samsung's SamsungOne) are left out (`FontCacheSkia.cpp`, as on Haiku).
- `SUMMIT_FINGERPRINTING_PROTECTION=0/1` in a debug build's
  files/summit.env forces it off or on for every site. It does not reach
  the arm64 engine on an x86_64 emulator, whose translated C library keeps
  its own environment: turn the setting off there instead.
- **Blend in** (#549) uses the session's WPE language setting, with a
  separate [VPN time zone option](android.md). The app binds the HTTPS
  request to Android's active VPN using
  [Network.openConnection](https://developer.android.com/reference/android/net/Network#openConnection(java.net.URL,java.net.Proxy)).
  It disables redirects and caches and ignores late replies after a
  network or settings change. It sends the estimated zone to existing and
  newly created web processes. Turning the feature off restores the
  previous zone and languages. Tor keeps UTC.
- **Check** with `tests/privacy/blend-in.py` in a non-English app locale.
  Compare a reload with Blend in off and on, plus a site exception. On
  API 36, French became US English in navigation and fetch headers,
  JavaScript and Intl. Protection reduced WebGL's maximum varying vectors
  from 32 to 30 and hid the renderer extension. With an emulator VPN and
  controlled HTTPS responses for Seattle, Perth and Amsterdam, an open
  page changed zone and UTC offset without reloading. New private and
  normal pages inherited the zone. A late answer after disconnect left
  the device zone intact. The test used a local endpoint and a Tor page
  waiting for a connection.

**Measured on the OPPO Find N2** (Snapdragon 8+ Gen 1, Adreno 730, 4
December 2026, debug build of the landed code), the fixture from 127.0.0.1
and localhost:

| | canvas, WebGL, audio, worker hashes, measureText |
|---|---|
| same site, reload | same |
| another site, same session | different |
| same site, next session | different |
| protection off | the same on both sites (measureText 260, 230.625) |

- **Reduced values:**
  - The 384 x 754 screen at -1,-1 becomes the view, 384 x 598 at 0,0.
  - WebGL extensions go from 24 to 18, without WEBGL_debug_shaders.
  - The phone has 8 cores, so hardwareConcurrency stays 8.
- **Fonts:** without protection, a page also measures OPPO's own families
  `sys-sans-en`, `op-sans-en` and `sans-serif-semibold`. With protection
  only the AOSP names remain (`casual`, `cursive`, `sans-serif-condensed`,
  `serif-monospace`, `roboto-flex` and the aliases such as Arial).
- **browserleaks canvas signature:**
  - off: 588F53F0… in both sessions;
  - on: 1712A393… and 2F1D5127….
- **CreepJS FP ID:**
  - off: 3af7d27d… in both sessions, no noise reported;
  - on: 2636480b… and 6b1e2a2b…, with "14% / 12% rgba noise".

**Also checked on an API 36 tablet emulator** (the arm64 APK under the
emulator's arm64 translation):

- An excepted site gets the unprotected values exactly.
- A private tab gets its own values, and different ones again in the next
  private session.
- A `target=_blank` tab is protected.
- The page menu's switch reloads the page unprotected and saves the site;
  in a private tab it is not saved.
- Settings › Remove and the main switch apply from the next load, in
  private tabs too.
- browserleaks and CreepJS behave as on the phone.
- With the keyboard up, the screen is the view's 1280 x 314.

**Speed on the Find N2**, protection on vs off, alternating runs with
cool-downs:

- Speedometer 3.1, 3 runs each: on 13.57 (13.48, 13.60, 13.63), off 13.55
  (13.66, 13.47, 13.52). No change.
- MotionMark 1.3.1, 2 runs each:
  - on: 647.8 and 667.7;
  - off: 678.9 and 510.0.
  - No change. Off's low run lost Design (2 against 10-21) and Suits; both
    are CSS stages that protection does not touch. On the phone,
    MotionMark varies by more than ±10 % between runs, as on the X399.

## Checking the isolating.org results

[isolating.org](https://isolating.org/) mixes browser guesses into its score.
To compare builds, use the same machine, network and window size. Start
each with a fresh normal profile, record the score and the timer row after
the tests finish, then reload. A short sample that sees no clock tick
earns no timer credit. A measured 1 ms or 2 ms step earns 8 or 18 points
of credit because the site guesses Firefox or Firefox strict. Its private
window guess also gives 8 points of credit on the test VM, even in a normal
window. Check the individual rows alongside the score.

For a local regression check, serve `tests/fixtures` on the test machine
with `python3 -m http.server 8190 --bind 127.0.0.1`. In a fresh Summit
profile visit `http://127.0.0.1:8190/`, then visit
`http://localhost:8190/fingerprinting-isolation.html` in the same tab.
Keep the tab visible for the animation samples. Check
`window.isolation.failures` once `window.isolation.done` is true.
A missing WebGL context is marked unavailable. Repeat with protection
off to see the driver's capabilities and the full tab history.

### air/OS x86_64 in QEMU, 14 December 2026

We ran the 33943d8 release and then changed only the WebKit library.
The live results were 55 three times and 63 once before (mean 57), then
60 five times after (mean 60). The service rate-limited the next run.
Only one pair of scoring conditions overlapped on the live page. When
neither run saw a timer tick, the score fell from 63 to 60. The removed
three points came from the debug renderer query, which had returned the
generic “Apple GPU” even on software rendering.

For a separate local comparison, we used the page's `getGPU` once per
engine, then ran its `getTimerResolution` and `computePrivacyScore` 1,000
times each with the remaining factors fixed to the live observations.
These are local samples in a loop, which has different timing from page
loads. They measure the effect of the scoring rules.

| Timer sample | Release | Changed engine |
| --- | --- | --- |
| No tick observed | 63 (951 samples) | 60 (961 samples) |
| Tick observed | 55 (49 samples) | 42 (39 samples) |
| Local mean | 62.61 | 59.30 |

The ten signals we addressed were the debug renderer, 2D texture size,
3D texture size, uniform block size, clock precision, frame timestamps,
audio buffer size, codec acceleration, input device presence and the
tab's cross-origin history depth. Only the renderer and timer affected
the number. The audio buffer already had 128 frames in this VM. The
change keeps the same answer when the driver uses another size.

The regression page passed on both WebGL versions. Turning protection
off restored the original limits, clock precision, anonymous microphone
and tab history. Summit's built-in privacy test flagged Arial and Courier
New with both engines. They matched the shared sans-serif and monospace
metrics in this test (#568). Canvas, offline audio and glyph hashes
changed between fresh profiles. The site still adds points for readable
hashes and a font count. The [follow-up measurements](isolation.md)
cover all eight signals, the corrected alias check and the Linux fix
for installed font names (#565–572).

## Limits

- Glyphs that none of a page's fonts has still come from any installed font
  (system fallback), as in Safari. A script that measures rare characters can
  still learn something about the fonts installed.
- `devicePixelRatio` and the window size are real values. The time zone
  follows the system except in Tor or with a known exit and Blend in.
- Summit's own user agent says Haiku. **Blend in** (#465, off by default,
  under the protection switch; always in Tor windows) gives protected pages
  Safari's user agent on macOS instead, and `platform` (`MacIntel`) follows
  it; a user agent preset (#123) is left as chosen. Pages told "Mac" take
  shortcuts from the Command key (`metaKey`), so on every page whose user
  agent names a Mac (Summit's own agent, which says "Macintosh; Intel
  Haiku" so that sites take it for desktop Safari, Blend in or a Mac
  preset) `navigator.platform` is `MacIntel` (#531) and Haiku's keys arrive
  as a Mac's: Command as `metaKey`, Control as `ctrlKey`, Option as `altKey`
  (`WebPage::keyEvent`, `frameSeesMacHaiku` in `EditingCommandsHaiku.h`).
  Before #531 the default agent said Mac while `platform` said `Haiku` and
  Command came as `ctrlKey`: editors that read the platform (CodeMirror,
  ProseMirror) and those that read the agent (VS Code) disagreed about
  which key was Command. Only another system's preset keeps Command as
  `ctrlKey`. Text editing (copy, paste,
  undo, word moves) uses the same physical keys either way, and Summit's own
  shortcuts are untouched (the browser keeps the event it sent). That
  removes the reason Blend in was off by default; whether to turn it on is
  the owner's decision. Fonts, the time zone and
  the window are not made Mac-like: a script that checks for Mac fonts can
  still tell Summit from Safari, but not one Summit user from another.
  Sites that offer downloads by system will offer the Mac one; turning
  protection off for the site (shield) brings Haiku back there.
- **Blend in's language** (#472): with Blend in and fingerprinting protection
  on, every page of the session sees en-US as the only language, as in Tor
  windows: `navigator.language(s)`, Intl's default locale and
  `Accept-Language: en-US,en;q=0.9` (Safari's on an English Mac), on sites
  excepted from protection too, since the language belongs to the session's
  web processes (`"blendIn"` in the session's network settings:
  `WebProcess::setNetworkSettingsHaiku`, `CurlRequest`). Turning it off gives
  open pages a `languagechange` event and the user's languages back.
  [Automatic local translation](page-translation.md#automatic-translation-with-blend-in-521)
  is a separate opt-in. Page scripts can observe the changes to their text.
  Linux has Blend in too (#472, docs/linux.md "Blend in").
  Android keeps its mobile user agent and can match an active VPN (#549).
- **[Exit time zone](vpn.md#match-the-exit-time-zone-520)** (#520).
  The session gives its web processes the zone at startup and after
  changes. At main document commit and when pages leave,
  `WebProcess::updateExitTimeZone` checks each loaded document's
  fingerprinting policy. It restores the original process setting when
  all pages are excepted, or when the session clears the override.
  `WTF::timeZoneDidChange()` invalidates JavaScriptCore's zone caches.
  Test with `tests/privacy/blend-in.py`. Compare the first sample with
  fresh `Intl.DateTimeFormat().resolvedOptions().timeZone` and
  `new Date().getTimezoneOffset()` reads after an exit change.
- **Blend in hides what Safari lacks** (#539): a page that blends in has no
  WebUSB, WebHID or Web Bluetooth (`navigator.usb`, `.hid`, `.bluetooth`
  and every `USB*`, `HID*`, `Bluetooth*` interface) and no Generic Sensor
  API (`Accelerometer` and the rest); `permissions.query()` rejects
  `accelerometer`, `gyroscope` and `magnetometer` with NotSupportedError, as
  Safari does (its permission names include them, it answers none). These
  are page preferences that WebCore reads when it makes a frame's global
  object, so a main-frame navigation that blends in sets them off before it
  goes on (`hideDeviceInterfacesHaiku` in `WebView.cpp`), and the next one
  that does not gives the page's own values back: the page, its frames
  (same- or cross-site, or made by script), its dedicated and shared
  workers and its pop-ups agree. A page taken back from the back/forward
  cache gets the values of the navigation that brought it back too. Only a
  change costs anything (one preferences message), never a request or a
  call. The window's own property count drops by 37 (1022 to 985 in the
  CreepJS checker). Turning Blend in on or
  off, or the shield for a site, takes effect at the page's next
  navigation. Sites that need a USB, HID or Bluetooth device or a sensor
  work again with protection off for the site (shield). Whatever the page,
  the `USB*`, `HID*` and `Bluetooth*` interfaces now come and go with their
  `navigator` object (the device setting, Tor windows, hardened mode).
  `openDatabase` stays as it is: upstream WebKit, which Safari ships, keeps
  it on `window` with Web SQL off and makes it look undefined (`typeof`
  `"undefined"`, the checker's "Open Database" false), and so does Summit.
- A site can link tabs that share a store and have loaded with the same salt.
  A script that sorts WebGL extensions can still compare the supported subset.
  The order has at most 256 possibilities and two sites can get the same one.
- A page's own cookies, the IP address and server-side signals are not
  fingerprinting. fingerprint.com's demo still recognises the X399 in a new
  session and in a private window: same IP, and a user agent only Haiku sends.
- The screen as the window (Safari's choice) is a rare value in itself. Cover
  Your Tracks counts the X399's real 1920x1080 at 9.75 bits and its 1121x538
  window at 18.38. Any page can read the window's size from `innerWidth` and
  `innerHeight` anyway, so reporting it as the screen tells a script nothing
  new. It also hides the display and changes when the window does. A test
  that scores only the screen still rates it worse.
- `document.fonts.check()` answers true for any installed family on every
  WebKit, protected or not: it only checks `@font-face` loads.

## Summit's own scripts in pages (#789)

A site could recognise Summit by what its scripts leave in the page. On air/OS
they run in Summit's own world, with their message handlers, and nothing is in
the page's: the engine has the Picture in Picture API and tells Summit of a
refused pop-up and of a DRM system it does not have (`B_WEBKIT_PAGE_NOTICE`,
`BrowserWindow::PageNotice`). The mark by which it finds a video is one the
page cannot see (`kVideoMarks` in `src/ui/PageScripts.h`): a script of
Summit's world sets it with `setUserInfo("+pip-<token>")`.

Where the engine or the platform does not do that yet, the
stand-ins for page APIs (`window.open` for blocked pop-ups, Picture in
Picture, DRM) are in the page's world: they have no name and no handler (one handler
is enough for `window.webkit` to appear), and reach Summit's world through an
event with a random name for each view (`StandInsForPages`,
`src/ui/PageScripts.h`, which says how to use them on every platform). What
they say counts as the page's word: Picture in Picture opens only on a click
or key the engine knows of.

GNOME and KDE do the same (`linux/common/PictureInPicture.cpp`): Picture in
Picture's handler is in the world of Automatic Picture in Picture, and Page
Tweaks and Save as Text run in worlds of their own. Only Allow Copy stays in
the page's world, without a name. Tor windows run no Page Tweaks. The card on
store pages has no attribute; what it remembers is in the world it runs in.

Windows does the same since #719 (`PageTools::install` in `windows/PageTools.cpp`):
the page side is `StandInsForPages`, and the handlers of Picture in Picture,
protected video and the tabs' undo keys are in worlds of Summit's. Windows has
no notice for a blocked pop-up, so nothing stands around `window.open` there.

Dark Pages needs marks a style sheet can match, and its sheet is made before
the page is known, so they are the same on every page: the attribute
`data-page-colors` on parts of a page that keep their colours, and the custom
property `--page-colors-turned`, by which the script finds that the style is
there (the engine gives out no computed value for the colour filter). They do
not name the browser, but a page that looks for them finds them. Names made
anew for each start would be worse: two sites could compare them. In any case
a page can see that its colours were changed: a root without a background
computes to white, and links without a colour to plain blue.

Still visible: `toString` of those functions, the stack of what is passed to
`open()`, an event the video controls send, and the attribute that marks a
video for a moment while it goes to Picture in Picture (all the time with
Automatic Picture in Picture, while it plays). Those need the engine.

## Comparison with Brave

[Brave's protections](https://github.com/brave/brave-browser/wiki/Fingerprinting-Protections)
use the top-level site and session as boundaries. Clearing site data is
another boundary. Summit applies that rule on the next load. Test it with
two sites and two stores. A named clear should change only the chosen
site in the chosen store.

In an offline Linux run of Brave Stable 1.101.68, canvas pixels and offline
audio samples repeated on a reload and changed on a second loopback site
and after a restart. Direct requests with an explicit `unsafe-url` policy
kept the full referrer on the same origin and sent only the origin across
ports. The redirect case did not meet Summit's stricter test. See
[Brave's referrer handling](https://github.com/brave/brave-core/blob/master/components/brave_shields/content/browser/brave_shields_util.cc)
and [Summit's test](../tests/engine/web/referrer.http.html).

[Brave's GPU protections](https://brave.com/privacy-updates/38-webgl-webgpu-fingerprinting-protections/)
and [voice tests](https://github.com/brave/brave-core/blob/master/browser/farbling/brave_speech_synthesis_farbling_browsertest.cc)
describe variation that can survive sorting. The headless reference run
had no voices. With SwiftShader, the same 36 WebGL extensions appeared in
the same order in all six samples. These observations cover one software
renderer. Summit exposes only real extensions and voices. Sorting defeats
the WebGL order change, and a rare default voice may still identify a
machine. Compare on hardware with multiple voices before drawing
conclusions about those surfaces.

## Tests

- `tools/linux/test-web.sh` checks site and session boundaries, named
  and whole-store clearing, and referrers across two loopback ports.
  `tools/privacy-session-probe.py` checks the resulting canvas and audio
  values in a running browser. Use a disposable profile since it clears data.

- tests/FingerprintingTests.cpp (script list parsing, the shipped list) and
  CoreTests (profile round trip).
- tests/fixtures/fingerprinting.html: every value above in `window.fpState`.
  Load it from two sites, reload it, and with protection off for the site.
  `webgl2.*` and `webgpu.r32float` are the reads #464 closed: under
  protection each differs between sites, except `webgl2.small` (a picking
  read) and `webgpu.compute` (a compute shader's storage buffer, exact by
  the rule above), which stay the same.
- tests/fixtures/fingerprinting-script.html: FingerprintJS from openfpcdn.io
  draws its canvas pictures; under protection they come back in one colour
  (`libraryColours` [1, 1]) while the page's own drawing keeps its colours.
  Turn the content blocker off for the test site first.
- tests/fixtures/page-marks.html (#789): what a page can see of Summit's own
  scripts, in the page, in a frame it has just made and in a loaded one: names,
  script functions where the engine has native ones (`toString`, `prototype`,
  the stack), `window.webkit` and its message handlers, attributes, elements
  and events. Serve `tests/fixtures` over http, open it and read its title,
  which should be "Page marks: none", or `window.pageMarks`. **Look again**
  repeats it after a feature was used. **Picture in Picture** puts a video into
  the browser's window, looks while it is there and again after it is back
  ("Page marks, video out: ..." and "video back: ..."): no attribute, no full
  screen and no event but the standard's may show it. It is the same page for
  every platform.
  A run counts only if it can fail: set `window.__summitTest = 1` in the page's
  console and look again, which must give one more mark. Known marks (#789):
  Dark Pages' custom property `--page-colors-turned` and its `data-page-colors`
  attributes (without the browser's name, #789), and `data-summit-pip` on a
  video that plays while automatic Picture in Picture is on, except on air/OS,
  where the engine keeps that mark out of the page; on GNOME,
  `MediaCapabilities.prototype.decodingInfo` reads as a function called
  `ProxyObject`, in the page and in its frames. The page itself has nothing
  Dark Pages marks, so try that one on a site too.

## Measurements

X399 (Threadripper, NVIDIA on NVK/zink), 2 December 2026, one profile with
127.0.0.1 protected and localhost excepted.

**The fixture** (tests/fixtures/fingerprinting.html):

| | canvas, WebGL, WebGPU, audio, worker hashes | measureText |
|---|---|---|
| same site, reload | same | same |
| same site, next session | different | different |
| another site, same session | different | different |
| excepted site | the unprotected values exactly | exact |

The noise on measureText was then a factor of 1 ± 3e-5 (an offset of 1 or 2 64ths of a pixel since #536). The reduced values are:

| | protected | not protected |
|---|---|---|
| screen | 1121 x 538 (the window) | 1920 x 1080 |
| speech voices | 8, all English | 69 |
| WebGL extensions | 22, no WEBGL_debug_shaders | 33 |
| GPUAdapterInfo | empty strings | "nvidia" |
| measurable fonts | Noto and the generic families | also Font Awesome 6 Free, etc. |
| Accept-Language (en-AU, fr, de) | en-AU,en;q=0.9 | en-AU, fr, de |
| known script (FingerprintJS) canvas | one colour | 889 and 618 colours |

hardwareConcurrency (8), `navigator.languages` (the first language) and the
WebGL strings were the same either way, because Summit already reduced them.

**Test sites, protection on:**

| | session 1 | session 1, reload | session 2 | private window |
|---|---|---|---|---|
| browserleaks canvas | B0CD7EA6… | B0CD7EA6… | 3E1EBDDB… | 184798FF… |
| browserleaks WebGL image | 4B696BA7… | | E096B692… | |
| CreepJS FP ID | 5b4dbd45… | | cb16878e… | |
| fingerprint.com visitor | 0qkno9R4… | | 0qkno9R4… | 0qkno9R4… |

- **browserleaks fonts:** 126 fonts, all Noto or generic families, the same
  in both sessions.
- **CreepJS:** reports "rgba noise" on canvas, the window as the screen and
  "Apple GPU".
- **Cover Your Tracks:** see the next table.
- **fingerprint.com:** its ID comes from the server side; the Limits section
  explains why protection cannot change it.
- **browserleaks** no longer has an audio test (December 2026). Cover Your
  Tracks, CreepJS and the fixture check Web Audio instead.

**Cover Your Tracks, bits of identifying information, protection off and
on.** The Pi 4 runs CI's arm64 packages of 2d79b5bb.

| | X399 off | X399 on | Pi 4 off | Pi 4 on |
|---|---|---|---|---|
| canvas hash | 18.39 | 0.92 (randomized) | 18.39 | 0.92 (randomized) |
| WebGL hash | 18.39 | 0.99 (randomized) | 18.39 | 0.99 (randomized) |
| AudioContext | 18.39 | 1.4 (randomized) | 18.39 | 1.4 (randomized) |
| screen | 9.75 (1920x1080) | 18.38 (the window) | 18.39 (640x480) | 18.39 (the window) |
| platform "Haiku" | 16.07 | 17.38 | 16.39 | 16.81 |
| hardware concurrency | 2.02 (8) | 2.02 (8) | 2.01 (4) | 2.02 (8) |
| fonts, WebGL vendor, language, Accept, device memory | 3.73, 3.05, 6.25, 7.97, 0.98 | same | same | same |
| verdict | unique | unique | unique | unique |

- 18.39 bits is the most the test can give: it means no other browser in its
  sample matched.
- Without protection, three values each identify the machine on every site:
  the canvas, WebGL and audio hashes.
- With protection, those three become per site and per session.
- The browser stays "unique" because of the Haiku platform, which only a user
  agent preset (#123) hides, and the window size.
- The platform's bits change between runs because the test's sample grows.

**arm64** (Raspberry Pi 4, V3D, CI packages of 2d79b5bb, 3 December 2026, the
same profile set-up as on the X399):

- The fixture agrees with the X399 table above:
  - the same values on reload;
  - every hash and measureText value different on the excepted site;
  - the excepted site gets the unprotected values exactly.
- Values that change:
  - hardwareConcurrency 4 becomes 8;
  - the 640 x 480 screen becomes the window;
  - WebGL extensions go from 29 to 21, without WEBGL_debug_shaders;
  - the worker's values follow the page's.
- V3D has no WebGPU adapter.
- With protection off, both sites read the same values.
- CreepJS: FP ID 78ac951c…, "13% rgba noise", the window as the screen,
  8 cores.

**Pages, protection on** (X399):

- Google Maps draws its WebGL vector map.
- A public Google Doc ("How Blink works") lays out and draws its canvas text.
- Figma: the community pages load, and two public prototypes draw in Figma's
  WebGL viewer. The editor needs a sign-in, so it was not tried.
- Excalidraw: a rectangle drawn with the pointer shows on screen, is kept in
  the scene and reads back from the canvas.
- slither.io connects, plays and draws.

**Performance** (protection on vs off, same build, ABBA):

- Speedometer 3.1, 3 runs each: 12.10 vs 12.20 (sd 0.29 and 0.08), no change.
- MotionMark 1.3.1, final build, 4 runs each: on 689 (sd 28) vs off 647
  (sd 46; 674 without one run at 568), no change. MotionMark varies by about
  ±10 % between runs on the X399. With the build before the shortcut below,
  7 runs each read on 642 vs off 686. That gap came from three off runs that
  ran Multiply and Images about 40 % and 20 % faster than any other run.
  Multiply is plain CSS, which protection does not touch.
- MotionMark's Images reads every canvas back each frame. On a copy of that
  stage (200 canvases of 50 x 50), WebKit's 2D noise cost 1.6 ms more script
  per frame (+23 %) on a protected site. With the flat-pixel shortcut it costs
  0.3 ms (+4 %).

**CreepJS checker** (creepjs.org/checker, #540), X399, 12 December 2026,
a new profile with default settings, CI packages of 1cb823a beside an
engine and app built from main with #531-#538:

| | before | after |
| --- | --- | --- |
| default settings | 3 lies, trust 85 | 1 lie, trust 93 |
| Blend in | 2 lies, trust 90 | 1 lie, trust 93 |

The one lie left, "WebGL vendor mismatch between masked and unmasked", is
the checker's rule for every WebKit and Chromium browser (`WebKit` against
`Apple Inc.`). Fonts found: 0 before, 9 of 18 after; `colorDepth` 32 before,
24 after; `platform` `Haiku` before, `MacIntel` after; the checker's ID the
same on a rescan and different in the next session, as before. `measureText`
costs about 0.1 µs more a call under protection (100,000 calls: 54-56 ms off,
62-78 ms on, in one session each); Speedometer 3.1 on browserbench.org
gave 12.1 ± 0.64 and 12.6 ± 0.66 with protection on, 12.6 ± 0.68 off: no
measurable change.

**Offline recheck of #531 through #539** (stock Haiku R1/beta6 x86_64
in QEMU, 15 December 2026 UTC). The earlier scores above are from the
public checker. This run used the repository's own pages.

Run `python3 tests/privacy/serve-checker.py` and open the two loopback
addresses in a fresh profile. Keep the two pages on separate ports so
the service worker controls only the second one.

- At `http://localhost:18540/`, compare the page, its three frames and
  its dedicated and shared workers. The default and private windows
  agreed on USB, HID and Bluetooth exposure in each scope. Blend in
  hid all three and the Generic Sensor interfaces. The page and a new
  frame both reported a 1121 × 501 screen with 24-bit colour and the
  platform was `MacIntel`.
- At `http://localhost:18541/`, evaluate `await probeAll()` in Web
  Inspector. The page, two dedicated workers, three shared workers and
  one service worker agreed on the pixel hash and text width in each
  run (`allSame`). The same site repeated its result. Switching to
  `http://127.0.0.1:18541/`, opening a private window and restarting
  Summit with the same profile each gave a different pixel hash.

Separate layout checks found that Arial, Helvetica and Helvetica Neue
matched Liberation Sans, Times and Times New Roman matched Liberation
Serif, and Courier and Courier New matched Liberation Mono. All six CSS
system font keywords gave 12 px Noto Sans. Of 36 strings measured in a
canvas at 14 px on both sites, 28 had different widths in one session
and 32 in another. The ratios between sites had 16 and 20 distinct
values respectively.
