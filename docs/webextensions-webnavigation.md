# webNavigation: same-document navigations and new tabs (#106)

Summit used to register `webNavigation.onHistoryStateUpdated`,
`onReferenceFragmentUpdated` and `onCreatedNavigationTarget` without ever firing
them. 1Password listens to `onCreatedNavigationTarget`. Single-page sites
change their address with `history.pushState()`, and extensions that follow
those sites (SponsorBlock, Vimium, many content filters) listen to
`onHistoryStateUpdated`.

| Event | Fired when | Details |
| --- | --- | --- |
| `onReferenceFragmentUpdated` | a frame moves to another fragment of its document: a `#anchor` link, `location.hash`, back/forward between fragments | as `onCommitted`: `tabId`, `frameId`, `parentFrameId`, `url`, `timeStamp` |
| `onHistoryStateUpdated` | `history.pushState()` / `replaceState()`, and back/forward between their entries | the same |
| `onCreatedNavigationTarget` | a page opens a tab or window: `window.open()`, `target="_blank"`, with or without an opener | `sourceTabId`, `sourceFrameId`, `sourceProcessId` (always -1), `tabId`, `url`, `timeStamp` |

`onTabReplaced` is still never fired: Summit does not swap one tab's page for another
(prerendering, instant pages).

## How

- **Permissions (#375).** As in Chrome and Firefox, every webNavigation event,
  `getFrame` and `getAllFrames` need only the `webNavigation` permission, not
  host access to the frame's URL, and frame URLs are always given. The tab
  must still be one the extension may see (private windows).
- **Same-document navigations** are taken from the UI process's
  `WebPageProxy::didSameDocumentNavigationForFrame()` (fragment) and
  `didSameDocumentNavigationForFrameViaJS()` (push, replace, pop), before the
  frame takes its new URL. WebCore reports a pop for every same-document load,
  fragment changes included; a pop that only changes the fragment is followed
  by a fragment report, so it is skipped. The events go through
  `WebExtensionContext::didSameDocumentNavigationForFrameHaiku()`, with the same
  checks as the other webNavigation events.
- **New tabs.** `WebPageProxy::createNewPage()` gives the controller the
  source page, frame and URL of each page it creates. Every context reports
  it just after `tabs.onCreated`, when the browser's tab list first shows the
  page; as in Chrome, that is before the new tab's `onBeforeNavigate`. The
  source tab only has to be one the extension can see (not a private tab it is
  kept out of).

## Details and timing (#375)

- `onDOMContentLoaded` fires when the frame's document has been parsed
  (`FrameLoaderClient::dispatchDidFinishDocumentLoad`, after the page's own
  `DOMContentLoaded` handlers), not at commit.
- Every event and frame object has Chrome's `frameType` (`outermost_frame` /
  `sub_frame`), `documentLifecycle` (always `active`: Summit has no
  prerendering and does not report frames in the back/forward cache),
  `parentDocumentId` (not on same-document events, whose documents the UI
  process does not know) and `processId` (the web process' id).
- `onCommitted` has `transitionType` / `transitionQualifiers` from the frame
  loader: `reload`, `form_submit`, `typed` (the browser's own loads: address
  bar, bookmarks, new tabs; there is no `from_address_bar` since which one is
  not known), `link`, and for frames `auto_subframe` / `manual_subframe` (a
  user's link or form in the frame); qualifiers `client_redirect`,
  `server_redirect`, `forward_back`. Same-document events are `link`, with
  `forward_back` for history traversals.
- `onErrorOccurred.error` is Chrome's `net::ERR_*` name of the failure
  (`net::ERR_ABORTED`, `net::ERR_NAME_NOT_RESOLVED`,
  `net::ERR_CONNECTION_REFUSED`, `net::ERR_BLOCKED_BY_CLIENT`, ...) mapped from
  libcurl's or libsoup's error; Firefox packages (a `gecko` id in the
  manifest) get Firefox's `Error code N` with the matching nsresult.
- `getFrame({documentId})` (Chrome 106) finds the document in the tabs the
  extension may see; `tabId` / `frameId` are optional then and must match.
- URL filters accept `cidrBlocks` (Chrome 123): IPv4 and IPv6 blocks, matched
  when the URL's host is an IP address.

Fixture: `tests/fixtures/extensions/webnavigation-375/` (see its README).

## Test recipe

`tests/fixtures/extensions/webnavigation/` (MV3, `webNavigation`, all URLs).
Serve `site/` over HTTP (`python3 -m http.server 8790` in that folder),
install the extension, open `http://HOST:8790/page.html`, wait 6 seconds,
click both "target" controls, and then open the extension's `log.html`.

| Step | Expected entries |
| --- | --- |
| load | `onBeforeNavigate` … `onCompleted` for `page.html` (frame 0) and `frame.html` (parent 0) |
| the frame's `pushState` | `onHistoryStateUpdated frame.html?pushed`, `parentFrameId` 0 |
| fragment link | `onReferenceFragmentUpdated page.html#one` |
| `pushState` / `replaceState` | `onHistoryStateUpdated page.html?pushed`, then `?replaced` |
| `history.back()` / `forward()` | `onHistoryStateUpdated page.html#one`, then `?replaced` |
| `target="_blank"` link, `window.open()` button | `onCreatedNavigationTarget target.html` (and `target.html?opened`) with the page's tab as `sourceTabId` and `sourceFrameId` 0, then the new tab's load events |

Verified on the X399 (23 Oct, wn106 build 18c07bd): all 25 entries as above,
the frame's identifier the same in its load and `pushState` events.
