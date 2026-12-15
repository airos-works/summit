# chrome.debugger, and what Claude in Chrome needed

Claude in Chrome (`fcoeoabgfenejglbffodgkkbkcdhcgfn`, 1.0.109) installed from
the Chrome Web Store did nothing in Summit: its toolbar button opened nothing.
Its service worker (an ES module) failed while loading, so it never registered
`action.onClicked`:

    Unhandled Promise Rejection: TypeError: undefined is not an object (near '...var Am=class e{static insta...')

A class in `ShortcutExecutionService-*.js` has
`static SESSION_GROUP_COLORS=[chrome.tabGroups.Color.BLUE, ...]`, evaluated
when the module loads, and Summit had no `chrome.tabGroups.Color`. Behind that
came the rest of what the extension uses and Summit lacked:

| API | Used for | Now |
| --- | --- | --- |
| `tabGroups.Color` | its tab group's colour, at module load | enum object |
| `declarativeNetRequest.RuleActionType`, `HeaderOperation`, `ResourceType` (and `RequestMethod`, `DomainType`, `UnsupportedRegexReason`) | header rules for its API and the side panel's WebSocket | enum objects |
| `runtime.getContexts` | finding its side panel (toggle, Ctrl+E) | implemented |
| `debugger` (permission and namespace) | every browser tool: screenshots, clicks, typing, JavaScript, console and network reading | implemented (below) |
| `dom.openOrClosedShadowRoot` | reading pages with closed shadow roots | implemented for content scripts |
| `chrome` on claude.ai | claude.ai hands the extension its sign-in with `chrome.runtime.sendMessage(id, {type: "oauth_redirect"})` | `chrome` = `browser` on pages an extension lists in `externally_connectable` |
| `identity.launchWebAuthFlow` ending at `chrome-extension://ID/...` | its silent re-sign-in redirects to `chrome-extension://ID/oauth_callback.html` | accepted as Chrome accepts it, beside `https://ID.chromiumapp.org/` |
| `identity.launchWebAuthFlow({interactive: false, abortOnLoadForNonInteractive: false, timeoutMsForNonInteractive})` | signing in again by itself after every start of the browser | the page loads unseen with the browser's cookies (below) |
| `WebSocket` in its service worker | its connection once signed in | the worker no longer waits on itself for the main thread (below) |
| `chrome.runtime.sendMessage(ID)` / `connect(ID)` from claude.ai in its side panel | its chat talks to the extension | accepted from pages in the extension's own views, not only from tabs (below) |
| `favicon` permission (`/_favicon/?pageUrl=`) | icons in its tab list | the icon the browser shows (FAVICON browser command) |
| `Page.handleJavaScriptDialog` | answering alert/confirm/prompt/beforeunload while it drives a page | implemented (below) |

Its tool list (`navigate`, `computer` with click/type/key/scroll/screenshot,
`read_page`, `find`, `form_input`, `javascript_tool`, `read_console_messages`,
`read_network_requests`, `get_page_text`, tab and tab-group tools) needs nothing
else from the browser.

## chrome.debugger

`chrome.debugger` speaks the Chrome DevTools Protocol (CDP) to a tab. WebKit's
Web Inspector protocol is close to CDP in its Page, Runtime and Network
domains and has no Input domain. A session
(`UIProcess/Extensions/haiku/WebExtensionContextAPIDebuggerHaiku.cpp`) is a Web
Inspector frontend connected to the tab's page, as Summit's developer tools and
MCP server are; it translates the extension's commands, carries out the ones
WebKit has no equivalent for natively, and sends the page's events back as
`debugger.onEvent`.

- `attach({tabId} | {targetId: "tab-N"}, "1.x")`: pages the extension's host
  permissions cover, `about:blank` and its own pages. One session a tab, as in
  Chrome ("Another debugger is already attached to the tab with id: N.").
- `detach`; a closed tab detaches with `onDetach(source, "target_closed")`.
- `getTargets()`: the tabs, as `{id: "tab-N", type: "page", tabId, url, title, attached}`.
- `sendCommand`:
  - `Page.enable`, `Runtime.enable` (also `Console.enable`), `Network.enable`:
    turned on in the page; `*.disable` only stops this session's events,
    because other frontends of the page share its agents.
  - `Runtime.evaluate`: WebKit's, with `awaitPromise` through
    `Runtime.callFunctionOn(awaitPromise)` and `wasThrown` as
    `exceptionDetails`. `replMode` (Claude's `javascript_tool`): code with
    top-level `await` or `return` is a syntax error in a script, so it runs
    again as the body of an async function in which every expression
    statement (in blocks, labels, if/else, loops and try, not in functions)
    assigns to a variable that the body returns: the value of the last one
    run, as in a REPL (a small tokenizer finds the statements). Code the
    rewrite breaks runs once more as written.
  - `Page.captureScreenshot` (`png`/`jpeg`, `quality`, `clip`): the frame the
    tab's view shows, in device pixels, as `tabs.captureVisibleTab` takes it;
    a hidden tab is painted by the page (`Page.snapshotRect`).
  - `Input.dispatchMouseEvent` (pressed/released/moved/wheel, buttons,
    clickCount, modifiers), `Input.dispatchKeyEvent` (keyDown/rawKeyDown/keyUp
    built from key, code, text and Windows key code; `char` and `commands` as
    editing commands), `Input.insertText` (the InsertText editing command):
    native events into the page, answered once the page has handled them.
    They reach background tabs too; CDP coordinates are CSS pixels of the
    viewport (times the page zoom).
  - `Page.getFrameTree` (from `Page.getResourceTree`), `Page.navigate`
    (a load of the address), `Page.bringToFront` (activates the tab),
    `Browser.getVersion`.
  - Accepted as no-ops: `Emulation.setFocusEmulationEnabled`,
    `Network.setBypassServiceWorker`, `Page.startScreencast`/`stopScreencast`,
    `Input.cancelDragging`, `Log.enable`, `Page.setLifecycleEventsEnabled`, ...
  - Anything else goes to the page unchanged, which works for the many
    commands both protocols share (`Page.reload`, `DOM.*`,
    `Runtime.getProperties`...).
  - `Page.handleJavaScriptDialog {accept, promptText}`: answers the oldest
    dialog the page shows; its window closes (the view's dialog host,
    `javaScriptDialogAnswerHaiku`) and the next queued one shows. Every
    dialog (the person's too) is reported as `Page.javascriptDialogOpening`
    `{url, message, type, defaultPrompt, hasBrowserHandler}` and
    `Page.javascriptDialogClosed {result, userInput}` while `Page` is
    enabled; without one showing the answer is "No dialog is showing".
    `WebView`'s UI client calls `debuggerJavaScriptDialogOpeningHaiku` and
    `...ClosedHaiku` (`UIProcess/haiku/WebExtensionDebuggerHaiku.h`).
- Events forwarded: `Page.frameNavigated` (with `type`), `loadEventFired`,
  `domContentEventFired`, `frameStartedLoading`, `frameStoppedLoading`;
  `Network.requestWillBeSent` (`walltime` as `wallTime`), `responseReceived`,
  `dataReceived`, `loadingFinished`, `loadingFailed`; console messages as
  `Runtime.consoleAPICalled` and JavaScript errors as
  `Runtime.exceptionThrown`; `Runtime.executionContextCreated`. A navigation
  into another web process keeps the session: the new (provisional) target
  gets the enabled domains before it commits, and commands still waiting on
  the old one fail with "Inspected target navigated or closed", as in Chrome.
- The frontend router broadcasts answers to every frontend of a page, so a
  session's identifiers start at 2,000,000,000 (above the developer tools'
  and the MCP server's; the inspector reads them as 32-bit integers).
  Console messages need the page's developer extras: sessions turn them on and
  the last one to end turns them off again (shared preferences, counted).

The calls travel as `debugger.METHOD` (and `runtime.getContexts`) in the
`SidebarActionHaiku` message and the events as `DispatchHistoryEventHaiku`,
as `tabGroups` does, so no IPC message was added. Extensions installed before
this get the `debugger` permission at their next start (the browser passes
every manifest permission the engine supports); the install prompt describes
it as "Control pages in tabs: read and change them, click and type in them".

## More of the protocol (4 Dec 2026, #397)

What extensions beyond Claude use, in the order #397 lists it. Commands
WebKit has nothing for now answer an error (`{code: -32000, message:
"METHOD is not supported in Summit: why"}`) instead of a success that did
nothing; `Emulation.setUserAgentOverride`, `Network.setCacheDisabled` and
`Page.setBypassCSP` are no longer silent no-ops.

- Attaching: the `debugger` permission alone attaches to any web page (as in
  Chrome; host permissions are not needed), `about:blank`, the extension's
  own pages and its own background page (`{targetId: "background-ID"}`);
  `file:` pages with file access; other extensions' pages are refused with
  Chrome's message. The install prompt's warning is unchanged.
- Since #444: not the extension galleries (Chrome Web Store,
  addons.mozilla.org), nor `file:` pages in the profile's folder (Summit's
  own History, start and other pages, its data). The rule is checked again
  for every page the tab goes to (start and commit of a main-frame load): a
  session whose tab goes where it may not ends with `onDetach`
  `target_closed`. While a session is attached the tab shows "NAME is
  debugging this tab" in its notice bar with Stop (`onDetach`
  `canceled_by_user`) (EXTENSION_UI `debugger.notice`, NotifyExtensionUIEvent
  `debugger.stop`; Linux and Android do not show it yet).
- `getTargets()`: tabs with `faviconUrl` (the icon the browser shows, as a
  data address) and `extensionId` for extension pages; extensions'
  background pages as `background_page` targets.
- Flat sessions: `Target.setAutoAttach({autoAttach, flatten: true})` reports
  the page's workers as `Target.attachedToTarget {sessionId, targetInfo}`;
  `sendCommand({tabId, sessionId}, ...)` goes to that worker (Runtime,
  Console, Debugger, Network); its events carry `sessionId`.
  `Target.attachToTarget` of the page itself gives a session handled as the
  page. `Target.getTargets`/`getTargetInfo`/`setDiscoverTargets`
  (`targetCreated`/`targetDestroyed`), `activateTarget`, `closeTarget`.
- Full-page screenshots: `Page.getLayoutMetrics` (`cssContentSize`,
  `cssLayoutViewport`, `cssVisualViewport`), `Emulation.setDeviceMetricsOverride`
  (the page laid out at that size; `screenWidth/Height` through
  `Page.setScreenSizeOverride`) and `Page.captureScreenshot` with
  `captureBeyondViewport` or a `clip` outside the view: painted by the page
  (`Page.snapshotRect`) at the device scale, from the top of the page when the
  override is taller than the view.
- Emulation: `setUserAgentOverride` (and `acceptLanguage` as a header),
  `setEmulatedMedia` (`media`, `prefers-color-scheme`,
  `prefers-reduced-motion`...), `setScriptExecutionDisabled`,
  `setTouchEmulationEnabled`, `setGeolocationOverride` (a bootstrap script, also
  run in the loaded document; turning one off takes effect at the next load);
  `setTimezoneOverride`, `setLocaleOverride`, `setCPUThrottlingRate`,
  `setDefaultBackgroundColorOverride` and the like answer errors (an empty
  override, which clears one, is accepted).
- Network: `setCacheDisabled` (`Network.setResourceCachingDisabled`),
  `setExtraHTTPHeaders`, `emulateNetworkConditions` (offline blocks
  requests; throttling is the network session's), `setBlockedURLs` (both
  forms), `getRequestPostData`, `getCookies`/`getAllCookies`/`setCookie(s)`/
  `deleteCookies`/`clearBrowserCookies` (the profile's cookie store; also
  `Storage.*Cookies`), `clearBrowserCache`, `requestWillBeSentExtraInfo`,
  `responseReceivedExtraInfo`, `requestServedFromCache`, WebSocket events.
- Fetch (and the old `Network.setRequestInterception`): on the Web
  Inspector's interception. `Fetch.enable {patterns}` pauses matching
  requests (request stage) or responses (`requestStage: "Response"`) and
  reports `Fetch.requestPaused`; `continueRequest` (url, method, headers,
  postData), `fulfillRequest` (status, headers, body), `failRequest`,
  `continueResponse` at the response stage (`getResponseBody` there answers
  an error: WebKit pauses before the body is read). Summit's own
  developer tools share the interception and answer only what they blocked
  (app `src/core/DevTools.cpp`).
- Page: `printToPDF` (the page printed to a PDF, base64), `captureSnapshot`
  (MHTML), `addScriptToEvaluateOnNewDocument` / `remove...` (bootstrap
  script; `worldName` runs in the page's world), `reload` with
  `scriptToEvaluateOnLoad`, `setDocumentContent`, `stopLoading`,
  `lifecycleEvent`; `createIsolatedWorld` errors (WebKit's inspector cannot
  make worlds).
- DOM: `getBoxModel`, `getContentQuads`, `describeNode`,
  `scrollIntoViewIfNeeded`, `setFileInputFiles` (files read and set as a
  person choosing them would; only with "Allow access to file URLs", else
  `Not allowed`, #444), `getNodeForLocation`, the DOM events; node
  identifiers are backend node identifiers. Overlay highlights;
  `Accessibility.getFullAXTree`/`getPartialAXTree`/`getRootAXNode` from the
  page's accessibility tree. `Input.dispatchTouchEvent` as the mouse's left
  button (the engine has no touch events on air/OS).
- Runtime: `addBinding`/`removeBinding` (`Runtime.bindingCalled`),
  `callFunctionOn`, `awaitPromise`, `getHeapUsage`, `compileScript`;
  Debugger (breakpoints, pause/resume, `evaluateOnCallFrame`, scripts;
  `Debugger.enable` turns on breakpoints and `debugger` statements, which
  JavaScriptCore keeps off until a frontend asks);
  `Profiler.start`/`stop` (a CPU profile from the ScriptProfiler's samples;
  an error on air/OS, whose JavaScriptCore is built without the sampling profiler),
  `HeapProfiler.collectGarbage`, `Performance.getMetrics`. Tracing and
  heap snapshots answer errors.

Checked on the X399 on 4 Dec 2026 (fixtures `debugger` and `debugger-nohost`,
pages served over HTTP): attaching with the `debugger` permission alone; a
full-page screenshot of a 5000 px page (`fullPage`: all five colour bands,
also with a `clip`); Fetch at the request stage (fulfil with a new body,
continue with a header, fail) and the response stage (fulfil,
continue); getTargets' `faviconUrl` and background pages, attaching to the
extension's own background page and the refusal for another's; flat
sessions (`Target.setAutoAttach` reports a page's worker, `Runtime.evaluate`
in it by `sessionId`, its console events carry the `sessionId`;
`Target.attachToTarget` of the page); Emulation (user agent, media and
colour scheme, touch, geolocation, scripts off), cookies, blocked URLs,
offline, POST bodies, the ExtraInfo events; DOM box model, quads,
describeNode, setFileInputFiles, DOM change events after
`getDocument({depth: -1})`; `getFullAXTree`; `printToPDF`; MHTML; touch as
the mouse; `addBinding`; `debugger` statements pausing; Performance
metrics; and the errors for setBypassCSP, setTimezoneOverride, Tracing and
(on air/OS) Profiler. Claude in Chrome's checks (targets, REPL evaluate,
click, type, key, screenshot, dialogs) still pass. A separate air/OS VM check received one
`Debugger.resumed` event after pausing and sending `Debugger.resume`.
WebSocket frame events still need a test with a WebSocket server.

## favicon

`chrome-extension://ID/_favicon/?pageUrl=URL&size=N`, for an extension with
the `favicon` permission (it is not a web-accessible resource, so only the
extension's own pages load it): the scheme handler asks the browser with a
FAVICON browser command (`page_url`, `size`), which answers with the PNG its
tabs show (`FaviconCache::DataURL`); a page without one fails to load, which
extensions answer with their own icon (Claude shows a globe).

## runtime.getContexts

From the UI process's pages of the extension: `BACKGROUND`,
`OFFSCREEN_DOCUMENT`, `POPUP`, `TAB` (with `tabId`/`windowId`), and other
extension views as `SIDE_PANEL` (the sidebar) or `DEVELOPER_TOOLS`; the
filter's lists (`contextTypes`, `tabIds`, `documentUrls`...) and `incognito`
apply. Claude's side panel shows as `sidepanel.html?tabId=N`. Since #390 each
page's frames come from its web process: every frame of the extension is a
context (`frameId` as `sender.frameId`), `documentId` is the document's real
identifier (the one `sender.documentId` and `runtime.getDocumentId()` give),
and a side panel has the `windowId` of the window that shows it.

## Checked (27 Nov 2026, Framework laptop, test copy of 1126 + this engine)

`tests/fixtures/extensions/debugger` (unpacked, `SUMMIT_EXTENSION_DEVELOPER_MODE=1`)
and its `page.html` served over HTTP, driven through the MCP `evaluate` tool
(`extension: "debugger@summit.test"`, `checks.*`): attach/second attach
refused/detach; enables; `Runtime.evaluate` by value, awaited, thrown;
REPL mode (`await slow(5)`, multi-line with declarations, `return 7`,
`await fetch(...).then(...)`, a loop with `await`, object literals); clicks
arrive trusted at the coordinates given; `insertText`, Backspace, Enter and
letters reach the field; PNG, JPEG and clipped screenshots of the shown tab and
of a hidden one; Network/Page/console events across a reload; a navigation to
another site and back with the session kept (events and input still work);
`onDetach` `target_closed` when the tab closed; `getTargets`; the content
script read the page's closed shadow root; `checks.signIn(auth.html)` ended at
`oauth_callback.html?code=42` of the fixture and closed its window;
`checks.dialog()` for confirm (accepted and dismissed), prompt (with text) and
alert gave the opening and closed events, the page got the answer and no dialog
window stayed; REPL values from if/else, try, loops and labelled loops;
`checks.favicon()` gave claude.ai's icon (32x32 PNG) and failed for a site
without one. Claude in Chrome: its service worker
starts (no TypeError, offscreen document created), the toolbar button opens its
side panel ("Log in") and puts the tab in an orange "Claude" group, Log in
opens claude.ai's sign-in, claude.ai sees `chrome.runtime.sendMessage` and the
extension answers its `oauth_redirect` message, and `getContexts` lists the side
panel. Not checked: signing in and running the agent (needs the owner's
claude.ai account).

## Claude's tools run through its own code (27 Nov 2026, later)

Without signing in, the extension's tool implementations
(`assets/ShortcutExecutionService-*.js` exports them: `computer`, `read_page`,
`get_page_text`, `form_input`, `javascript_tool`, `read_console_messages`,
`read_network_requests`, `tabs_context`, `tabs_create`, `resize_window`...)
were imported into one of its pages in the laptop test copy and run against a
tab in its group with a permission manager that allows everything. That found
two more gaps, now fixed:

- `scripting.executeScript({func})` never worked in Summit: the function went
  through `toString()`, which converts only string values, so the page got
  `().apply(null, [])` ("SyntaxError: Unexpected token ')'"). The source now
  comes from `JSValueToStringCopy`, and a frame's `error` is an Error (with
  `message`, as Firefox gives it) rather than a string. `read_page`,
  `get_page_text`, `form_input` and the click-by-reference path all use it.
- `tabs.create({url: "chrome://newtab"})` was refused; `chrome://newtab`,
  `edge://newtab` and `about:newtab` now open the browser's new tab.

Then every tool above answered correctly: the accessibility tree with refs,
page text, clicks by coordinate and by ref (trusted, counted by the page),
typing, Backspace and Return, scrolling (with its screenshot), `form_input`,
`javascript_tool` with `await` and a value from an `if` block, the console
message the script logged, the `fetch` it made, a new tab, a window resize and
screenshots. `navigate` and `find` call Anthropic's API (a site-safety lookup,
a small model), so they need the extension signed in.

A tab restored but never shown since start has a 320x200 view, so tools acting
on it see that viewport until the tab is selected once.


## Signing in (28 Nov 2026)

Signing in from the laptop's own Summit spun on claude.ai's authorize page.
Two causes, both fixed:

- claude.ai tries Claude's extension IDs in turn and took Summit's empty
  answer for a missing ID as success (docs/webextensions-external-messaging.md).
- A POST whose HTTP/2 stream failed could not be sent again: curl had no seek
  callback for request bodies ("Send failed since rewinding of the data
  stream failed"). `CurlRequest` now rewinds its form data
  (`CurlFormDataStream::rewind`, CURLOPT_SEEKFUNCTION); a streamed body still
  cannot be.

## Signed out after every restart (2 Dec 2026, #305)

On the Framework Desktop, Claude in Chrome had been signed in, and after
Summit restarted it showed its sign-in page again: its stored state had
`lastAuthFailureReason: "session_expired"`, its account and organization, and
no tokens. The extension keeps its access and refresh tokens in
`chrome.storage.session`, which a browser empties when it quits (a copy of
the refresh token on disk is behind a server-side flag and
`storage.local.setAccessLevel`). When it needs a token and has none, it signs
in again by itself: `identity.launchWebAuthFlow` with `interactive: false`,
`abortOnLoadForNonInteractive: false` and `timeoutMsForNonInteractive` (up to
30 s) on claude.ai's authorize page with `prompt=none` and the account as
`login_hint`, which, with claude.ai's session cookie, sends a script on the
page to `https://ID.chromiumapp.org/?code=...`. Summit refused every flow
without interaction at once ("User interaction required."), so the extension
stopped with `session_expired` and asked for a sign-in again.

Summit now loads such a page unseen, as Chrome does
(docs/webextensions-identity.md): a page of the profile with its cookies,
not a tab and never shown, that ends the flow when it gets to the redirect
address, and fails with Chrome's messages, word for word, when it does not
(Claude in Chrome tells "the page loaded and nothing happened" from "the page
never loaded" by them).

Checked in a local x86_64 VM (QEMU, CI 20261202.0603 with the new engine) with
a test profile holding Claude in Chrome 1.0.109, its stored state and the
claude.ai cookies. Started without tokens, the extension signed itself in
again within seconds of the start (`Summit sign-in page: loaded claude.ai`,
then `got to the redirect address`): `storage.session` held an access and a
refresh token again, and `lastAuthFailureReason` was cleared.

Two more bugs then kept the side panel from working. Both are fixed:

- **The service worker froze on its first WebSocket.** Once it has tokens,
  the worker opens a WebSocket, and its web process stopped answering.
  `WorkerThreadableWebSocketChannel::Bridge::initialize` posts the creation
  of its main-thread peer to the loader and waits on a semaphore for it. An
  extension's service worker runs on the main thread itself
  (`WorkerMainRunLoop`), so that task could never run. On the main thread
  the bridge now creates the peer at once
  (`ScriptExecutionContext::ensureOnContextThread`). The code it replaces is
  upstream WebKit's.
- **The panel's claude.ai frame could not reach the extension.** The side
  panel shows claude.ai in a frame that talks to the extension with
  `chrome.runtime.sendMessage(ID, ...)` and `connect` (claude.ai is in its
  `externally_connectable`). WebKit took those only from pages in tabs and
  dropped the frame's messages, so the panel said "Can't reach Claude in
  Chrome. Claude in Chrome didn't respond." A page shown in one of the
  extension's own views that is not a tab (its side panel, popup or another
  of its pages) may now message it, without `sender.tab`, as in Chrome
  (`isInViewOfExtensionHaiku` in `WebExtensionContextAPIRuntime.cpp`).

With both fixed, its agent ran end to end on the fixture page. Asked in the
side panel to "Click the Click me button on this page, then tell me what the
page says", Claude used three actions: `find` ("Click me" button), a click
(the page logged `click 120,50 trusted=true`) and a read of the page, then
answered with the page's text. A second request typed "hello" into the text
box and sent the tab to another address with `navigate`. `find` and
`navigate` are the tools that needed the Anthropic API, so they need the
sign-in. In the VM the panel takes about 20 s to show its chat each time it
opens, because it loads the whole claude.ai app and the VM draws in software.

A tab showing one of a Chrome extension's pages (`chrome-extension://`, such
as Claude's `blocked.html`) now comes back with the session. Before, the app
held only `webkit-extension:` tabs until extensions had loaded, so such a tab
failed with "This extension is not available." at start (`src/main.cpp`, now
`IsExtensionPageURL`).

`launchWebAuthFlow` without interaction, with the debugger fixture's
`checks.silentSignIn(page, query, flow, ownPage)` and its `silent.html` (same
VM, final engine; no tab was opened or closed in any of them):

| Page | Options | Answer | Time |
| --- | --- | --- | --- |
| script redirect while loading | defaults | `…chromiumapp.org/cb?code=7` | 53 ms |
| script redirect from the load event | defaults | `…/cb?code=7` | 22 ms |
| script redirect at once, to the extension's own page | defaults | `…/oauth_callback.html?code=7` | 20 ms |
| server redirect (302) | defaults | `…/cb?code=9` | 9 ms |
| server redirect to the extension's own page | defaults | `…/oauth_callback.html?code=9` | 24 ms |
| redirect only with a cookie, cookie set in a tab first | defaults | `…/cb?code=7` | 17 ms |
| same, no cookie | defaults | User interaction required. | 703 ms |
| redirect 500 ms after the load event | defaults | User interaction required. | 267 ms |
| same | `abortOnLoad…: false`, `timeoutMs…: 5000` | `…/cb?code=7` | 1822 ms |
| changes only its `#fragment` after loading | defaults | User interaction required. | 516 ms |
| stays | `abortOnLoad…: false`, `timeoutMs…: 2000` | User interaction required. | 2002 ms |
| HTTP 404 | defaults | Authorization page could not be loaded. | 12 ms |
| refused port | defaults | Authorization page could not be loaded. | 9 ms |
| unknown host | defaults | Authorization page could not be loaded. | 481 ms |
| HTTP 204 | defaults | User interaction required. | 990 ms |
| answers after 10 s | `timeoutMs…: 2000` | Authorization page load timed out. | 2002 ms |

The interactive flow (`checks.signIn`) still answered
`…/oauth_callback.html?code=42`. httpbin.org now answers 403 to
`/redirect-to` with a `chromiumapp.org` address, so the server redirects came
from a small local server that answers 302 to its `?url=`.

While testing, the Framework Desktop ran out of kernel ports about 100 s after
a first test copy started there, and app_server could not start again. The
cause is not known (#347). The rest of the testing was done in the VM.

The Framework Desktop retained 18 WebProcess crash reports timestamped
17:51:26 on 2 December. All identify the installed Summit and WebKit
packages as `20261130.2355`. Each main thread called `debugger()` from
`BApplication::_ReconnectToServer()` with “Can't reconnect to app server!”.
This places the installed browser on the machine alongside the
`20261202.0603` test copy when app_server failed. The reports contain
thread stacks and loaded images. Identifying which team accumulated ports
requires a port inventory from before the failure.

On 7 December, both test copies on the X399 logged direct presentation.
During a 133-second capture at three-second intervals, the system used
385–492 of 4,096 ports in samples with two copies running. After the
copies exited, usage fell to 286. Compared with the earlier idle capture,
all 17 additional ports belonged to `keystore_server` and were named
`tmp_rport0`. Its application keyring access window was open, and 50
messages were queued on its application looper port. On the Framework
Desktop that day, the keystore held one `tmp_rport0` and its looper queue
was empty. For a future capture, `listport` includes the system total,
team IDs, port names and queued-message counts in one snapshot. To keep
the snapshots on an observing machine, run this there with the target's
SSH hostname:

```sh
ssh "$target" 'for n in $(seq 1 60); do date; listport; sleep 3; done' > ports.log
```

### Reply ports left after exit (#347, 16 December)

On the X399, two copies with separate profiles painted animated canvases
directly into different parts of the screen. Each reported 882×546 frames.
We recorded `sysinfo` and `listport` every three seconds, started the
second copy 30 seconds after the first, and watched both together for
about 178 seconds. We set the test to stop above 690 ports or if usage
rose more than 32 above the settled count. The system limit was 4,096.

| Exit path | Used with both copies | Ports held by app_server | Extra cached reply ports held by keystore_server after both exits |
| --- | --- | --- | --- |
| Previous | 534–537 | 18 | 2 |
| With cleanup | 536–539 | 18 | 0 |
| With cleanup and `SUMMIT_DIRECT_PRESENT_BACK=0` | 536–539 | 18 | 0 |

The last run exercised presentation without app_server's copy, as
happens after a failed import. The X399 did not reproduce the AMD
driver's `-4` result or the loss of the direct daemon. Both runs with
cleanup started and finished with 409 ports in use.

The application keyring access window was already open. Each launch
added one `tmp_rport0` to the key store's team. A synchronous
`BMessenger::SendMessage` lends the receiver a reply port while waiting.
If the sender uses `_Exit`, libbe skips normal cleanup and the kernel
still sees the receiver as the owner. Summit now calls libbe's cached
reply port cleanup immediately before `_Exit`. This leaves the global
handler table alone while worker threads finish. Each new port ID
disappeared when its sender quit. The key store retained its original
161 cached port IDs. The pending requests and the decision about the
prompt still belong to the server and user.

To check the exit path without the key store, run this on Haiku from
the repository root. A child sends a synchronous message to a silent
test receiver. The test checks that the reply port changes hands and
compares Summit's exit with a raw `_Exit`.

```sh
private=/boot/system/develop/headers/private
g++ -std=c++23 -Wno-multichar -Isrc -I"$private" -I"$private/app" \
  tests/NativeReplyPortTests.cpp -lbe -o /tmp/NativeReplyPortTests
/tmp/NativeReplyPortTests
```

The measured leak depends on unanswered requests at exit. It does not
explain the Framework Desktop exhausting its ports while the test copy
was still running. The owner of those ports remains unknown. For a
repeat test, record the team IDs of both copies and their helpers.
Start the capture before either launch and stop the test copies if
usage keeps climbing. To save counts without command lines or port
names, run this on the observing machine.

```sh
ssh "$target" 'for n in $(seq 1 100); do listport; sleep 3; done' \
  | awk -f tools/bench/haiku-ports.awk > ports.tsv
```

## On public sites, and a blank first side panel (2 Dec 2026, later)

Checked in the same VM with CI's packages of 6d0c0697 (20261202.0817), the
profile as above. The extension signed itself in at start with no window
(`Summit sign-in page: loaded claude.ai`, then `got to the redirect
address`; both tokens back in `storage.session`), and its agent worked on
public sites:

- On `en.wikipedia.org`, "Use the Wikipedia search box on this page to
  search for WebKit, open the WebKit article, and tell me its first
  sentence": `find` (the search input), a click, typing, Return, then a read
  of the article, and the article's first sentence as the answer. Run again
  from a fresh VM, it used five actions, all of them successful.
- Its JavaScript tool ("Ran page script") answered with the article's
  `document.title`, "Haiku (operating system) - Wikipedia". The script goes
  through `chrome.debugger` as `Runtime.evaluate` with `replMode`,
  `awaitPromise`, `returnByValue` and a timeout, wrapped in the labelled
  block that checks `location.origin`. The debugger fixture's
  `Runtime.evaluate` with the same options gave the same answer on the page.
- `navigate` took the tab to `https://example.com/`.

One bug showed up there: **the side panel stayed blank the first time it
was opened after a start**. Closing and opening it again, or opening it
after the extension had gone idle, worked. About a second after the click,
the extension's web process ended, with no crash report and nothing in
the log, taking its background page and offscreen document with it. It
was not a crash. The network process had asked the UI process to end the
web process for an invalid `CookiesForDOMAsync`: the claude.ai frame in the
panel had called `cookieStore`.

The preferences that the network process checks a web process's messages
against (WebKit's shared preferences for a web process, here the Cookie
Store API's `[EnabledBy]`) are those of the first page in the process. An
extension's pages share one process, through their browsing context group.
Its background page was made without Summit's web page preferences, while
the side panel and the extension's other pages in views got them in
`WebView::initialize`. They differed in 20 of these preferences: the Cookie
Store API, Permissions, Push, WebAuthn, WebGPU, PeerConnection, MediaRecorder,
the file system and more. So the panel's first `cookieStore` call ended
the whole process. (Why a later open worked, in a process started again,
was not looked into further.)

Every page of an extension now gets the preferences Summit gives web pages
(`applyHaikuWebPagePreferences` on Haiku, `applySummitWebPagePreferences` on
Android, in `WebExtensionContext::webViewConfiguration`), as Chrome gives
its extension pages the same web platform. The extension's own settings
still come after them. The UI process now prints `Summit: the network
process refused a message of web process N (...); it is ended` or `Summit:
web process N sent an invalid message (...)` when it ends a process for
this, which nothing showed before. Checked twice from a fresh start: the
panel showed its chat on the first open, the process kept all three pages,
and the agent answered a question about example.com (three actions).
