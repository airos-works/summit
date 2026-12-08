# Native extension script injection

Manifest V2 `browser.tabs.executeScript` and `chrome.tabs.executeScript` now
execute source code or packaged files in isolated extension worlds inside
existing native browser tabs. No manifest content script or reload is needed.
Omitted, null and undefined tab IDs select the active tab of the current window.

The UI captures frame/document identities, requires existing host or activeTab
grants, and checks access again after document readiness. The `tabs` metadata
grant cannot authorize execution. File/private access remains separate. The
web process revalidates the document path, authorized URL, live extension
controller and isolated-world identity before evaluating ordinary script.
Global declarations persist; last-statement values, resolved promises and thenables return
through the existing structured-clone IPC transport.

Main-frame execution is the default. Frame/document targets, all frames and
embedded blank/srcdoc inheritance are supported. A failed requested root
rejects the call; failed children are omitted and the main result stays first.
Privileged pages and top-level blank documents are rejected.

### Firefox MV2 frame targets

The December audit asked whether `tabs.executeScript` should run in a
`data:` iframe. Firefox 161.0.1 rejected that frame both with and without
`matchAboutBlank`. Granting `<all_urls>` produced the same result. The
switch covers embedded blank and srcdoc documents whose parent the extension
can access. [Firefox API reference](https://developer.mozilla.org/en-US/docs/Mozilla/Add-ons/WebExtensions/API/tabs/executeScript)

A loopback fixture loaded a top document with one `srcdoc` iframe and one
`data:text/html` iframe. A Firefox MV2 extension with the loopback host grant
used `webNavigation.getAllFrames` to find each frame and passed its ID to
`tabs.executeScript` with a packaged file that reads `document.title`.
Firefox, air/OS on the X399, Android on an emulator, and the GNOME and KDE
shells returned these results.

| Target | `matchAboutBlank: false` | `matchAboutBlank: true` |
| --- | --- | --- |
| HTTP top frame | Top document title | Top document title |
| Embedded `srcdoc` frame | Rejected | Srcdoc document title |
| Embedded `data:` frame | Rejected | Rejected |

## Package files in Firefox content scripts

Firefox 161.0.1 allowed an MV2 content script to fetch a text file and import
a JavaScript module from its own package with `browser.runtime.getURL()`.
An MV2 content script could also read its own text file with asynchronous
and synchronous XMLHttpRequest.
These files could stay private to the package. Under MV3, these operations
required a matching `web_accessible_resources` entry. Public files worked
in both versions.

Firefox MV2 content scripts need absolute addresses for `new Request()`,
`fetch()` and `XMLHttpRequest.open()`. The loopback fixture's relative
`./fixture` address produced `TypeError` for Request and fetch and
`SyntaxError` for XMLHttpRequest in Firefox 161. MV3 resolved the address
against the page URL. An MV2 script can explicitly resolve a page address with
`new URL(path, document.baseURI)` or use the page's networking functions.

Firefox MV2 also supplies a `content` object with `fetch`, `XMLHttpRequest`
and `WebSocket`. Its `fetch` uses the page’s permissions. In the same test
it could read the public text file and rejected the private file. Firefox
MV3 leaves `content` undefined. [Firefox content scripts](https://developer.mozilla.org/en-US/docs/Mozilla/Add-ons/WebExtensions/Content_scripts#xhr_and_fetch)

The loopback fixture in `tests/fixtures/extensions/content-script-package-files`
uses `/fixture` and writes its results to the root element’s dataset. Its
`privateText` and `privateModule` fields contain the two packaged values.
The `privateXHR` and `privateSyncXHR` fields match `privateText`, and
`pagePublicXHR` contains the public file read with the page’s constructor.
The `pagePrivate` field records the error from the page-mode fetch.

## Host access in Firefox MV2 content scripts

Summit on air/OS x86_64 and ARM64, Android, GNOME and KDE matched Firefox 161.0.1 in all
20 request cases with access to the destination granted and all 20 with
access denied. The `content-script-host-grants` fixture uses two loopback
origins to check request credentials, redirects, packaged files, and
synchronous and asynchronous XMLHttpRequest. In both runs a manual
redirect returned an `opaqueredirect` response with status zero and an
empty body. With the destination grant denied, synchronous XMLHttpRequest
threw `NetworkError` and its error handler never ran.

A separate run withdrew site access while a request was in flight. The
extension’s fetch rejected with `TypeError` when the response arrived.

## Native verification

On 8 December 2026, air/OS arm64, GNOME and KDE loaded the private text file and
module in the Firefox MV2 content-script world. The MV2 page-mode fetch
could read the public file and rejected the private file. The MV3 fixture
loaded the declared public file and module and rejected both private URLs.

On air/OS x86_64 and arm64, Android, GNOME and KDE, both synchronous and
asynchronous XMLHttpRequest read a private package file from an MV2 content
script. MV3 rejected both reads. Both manifest versions read the file
declared in `web_accessible_resources`.

The full engine and bundle `bundle-zwmpgvis` build with patch
`0ebce0e871f549817c218e0e8a92a4f441408201d46d3aedd2f60e66a6ace206`.
Six suites pass **2,026 native checks**:

| Suite | Native checks | Evidence under `.vm/` |
| --- | ---: | --- |
| Script injection | 523 | `modern-extension-tab-script-f7ad01f83e9b005e55db70d1/result.json` |
| Published Dark Reader | 78 | `modern-darkreader-2f787a410b4545772a98aa5d/result.json` |
| Tab messaging | 294 | `modern-extension-tab-messaging-0a9bbf017cd182d15e79b473/result.json` |
| Messaging lifecycle | 251 | `modern-extension-messaging-lifecycle-a6ae48897e753a268edc8e40/result.json` |
| Programmatic popups | 342 | `modern-extension-open-popup-fe9e7a13ad586eb8a5ce17ed/result.json` |
| Extension access | 538 | `modern-extension-extension-access-910f78013a3b4bc7ce786558/result.json` |

All browsers exit normally, groups drain, crash intervals are clean, and
source/package/bundle hashes match. Aggregate evidence is
`.vm/tabs-execute-script-runtime-validation.json`.

The distributable is `artifacts/modern-browser/bundle-zwmpgvis/`, copied with
matching engine source at host revision `1364589`. Its 399 artifact entries
match their inventory. Copy provenance SHA-256 is
`fcc40a10273a9cf02dd13184ccb989ce03074f55ea9d69bf0dc7733886a474c2`;
the complete WebKit source archive SHA-256 is
`5d3b9e91c512b757c44d37c2b5dc55aa0adbf906e4c6fa798ddcec321dc096e2`.
Validation is `.vm/tab-script-artifact-validation.json`.

The injection suite has **113 unique JavaScript cases**, installed through the
real picker and consent UI after the target documents load. Its four reports
contain 95, 103, 110 and 113 cumulative cases. It verifies code/files, optional
and invalid IDs, callbacks/lastError, promises, exceptions, structured types,
isolated globals, page-observed DOM changes, independent extensions, and
rejection for a tabs-only extension. Frame/blank/srcdoc targeting, partial
all-frame errors, stale documents, closed tabs and pending-promise cancellation
are also exercised.

Controlled resources test actual loading boundaries: a blocked parser permits
start execution while loading; releasing it permits end execution while
interactive; a separately held image keeps explicit/default idle requests
pending until the document is complete.

The unmodified published Dark Reader 4.9.131 package themes a page that was open
before installation. Its native load-success sequence stays unchanged. Real
pointer input to popup Off/On restores the original colors and dark theme
without reloading. Other popup controls remain outside this coverage.

```sh
python3 tools/test-modern-extension-tab-script.py --bundle /path/to/native/bundle
SUMMIT_NATIVE_TMPDIR=/SummitExtensions/summit/tmp \
  python3 tools/test-modern-darkreader.py --bundle /path/to/native/bundle --watch
```

## Remaining compatibility work

Live host revocation, activeTab/file/private execution, unload/removal while
waiting, MV3 exposure and out-of-process iframe ancestors need additional
runtime coverage. The readiness waiter learns host revocation at the UI check
after readiness; it does not immediately cancel a never-ready document solely
on revocation. Remote ancestor IDs may be unavailable in a local frame tree
when site isolation is enabled.

Both namespaces currently await returned promises and thenables. Exact historical Chrome MV2
promise-result behavior remains compatibility work; its original execution
path differs from Firefox's awaited result. The [result compatibility investigation](webextensions-script-results.md)
documents why package origin must be considered alongside namespace spelling.
Structured-clone side data, other Dark Reader controls and restart persistence
also remain unverified. The full browser and Safari/Chrome/Firefox extension
compatibility requirements remain active.

## Thenable follow-up verification

The newer `bundle-o7hhvrm9` builds and links with engine patch
`5922459b937953f3744459c266e3cc5baf5d0240e92ef0c5c171c48fd83db54b`.
Its injection suite passes **129 unique JavaScript cases / 585 native checks**,
including 16 additional thenable cases. Unmodified Dark Reader 4.9.131 passes
its **78 native checks** on the same bundle. Both browsers exit normally,
their process groups drain, all recorded inputs remain unchanged, and complete
crash-log intervals contain no events. These two runs total 663 native checks;
the six-suite table above records the earlier bundle's verification.

Evidence is `.vm/modern-extension-tab-script-b64e8d1a5d86f20693f202da/result.json`
and `.vm/modern-darkreader-438f2446a7514a57d7ea9f89/result.json`.
The expanded fixture reproduces the thenable failure on the earlier bundle
in `.vm/modern-extension-tab-script-51fa45dd4a6aed5ad09a2341/result.json`.

The verified export is `artifacts/modern-browser/bundle-o7hhvrm9/`, including
the matching engine source. [Copy provenance and artifact digests](modern-bundle-copy.md#thenable-script-results)
record the 399-entry inventory check.
