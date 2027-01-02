# Extensions in Summit

Summit runs Chrome and Firefox extensions (Manifest V2 and V3) and Safari web
extensions on WebKit's WebExtensions implementation, on air/OS, Linux and
Android. The [Windows preview](#windows) installs them from the stores and
from files too, with a smaller set of features. This page lists what
extensions can use on each port. The engine build is described in
[engine/EXTENSIONS.md](../engine/EXTENSIONS.md); the per-topic records are the
`webextensions-*.md` files next to this one.

## Packages and families

- Install from the Chrome Web Store or Firefox Add-ons (the Add to Summit card
  on the store page), or from a `.crx`, `.xpi`, `.zip` or folder (Extensions
  window). CRX3 signatures and Mozilla's signatures are checked. On air/OS,
  a package that neither the Chrome Web Store nor Mozilla signed (a folder, a
  ZIP, a self-signed CRX, an unsigned XPI) installs only with extension
  developer mode on (Preferences › Developer, #443): such a package can carry
  another extension's `key`, and with it its identity. The MCP server's
  `install_extension` counts as a developer install.
- **Safety (#447, air/OS).** Once a day Summit fetches the chrome-mal-ids list
  of malicious extensions (The Privacy Commons Institute, CC BY 4.0;
  `[divergent]` entries left out; `src/core/ExtensionBlocklist.cpp`). A listed
  extension is not installed, and an installed one is turned off with the
  reason shown in the Extensions window; the user may turn it on again, and it
  then stays on. The same happens when the Chrome Web Store's update answer
  marks an extension `_malware` or Mozilla has disabled an add-on; an
  extension its store no longer offers gets a warning.
- **Site access (#446, air/OS).** The Extensions window shows what each
  extension can do in plain words (the riskiest first) and which sites it may
  read and change: when you click it, on specific sites (each removable, for
  ever or for one day) or on all the sites it asks for; its toolbar button's
  menu has the same for the current site. A site it asks for but was not
  given is "on click": using its button, menu item or shortcut there grants
  that tab's site until the tab leaves it, and its content scripts for the
  site run then (`BWebKitContext::SetExtensionHostAccess`). `userScripts`
  has its own switch, off when installed, as in Chrome and Firefox.
- **Updates never widen access.** An update, silent or approved, keeps the
  sites (day grants with their expiry) and switches as the user left them.
  Only permissions and sites that are new in it and were approved are added,
  except `userScripts` (off until switched on) and patterns that overlap a
  site the user had withheld. "All sites" stays all sites when the new version
  words its pattern differently (`ExtensionGrantsForUpdate` in
  `src/core/ExtensionUpdateCheck.cpp`, on air/OS, Linux and Android).
- **Web-accessible resources (#450).** `use_dynamic_url` works: each start (or
  reload) of an extension gives it a random alias host; resources listed with
  `use_dynamic_url` load in pages only through it, and `runtime.getURL()` in
  content scripts returns the alias address for them. A frame opened through
  the alias is redirected to the extension's own address, so it keeps its
  APIs and storage. Probes of resources a page may not load fail exactly like
  probes of extensions that are not installed.
- A package follows the browser it was built for, its *family*: Chrome for a
  Chrome identity (a CRX, or a manifest `key`), Firefox for a Gecko identity or
  a manifest naming one (`browser_specific_settings.gecko`). Where Chrome and
  Firefox answer differently (cookie store ids, bookmark roots,
  `runtime.getPlatformInfo`, `getBrowserInfo`, `onInstalled` reasons, enum
  values, the alarm minimum, the identity redirect address), each package gets
  its own browser's answer. Firefox packages see Firefox 140.
- Firefox extension messages preserve dates, maps, typed arrays and cycles across
  processes. Chrome packages use JSON by default and can opt into structured
  clones with `"message_serialization": "structured_clone"`. Native hosts use JSON.
  On ARM64, the Firefox and opted-in Chrome fixtures round-tripped a cyclic
  object containing a date, map and typed array through both a tab message
  and a port. The default Chrome fixture rejected the cycle and serialized
  the date as a string.
- The `chrome` and `browser` objects are both there; `browser` returns
  promises, `chrome` takes callbacks or returns promises.

## Compatibility mode and Safe Mode

**Compatibility mode** (#628, the shield panel's first row, see
[content-blocker.md](content-blocker.md#compatibility-mode-628)) turns
extensions off for one site, with Summit's own protections. The engine keeps
one list of such sites for the profile (`WebExtensionController::
setExtensionsOffForSiteHaiku`, fed by the `extensions` site policy on
air/OS and by the extension host's `setExtensionsOffForSite` request on
Linux). A site's subdomains are included. For a page of such a site:

- content scripts (manifest and registered, CSS too) are not injected: the
  site is added to every extension's exclude patterns, and extensions are
  told again when the list changes;
- permission checks answer "denied" for the site's addresses
  (`permissionState`, before `activeTab` and granted hosts), so
  `scripting.executeScript`, `insertCSS` and `tabs.executeScript` are
  refused there;
- webRequest events (blocking ones included) are not sent for the site's
  main-frame loads or for any request of its pages;
- declarativeNetRequest rule lists are left out of the site's page loads
  (`updateWebsitePoliciesForNavigation`), so no extension rule blocks or
  redirects its requests.

The extension proxy (`proxy.settings`, `proxy.onRequest`) still applies:
it decides where connections go, not what the page gets. A third-party
frame inside the site keeps its own site's rules (exclusion goes by the
frame's address, as Firefox's quarantined domains do).

**Safe Mode** (#628) starts Summit with every extension off for that run:
hold Shift while Summit starts (air/OS, Windows), or start it with
`--safe-mode` (air/OS, Linux GNOME and KDE, Windows). It opens one new window and does not restore
the last session; that session stays saved as it was. A notice in the window
offers **Restore Last Session** (the saved windows and tabs open beside the
new one) and **Turn Extensions Back On** (they load as at a normal start).
Nothing is changed for the next start: quitting in Safe Mode keeps the saved
session, and extensions load again. Extensions are not turned off in their
settings, so their own data and choices are untouched.

## Namespaces

Generated by `tools/extension-api-coverage/coverage.py table` from the engine's
extension IDL, Chrome's types (chrome-types 0.1.468) and MDN's Firefox data
(browser-compat-data 8.1.12). "Summit members" counts functions, events,
properties, enum objects and constants. "all" means Summit has every member
that browser has; the gaps that remain are listed, with reasons, in
`tools/extension-api-coverage/expected-missing.txt`, which CI keeps true. A
member being present does not mean every port answers it: see the next
sections.

| Namespace | Summit members | Chrome | Firefox |
|---|---|---|---|
| `accessibilityFeatures` | 0 | not in Summit | (none) |
| `action` | 21 | all | all |
| `alarms` | 6 | all | all |
| `bookmarks` | 24 | all | all |
| `browserAction` | 21 | (none) | all |
| `browserSettings` | 116 | (none) | all |
| `browsingData` | 16 | all | all |
| `captivePortal` | 9 | (none) | all |
| `clipboard` | 1 | (none) | all |
| `commands` | 6 | all | all |
| `contentScriptGlobalScope` | 0 | (none) | not in Summit |
| `contentScripts` | 1 | (none) | all |
| `contentSettings` | 92 | all | (none) |
| `contextMenus` | 13 | all | (none) |
| `contextualIdentities` | 11 | (none) | all |
| `cookies` | 9 | all | all but `sameSiteStatus` |
| `debugger` | 8 | all | (none) |
| `declarativeContent` | 11 | all | (none) |
| `declarativeNetRequest` | 35 | all | all |
| `desktopCapture` | 6 | all | (none) |
| `devtools.inspectedWindow` | 6 | all | all |
| `devtools.network` | 3 | all | all |
| `devtools.panels` | 12 | all but `Theme` | all |
| `devtools.performance` | 2 | all | (none) |
| `devtools.recorder` | 3 | all | (none) |
| `dns` | 1 | (none) | all |
| `dom` | 1 | all | (none) |
| `downloads` | 24 | all | all |
| `events` | 0 | (none) | all |
| `extension` | 12 | all but `setUpdateUrlData` | all |
| `extensionTypes` | 6 | all | all |
| `find` | 3 | (none) | all |
| `fontSettings` | 20 | all | (none) |
| `gcm` | 0 | not in Summit | (none) |
| `history` | 10 | all | all |
| `i18n` | 6 | all | all |
| `identity` | 8 | all but `AccountStatus` | all |
| `idle` | 4 | all | all |
| `incognito` | 0 | not in Summit | (none) |
| `instanceID` | 0 | not in Summit | (none) |
| `management` | 17 | all but `createAppShortcut`, `generateAppForLink`, `installReplacementWebApp`, `launchApp`, `setLaunchType` | all |
| `menus` | 13 | (none) | all |
| `mimeHandler` | 0 | not in Summit | (none) |
| `notifications` | 13 | all | all |
| `offscreen` | 4 | all | (none) |
| `omnibox` | 8 | all | all |
| `pageAction` | 21 | (none) | all |
| `pageCapture` | 1 | all | (none) |
| `permissions` | 8 | all | all |
| `pkcs11` | 0 | (none) | not in Summit |
| `power` | 4 | all | (none) |
| `printerProvider` | 0 | not in Summit | (none) |
| `privacy` | 439 | all but `AutofillBlockedType` | all |
| `proxy` | 9 | all | all but `onRequest` |
| `publicSuffix` | 4 | all | all |
| `readingList` | 7 | all | (none) |
| `runtime` | 49 | all | all |
| `scripting` | 9 | all | all |
| `search` | 4 | all | all |
| `sessions` | 13 | all | all |
| `sidePanel` | 17 | all | (none) |
| `sidebarAction` | 17 | (none) | all |
| `storage` | 58 | all | all |
| `system.cpu` | 1 | all | (none) |
| `system.display` | 18 | all | (none) |
| `system.memory` | 1 | all | (none) |
| `system.storage` | 7 | all | (none) |
| `tabCapture` | 5 | all | (none) |
| `tabGroups` | 10 | all | all |
| `tabs` | 62 | all | all |
| `theme` | 4 | (none) | all |
| `topSites` | 1 | all | all |
| `tts` | 9 | all | (none) |
| `ttsEngine` | 0 | not in Summit | (none) |
| `types` | 3 | all | all |
| `userScripts` | 9 | all | all |
| `userScripts_legacy` | 0 | (none) | not in Summit |
| `webAuthenticationProxy` | 0 | not in Summit | (none) |
| `webNavigation` | 13 | all | all |
| `webRequest` | 25 | all | all |
| `windows` | 16 | all | all |

An extension's own page may close its popup, window or tab with
`window.close()` whatever pages of the extension it went through, as in Chrome
(#1078; Bitwarden does after filling in a login). A web page may only when a
script opened it or its history has one entry. Tried on GNOME, KDE and Android.

## Tested store extensions

We installed these versions from their Chrome Web Store pages and opened
all three popups on each desktop below. We checked the login fields with a
test account, counted requests at the server and read the page's background
colour. The table includes the restart tests. The detailed results below
give the controls and counts for each test (#1045).

| Desktop and Summit build | Tested | Bitwarden 2026.11.2 | uBlock Origin Lite 2026.1223.54 | Dark Reader 4.9.138 |
| --- | --- | --- | --- | --- |
| GNOME and KDE, published `0.1.0.git20261225.0911` | 25 Dec 2026 | Filled before and after restart. Save prompt sometimes late. | Blocked all five requests, including on the first page in five restarts per desktop. | Darkened the page and kept settings after restart. Some new tabs stayed light under load. |
| air/OS, development build | 25 Dec 2026 | Filled before and after restart. | Blocked all four requests once ready. The first page in **all five restarts** was unprotected. | Darkened the page and kept settings after restart. Some inline colours needed a reload. |
| Windows 11, published `0.1.822.1` | 26 Dec 2026 | Filled before and after restart. Sign-in had stalled in `0.1.776.1`. | Blocked all four requests once ready. The first page in **four of twelve restarts** was unprotected. Popup had an empty strip. | Darkened the page and kept settings after restart. The first page could briefly appear light. |
| air/OS, published `0.1.0~git20261227.0300-1` | 27 Dec 2026 | Filled both fields before and after restart. | Blocked all four requests once ready. Both restarts let all four through on the first page. | Background changed from light to dark and stayed dark after restart. |
| Haiku R1/beta6, published `0.1.0~git20261227.0300-1` | 27 Dec 2026 | Filled both fields before and after restart. | Blocked all four requests, including on the first page after one restart. | Background changed from light to dark and stayed dark after restart. |

### Published air/OS and Haiku packages, 27 December 2026

In separate virtual machines we checked clean store installs and repeated
the functional tests with a saved store profile and a local Bitwarden test
vault. Summit trusted the vault's test certificate for these runs. Without
extensions the server saw four of five requests on each system. The fifth
host (Google Analytics) failed even in that control, so we excluded it.
On air/OS both later test pages sent zero requests. On Haiku the first
page, the restart and the later page each sent zero. On both systems
Dark Reader changed the article background from RGB (220, 218, 215)
to (24, 26, 27).

These builds predate the startup changes in
[#1314](https://github.com/airos-works/summit/issues/1314).

### Linux, published package `0.1.0.git20261225.0911`, 25 December 2026

Ubuntu 26.04, in a container, once with the GNOME and once with the KDE
browser. The two gave the same results unless a cell says otherwise. The page's
fields were read after each fill.

| Bitwarden 2026.11.2 | GNOME and KDE |
| --- | --- |
| Install from its store page | Yes |
| Popup opens, sign in, saved logins listed | Yes, with a server of one's own on a public address. One on the local network was not tried with this package; the package of 23 December refused the request and Bitwarden showed no error. |
| Fill a saved login from the popup | Yes |
| Menu inside the login field | Yes, it appears and fills |
| Fill by shortcut (Ctrl+Shift+L) or context menu | Yes, both |
| Open the popup by shortcut (Ctrl+Shift+U) | Yes |
| Offer to save a new login | **Mostly**: when the page after the sign-in took a second to load, 22 of 22 times; when it was there at once, 35 of 48 times. The computer was very busy. A missed offer comes as soon as any other page loads, because Bitwarden begins to wait for the end of the loading only after it has asked for the tab. A saved login is in the vault afterwards. |
| After a restart | Signed in, locked; the master password opens it, and popup, shortcut and field menu fill again |

| uBlock Origin Lite 2026.1223.54 | GNOME and KDE |
| --- | --- |
| Install from its store page | Yes |
| Popup opens | Yes |
| Blocks: requests to five listed hosts, counted at the server | Yes, 0 of 5 arrive from about a minute after the installation, on GNOME a little later; 5 of 5 without it |
| Turn it off for one site in its popup, and on again | Yes. Off for the site: 5 of 5 arrive, also after a restart; on again: 0 of 5. The change took from half a minute to more than a minute on a very busy computer and is lost if the popup is closed earlier. |
| After a restart | Yes, 0 of 5 arrive, also from the first page (5 of 5 starts each) |

| Dark Reader 4.9.138 | GNOME and KDE |
| --- | --- |
| Install from its store page | Yes |
| Makes a white page dark | **Mostly**: the background read from the page goes from `rgb(255, 255, 255)` to `rgb(24, 26, 27)`. On a very busy computer some new tabs stayed as they were, because Summit named a new tab to extensions too late: 12 of 272 with fewer than 100 tabs open, 73 of 119 with hundreds. |
| Popup, and change its settings | Yes: Light, Off and On each change the page |
| After a restart | Yes, the chosen settings are kept |

### air/OS, development build, 25 December 2026

A build of main's source with a development engine, not a published package.
x86_64, in a virtual machine without graphics acceleration.

| Bitwarden 2026.11.2 | air/OS |
| --- | --- |
| Install from its store page | Yes |
| Popup opens, sign in, saved logins listed | Yes, with a server of one's own |
| Fill a saved login from the popup | Yes |
| Menu inside the login field | Yes, it appears and fills |
| Fill by shortcut (Command+Shift+L) or context menu | Yes, both |
| Open the popup by shortcut (Command+Shift+U) | Yes, since the correction of the same day; before that Summit took the keys |
| Offer to save a new login | Yes, and it is in the vault afterwards |
| After a restart | Signed in, locked; the master password opens it, and popup, shortcut and field menu fill again |

| uBlock Origin Lite 2026.1223.54 | air/OS |
| --- | --- |
| Install from its store page | Yes |
| Popup opens | Yes |
| Blocks: requests to four listed hosts, counted at the server | Yes, 0 of 4 arrive from about a minute after the installation; 4 of 4 before that and without it |
| Turn it off for one site in its popup, and on again | Yes, each takes effect within about a minute |
| After a restart | **Partly**: the first page is not protected (5 of 5 starts), a second one some seconds later is (#1072) |

| Dark Reader 4.9.138 | air/OS |
| --- | --- |
| Install from its store page | Yes |
| Makes a white page dark | Yes, the background read from the page goes from `rgb(255, 255, 255)` to `rgb(24, 26, 27)` |
| Popup, and change its settings | Yes: Light, Dark, Off and On each change the page. On a page with `style` attributes a part keeps the old colours until it is loaded again; Chromium 149 does the same. |
| After a restart | Yes, the chosen settings are kept |

### Windows, published version 0.1.822.1, 26 December 2026

Windows 11 in a virtual machine that was very slow that day. In 0.1.776.1
Bitwarden's sign-in did not finish.

| Bitwarden 2026.11.2 | Windows |
| --- | --- |
| Install from its store page | Yes |
| Popup opens, sign in, saved logins listed | Yes, with a server of one's own |
| Fill a saved login from the popup | Yes |
| Menu inside the login field | Yes, it appears and fills |
| Fill by shortcut (Ctrl+Shift+L) or context menu | Yes, both |
| Open the popup by shortcut (Ctrl+Shift+Y) | Yes |
| Offer to save a new login | Yes, 7 of 7 times; a saved login is in the vault afterwards |
| After a restart | Signed in, locked; the master password opens it, and popup, shortcut and field menu fill again |

| uBlock Origin Lite 2026.1223.54 | Windows |
| --- | --- |
| Install from its store page | Yes |
| Popup opens | Yes, with an empty strip beside its content (#1279) |
| Blocks: requests to four listed hosts, counted at the server | Yes, 0 of 4 arrive from about a minute after the installation; 4 of 4 before that and without it. Until then a line in the window says that the blocking starts in a moment. |
| Turn it off for one site in its popup, and on again | Yes. Off for the site: 4 of 4 arrive; on again: 0 of 4. The change took about a minute there; in 0.1.776.1 it was lost if the popup was closed earlier, which was not tried again. |
| After a restart | **Mostly**: it blocks again, but on a very busy computer the first page can load before it does: in 8 of 12 starts with these three extensions 0 of 4 arrived, in the other 4 starts 4 of 4 (#1314). The line in the window is there until the blocking works. |

| Dark Reader 4.9.138 | Windows |
| --- | --- |
| Install from its store page | Yes |
| Makes a white page dark | Yes, the background read from the page goes from `rgb(255, 255, 255)` to `rgb(24, 26, 27)`, also in all 19 new tabs that were read |
| Popup, and change its settings | Yes: Light, Dark, Off and On each change the page |
| After a restart | Yes, the chosen settings are kept. The first page can be light until Dark Reader has started, then turns dark by itself. |

## air/OS

Everything in the table works on air/OS, with these limits (each issue's
record says more):

- **Capture.** An extension with the `desktopCapture` permission can ask the
  user to choose a screen or window with `chooseDesktopMedia()`. Its callback
  receives a stream ID that expires after ten seconds and can be used once
  with `getUserMedia()`. If the extension names a target tab, only the
  document selected in that tab can use the ID. Canceling a pending request
  by its numeric ID suppresses its callback.
- Window sharing requires the air/OS window-content API. In the x86_64 QEMU
  test, all 16,384 pixels came from the selected window, both before and
  after another window completely covered it. Hiding the selected window
  made the capture unavailable. Older systems omit the window choice.
  [air/OS window-content API](https://github.com/airos-works/haiku/commit/5da6c97a3b)
- In x86_64 and ARM64 air/OS QEMU, a Manifest V2 background page captured its selected tab
  with both `tabCapture.capture()` and `getMediaStreamId()`. Both streams
  showed the tab’s exact red and green pixels across navigation and ended
  when the tab closed. A Manifest V3 offscreen document captured both a
  Web Audio oscillator and an HTML audio element in the selected tab.
  Changing their frequencies changed the recorded tones. Audio from a
  second tab stayed at least 15 dB below the selected tones. Stopping the
  video track of a combined stream left its audio live.
- For a still image of a tab, use
  `captureVisibleTab` or Firefox’s `captureTab`. For a page archive, use
  `pageCapture.saveAsMHTML`. An unavailable stream ID causes
  `getUserMedia()` to reject the request before opening a device picker.
- **Never-firing events and stubs:** `notifications.onPermissionLevelChanged`
  and `onShowSettings`, `bookmarks.onChildrenReordered`,
  `identity.onSignInChanged`, the `system.storage` attach/detach events and
  `system.display.onDisplayChanged`, and `captivePortal` (Summit does not probe).
  `runtime.restart()` does nothing.
- **Tabs and actions:** The two-argument `tabs.moveInSuccession(tabIds, tabId)`
  linked three tabs in order on x86_64 and arm64. On both architectures, a
  service worker in a subfolder passed a relative path to `action.setIcon`. The toolbar
  displayed the image from the extension root. On both architectures, switching the system
  toolbar from light to dark selected the matching `theme_icons` image even
  with a single-file `default_icon`. Home opened the extension's packaged
  `chrome_settings_overrides.homepage` in the current tab's position. After
  disabling the extension, Home returned to the start page.
- `windows.update({drawAttention: true})` marks an inactive window in its
  title. Focusing the window or passing `false` clears the mark and retains
  the extension’s `titlePreface`. GNOME and KDE show the same indicator.
- A service worker can call `windows.create()` with `setSelfAsOpener` omitted
  or set to `false`. Passing `true` rejects the request because a worker has no
  DOM window. An extension document that opens another page of the same
  extension with `true` becomes that page’s `window.opener`. This also works
  when an iframe makes the call. Omitting the option or passing `false`
  leaves the opener null. Summit rejects requests to carry an opener across
  the private-browsing boundary or into a named container. HTTP and HTTPS
  windows still open with a null opener.
- Extension themes colour the toolbar, address field and tabs. New windows
  inherit the global theme. Passing a window ID to `theme.update` changes
  that window, and `theme.reset(windowId)` restores its inherited colours.
  `theme.getCurrent()` reads the last focused window. Static themes use the
  same colours. A packaged `images.theme_frame` image appears at the top right
  of the tab strip. A window inherits the global image after a scoped reset.
  Additional background layers and gradients are still unsupported.
- **Options pages** open inside the Extensions window unless the manifest
  requests a tab. Reopening the page keeps its document. Firefox MV2
  `browser_style` uses the system fonts and colours.
- **Push.** An installed extension with the approved `notifications` permission
  can use `registration.showNotification()`. On air/OS it can also subscribe
  with `userVisibleOnly: true`. On the X399 and in ARM64 QEMU, the first
  message after the worker went idle woke a new worker and displayed its
  notification. ARM64 builds enable WebSockets in the bundled libcurl so the
  browser can connect to its push service. On both architectures, the same
  subscription received a message after Summit restarted. Disabling
  the extension stopped further notifications.
  A site notification block takes precedence over the manifest grant.
- **declarativeNetRequest:** every action and condition; `regexFilter` has no
  backreferences. The air/OS x86_64 and arm64 fixture checks parser and fetch requests
  on a tab opened immediately after a session rule update
  ([webextensions-dnr-downloads.md](webextensions-dnr-downloads.md)).
  - Static block and allow rules that match host suffixes can share a
    trigger when their priorities and other conditions agree (#1276).
    With match reporting, groups contain at most 128 hosts from one ruleset.
    Summit resolves the request host against the group in declaration order,
    including subdomains at a label boundary. The extension receives the
    original rule and ruleset IDs. Disabled rules stay out of the group.
  - Summit keeps a compiled list without session rules for the next start.
    Changing a site's filtering mode can reuse the compiled rules when the
    exception has priority over the list. See [startup](#pages-wait-for-the-extensions-that-block-1072-1314).
- **webRequest:** Chrome extensions receive `onActionIgnored` when another
  extension wins a conflicting request change. A subframe request carries
  the parent document ID reported by `webNavigation`. A nonblocking
  `onHeadersReceived` listener sees the HTTP 401 challenge before
  `onAuthRequired` answers it. For direct HTTP(S) requests to restricted ports, Chrome
  packages receive request events followed by `net::ERR_UNSAFE_PORT`. Firefox
  packages receive no events for the refused request. Redirects to a
  restricted port keep the original request ID.
- **dns.resolve and held requests (#615).** uBlock Origin asks
  `dns.resolve` for each new host while that host's request waits in
  `onBeforeRequest`. These lookups used to run one at a time, so 20 new hosts
  behind a 25 ms resolver added about half a second to a page. Now:
  - Up to 8 lookups run at once, and calls waiting for the same name and
    flags share one lookup.
  - While a request is held, the network process looks up its own name in
    the request's session, partition and Secure DNS settings, and the request
    reads that answer when the listeners let it go. It is a lookup only and
    never a connection: the listeners may still block the request. On Linux
    the lookup carries the DNS cache key of the request's own SoupSession
    and asks A and AAAA apart, as its connection will, so the request reads
    the answer there too (#622); `rel=dns-prefetch` does the same.
  - That lookup is skipped in Tor, private and (on air/OS) container sessions, through a
    proxy that resolves names, when an extension's `proxy.onRequest` may still
    choose a proxy, with Preferences › Privacy › Preload pages off, and for
    names looked up in the last 30 seconds. It does run for hosts uBlock
    Origin then blocks.
  - Firefox packages get `proxyInfo` in their webRequest details on air/OS
    (`type`, `host`, `port`, `proxyDNS`), so uBlock Origin looks no name up
    for a request whose proxy resolves names. On Linux `proxyInfo` is still
    null.
  - `dns.resolve` still asks the system's resolver, not the session's DNS
    over HTTPS.
- **debugger:** `setBypassCSP`, timezone override, Tracing and the Profiler domain answer
  errors (WebKit has no equivalent).
- **Extension search providers.** On air/OS, Android, GNOME and KDE,
  `chrome_settings_overrides.search_provider` adds an HTTPS GET engine to
  Preferences and `search.get()`. The address bar accepts its keyword.
  On a fresh install, `is_default` asks the user before switching. Disabling
  or removing the selected extension restores the previous built-in engine.
  Search templates support `{searchTerms}` in the path and query string
  and `search_url_get_params`. Providers requiring a POST body are skipped.
- **Action placement.** On air/OS, GNOME and KDE, `browser_action.default_area`
  (MV2) and `action.default_area` (MV3) place a button in the navigation bar
  (`navbar`), extensions menu (`menupanel`), tab strip (`tabstrip`), or
  bookmarks bar (`personaltoolbar`). Summit remembers its placement across
  updates and restarts. The Android browser menu scrolls to reach every
  extension action. On Android, `action.getUserSettings()` reports
  `isOnToolbar: false`.
- **Startup pages.** On air/OS, Android, GNOME and KDE, a normal cold launch
  opens the first HTTP or HTTPS address in `chrome_settings_overrides.startup_pages`.
  The most recently installed enabled extension that loads with a valid page wins.
  The install prompt names the page, and an update that adds or changes it needs
  approval. Opening a link directly keeps the usual link-opening behavior.
  Disabling all startup-page extensions restores the usual startup behavior.
  On air/OS, GNOME, KDE and Android the page opens beside the last session's
  windows or tabs when Preferences reopen them (#978), unless one of the tabs
  is on its site.
- **Private browsing.** A Chrome package declaring `"incognito": "split"`
  starts in regular windows. With **Allow in private tabs** turned on, it
  gets a separate background in the private session. On Android, GNOME and
  KDE, each background saw only its own tabs, windows and cookie store. The
  package pages kept separate DOM storage. On some fresh Android installs, the regular
  page listed no service worker registration even after its worker replied.
  Writes to `chrome.storage.local`, `sync` and `session` were visible in both
  instances. On Android, turning off private access closed the private package tab and
  the regular worker continued running. On all three, a private extension page
  could search both regular and private downloads. The regular page saw only
  regular downloads. On Android, closing the last private tab cleared the private download
  history. After private access was granted again, the new private worker
  saw the regular download. Only that download was in the saved history.
  Opening the toolbar popup in each window reached that window’s worker and
  DOM storage. The regular popup still opened after private access was withdrawn.
  Both instances saw session and dynamic request rules added by either worker.
  After private access was withdrawn, the regular rule still blocked its test
  request. Each instance’s match history listed only its own tab.
  The GNOME and KDE tests also verified that a rule added in a private window
  blocked the requested image there. In x86_64 and ARM64 air/OS QEMU, the regular
  worker saw the default cookie store and four named containers. The
  private worker saw only its private store. Both saw changes to local,
  sync and session storage. The private worker could read the regular
  worker’s request rules. Each worker blocked an image in its own tab
  and saw only its own tabs in its match history. After private access
  was withdrawn, the regular worker retained the shared rules and storage
  values and could see only its regular download. Local Network Access
  refused the private package page’s HTTP fetch to the loopback test server.
  Firefox packages read `not_allowed` from `runtime.getManifest()` for a
  split request and `spanning` when the key is omitted. In Chrome for Testing
  149, the regular and private split backgrounds each saw only their own
  windows. The package pages had separate DOM local storage. Both backgrounds
  shared `chrome.storage.local`, `sync` and `session` values. Both also
  received `storage.onChanged` for writes from either context. In spanning
  mode, one background saw both windows and Chrome refused to open the
  package page in a private tab. Firefox 161 allowed its spanning extension
  to open a packaged page after the user granted private access. [Firefox manifest reference](https://developer.mozilla.org/en-US/docs/Mozilla/Add-ons/WebExtensions/manifest.json/incognito)
  [Chrome manifest reference](https://developer.chrome.com/docs/extensions/reference/manifest/incognito)

  In Summit, an approved Firefox spanning extension can open its own page in
  a private tab. The page reports `extension.inIncognitoContext` as true. Its
  `localStorage` belongs to the private session and its `storage.local`
  belongs to the extension. Revoking access closes the extension’s open private
  package pages. On Android the switch is **Allow in private tabs** in the
  extension’s settings. Chrome spanning package tabs require a regular window.
  On air/OS x86_64 and arm64, Android, GNOME and KDE, the Firefox fixture
  opened a private package page with fresh DOM storage and read the value
  its regular page had saved in `storage.local`. The private page reported
  that service workers were unavailable. On each platform the Chrome
  spanning fixture opened its package page only in the regular window.
- **Website data and tracking prevention.** Clearing cookies and website data
  leaves an extension's service worker running, and what the extension keeps in
  IndexedDB, cache storage and `localStorage` (#1259). Tracking prevention
  leaves them alone too (#1299). It removes the storage of sites without a
  user's touch, for the first time five seconds after a start, and knows sites
  only by name: before, it took an extension's identifier for such a site, so
  every Manifest V3 extension lost its worker and its storage at every start.
  A private session keeps nothing.
- Firefox Manifest V2 packages can register user scripts after the user enables
  **Allow user scripts** and grants access to the matching sites. Closing the
  registering document releases its scripts. See [user scripts](webextensions-userscripts.md).
- Haiku has no global hotkeys for `commands.global`.
- Chrome and Summit ignore the MV3 manifest field `content_security_policy.isolated_world`.
  On Chrome for Testing 149.0.7827.55 and Summit on the X399, a packaged
  content script ran with either `"script-src 'none'"` or an object in that
  field. Chrome supplies its own isolated-world policy. Its manifest parser
  reads `extension_pages` and `sandbox`. [Chromium CSP handler](https://github.com/chromium/chromium/blob/1ecfed947cc73e30a2369bbefef0ed460e74da40/extensions/common/manifest_handlers/csp_info.cc#L377)
- **contentSettings:** javascript, popups, notifications, location, camera and
  microphone, one site per pattern; the other settings answer that Summit has
  no per-site setting for them.
- **Extension settings:** Uninstalling an extension restores the user's font
  and browser settings. Disabling or uninstalling it also restores the user's
  privacy settings. Preferences › Privacy names the
  extension whose value is in force, and the browser asks once before an
  extension turns tracker blocking, fingerprinting protection or cross-site
  tracking prevention off (#449).
- **Not offered:** `webAuthenticationProxy`, `printerProvider`, `gcm` and
  `instanceID`, `ttsEngine`, `accessibilityFeatures`, `pkcs11`, Chrome Apps'
  `management` functions (see `expected-missing.txt`).

On air/OS arm64, moving a tab fired one `tabs.onMoved` event with the old
and new indices. Repeating the move to the same index fired none. The arm64
checks also verified that uninstall restored font size, zoom and privacy
preferences. In network tests, the losing extension received
`webRequest.onActionIgnored`, the subframe's parent document ID matched the
navigation event, and a request woke a stopped MV3 worker in time to block
the load. The debugger fixture received one `Debugger.resumed` event after
resuming a paused tab. Clicking a stylesheet link in the ARM64 DevTools
Styles pane delivered its URL, stylesheet type and zero-based line number
to the extension. Changing the system theme delivered both light and dark
theme events.

## Linux

Same engine, same catalog; the browser's answers are in
`linux/common/Extensions.cpp` ([linux.md](linux.md#extensions)). Tested in a
container on GNOME and KDE (#398). Beyond air/OS's limits:

- **Access asked for later** (`permissions.request()`). After a click in the
  extension's page the browser names the extension and everything it asks for;
  the answer is for all of it, and closing the question means no. An open
  popup of the extension closes for it; on Android it stays below the
  question. What was allowed is listed in the extension's site access and can
  be taken back there. GNOME, KDE and Android need engine requests of their
  own for it (`askPermissions`, `respondPermission`, #1055, #1134).
- On Linux, the XDG ScreenCast portal selects the screen or window. Extensions
  receive a video-only stream. The portal session closes when an unused grant
  expires, private access is revoked for a private grant, or the last track
  ends. In GNOME and KDE, the browser received distinct streams from an
  isolated test portal over PipeWire. All 3,072 pixels matched the selected
  window or screen, with either a stream serial or a node ID. Stopping the
  window at the portal ended its original track and its clone. The separately
  shared screen stayed live.
- Both Linux browsers also used Ubuntu’s XDG desktop portal and its wlroots
  backend to share a 640 × 480 virtual Sway monitor. Declining returned an
  empty ID. After approval, all 768 sampled pixels changed from red to blue
  as the monitor updated. The receiver could use the ID once, and stopping
  the original track left its clone live.
- On GNOME and KDE, tab capture delivered both a Web Audio oscillator and an
  HTML audio element from the selected tab. Both tones changed with playback,
  and a third tone playing in another tab stayed below the test threshold.
  Stopping the video track left audio playing. Closing the selected tab
  ended capture and cleared its entry in `tabCapture.getCapturedTabs()`.
- **Answered:** native messaging (Chrome's, Chromium's and Mozilla's host
  folders), private windows, pinning, moving tabs between windows, `sessions`,
  `browsingData` (no passwords), page downloads in `chrome.downloads` and
  `getFileIcon`, `downloads.setUiOptions`, `proxy.settings` (a proxy script
  or automatic detection is refused with an error, and the proxy stays as it
  was), `management`, the window type and state, and the simple `tabs` additions
  (autoDiscardable, successors, zoom settings, titlePreface, session values),
  and `tabs.print`, `printPreview` and `saveAsPDF(pageSettings)` (the print
  dialog; the Save as PDF dialog, then the status Firefox answers), and tab
  groups (`tabs.group`/`ungroup`, `tabGroups` get, query, update and move,
  their events, and each tab's `groupId`).
- **Refused with an error extensions can catch:** the sidebar and
  `sidePanel`, developer tools pages, `contextualIdentities` (Firefox's
  "containers disabled" error), `tabs.hide`/`show` and split views,
  `commands.openShortcutSettings`, and the browser-answered namespaces of
  #393-#395 (`readingList`, `power`, `system.*`, `fontSettings`,
  `browserSettings`, `contentSettings`). One call of these works:
  `fontSettings.getFontList` gives the names of the desktop's fonts.
- GNOME and KDE apply global and per-window extension colours to the toolbar,
  address field and tab bar. A packaged frame image is drawn behind the tabs.
  Resetting restores the inherited or system appearance.
- `omnibox` commands are accepted. The address bar has no keyword mode.
- On GNOME and KDE, embedded options open inside the Extensions dialog.
  Reopening kept the unsaved form value and the tab count stayed the same.
- **Privacy:** the settings air/OS maps to its preferences read
  `not_controllable`.
- On GNOME and KDE, dismissing a desktop notification fires
  `notifications.onClosed` with `byUser` set to true. Interactive
  `identity.launchWebAuthFlow` returns the URL of the extension callback.
  `tabs.toggleReaderMode` opens an article in Reader view and returns to
  its source on the next call.

### Pages wait for the extensions that block (#1072, #1314)

Summit loads enabled blockers first. Web pages wait while an extension
with blocking rules loads, even if the first page opens later in startup.
After the extension loads, pages wait up to ten seconds for a saved list
or four seconds if the engine cannot report the list's status. Time when
the window cannot process events is excluded from those two intervals.
There is a 30-second limit from the start of loading extensions.
When the engine reports that it needs to compile a list, pages can load
immediately. The window reports the delay and the extension popup shows
“Preparing blocking rules…” while the first list or an update is being made.

The tab shows loading while a page waits, and Stop cancels it. Local pages
and Tor windows skip this wait. Private windows wait only for extensions
allowed there. GNOME, KDE and Windows also wait when a blocker is turned
back on. Windows waits after an installation or update too. See
`summit::PagesWaitForRules` in `src/core/BlockingRules.h`.

On GNOME and KDE each tab that isn't loaded needs a placeholder page before the
first extension loads, so that the extension finds every tab. With hundreds of
tabs that takes seconds. Summit makes them a few milliseconds at a time, the tabs
in front first, so the windows answer meanwhile; the extensions load when the
last one is there (#1311). Not where an extension may choose the first page: the
windows open only after it.

When 100 or more tabs span several windows, Summit opens the last saved
window first and restores the others one at a time. Shared tab strips,
configured startup pages and extensions already running need the original
window order. Saving during restoration preserves windows still to open.
Summit's own blocker counts up to 50 ms per turn of the event loop toward
its two-second wait, with an overall limit of ten seconds.

The Linux test `linux/tests/extension-blocking.py` turns a blocker back on
while 600 tabs are being restored. It also checks all 903 tabs after a
three-window restore and after quitting during it. A local server checks
which requests arrive on the first page and on a site with an exception.
The test checks that a duplicate rule ID is reported, that the next start
reuses the saved refusal and that a change of engine invalidates it.

After an update, the previous list can stay in force until its replacement
is ready if the person's choices still match. Cleanup preserves a list
being prepared for the next start and removes abandoned partial files.

### Extension storage and packages

A lock on an extension database delays the first read on its storage queue.
Writes to that store wait behind the read. If the dynamic rule store is
unavailable, Summit can load the package rules independently and retry
the saved rules. The window reports a failed read or a failed compilation.
Summit puts a corrupt SQLite database aside with a `.damaged` suffix.
A lock, a permissions failure or a full disk leaves the database in place.

Extension archives can expand to 1 GiB, subject to a 200-to-1 aggregate
expansion limit, 10,000 entries and 64 MiB per file. Extraction checks
available space including a 64 MiB reserve before writing the files.

## Android

The Android `desktopCapture` picker requests the screen when the extension
includes `"screen"`. The system consent dialog and a foreground sharing
notification identify the live projection. The stream is video-only.
A window-only request returns no selection. On Android 16, a test extension
declined the system picker and received an empty stream ID. After approval,
it redeemed an ID once with `getUserMedia()`. All 400 sampled pixels changed
from red to blue with the shared activity. A cloned video track stayed live
after the original stopped, and stopping the clone ended capture. Locking
the emulator also stopped frame delivery in the Android service test.

On the Android emulator an MV3 extension obtained a tab video stream after
the user selected its toolbar action. Its offscreen document redeemed the
stream ID once. The first frame matched the red loopback page, then the same
track showed green after navigation. Closing the selected tab ended the
track and cleared `tabCapture.getCapturedTabs()`. A request made before the
user invoked the extension was denied.

The Android audio test captured a Web Audio oscillator and an HTML audio
element from the selected tab. The offscreen receiver measured 440 and
660 Hz, then 550 and 770 Hz after both sources changed. The 1320 Hz tone
playing in another tab stayed at least 15 dB below the selected tones.
In a second run the receiver requested audio and video together. Stopping
the video left the audio live through both tone changes. Closing the source
tab ended the audio track and cleared the active capture list in both runs.

Same engine; the answers are in
`android/app/src/main/java/works/airos/summit/extensions/Extensions.kt`
([android.md](android.md)). On an x86_64 Android emulator, extensions set and
reset zoom, pinned and discarded tabs, restored a closed tab, cleared browsing
data and took control of the proxy. Dismissing an extension notification from
the Android notification shade delivered its ID and `byUser: true`. Moving a
tab delivered one `tabs.onMoved` event with the old and new indices. Repeating
the move at the same index delivered none. Interactive sign-in returned the
extension's redirect URL. For a completed download with no installed viewer,
`downloads.getFileIcon` returned Android's icon for the MIME type.

- **Answered:** zoom, pinning and discarding tabs, `sessions`, `browsingData`,
  `getFileIcon`, `setUiOptions`, `proxy`, notification icons and `onClosed`,
  interactive `launchWebAuthFlow` in a popup window,
  `runtime.getPlatformInfo().os` "android", `gecko_android` shown on install.
- **Refused, the proxy stays as it was:** a proxy script or automatic
  detection in `proxy.settings.set`.
- **Refused:** reader mode (no Reader view), sidebars, tab groups, developer
  tools, containers.
- `windows.update({drawAttention: true})` marks Summit in Android’s recent
  tasks while its window is inactive. Returning to Summit restores the
  original task label and colours.
- Extension themes colour the browser controls. The main window and popup
  windows can have different colours. A scoped reset restores the global theme.
  Packaged frame images appear behind the top toolbar.
- Embedded options open inside the Android Extensions screen. Back returns
  to the list of installed extensions. On the emulator an MV2
  options page used border-box sizing and disabled body text selection by
  default. Opting out of `browser_style` restored both Web defaults.
- **idle:** follows the app's own input and the screen lock; Android gives
  apps no system-wide input.
- Long-press menus display extension icons on submenus and commands. Both
  retain their icons after restarting the app.

## Windows

Open **Manage extensions** with Ctrl+Shift+A in a regular window. The
[Windows guide](windows.md#extensions) covers package review, updates
and the [reading light test](windows.md#testing-extensions).

* The [reading light fixture](../tests/fixtures/extensions/windows-action)
  uses a Manifest V3 background worker, a manifest content script and an
  action with a click listener or a popup. Actions share the **Extensions**
  toolbar menu (Alt+X). A badge appears beside the action's title. A popup
  has its page's size, from 120 × 40 to 800 × 600 (`src/core/ExtensionPopup.h`),
  and follows it; Escape closes it unless its page used the key.
* The fixture exercises `action.onClicked`, `action.setBadgeText`,
  `runtime.getManifest`, `runtime.getPlatformInfo` (`os` is `win`),
  `runtime.sendMessage` and `runtime.onMessage`. It reads and writes
  `storage.local`, observes `storage.onChanged` and checks the sender
  against `tabs.query({active: true})` after a permission change.
* Windows uses the shared WebKit extension engine and Summit's installation
  catalog. Each installation has its own identifier, approved fingerprint
  and stored grants. The browser checks enabled packages before navigating
  regular tabs at startup. Private windows have no extension controller.
* The installer accepts required permissions for `activeTab`, `alarms`,
  `bookmarks`, `clipboardRead`, `clipboardWrite`, `contextMenus` and `menus`,
  `contextualIdentities`, `cookies`, `declarativeNetRequest` (including `Feedback` and `WithHostAccess`),
  `fontSettings`, `history`, `idle`, `nativeMessaging`, `notifications`, `offscreen`,
  `privacy`, `scripting`, `search`, `storage`, `tabs`, `unlimitedStorage`,
  `userScripts`, `webNavigation`, `webRequest`, `webRequestAuthProvider` and
  `webRequestBlocking`. An extension that asks for others is installed too: the
  review and **Package and access** name what Summit for Windows does not have
  yet, and calls that need it are answered with an error. `debugger`, `proxy`,
  `geolocation`, `tabCapture` and `desktopCapture` are not given to it at all
  (`extensionPermissionState()`), nor are local files. It also displays Firefox data collection
  declarations.
  Permission approval alone doesn't implement every method in a namespace.
* The offer on a store's page is `core/StoreOffer` in a script world of its
  own, the download `core/ExtensionStoreDownload`, the search for updates
  `core/ExtensionUpdateCheck`; all three end in the review of
  `core/ExtensionArchiveInstall` (`windows/Extensions.cpp`, #900).
* What extensions ask of the browser is answered in
  `windows/ExtensionCommands.cpp` (#946): tabs and windows (open, close,
  select, load, move, pin, zoom, size and state), bookmarks, history
  and search with the same code as on the other systems
  (`core/ExtensionBrowserData`), and an extension's own pages in tabs.
  Private windows do not exist for them. A tab that is not loaded has a page
  that stands for it (`windows/PlaceholderPages.cpp`, #1312): extensions get
  its address and title and `discarded: true`. The pages are made a few at a
  time while an extension runs, have no process, and become the tab's page when
  it loads. `tabs.discard` is refused, and `windows` does not tell a window's
  place and size.
* `commands`: their keys work in ordinary windows, after Summit's own ones,
  and are changed under **Preferences › Shortcuts › Extension shortcuts**
  (`core/ExtensionShortcut`). Items of `contextMenus` and `menus` stand at
  the end of a page's menu, in a menu of the extension's name when it has
  several.
* `permissions.request` asks the person. What an extension got that way, its
  sites and its programs are listed under **Extensions › Access…**, where each
  can be taken back (`windows/ExtensionAccess.cpp`).
* `userScripts` is off when an extension is installed; **Access…** has the
  switch, as on the other systems.
* `notifications` appear as Windows notifications with the extension's name and
  up to two buttons. `idle` goes by the input of the whole computer and by the
  lock of the session. `fontSettings` only gives the list of fonts; its other
  methods return an error (`windows/ExtensionDesk.cpp`).
* Native messaging: a program registers its manifest as the default value of
  `Software\airOS\Summit\NativeMessagingHosts\<name>`, under
  `HKEY_CURRENT_USER` or `HKEY_LOCAL_MACHINE`. Packages made for Chrome are
  also looked up under `Software\Google\Chrome` and `Software\Chromium`, and
  those for Firefox under `Software\Mozilla` (`NativeMessagingHosts` in each).
  The manifest and the program have to be on a local drive. Summit asks before
  an extension starts a program the first time, and again when the program's
  path changes.
* The panel of an extension (`side_panel`, `sidebar_action`) stands between the
  vertical tabs and the page ([Extension sidebars](webextensions-sidebar.md)).
* Extensions can start, list and cancel downloads. The Windows download manager
  chooses a safe filename and checks the file with Windows Attachment Services.
  It treats a suggested filename as a single name and avoids overwriting files.
* `browsingData` clears cookies, caches, site storage, history or form history.
  Host filters apply to site data without a time range. Passwords and the
  downloads list cannot be cleared by extensions.
* `sessions` lists and restores closed tabs and windows. Extensions can group
  tabs, edit titles and colors, unload eligible background tabs with
  `tabs.discard`, and read the installed extension list with `management`.
  These commands leave private windows and off-the-record tabs out.
* There is no folder import, private access switch or local file access.
  Browser commands without a Windows implementation return an error.
  Treat the namespace table above as a guide to the shared engine. A name
  visible in JavaScript does not guarantee a Windows implementation.

## Checking

- `tools/extension-api-coverage/coverage.py check` (CI) fails when a member
  goes missing or a listed gap is closed without updating the list.
- `tools/extension-api-coverage/probe.py` installs
  `tests/fixtures/extensions/api-surface` into a running Summit over MCP and
  reports what each context (service worker, extension page, offscreen
  document, content script) actually sees, per port.
- A fresh profile hides faults of tracking prevention: it removes nothing until
  the profile's oldest touch or key press in a page is more than an hour old.
  To check that extensions keep running, use a profile that old, and look
  whether the extension's worker still answers 20 seconds after a start.
- The focused fixtures in `tests/fixtures/extensions/` are installed with the
  MCP `install_extension` tool ([mcp.md](mcp.md)).
