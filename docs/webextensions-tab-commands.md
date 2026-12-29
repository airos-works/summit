# Extension tab and window commands

Extensions can now ask the native browser to open, close, select, navigate and
reload tabs and to open, close, focus and minimize windows. The engine never
changes a host tab by itself: every change is a *browser command* sent through
the public SDK to the application, which performs it in its own tab model and
answers. This enables `tabs.create/update/remove/reload/goBack/goForward`,
`windows.create/update/remove`, and adds `tabs.insertCSS/removeCSS`,
`tabs.connect`, the `scripting` namespace implementation, tab lifecycle events
and a clean failure for native messaging.

Status: **syntax-checked only**. Nothing here has been linked or run; see
"Verification" below. The engine delta is `.cache/tabs-commands.patch` and the
Summit delta is `.cache/tabs-commands-app.patch`.

## SDK protocol (`WebKit/WebKitContext.h`)

```cpp
status_t BWebKitContext::SetBrowserCommandListener(const BMessenger&);   // application thread, local target
void BWebKitContext::RespondToBrowserCommand(uint64 identifier, status_t status,
    const std::vector<BWebKitView*>& createdViews = { }, const char* error = nullptr);  // any looper
```

The listener receives `B_WEBKIT_BROWSER_COMMAND` (`'wbcm'`) with:

| Field | Type | Meaning |
| --- | --- | --- |
| `identifier` | uint64 | Pass back to `RespondToBrowserCommand`. |
| `command` | uint32 | One of the `B_WEBKIT_BROWSER_*` values below. |
| `deadline` | int64 | `system_time()` microseconds; 30 s after the request. |
| `extension_identifier`, `extension_name` | string | Attribution only. |
| `view` + `page_identifier` | messenger + uint64 | A tab: the messenger of its `BWebKitView`. Repeated for several tabs. |
| `window` + `window_identifier` | messenger + uint64 | A window: the messenger given to `SetBrowserWindowTabs`. Parallel to `view` when repeated. |

| Command | Extra fields | Expected result |
| --- | --- | --- |
| `B_WEBKIT_BROWSER_OPEN_TAB` | `url` (absent: new-tab page), `active`, `index` (int32, -1 appends), optional `window`, optional `opener`/`opener_page_identifier`, `container`, `discarded` + `title` (open unloaded) | Exactly one created view. |
| `B_WEBKIT_BROWSER_CLOSE_TABS` | repeated `view`/`window` | `B_OK` only when every tab closed; `B_CANCELED` when the user kept one. |
| `B_WEBKIT_BROWSER_ACTIVATE_TAB` | `view`, `window` | Select the tab; do not raise the window. |
| `B_WEBKIT_BROWSER_NAVIGATE_TAB` | `view`, `url` | Start the load. |
| `B_WEBKIT_BROWSER_RELOAD_TAB` | `view`, `bypass_cache` | Start the reload. |
| `B_WEBKIT_BROWSER_GO_BACK` / `GO_FORWARD` | `view` | Start the history navigation. |
| `B_WEBKIT_BROWSER_OPEN_WINDOW` | repeated `url`, repeated `view` (tabs to adopt), `focused`, `type` (`normal`/`popup`), `state`, `private`, `container`, `title_preface`, optional `with_opener` | One or more created views, all in the new window. |
| `B_WEBKIT_BROWSER_CLOSE_WINDOW` / `FOCUS_WINDOW` | `window` | |
| `B_WEBKIT_BROWSER_SET_WINDOW_STATE` | `window`, `state` (`normal`, `minimized`, `maximized`, `fullscreen`) | |
| `B_WEBKIT_BROWSER_TABS` | `method`, `arguments` (JSON), repeated `view`, optional `window` | JSON (`RespondToBrowserCommandWithData`); see "Tabs and windows beyond the basics" below. |

Rules for hosts:

- Answer every command exactly once. Unknown commands get `B_NOT_SUPPORTED`.
- Make the change visible with `SetBrowserWindowTabs` **before** answering.
  Both calls queue to the WebKit main thread in order, so the engine can resolve
  the created views as tabs, `tabs.query` already reflects the change and the
  returned `tabs.Tab` has its final window and index.
- When `OPEN_WINDOW` carries `with_opener`, pass its request identifier to
  `CreateExtensionView` on the application thread for each new extension
  page. WebKit looks up the calling frame when it creates the page.
- Pass created views from the looper that owns them, while they are alive.
- `B_WEBKIT_BROWSER_COMMAND_CANCELLED` (`'wbcc'`, `identifier` only) means the
  engine stopped waiting (deadline, extension unload, listener change). A late
  answer is ignored; no answer is needed.
- An optional `error` string is shown to the extension (trimmed to 512 chars).

Failure behaviour seen by extensions (promise rejection or `runtime.lastError`,
never a hang): no listener → "it is not implemented"; no answer within 30 s →
"the browser did not respond in time"; extension unloaded or listener replaced →
"the request was cancelled"; at most 256 commands may be pending per profile.

## Engine semantics

- `tabs.create`, `tabs.update({url})` and `windows.create({url})` accept only
  `http(s):`, `about:blank` and the calling extension's own pages. `javascript:`,
  `data:`, `file:`, other extensions' and internal URLs are rejected before the
  host is asked (this matches Firefox and is stricter than upstream WebKit, which
  leaves URL policy to the embedder).
- Window and tab lookups keep the existing private-browsing rule: objects of a
  profile the extension may not access are "not found". `windows.create` rejects
  an `incognito` value that differs from the calling profile, because a native
  profile is entirely private or entirely persistent.
- `tabs.insertCSS`, `scripting.insertCSS` and `scripting.executeScript` require
  host or `activeTab` access to the committed document; the `tabs` permission
  never authorizes injection, and `file:` documents also need file access.
  Injected style sheets carry an allowlist of the extension's current grants, so
  they stop applying if the tab later navigates somewhere it cannot access
  (upstream attaches them without a URL limit).
  `scripting.insertCSS` also reaches `about:blank`, `about:srcdoc`, `blob:` and
  `data:` frames of a page the extension may change, as `executeScript` does
  (#1148); `tabs.insertCSS` does so only with `matchAboutBlank`. `removeCSS`
  takes a style out of the given tab only, also if another tab has the same one
  (#1106).
- `scripting.executeScript` reuses the native tab-script executor: the
  isolated world by default, the page's own with `world: "MAIN"` (no extension
  APIs there; `MAIN` with a `worldId` is refused), `files` run in order and the last
  supplies the result, `func`/`args` travel as source text plus JSON, results are
  structured clones with `frameId`/`documentId`, `injectImmediately` maps to
  document-start. `tabs.insertCSS/removeCSS` remain Manifest V2 only.
- `tabs.onCreated`, `onRemoved` (with `isWindowClosing`), `onActivated`,
  `onAttached` and `onDetached` are now derived from committed tab-registry
  transitions, ordered as browsers do (tab removal before window removal, window
  creation before its tabs). Tabs that exist when an extension loads are not
  reported as created.
- `runtime.sendNativeMessage` rejects, and a `runtime.connectNative` port
  disconnects with `runtime.lastError`/`port.error`, both saying
  `No such native application <name>` (Firefox's wording). Previously the first
  never settled and the second never disconnected.

## Summit behaviour

- Summit has several windows (since 26 Sep 2026). `windows.create` opens a
  window, a toolbar-only popup window for `type: "popup"` (`panel` and
  `detached_panel` too), with its `state`, geometry, `focused: false` (behind
  the focused window), `incognito`, `cookieStoreId` and `titlePreface`;
  `windows.update` and `windows.remove` act on any window. Details are under
  "Tabs and windows beyond the basics" below.
- `tabs.remove` goes through the normal asynchronous close handshake
  (`RequestClose` → beforeunload → `CommitClose`), one tab at a time, without
  blocking a looper. The command succeeds when every tab is gone and fails with
  "The tab was kept open." when the user stays on a page or a window close is
  cancelled. A prompt left open past the deadline rejects the promise while the
  close itself may still complete. Tabs in several windows get one command per
  window (a window closes only its own tabs); the call succeeds when all of
  them have, and otherwise reports the first failure.
- Extension pages open in the privileged extension view through the existing
  application-thread path; the command identifier travels with that request.
- Failures of extension-requested tabs are reported to the extension, not shown
  as alerts.

## Zoom (#106)

`tabs.getZoom()` reads the tab's page zoom. `tabs.setZoom()` sends
`B_WEBKIT_BROWSER_SET_ZOOM` (`zoom`: 0.25 to 5, or 0 for the default) to the
browser, which zooms the tab the way its own zoom commands do: the zoom
indicator shows it and the zoom is remembered for the site, so the site's other
tabs follow (`BrowserWindow::SetTabZoom`). Values outside that range throw.
`tabs.onZoomChange` reports every page zoom change of a tab the extension can
see (from `WebPageProxy::setPageZoomFactor`), with `zoomSettings`
`{mode: "automatic", scope: "per-origin"}`, which is how Summit remembers zoom,
unless `setZoomSettings` changed the tab's (see below).
Verified on the X399 (24 Oct, zc106 build): `onZoomChange` fired 1 → 1.5 and
1.5 → 1 with `automatic/per-origin`. `getZoomSettings()` reports the tab's mode (default zoom 1). `setZoomSettings()`
(since #364) takes `automatic`/`manual`/`disabled` and `per-origin`/`per-tab`:
`per-tab` and `manual` keep the zoom to the tab (not remembered for the site;
`manual` scales the page like `automatic`), `disabled` resets it to 100 % and
refuses zoom changes. Fixture: `tests/fixtures/extensions/tab-zoom` (open
`https://example.com/?zoom`).

## Pinned tabs (#106)

`Tab.pinned` is the browser's own pinned state: Summit reports each change with
`BWebKitContext::SetBrowserTabPinned()` (Pin Tab, restored sessions), and
`tabs.onUpdated` reports `{pinned}`. `tabs.update({pinned})` sends
`B_WEBKIT_BROWSER_SET_PINNED`, which the browser handles like its tab menu's
Pin Tab (the tab moves to the pinned group). `tabs.create({pinned: true})`
pins the new tab once it exists, and `tabs.query({pinned})` filters by it.
Fixture: `tests/fixtures/extensions/tab-pin` (open `https://example.com/?pin`). Verified
on the X399 (24 Oct, pin106 build ca81f4b): `pinned=false`, then after
`update({pinned: true})` an `onUpdated {pinned: true}` and `get`/`query`
agreeing, then `onUpdated {pinned: false}` after unpinning.

## Selected tab (#106)

Chrome's Manifest V2 `tabs.getSelected(windowId?)` gives the active tab of the
window (default: the current one), as `tabs.query({active: true, windowId})`
does, using WebKit's Cocoa version. Manifest V3 extensions don't get it, as in
Chrome. Fixture: `tests/fixtures/extensions/tab-get-selected`.
Verified on the X399 (25 Oct, lf113 build): the callback and promise forms
and `getSelected(windowId)` gave the same tab as `tabs.query({active: true,
currentWindow: true})`. An invalid window id was treated as the current
window; it is refused since (as in Chrome).

## Detect language (#106)

`tabs.detectLanguage()` returns the language the page declares: its
`<html lang>`, else a `Content-Language` `<meta>` (first entry). A page that
declares neither has its text (the first 20,000 characters) read by the
detector `i18n.detectLanguage` uses (CLD2, `DETECT_LANGUAGE`), as Chrome
does: its main language when CLD2 is sure, else `"und"`. It runs
a short script in a nameless world of the tab's main frame and needs access to
the tab (host permission or `activeTab`). Verified on the X399 (24 Oct, dl106 build): `en` for
`https://example.com/` (`<html lang="en">`).

## Reload without the cache (#106)

`tabs.reload({bypassCache: true})` sends `RELOAD_TAB` with `bypass_cache`; the
browser calls the new `BWebKitView::ReloadFromOrigin()`, which reloads with
WebCore's `ReloadOption::FromOrigin`. Verified on the X399 (24 Oct, rl106
build) against a header-logging server: the bypassing reload sent
`Cache-Control: no-cache` and `Pragma: no-cache` without `If-Modified-Since` /
`If-None-Match`. Summit's ordinary reload sent the same headers for that
top-level page, so the difference shows in subresources (from origin, not the
memory cache) rather than in the page request. The tab-zoom fixture's zoom
settings steps passed too (`automatic/per-origin/1`; `manual` rejected).

## Highlighting (#106)

`tabs.highlight({windowId, tabs})` selects the tabs at the given indices and
activates the first one. Summit validates every index before changing the
window. The returned window and `tabs.query({highlighted: true})` report the
selected tabs in strip order. Changing the membership or switching the active
tab within a selection fires `tabs.onHighlighted`. Firefox lists the IDs in strip order. Chrome
lists them by ID and also reports changed selection indices after a move or
removal. Firefox packages can request a window
without its tab list using `populate: false`.

`tabs.update({highlighted: true})` adds a tab to the selection. Chrome
packages activate a newly added tab. Firefox packages can pass `active: false`
to keep the current tab in front. Removing the last highlight rejects for a
Chrome package. A Firefox package keeps that tab selected and resolves.
When an extension removes the active tab from a multiple selection, Chrome
keeps the surviving highlights. Firefox selects the successor alone.

The Chrome and Firefox fixtures passed on the X399, Android, GNOME and KDE.
They check overlapping updates, invalid indices, event order, closing the
active tab, and independent selections in a popup and its parent window.

## Window geometry (#106)

Windows report `left`, `top`, `width` and `height`: the browser reports each
window's frame (screen pixels, without the window border) with
`BWebKitContext::SetBrowserWindowFrame()` when it publishes its tabs and when
the window moves or resizes. `windows.update()` with any of them sends
`B_WEBKIT_BROWSER_SET_WINDOW_FRAME` (missing members are NaN and kept); the
browser moves and resizes the window within its size limits. `windows.create()`
passes the geometry with `OPEN_WINDOW`, and the new window applies it the same
way (`BrowserWindow::ApplyCommandFrame`). `windows.onBoundsChanged` fires once a
window has stopped moving or resizing for 100 ms (the browser reports every
step of a drag). Verified on the X399 (24 Oct, geo2 build): `onBoundsChanged`
reported 120,90 900×640 after the update and one event for the width change and
restore that followed within 100 ms; `windows.create` with 200,150 700×500
opened a window of exactly that frame. Fixture:
`tests/fixtures/extensions/window-geometry` (open `https://example.com/?geometry`). Verified on
the X399 (24 Oct, geo106 build): 75,65 1121×681 → update to 120,90 900×640 →
width only 1000×640 → restored 75,65 1121×681, matching the window's real
frame (`hey … get Frame of Window 0`); width 0 rejected.

## Duplicate (#106)

`tabs.duplicate()` opens a new tab at the original's address, after it (or at
`index`), active unless `active: false`, with the original as its opener. It
goes through the same `OPEN_TAB` command as `tabs.create()`. Since #364 the
copy gets the original's back/forward list (session state restored into the
new page).

`openerTabId` (since opener106): the controller remembers which page opened
which, from `WebPageProxy::createNewPage()` (links with `target`,
`window.open()`) and from `tabs.create()` with `openerTabId` (and so
`tabs.duplicate()`), while both pages are open. A tab reports its opener's
identifier when the extension can see the opener. Verified on the X399 (24 Oct,
opener106 build): a `target="_blank"` tab reported its page's tab as opener,
`tabs.duplicate()`'s copy reported the original, and tabs the browser opened
itself reported none.

Verified on the X399 (23 Oct, zoom106 build 538d837) with
`tests/fixtures/extensions/tab-zoom`: `getZoom` 1, then 1.5 after
`setZoom(1.5)`, 1 after `setZoom(0)`; `duplicate` opened the same address at
index 2 after the original at 1, and removing it worked; `setZoom(9)` threw
the range error.

## tabs.move

`tabs.move(ids, {index, windowId})` sends `MOVE_TAB` for each tab in turn:
within its window the host reorders its tab list; with another `windowId`
(`target_window` in the command) the host moves the tab's page view into
that window at `index` (as dragging a tab between windows does: the page
keeps its state), pinned tabs staying first, without bringing that window
forward, and the window that takes the tab answers once it is there. A
window left without tabs closes. Tabs cannot move between private and normal
windows (each has its own session), as in Chrome.

`tabGroups.move` to another window moves the group's tabs, and the groups inside
it, the same way (#736). The tabs keep their identifiers: the window that gives
them away reports its own tabs only when the other has them (`kTabTaken`).

## Not implemented

`tabs.onMoved` (never fired yet). Native messaging hosts are in
[webextensions-native-messaging.md](webextensions-native-messaging.md). Navigating an ordinary tab to an extension page (or the
reverse) is refused by Summit because the two use different view types.

The `scripting` namespace is exposed to extensions with the `scripting`
permission (`WebExtensionAPINamespace.idl`).

## Tabs and windows beyond the basics (#363, #364, #368, #384)

Requests the upstream messages do not cover travel in `SidebarActionHaiku`
as `tabs.METHOD` / `find.METHOD` (`WebExtensionTabsExtraHaiku.cpp`); most
become a `B_WEBKIT_BROWSER_TABS` command, which Summit answers in
`BrowserWindowExtensionTabs.cpp`. Linux and Android answer it
`B_NOT_SUPPORTED` (unknown command), so these calls reject there.

| API | Summit |
| --- | --- |
| `tabs.hide/show` (`tabHide`), `Tab.hidden`, `query({hidden})` | hidden tabs leave the strip (Ctrl+Tab and Cmd+1-9 pass over them); never the shown, a pinned or a capturing tab; selecting one shows it; kept with the session |
| `tabs.moveInSuccession`, `update({successorTabId})`, `Tab.successorTabId` | the tab selected when the shown tab closes |
| `update({autoDiscardable})`, `Tab.autoDiscardable` | memory-pressure unloading leaves the tab |
| `create({discarded, title})` | unloaded tab, loads when selected |
| `update({loadReplace})` | `location.replace()` (no new history entry) |
| `captureTab`, `captureVisibleTab({rect, scale})` | the page painted again (any tab) |
| `print`, `printPreview`, `saveAsPDF(pageSettings)` | the File menu's Print; Save as PDF panel, answers its status |
| `createSplit`, `unsplit`, `Tab.splitViewId` | tab tiles (#336), side by side |
| `highlight({tabs})` | selects every listed index, activates the first, returns the window |
| `warmup` | resolves |
| MV2 `getAllInWindow`, `sendRequest`, `onActiveChanged`, `onSelectionChanged`, `onHighlightChanged` | as `query`, `sendMessage`, `onActivated`, `onHighlighted` |
| `find.find/highlightResults/removeHighlighting` (`find`) | text walk in the page, find-bar highlight |
| `windows.create({type: "popup", state, focused, incognito, titlePreface, cookieStoreId})` | Summit's pop-up window (toolbar only: no tab strip while it has one tab, no bookmarks bar), opened behind the focused window with `focused: false`; Window `type`/`state`/`title` reported |
| `windows.update({state: maximized/fullscreen, focused: false, titlePreface})` | zoom to screen, page-area full screen, another window focused |
| `sessions.set/get/removeTabValue`, `...WindowValue` | kept with the session across restarts |

Tab objects also carry `favIconUrl`, `lastAccessed`, `width`/`height`,
`pendingUrl`, `mutedInfo.reason/extensionId`, `attention`, `sharingState`,
`frozen` (false); `onUpdated` reports `audible`, `discarded`, `favIconUrl`,
`autoDiscardable`, `hidden` and honours Firefox's filter argument.
Discarding a tab fires `tabs.onReplaced` and `webNavigation.onTabReplaced`;
the unloaded copy keeps the opener. A tab the extension mutes shows as muted
in the tab strip and tab menu.
The tab strip supports one selected tab per window.

## Verification

Done: every changed or new engine translation unit, the regenerated IPC
receiver, serializers and JS bindings, and Summit's `main.cpp` and
`BrowserWindow.cpp` were compiled with `-fsyntax-only` in the QEMU guest, in a
private mirror under `/SummitExtensions/summit/claude-tabs/`, using the frozen
build's flags without its precompiled header. See the hand-off report for the
exact unit list and results.

Not done: linking, any run of the engine or Summit, any extension exercising
these paths, the Cocoa adapter edits (never compiled here), and native unit tests
for the new parsers and the command broker.

## Manual test recipe

1. Apply both patches, make the namespace edits, rebuild the engine and Summit.
2. Load an MV2 test extension with `tabs`, `<all_urls>` and `nativeMessaging`
   whose background page runs, step by step:
   - `browser.tabs.create({url: "https://example.org", active: false})` → a
     background tab opens; the promise yields a `Tab` with `windowId`, `index`,
     `active: false`; `tabs.onCreated` fired once; `tabs.query({})` lists it.
   - `browser.tabs.update(id, {active: true})` → tab selected, `onActivated`
     carries `previousTabId`; `{url: "https://example.com"}` → navigates;
     `{url: "javascript:1"}` → rejects without touching the tab.
   - `browser.tabs.reload(id)`, `goBack(id)`, `goForward(id)`.
   - `browser.tabs.remove([id])` → resolves after the tab is gone, `onRemoved`
     fires. Repeat on a page with a `beforeunload` handler and choose Stay → the
     promise rejects and the tab remains.
   - `browser.windows.create({url: ["https://a.example", "https://b.example"]})`
     → two tabs in the same window, first selected; `windows.remove(thatId)` →
     only those two close. `windows.remove` without a prior create → rejects.
   - `browser.tabs.insertCSS(id, {code: "body{outline:4px solid red}"})` then
     `removeCSS` with the same details; navigate to a site without permission and
     confirm the rule no longer applies.
   - `const p = browser.runtime.connectNative("com.example.none");` with a
     `p.onDisconnect` listener → it fires promptly and `p.error.message` /
     `runtime.lastError.message` is `No such native application com.example.none`;
     `browser.runtime.sendNativeMessage("com.example.none", {})` rejects.
3. Stop answering commands (comment out the `B_WEBKIT_BROWSER_COMMAND` case in
   `BrowserWindow::MessageReceived`) → `tabs.create` rejects after 30 s with "the
   browser did not respond in time". Clear the listener → it rejects at once with
   "it is not implemented".
4. With the real 1Password build: unlock, use "Open & Fill", and the
   save-login prompt; confirm the unlock popup opens as a tab and is closed again
   by the extension without closing Summit.
