# Blocking webRequest

Extensions with the `webRequestBlocking` permission can now change requests
from `webRequest` listeners registered with `blocking` (or `asyncBlocking` for
`onAuthRequired`), with Chrome/Firefox MV2 semantics:

| Event | Honoured reply fields |
| --- | --- |
| `onBeforeRequest` | `cancel`, `redirectUrl` (main-frame and subresource loads, also for every redirect hop) |
| `onBeforeSendHeaders` | `cancel`, `requestHeaders` (full replacement) |
| `onHeadersReceived` | `cancel`, `responseHeaders` (full replacement) |
| `onAuthRequired` | `cancel`, `authCredentials` (`blocking` return value, Promise, or `asyncBlocking` callback) |

Status: **syntax-checked only** (every changed unit, the regenerated IPC
receivers and serializers; see "Verification"). Nothing has been linked into a
browser or run. The engine delta is `.cache/webrequest-blocking.patch`.

## Design

```
WebProcess (page)          NetworkProcess                      UIProcess                         WebProcess (extension)
  load ───────────────▶ NetworkResourceLoader
                         phase bit set in NetworkProcess? ──no──▶ load continues (no extra IPC)
                            │ yes
                            ▼
                         ResourceLoadWebRequestDecisionHaiku ─▶ NetworkProcessProxy (validate page/frame/store)
                           (async reply)                          WebExtensionController::decideWebRequestHaiku
                                                                   eligible contexts (webRequestBlocking + host
                                                                   permission + live blocking listener)
                                                                     └─ WebExtensionContext::dispatch… ──▶ DispatchBlockingWebRequestHaiku
                                                                                                            blocking listeners only; value,
                                                                                                            Promise or asyncBlocking callback
                                                                   BlockingTransaction: decode, re-authorize, ◀── Vector<String> JSON replies
                                                                   merge, 20 s timeout
                         apply result ◀──────────────────────── WebExtensionWebRequestGateResultHaiku
```

* **Fast path.** The UI process keeps, per controller, the set of phases that
  have a live blocking listener in an extension holding `webRequestBlocking`,
  and pushes the process-wide union to every network process
  (`NetworkProcess::SetWebRequestBlockingPhasesHaiku`, also sent to network
  processes launched later). `NetworkResourceLoader` only asks the UI process
  when the page has loaded extensions (`pageHasLoadedWebExtensions`) and the
  phase bit is set. Without a blocking listener there is no extra IPC; with one
  (uBlock Origin) each request costs one Network→UI→extension round trip per
  consulted phase. The mask is only a hint: when the UI process finds no live
  blocking listener for a phase it recomputes and republishes the mask.
* **Gate points** (`NetworkResourceLoader.cpp`, `PLATFORM(HAIKU)` only):
  `onBeforeRequest` then `onBeforeSendHeaders` run before the disk/prefetch
  cache lookup or network load in `startRequest`, before cached/synthetic
  redirects restart the load, before a server redirect hop is followed, and
  before `restartNetworkLoad`. `onHeadersReceived` runs at the top of
  `didReceiveResponse` (before the response is observed or delivered).
  `onAuthRequired` runs from `NetworkLoad::didReceiveChallenge` through the new
  `NetworkLoadClient::decideAuthenticationChallengeHaiku` hook, before the
  embedder is asked.
* **Cancel** fails the load with the content-blocker error (as a DNR block
  does). A main-frame cancel therefore shows the blocked-load error page.
* **Redirect** is an internal `307 Internal Redirect` (method and body kept,
  `Non-Authoritative-Reason: WebRequest API`, `Access-Control-Allow-Origin`
  echoed for CORS requests, `no-store`). It goes through the ordinary
  `willSendRedirectedRequest` path, so the WebProcess, navigation policy,
  CORS/mixed-content checks and the redirect limit (20) all apply, and
  `onBeforeRequest` runs again for the new URL. Synthetic redirects are never
  cached.
* **Header replacement** replaces the whole header list (Chrome semantics).
  Replacing `Content-Type` in `onHeadersReceived` also updates the derived MIME
  type and charset.
* **Auth**: `cancel` exposes the 401/407 response (Chrome behaviour);
  credentials are applied with session persistence. At most 3 extension
  credential attempts per load, then the ordinary authentication path takes
  over (prevents loops with wrong credentials).

## IPC (all `ENABLE(WK_WEB_EXTENSIONS) && PLATFORM(HAIKU)`)

| Message | Direction | Notes |
| --- | --- | --- |
| `NetworkProcess::SetWebRequestBlockingPhasesHaiku(uint8_t)` | UI→Network | Bit per phase (0 BeforeRequest … 3 AuthRequired). |
| `NetworkProcessProxy::ResourceLoadWebRequestDecisionHaiku(pageID, phase, ResourceLoadInfo, ResourceRequest, body?, ResourceResponse?, AuthenticationChallenge?) -> (WebExtensionWebRequestGateResultHaiku)` | Network→UI | `MESSAGE_CHECK` on the phase. Page must exist, be open and use this network process' data store; the frame must belong to the page. Every failure replies empty (continue). |
| `WebExtensionContext::Add/RemoveBlockingWebRequestListenerHaiku(frameID, type[, count])` | Web→UI | `isLoadedAndPrivilegedMessage`. Tracked as weak frames, so closed pages drop out automatically. |
| `WebExtensionContextProxy::DispatchBlockingWebRequestHaiku(phase, tab, window, ResourceLoadInfo, request, body?, response?, challenge?, mainFrame?) -> (Vector<String>)` | UI→Web | One JSON `BlockingResponse` per blocking listener, empty for no decision. |

`WebExtensionWebRequestGateResultHaiku` (new `.serialization.in`, appended in
`PlatformHaiku.cmake`) carries `cancel`, `redirectURL?`, `headers?` and
`credentials?`.

## Semantics

* Only extensions with `webRequestBlocking` **and** host permission for the
  request (the same live tab/private-browsing/host checks as observation) may
  block. Eligibility is checked when dispatching and again when each reply
  arrives. `addListener(..., ['blocking'])` without the permission throws, as
  in Chrome; `blocking` with `asyncBlocking`, `asyncBlocking` outside
  `onAuthRequired`, and `blocking` on non-blocking events also throw.
  `extraHeaders` is accepted and ignored (all headers are always exposed).
* **Conflicts** (`WebExtensionWebRequestMergeHaiku`, unit-tested): any cancel
  wins; otherwise the most recently installed extension (native installation
  order from the package registry) wins conflicting modifications; header edits
  are deltas against the headers the listeners saw, so non-conflicting edits of
  different extensions combine, a conflicting delta is dropped whole.
  Extensions without native installation metadata (not installed through
  `ExtensionPackageRegistryHaiku`) only observe.
* **Invalid replies are ignored** (`WebExtensionWebRequestDecisionHaiku`,
  unit-tested; Chromium rules, e.g. `cancel` combined with other keys is
  invalid). A thrown exception, a rejected Promise, `undefined` or `null` means
  no decision.
* **Promises** are accepted from every blocking listener (Firefox); the
  `asyncBlocking` callback is accepted for `onAuthRequired` (Chrome).
* **Timeouts fail open.** The WebProcess stops waiting for unsettled listeners
  after 18 s, the UI process completes the decision after 20 s with whatever
  replies arrived (`webExtensionWebRequestListenerTimeoutHaiku`,
  `webExtensionWebRequestBlockingTimeoutHaiku` in
  `WebExtensionWebRequestGateResultHaiku.h`). A closed extension or network
  connection also completes with an empty result. A load is never held
  indefinitely.
* **Observation is not duplicated.** Blocking listeners are invoked by the
  blocking dispatch; the later observation of the same load and phase skips
  them (bounded per-process record keyed by resource-load id and phase) and
  still reaches non-blocking listeners. When no blocking dispatch happened
  (e.g. a cached response for `onHeadersReceived`), blocking listeners get the
  ordinary observation, without effect.
* Redirect destinations: `http(s)` URLs redirect. A `data:` URL or a resource
  the redirecting extension lists in `web_accessible_resources` (uBlock
  Origin's `redirect=` surrogates: `noop.js`, `google-ima.js`, `1x1.gif`…) is
  served by the network process as a `200` response under the request's own
  URL (#103): the UI process reads the bytes and MIME type
  (`WebExtensionControllerWebRequestBlockingHaiku.cpp`) and returns them in
  the decision; `NetworkResourceLoader::serveWebRequestSurrogateHaiku` answers
  with them (`Access-Control-Allow-Origin` echoed, `no-store`, not offered to
  `onHeadersReceived`). Chrome's internal redirect to the extension URL is not
  observable to scripts either, and a redirect to a `data:` or extension URL
  would fail the WebProcess' redirect checks. Any other destination
  (`about:blank`, a resource that is not web-accessible, another extension's
  URL) is applied as a **cancel**.
* WebSocket connections (#103) pass `onBeforeRequest` with type `websocket`
  before the network process connects
  (`NetworkConnectionToWebProcess::createSocketChannel`): a cancel fails the
  connection as one the server refused (`error`, `close` 1006) and a redirect
  to a `ws:`/`wss:` URL connects there instead. Match patterns treat `ws:` and
  `wss:` URLs as `http:` and `https:` (host permissions and listener filters,
  as in Chrome).

## Limits

* Synchronous XHR is held too (#372); the UI process leaves out listeners in
  the requester's own WebProcess, which is blocked.
* Requests no tab makes (an extension's background page and its own fetches,
  pages that are no tab) are reported with `tabId: -1` (#372); an extension's
  own pages are seen by that extension only.
* Disk-cache hits (#372) send `onBeforeRequest`/`onSendHeaders`/
  `onHeadersReceived`/`onResponseStarted`/`onCompleted` with `fromCache`;
  a blocking `onHeadersReceived` may cancel, redirect or change the cached
  response's headers. Revalidated (304) responses are not offered.
* Not intercepted: service-worker handled fetches, speculative/prefetch
  loads and downloads.
* `redirectUrl` (http(s) only) is honoured from `onHeadersReceived` (both
  families) and `onBeforeSendHeaders` (Firefox packages only); Firefox's
  `upgradeToSecure` too. `cancel: false` may come with other fields.
* Request bodies: up to 16 MiB of in-memory bytes (files count by path only);
  `multipart/form-data` gives `formData` (file fields: the file name).
* On curl builds `onBeforeSendHeaders` sees the `Cookie` (jar), `Host` and
  `Accept-Encoding` headers libcurl adds, and may change or remove them
  (#372). WPE (libsoup) builds do not show them.
* Event pages: a blocking listener registered by a non-persistent background
  page outlives its unloading; the next request wakes it and waits for its
  answer (within the listener timeout; about 270 ms on the X399). A page
  with an inspector session (the Summit MCP page tools keep one until
  `page_detach`) never unloads, so detach before testing this.
* An MV3 service worker's blocking listeners and its `onAuthRequired`
  (`asyncBlocking` with `webRequestAuthProvider`) answer as a background
  page's do. On air/OS x86_64, a request started a fresh worker instance
  after 38 seconds idle. Its blocking listener cancelled the request before
  it reached the server.
* A nonblocking `onHeadersReceived` listener with host access sees the
  HTTP 401 challenge before `onAuthRequired`. The credential provider runs
  once per challenge. If it supplies valid credentials, `onCompleted`
  reports the successful response under the same `requestId`. If it cancels,
  the page receives the 401 and the observer sees its headers only once.
  On the X399, a worker that listened only for response headers restarted
  after 45 seconds idle to receive the challenge. A separate extension
  without host access received no headers.
* When WebCore refuses a direct HTTP or HTTPS request to a restricted port,
  Chrome packages with host access receive `onBeforeRequest`,
  `onBeforeSendHeaders`, `onSendHeaders`, and `onErrorOccurred` with
  `net::ERR_UNSAFE_PORT`. Firefox packages receive no direct-request events.
  For an HTTP redirect to a restricted port, both families see the redirect
  response under the original request ID. Chrome then sees the same failure
  sequence as a direct request. Firefox sees `onResponseStarted` with status
  zero followed by `onErrorOccurred` with `NS_ERROR_NET_ON_RECEIVING_FROM`.
  The port check still prevents a connection.
* A redirect from a blocking listener is observed as in Chrome: `onBeforeRedirect`
  (internal `307`), then the new URL's `onBeforeRequest`…`onCompleted` under the
  same `requestId`.
* WebSockets: observers get `onBeforeRequest`, `onBeforeSendHeaders`,
  `onSendHeaders`, `onHeadersReceived` and `onResponseStarted` (`101`, with the
  handshake's response headers), then `onCompleted`, or `onErrorOccurred`
  (`net::ERR_BLOCKED_BY_CLIENT` for a cancel); a blocking `onBeforeSendHeaders`
  changes the handshake's request headers.
* Pings and `navigator.sendBeacon` are ordinary keep-alive loads of the
  page's `CachedResourceLoader` in this engine (the old `PingLoad` is gone),
  so they pass the same gates as other subresources.
* Firefox's `webRequest.filterResponseData()` (#383; `webRequestBlocking`,
  and in Manifest V3 also `webRequestFilterResponse`, as in Firefox: uBlock
  Origin's MV2 build has no `webRequestFilterResponse`): the network process
  holds the body (`NetworkStreamFilterHaiku.cpp`) and exchanges chunks with
  the extension's WebProcess directly; 1 MiB in flight per filter, `close()`
  ends the page's body, `disconnect()` (or the extension's process going
  away) passes the rest through. Filtered responses bypass the disk cache on
  the way in and lose `Content-Length`. `getSecurityInfo()` answers during a
  blocking `onHeadersReceived` (certificates from the curl chain: subject,
  issuer, validity, SHA-1/SHA-256 fingerprints, `rawDER`; curl keeps the
  chain as PEM, the fingerprints and `rawDER` are of the DER bytes).
* No `handlerBehaviorChanged` cache flush is needed (listeners are consulted
  for every request) and no DNR header constraints are passed to the merge yet.
* Each blocking phase costs one round trip per request while any blocking
  listener exists; Speedometer is unaffected unless a blocking extension is
  installed.

## Decisions for the lead

1. **Non-HTTP(S) redirects are served, not followed** (#103, 23 October
   2026): `data:` URLs and the redirecting extension's web-accessible
   resources become the response itself; anything else is a cancel.
2. **Unregistered contexts do not block** (they lack the immutable
   installation order the conflict rules need).
3. **MV3** manifests may use `webRequestBlocking` (Firefox model; Chrome only
   allows it for policy-installed extensions).
4. **Partial replies on timeout** are applied (e.g. a fast extension's cancel
   still wins over a hung one).

## Test recipe

Fixture: `tests/fixtures/extensions/webrequest-blocking/` (MV2, persistent
background, `webRequest`, `webRequestBlocking`, host permissions for
`http://127.0.0.1/*` and `http://localhost/*`) and its local server.

1. In the guest: `python3 tests/fixtures/extensions/webrequest-blocking/server.py 8765`.
2. Install the fixture folder through the extension manager (**Add
   extension…**, unpacked folder), approving `webRequestBlocking` and the host
   permissions. Installing through the manager gives the context the native
   installation metadata that blocking requires.
3. Open `http://127.0.0.1:8765/`. The page probes each case and fills a table:

| Row | Expected |
| --- | --- |
| plain | `200 plain /plain.txt` |
| cancel (`/wr-block/`) | `blocked` (fetch rejects); the image row also `blocked` |
| redirect (`/wr-redirect/`) | `200 redirected /wr-redirected.html?from=…` |
| promise cancel | `blocked` |
| invalid reply | `200` (the invalid reply is ignored) |
| request header | JSON echo contains `"x-summit-webrequest": "request-header-added"` |
| response header | `response-header-added` |
| auth (`/wr-auth/`) | `200 authorized`, no credential prompt |
| surrogate data: URL (`/wr-surrogate-data/`) | `200 surrogate data` |
| surrogate not web-accessible (`/wr-surrogate-hidden/`) | `blocked` |
| surrogate script (`/wr-surrogate-js/`) | `ran 1 time(s)`: the extension's `noop.js` ran as the page's script |
| websocket allowed (`/ws/echo`) | `open, message hello, close 1000` |
| websocket cancel (`/wr-block/ws`) | `error, close 1006`, and the server never sees the handshake |
| beacons | `ok sent, blocked one stopped` |
| slow (never settles) | `200` after about 20 s (fail open) |

4. Click the main-frame links: `/wr-block/page.html` shows the blocked-load
   error page, `/wr-redirect/page.html` lands on `/wr-redirected.html`,
   `/wr-auth/page.html` loads without a prompt.
5. `http://127.0.0.1:8765/hits` lists the server hits: no `/wr-block/` or
   `/wr-promise-block/` entries may appear (cancelled before the network), and
   `/wr-redirect/` must not appear either (redirected before the network).
6. The extension console (`[wr-fixture]` lines) shows each decision once and a
   `completed`/`error` line per request (non-blocking observers still work).
7. Performance: with the fixture disabled, a Speedometer run must match the
   baseline (no IPC is added); with it enabled, expect one extra round trip per
   request and phase.

## Verification

* `-fsyntax-only` with the real Modern compile flags (scratch overlay first on
  the include path, IPC headers and serializers regenerated into the scratch
  directory) passed for all changed units, the four regenerated message
  receivers, `GeneratedSerializersSharedExtensions.cpp`, and unchanged units
  that include the modified headers (`WebExtensionContext.cpp`,
  `WebExtensionController.cpp`, `WebExtensionControllerWebRequest.cpp`,
  `WebExtensionContextWebRequest.cpp`, `WebExtensionContextAPIEvent.cpp`,
  `WebExtensionContextProxy.cpp`, `NetworkProcess.cpp`).
* The decoder/merge helpers are byte-identical to the previously unit-tested
  candidate (`tests/EngineExtensionWebRequest{Decision,Merge}Tests.cpp`).
* **Not verified:** linking, runtime behaviour, the fixture recipe above,
  performance, and interaction with DNR.
