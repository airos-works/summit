# 1Password in Summit

Target package: the unmodified **Firefox** build of 1Password, `8.12.32.33`
(Manifest V2, Gecko ID `{d634138d-c276-4fc8-924b-40a0ea21d284}`), installed from
1password.com through Summit's extension manager. SHA-256 of the XPI:
`b952fb617027f78b5649ffdd88f58bc07da92d21dc73cc6bb6e28879e5e2e30b`.

There is no 1Password desktop app for KunanyiOS/Haiku, so the extension has to
run in its standalone mode: sign in to a 1Password account in a tab, unlock in
the toolbar popup, fill from the inline menu.

## Status (September 20, 2026)

| Stage | State |
| --- | --- |
| Install, consent, restart | Worked before this work |
| Background page start-up | **Fixed.** Reaches `👍 Finished initializing 1Password`: WebAssembly core, IndexedDB upgrade, feature-flag download, desktop-app probe failing gracefully |
| Previously installed copy picks up new permissions | **Fixed.** No reinstall needed (see *Permission upgrade*) |
| Toolbar click while signed out | **Works.** The background opens its welcome/permission-setup page through `tabs.create`; the page renders as designed ([screenshot](screenshots/1password-welcome.png)) |
| Welcome page rendering | **Fixed.** Its Figma-exported SVG used `fill-opacity:0.01` placeholder rects and `<pattern>` image fills; Haiku drew the first opaque black and the second as black (see *Rendering fixes*) |
| "Sign in" from the welcome page | **Fixed.** The extension tab navigating to `start.1password.com` is replaced by a web tab showing the sign-in form; the Safari 26 user agent removes the outdated-browser banner |
| Account sign-in | **Works.** The owner signed in to a real account |
| Inline field icon on login pages | **Works.** The icon appears in the username field and offers to unlock ([screenshot](screenshots/1password-inline-icon.png)). All eight manifest content scripts are registered and matched, including the `world: MAIN` entry |
| Unlock popup, inline menu suggestions, autofill, save login | Not yet verified. Needs the owner's master password |

## Sign-in spinner after authentication (14 December 2026)

With Firefox extension 8.12.48.25 on air/OS, the sign-in page completed
authentication and account requests but reported a null `ExtensionHandshake`
detail. Both the page and extension background process were responsive.
The extension sends its ready event with a detail cloned to `window.document`.
The page tried to read the content script's proxy for that copy and got
`null`. The [content helper fix](webextensions-content-script-helpers.md)
lets the page read its own object again.

The [CI fixture](../tests/fixtures/extensions/content-helpers/README.md)
exercises this exchange with dummy data. It does not sign in to an account
or test vault unlock end to end.

## The popup that kept spinning (1 October 2026)

With `bundle-5wfht_91` the toolbar popup showed only a spinner on Proton
Mail's sign-in page, while on other pages it offered to unlock. The popup asks
the background for the page's details, and the background asks the page's
content scripts, which never answered: the Proton tab's main thread was
deadlocked. Proton's crypto worker compiles WebAssembly; the compiler thread
that finishes it arms the worker's JavaScriptCore timer under JavaScriptCore's
one timer lock, and in the Haiku port arming a timer waited for the looper of
the timer's thread. The worker held its looper while firing a timer of its own
and waited for that lock, and the main thread waited on the same lock the next
time it scheduled a garbage collection (for a new frame). The page still looked
normal, but nothing ran in it any more, not even Developer Tools.

The worker run-loop fix for issue #4 made this possible: before it, worker
threads never cycled their looper. Timers in `RunLoopHaiku.cpp` now keep their
state under a lock of their own, so no thread waits for another thread's looper
to arm or stop a timer. `tools/bench/pages/worker-timers.html` reproduces the
pattern (four workers compiling WebAssembly while the page creates frames).

The frozen tab also explains a browser that could not be closed: the port
cancelled a close when a page did not approve it within 30 seconds, so a
deadlocked tab kept its window and the application open. See
[STATUS.md](STATUS.md) for how hung pages close now.

## How the gaps were found

`tools/make-traced-extension.py` unpacks a package into a *diagnostic copy* and
injects `tools/extension-gap-tracer/summit-gap-shim.js` into every extension
page. The shim reports missing namespaces and members, replaces them with
logging stubs so start-up continues past the first failure, and reports
unhandled rejections. Run the copy with

```sh
SUMMIT_EXTENSION_DEVELOPER_MODE=1 SUMMIT_TRACE_EXTENSION_CONSOLE=1 ./run-browser.sh --profile …
```

Developer mode lets an edited unpacked package keep its approval for that
session. The engine additionally compares `LastSeenResourceFingerprint` in the
extension's `State.json`; a diagnostic profile has to carry the new value.
Results from a traced copy never count as verification of the published
package. `SUMMIT_TRACE_PAGE_CONSOLE=1` does the same for ordinary tabs, which
is where content-script errors appear.

## What was missing, in the order 1Password hit it

1. `chrome.notifications` — namespace absent (`onClicked` of undefined).
   Added `create/update/clear/getAll/getPermissionLevel` and the four events,
   shown through `BNotification`. Clicks reach the extension since #102
   (the notification starts Summit again with its identity).
2. `chrome.privacy` — added by the previous agent but never linked: two
   sources included `WebExtensionPrivacyControllerHaiku.h` without its `haiku/`
   directory. Added the `services` category (`passwordSavingEnabled`,
   `autofill*`). Since #378 (4 Dec 2026) they follow Summit's own password
   manager and autofill, which an extension such as 1Password can turn off
   (`controllable_by_this_extension`; the app keeps the values in force in
   `core/ExtensionPrivacy`).
3. `webRequest.*.addListener(listener, filter, ["blocking"])` — two generator
   bugs. The binding required a dictionary for `extraInfoSpec`, which is an
   array; and with two arguments the right-to-left matching of optional
   parameters assigned the *filter* to `extraInfoSpec`. `JSONValue=Array` now
   types the parameter. `blocking`, `asyncBlocking` and `extraHeaders` are
   accepted and observed, as in Safari; listener return values are not applied
   to the request yet. `webRequestBlocking` is a recognized permission.
4. `runtime.connectNative` / `sendNativeMessage` — never settled, so the
   desktop-app probe would wait forever. They now fail with
   `runtime.lastError`, and 1Password falls back to standalone mode.
5. Extension `.wasm` files were served without `application/wasm`, which
   `WebAssembly.instantiateStreaming` requires. The Haiku MIME table now lists
   wasm, mjs, json, css and font types instead of depending on the system
   database.
6. `menus.create({contexts: [..., "tab", "password"]})` — Firefox's `password`
   context was rejected. It maps to editable fields; `bookmark` and
   `tools_menu` are accepted since #374 (the browser asks for them with
   `GetExtensionMenu`), `launcher` is ignored when a supported context
   accompanies it.
7. `webNavigation.onCreatedNavigationTarget` — fired since #106 (see
   [webextensions-webnavigation.md](webextensions-webnavigation.md)), as are
   `onHistoryStateUpdated` and `onReferenceFragmentUpdated`; `onTabReplaced`
   never fires.
8. `runtime.getBrowserInfo` (Firefox only), `runtime.onSuspend`,
   `onSuspendCanceled`, `onUpdateAvailable`, `requestUpdateCheck`,
   `webRequest.handlerBehaviorChanged`, `idle.*`, `management.getSelf/getAll`.
   `idle` uses the input server's `idle_time()`. `management` lists every
   installed extension since #388 (see
   [webextensions-runtime-management.md](webextensions-runtime-management.md)).
9. `tabs.create/update/remove/reload/insertCSS/connect`, `windows.create/
   update/remove` and the whole `scripting` namespace were compiled for Cocoa
   only. See [tab commands](webextensions-tab-commands.md).

## Rendering fixes found through 1Password

- The Haiku graphics context ignored the context's global alpha for fills. SVG
  `fill-opacity`, `stroke-opacity` and canvas `globalAlpha` reach the context as
  that alpha, so translucent shapes were painted opaque. Fills now multiply the
  color's alpha by it, and changing it no longer replaces a translucent color's alpha.
- Pattern fills (`fill="url(#pattern)"`, canvas `createPattern`) were not
  implemented and drew in the default black. Rects and paths now tile the
  pattern image in pattern space.
- Checked while investigating: canvas `drawImage`, `createImageBitmap` from
  canvases and `ImageData`, and `putImageData` all produce correct pixels.
  `OffscreenCanvas` is absent because the port builds with
  `ENABLE_OFFSCREEN_CANVAS` off; enabling it needs a full rebuild and a review
  of ImageBuffer painting from worker threads.

## Permission upgrade

The install consent always listed every required manifest permission, including
ones the engine could not provide at the time. The engine only granted what it
supported, so an extension installed earlier never received permissions added
later. At browser start-up Summit now names the currently supported required
permissions, and the engine grants those that are neither granted nor denied
yet. Optional permissions and origins are never added this way. 1Password's
existing installation received `idle`, `management`, `privacy` and
`webRequestBlocking` without being reinstalled.

## Launching with extensions

Extension packages are staged beside the profile
(`<profile>/ExtensionStaging/<team>`). Before that, staging used the system
temporary directory; on a machine whose boot volume is small or full that copy
fails or crawls, and the browser comes up with no extensions and nothing in the
log. A desktop entry that still points at an older build without extension
support, or at a different profile, produces the same impression.

## Known limits that affect 1Password

Updated 20 October 2026. Since this was first written, blocking `webRequest`
(cancel, redirect, headers and `onAuthRequired`,
[webextensions-webrequest-blocking.md](webextensions-webrequest-blocking.md)),
the `downloads` API (exporting the Emergency Kit,
[webextensions-dnr-downloads.md](webextensions-dnr-downloads.md)),
`storage.managed` and OffscreenCanvas have landed. What is left:

- No desktop-app integration, biometrics or SSH agent: those need a native
  messaging host (#106).
- Since 29 Oct content scripts have Firefox's `cloneInto` and
  `exportFunction` (`docs/webextensions-content-script-helpers.md`). The
  Firefox build's injected scripts call `cloneInto(detail, window,
  {cloneFunctions: true, wrapReflectors: true})` for the CustomEvents they
  send the page (1password.com sign-in, remote autofill pairing); they now
  get copies made in the page's world. Not yet rechecked with 1Password itself.

## CPU scheduling (9 October 2026)

Extension-owned pages retain normal Haiku thread priorities from creation,
using their extension configuration before the first `webkit-extension:` URL
commits. This covers the initial `about:blank` background host and service
worker host. Ordinary hidden tabs still use `B_LOW_PRIORITY`; loaded extension
background pages already kept normal priority and disabled hidden-page DOM
timer throttling.

`EngineExtensionRuntimeTests.cpp`, with `SUMMIT_EXTENSION_SCHEDULING=1`,
compares a hidden ordinary page with an extension-configured `about:blank`
host, then checks actual extension background timers, asynchronous PBKDF2,
message/storage operations, priority after loading and context reload. This
checks scheduling, not the latency of unlocking a particular 1Password vault.

The old bundle measured priority 5 for both preflight pages and failed the
extension startup check. `bundle-b46l7ic6` measures priority 5 for the ordinary
hidden page and 15 for the extension host; all 18 native checks pass, including
two background load/storage rounds. Both runs cleanly release their helpers.
Evidence: `.vm/fixes-2026-10-09/priority-{baseline,final}.log`.

## Start-up, clicks and frames (30 October 2026, #117)

Measured on the laptop (Framework 13) and the X399 with a copy of the owner's
1Password 8.12.41.1 package in a test profile, not signed in (a signed-out
1Password still loads its background page and injects its content scripts
into every frame). `SUMMIT_EXTENSION_TIMING=1` gives the browser's and the
engine's milestones; a diagnostic copy of the package with a shim in
`background.html` (wrapping `fetch`, `WebAssembly.*`, `indexedDB.open` and
`storage.*`, and watching the main thread with a 10 ms timer) showed what
the background page waits for. The shim copy is for diagnosis only.

**Background page start.** From "browser ready" to "Finished initializing
1Password", warm caches, three alternated launches each of the engine
before (`text117-base`, main of the afternoon) and after:

| | before | after |
| --- | --- | --- |
| X399 | 2.63-2.92 s | 1.44-1.59 s |
| laptop | 0.84-1.12 s | 0.78-0.82 s |

Where the X399's time went: `WebAssembly.instantiateStreaming` of
`op_wasm_b5x_bg.wasm` (16 MB) took 1.31 s, all of it with the background
page's main thread blocked (1.24 s). The file arrived in 21 ms; the cost was
JavaScriptCore's streaming compiler giving the worklist one plan per
function, each waking a compiler thread (a system call on Haiku) and then
contending with it for the worklist's lock, tens of thousands of times on a
32-thread machine. Functions now go to the worklist in runs of up to 256 (or
256 KB) (`WasmStreamingCompiler.cpp`, `WasmStreamingPlan.cpp`,
`SUMMIT_WASM_STREAMING_BATCH=0` restores a plan per function): "Initializing"
to "WASM: Initializing" went from 1.40-1.43 s to 0.35-0.38 s. The laptop
was never bound by it (0.19-0.23 s either way).

The browser also checked the package's Mozilla signature on every launch,
hashing all 1,000 files on the main loop (50 ms on the laptop, 90-110 ms on
the X399) right after the work queue had hashed the same files against the
package cache's record. The verdict is now kept beside that record
(`ExtensionPackageCache/<key>/xpi-signature`, tied to the fingerprint) and
the check, when it is needed, runs on the work queue
(`ExtensionPackageRegistryHaiku.cpp`, `SUMMIT_XPI_SIGNATURE_CACHE=0`).
"Browser ready" to "background page created": 0.17-0.20 s to 0.12-0.13 s on
the laptop, 0.25-0.31 to 0.15-0.18 s on the X399 (one run 0.27).

What is left is 1Password's own: compiling the module (0.2-0.35 s), opening
its IndexedDB databases (90-260 ms, longer the first time, with upgrades)
and waiting for `https://my.1password.com/api/pre-registration-features`
(520-650 ms when it is not cached) before it reports itself initialized.
The first launch after a new Summit build is slower again (1.2-1.7 s to
`load`): JavaScriptCore's bytecode cache belongs to one build.

**Clicks.** Not reproduced with the package signed out. With a page-side
harness (event timestamps, the handler, the next animation frame and a task
after it, Event Timing entries), clicks on buttons, links, a login form's
fields and a button that inserts 200 small forms took the same time with
and without 1Password, on a local page and on github.com/login (down to
click handler 2-3 ms, to the next frame 10-30 ms; the first focus of a
field 8-13 ms once). YouTube, search results page, click on a thumbnail to
`playing`: laptop 435-580 ms with 1Password against 480-500 without; X399
640-790 against 680-730. `runtime.sendMessage` from a content script to a
background page and back takes under 1 ms (a test extension, with and
without 1Password loaded, 100 KB messages 1-2 ms), so Summit's message path
is not the cost. The 0.3-1 s of 3 October was measured signed in, before
the bytecode cache, the WebAssembly memory fix (#6) and the timer deadlock
fix; whatever is left needs a signed-in profile to see.

**Every frame.** 1Password's `inject-content-scripts.js` runs in every frame
and imports `inline/injected.js` (449 KB) as a module into each one. Ten
same-origin iframes inserted by a click: all loaded after 32 ms without
1Password and 119 ms with it on the laptop (48 and 179 ms on the X399);
the injected module's evaluation is 7-9 ms of that per frame. JavaScriptCore
parsed the whole module again for each document only to find its imports
and exports. The main thread now keeps that analysis for the last few large
modules (64 KB and more) and builds the record from it when the same source
text comes again (`JSModuleLoader.cpp`, `SUMMIT_MODULE_ANALYSIS_CACHE=0`).
Since #1053 the analysis is kept with the module's compiled code instead.
Main-thread CPU for 100 such frames on the laptop went from 3.0 s to 2.4 s
(two alternated profiles each); the time to the frames' load events did not
move measurably, and on the X399 the test saturated the main thread both
ways.

**Toolbar icon.** 1Password sets its toolbar icon with `browserAction.setIcon`
(PNGs with an embedded ICC profile). The toolbar asks for the 16 and the
32 pixel icon on every action update (each navigation and tab switch), the
action keeps one size, so both were decoded again each time, and every PNG
decoder with an `iCCP` chunk built its own colour transform: 11 ms per
update on the X399, 4.5 ms on the laptop, on the browser's main thread. PNG
decoders now share transforms by profile bytes (see performance.md): 0.4-0.9
ms per update on the X399.

**The first popup pre-load after launch** (the 3.9 s stall of 28 September)
did not come back in eight launches on the laptop with a test extension that
has a popup, hovered 0.2-1.2 s after launch, alone and while 1Password was
starting: the popup page was created within 1 ms of the hover each time.
The popup document loads in the extension's own web process, so while that
extension's background page is still busy starting, the document waits for
it (here up to 400 ms, with a background page that computes for 1.5 s). The
click on the pre-loaded popup to its first frame was 5-10 ms. A signed-out
1Password has no popup (its button opens the welcome page), so its own
popup was not measured. Summit's MCP `click` tool can now hover and click an
extension's toolbar button (`extension=<identifier>`, kind `move` or
`click`) without moving the pointer.
