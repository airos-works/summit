# Private windows, zoom, search engines and clearing data

Added 28 September 2026, on top of [browser-ui.md](browser-ui.md) and
[browser-windows.md](browser-windows.md).

![A private window](screenshots/private-window.png)

## What the user sees

### Private windows

- **File › New Private Window** (Shift+Alt+N) opens a window drawn in purple:
  its tabs, toolbar, buttons, bookmarks bar and status line, in both the Haiku
  and the Safari-like look. A **Private** badge (a white mask) ends the
  toolbar, the title reads "… — Summit Private Browsing" (so does the Deskbar)
  and the Window menu adds "(Private)".
- New tabs show a private start page: what Summit forgets and keeps, and a
  search field for the chosen search engine. Home still goes to the home page.
- Every private window shares one private session, as in other browsers. Its
  cookies, cache, local storage, IndexedDB, CacheStorage and service workers
  live only in memory, apart from normal windows (neither can see the other's
  cookies). CacheStorage there is kept for the session too, not only while a
  page of the site is open (#514: the engine's in-memory store lost a cache's
  entries once no page used it).
  When the last private window closes, all of it is gone; the next private
  window starts empty. Video and audio a page plays there are fetched into
  memory, never to disk (#428); normal windows' go to a file in `/tmp` whose
  name is removed as soon as it is made, so nothing is left after a crash.
- **Locking** (#430): Window › Lock Private Windows, or Preferences › History
  and Data › "Lock private and Tor windows" after 1-60 minutes without input
  (`lockPrivateWindows` in `profile.json`, minutes; idle from the system's
  `idle_time()`), hides every private and Tor window, pauses their pages'
  media, closes a picture-in-picture video and gives them a title that names
  nothing ("Summit Private Browsing (locked)") in the Deskbar and window lists.
  They also lock when the screen saver starts ("Also when the screen saver
  starts", on by default, `lockPrivateWindowsOnScreenSaver`; the registrar's
  launch notice for `application/x-vnd.Haiku.screenblanker`), and can close
  instead after 1-24 hours without input ("Close private and Tor windows",
  `closePrivateWindows`, minutes). A small "Private windows locked" window
  offers Unlock or Close Them (ends the sessions). Unlock needs the
  fingerprint reader where air/OS has one with a finger enrolled, or the
  primary password (#420, checked against the vault's Argon2id key) where one
  is set; with neither, Unlock needs nothing: the lock then hides the pages
  from a glance, it is not access control (air/OS has no login password).
  On Windows (#948, `windows/PrivateLock.cpp`) the command is in the ⋯ menu
  while a private window is open, they lock with the screen as well, and
  Unlock asks for Windows Hello or the Windows password.
- Log lines (stderr, and the MCP server's `logs`) name no address of a private
  or Tor page ("(private)", #429), and a crashed private or Tor tab's "Send
  Report" form leaves the site out.
- Private windows record no history (nor history title updates), are never
  reopened with the session, and store no site icons on disk (they show icons
  already known and keep new ones in memory). Recently closed tabs stay in
  that window.
- Zoom levels chosen in a private window last for the private session only;
  saved levels from normal windows do not apply there (#463), as in Safari:
  a site's remembered zoom would tell it the visitor.
- **Stricter protections** (#463): private windows always prevent cross-site
  tracking, protect against fingerprinting and block trackers at least at the
  Standard level, whatever Preferences or an extension says
  (`*InForce(profile, true)`, `GiveCrossSiteSettings(context, profile, 1)`).
  Protections turned down for a site in normal windows (shields down,
  blocker off, cross-site cookies kept, fingerprinting off) stay up in
  private ones; a private window's shield panel starts from the defaults and
  its choices last the session. Of the saved site permissions only refusals
  apply (a site allowed the camera or notifications in normal windows asks
  again); answers given in a private window are forgotten with it. Private
  windows preconnect to nothing while an address is typed.
- Links: the page context menu offers **Open Link in New Private Window**; in
  a private window, "new window" links, pop-ups and Move Tab to New Window stay
  private. File › New Window always opens a normal window.
- Extensions do not run in private windows unless allowed there, one by one,
  in the Extensions window (**Allow in private windows**, added 30 September;
  see [browser-extensions-default.md](browser-extensions-default.md)). New
  tabs they open, and pages opened from outside Summit (command line,
  Tracker), go to the front normal window, or open one.
- Downloads and bookmarks made in a private window are kept. A bookmark
  saved to the regular profile can appear on other devices if you choose
  bookmarks in [Summit Sync](sync.md). Private visits and session data
  stay out of the vault.
- **Off-the-record visits** (#345): one site, in one tab of a normal window,
  in a fresh private session of its own that nothing records and that is
  forgotten when the tab leaves the site or closes. Sites ask for it with
  `Request-OTR: 1` or are on a bundled list; Reload Off the Record starts one
  for any site. See [off-the-record.md](off-the-record.md).

### Zoom

- View › Zoom In (Alt++ or Alt+=), Zoom Out (Alt+-), Actual Size (Alt+0), and
  **Alt with the mouse wheel** over the page (up zooms in). Steps are
  Firefox's: 30, 50, 67, 80, 90, 100, 110, 120, 133, 150, 170, 200, 240, 300,
  400 and 500%.
- While a page is not at 100% its zoom shows in the toolbar, after the address
  field (a pill in the Safari-like look). Clicking it resets the page to 100%.
- Zoom is remembered per site (host without "www.", with its port; one entry
  for local files), in `profile.json` as `siteZoom`. A site opens at its zoom
  in new tabs and after a restart; changing it changes every tab of that site
  in every window; a page on another site returns to that site's zoom.

### Search engine

Edit › Preferences… › General › Search engine: **DuckDuckGo** (default),
**Google** or **Bing**. Text typed in the address field that is not an
address, the private start page's search field and the context menu's
"Search *Engine* for "…"" (which now always searches, even for text that looks
like an address) use it. Saved as `searchEngine` in `profile.json`.

### History and Data (Preferences)

- **History: N pages — Clear History…** asks, then forgets every visited page,
  the History page file written from them, recently closed tabs in every
  window, and the icons of sites that are not bookmarked. (History › Clear
  History… does the same.)
- **Cache: size — Clear Cache** removes WebKit's disk and memory caches at
  once. The size is measured from `<profile>/WebKit/Cache` on a separate thread.
- **Cookies and site data — Clear Cookies and Site Data…** asks, then removes
  cookies, local and session storage, IndexedDB, service worker registrations
  and their caches. It signs you out of websites. **Extensions keep their own
  data**: storage under `webkit-extension:` origins (for example 1Password's
  vault in IndexedDB) is not touched.

## How it works

- `src/main.cpp` creates the private `BWebKitContext` (non-persistent website
  data store, its own process pool) when the first private window opens, gives
  it the download listener, and releases it when the last private window
  closes — after cancelling any of its downloads still running
  (`fRetiredPrivateContexts`). Windows are routed by kind: `FrontNormalWindow()`
  receives command-line pages, Tracker drops and extension commands.
- `BrowserWindow` takes `BrowserWindowOptions::privateBrowsing`; `fPrivate`
  skips `Profile::Visit`, history titles, `SaveSession` and on-disk icons
  (`FaviconCache(…, persistent = false)`). `summit:home` loads
  `<profile>/WebKit/Pages/private.html`, written by `RenderPrivateStartPage`.
- Colours: `SetPrivateWindow()` registers the window; `ChromeColorsFor(view)`
  gives Summit's own views (tabs, buttons, bookmarks bar, zoom button, badge)
  the purple palette, and the window colours the toolbar, address control and
  status line directly.
- Zoom: `src/core/Zoom.*` has the steps, `ZoomKey()` and labels. The window
  owns each tab's zoom (`Tab::pageZoom`, applied with
  `BWebKitView::SetZoomFactor`) and ignores the engine's reports, which can
  predate the latest change. A new tab gets its site's zoom before it loads;
  `ApplySiteZoom` runs when a tab's address changes site. `SharedProfile::
  SetSiteZoom` saves (with the next session save, as a wheel turns through many
  steps) and announces `kZoomChanged` with the site; private windows keep a
  separate map. `ZoomWheelFilter` turns Alt+wheel over a page view into zoom
  steps; it reads the modifier keys from the window's own input messages,
  because wheel messages carry none and `modifiers()` costs an input_server
  round trip per notch (an inactive window still asks).
- Search: `SetSearchEngine()`/`SearchURL()` in `src/core/Address.*`; the
  application sets the engine at startup and inside the profile change, so
  windows already see the new engine when they hear of it.
- Clearing: the application calls the new engine API
  `BWebKitContext::RemoveWebsiteData(types, reply, identifier,
  includeExtensions = false)` (`Source/WebKit/UIProcess/API/haiku/
  WebKitContext.cpp`). Cookies and caches are removed whole; storage types are
  fetched as records, `webkit-extension` origins are dropped from each record,
  and the rest is removed by record. It answers `B_WEBKIT_WEBSITE_DATA_REMOVED`.
  `SharedProfile::ClearHistory` does the history side.
- Two fixes found while testing: the Preferences window is centred over the
  front window by hand, because on the X399's two monitors `CenterIn()` moves a
  still-hidden window to the monitor under the pointer; and extension-page tabs
  of a restored session wait in the application until extensions have loaded
  (they used to fail with "This extension is not available.") and keep their
  places.

## Tests

`build-host/summit_tests` (103 checks) covers the search engines, zoom steps,
labels and site keys, the new profile fields (and their fallbacks for unknown
engines and unusable zoom entries) and the private start page.

On the X399 (bundle `bundle-ztn5nkzi`, engine `SkiaCGMiPGO` with the new API),
driven with `tools/bench/summitctl` (new commands: `newprivatewindow`,
`closewindow`, `zoomin`/`zoomout`/`zoomreset`, `search`, `style`,
`clearhistory`/`clearcache`/`clearsitedata`, `preferences`; `state` and
`windows` report `private` and each tab's zoom) and VNC mouse input, with a
cookie/storage echo server on the LAN (`httpbin.org` and `postman-echo.com`
are on the Public Suffix List, and the curl ports refused their own cookies
until #667; see networking.md):

- a cookie set in a normal window is not seen in a private one and vice versa;
  two private windows share theirs; after the last private window closed a new
  one started with none; the private context's web processes exited; no
  private address reached `profile.json` or the Favicons folder;
- Alt+=, Alt+wheel (active and inactive window), the toolbar indicator and its
  reset, per-site memory across tabs, sites, Back and a restart;
- each search engine from the address field; the Preferences menu;
- Clear Cache (21 MB to 56 KB), Clear History (list and unbookmarked icons),
  Clear Cookies and Site Data: a web page's cookie, localStorage and IndexedDB
  were gone, while a test extension's own localStorage and IndexedDB values
  survived;
- the private look in both interface styles; the private link menu.

`tools/bench/vnc-input.py` gained `shot` (a framebuffer grab over VNC, which,
unlike Haiku's `screenshot`, does not stall app_server) and `wheel --mod`.
The X399 desktop is shared with other sessions: keyboard focus follows
whichever application opened a window last, so these tests send no VNC
keystrokes.

## Not done

- ~~No "Clear recent history" time range; data is cleared for all time.~~ Done
  20 October (#109). Preferences › History and Data has **Clear what was saved
  in:** the last hour, 24 hours, 7 days, 4 weeks or all time, for Clear History,
  Clear Cache and Clear Cookies and Site Data. History forgets the visits of
  that time (a page falls back to its last visit of an earlier day, or goes);
  cookies and caches are removed by their own times
  (`BWebKitContext::RemoveWebsiteDataSince`); site storage (local storage,
  IndexedDB, service workers) keeps no times, so it is removed for the sites the
  history saw in that time, by registrable domain: clear cookies and site data
  before the history of the same time. Extensions' storage is kept.
  On Windows (#1162, `windows/Clearing.cpp`) each of the three buttons asks for
  the range. Cookies and site data go by site, as on Linux and Android (#1007):
  a site first used within the range loses all of it, one used before or kept
  signed in keeps it, and a box beside the ranges clears the sites used before
  too. The cache goes by the time each file was stored.
- **Site data** in the same tab lists the sites that keep data, largest first,
  with their size and a total (`FetchWebsiteDataSizes`); Remove deletes a
  site's data, its cookies included (`RemoveWebsiteDataOfSites`). Extensions'
  own origins are not listed.
- The cookie/site-data size is not shown (it includes extensions' data, which
  is kept).
- ~~Text-only zoom is not offered.~~ Done 20 October: View › Zoom Text Only
  (kept in the profile, `zoomTextOnly`) makes Zoom In and Zoom Out change the
  tab's text size (the engine's text zoom, steps of 10%) instead of the page's;
  it is not remembered per site. Actual Size resets both.
- ~~Private windows cannot allow chosen extensions yet.~~ Done 30 September.

## Cross-site tracking prevention (#141, 1 November 2026)

Safari's protections, using WebKit's own Intelligent Tracking Prevention
rather than a mechanism of Summit's.

### What the user sees

- **Preferences › Privacy › Prevent cross-site tracking**, on by default (in
  `profile.json` as `preventCrossSiteTracking`). Content from another site in
  a page (frames, images, scripts, fetches: "third parties") neither sends nor
  stores its site's cookies, in normal and private windows and in containers.
  Partitioned cookies (CHIPS, #121) still work: they belong to the top-level
  site anyway.
- A cross-site frame can ask with `document.requestStorageAccess()` after a
  click in it, for a site the user has visited and clicked in before (WebKit's
  rule). Summit asks: "Allow comments.example to use cookies and website data
  while you browse news.example?" (Block, Not Now, Allow). Block and Allow are
  remembered for that pair of sites and listed under **Site Permissions** as
  "Cross-site cookies" (*embedded* on *site*), where they can be changed or
  removed; a removed pair asks again. `document.hasStorageAccess()` reports
  the grant.
- **Sites allowed cross-site cookies** (same tab): on these sites' pages,
  third parties keep their cookies, as without the protection. For a sign-in
  that breaks (an embedded login of another site). Typed as a host name or an
  address; kept in `profile.json` as `crossSiteCookieSites`. The engine
  applies an entry to its registrable domain (teams.microsoft.com covers
  microsoft.com's pages).
- **Private windows** remove click-tracking parameters from the addresses
  they open, as Safari's Link Tracking Protection does: `fbclid`, `gclid`,
  `dclid`, `gbraid`, `wbraid`, `msclkid`, `mc_eid`, `igshid`, `twclid`,
  `yclid`, `_hsenc`, `_hsmi`, `oly_enc_id`, `oly_anon_id`, `__s`, `vero_id`,
  `wickedid`, `ttclid`, `li_fat_id`, `s_cid` and `mkt_tok`. Other parameters
  stay.

### How it works

- Engine (`WebViewContextHaiku.cpp`): every store of a context (the profile,
  its containers, private sessions) has WebKit's tracking prevention on
  (`WebsiteDataStore::setTrackingPreventionEnabled`) with
  `ThirdPartyCookieBlockingMode::All`, WebKit's default. The host turns it off
  with `SetSitePermission("cross-site-tracking", "*", 0)`;
  `SUMMIT_TRACKING_PREVENTION=0` forces it off for testing.
- That also runs the rest of ITP, as in Safari: its statistics database
  (`Data/ResourceLoadStatistics/observations.db` under the profile's WebKit
  folder), the 7-day cap on cookies that scripts set, the removal of the
  script-written storage (local storage, IndexedDB, service workers; not
  cookies) of sites the user has not interacted with in the last 30 days of
  browsing, and the removal of all data of sites it classifies as trackers.
  Sites that already had data when ITP first ran are grandfathered for a
  while, and the exception sites below are never cleared.
- The 7-day cap, and the one on how long third parties' responses stay in the
  cache, came from the statistics store's own queue once it had opened its
  database. A page restored at start-up, or open while the network process
  restarted after a crash, could set cookies for their full lifetime before
  that (new profiles on Linux: 12 of 20 starts on GNOME, 12 of 12 on KDE).
  `NetworkSession.cpp` now sets both together with tracking prevention itself,
  on every platform, and removes them when it is turned off; before, they
  stayed until the process ended (#784). Private and Tor windows have no cap,
  as in WebKit: their cookies end with the window.
- WebKit's decision (`NetworkStorageSession::thirdPartyCookieBlockingDecisionForRequest`)
  was computed but ignored by the Curl port: `NetworkStorageSessionCurl.cpp`
  now applies it to `document.cookie` and to raw cookie reads (only
  partitioned cookies when blocked), and `NetworkDataTaskCurl.cpp` to the
  `Cookie` header (partitioned only) and to `Set-Cookie` (only `Partitioned`
  cookies stored when blocked). Web processes leave the decision to the
  network process (`WebCookieJar.cpp`), which knows partitions and
  exceptions.
- Storage access is WebKit's: the network process's ITP store checks the
  request and asks the UI process (`requestStorageAccessConfirm`), which asks
  the host through the site permissions (`SitePermissionsHaiku`, kind
  `storage-access`, the pair "site embedded" as its origin). On Haiku the ITP
  store asks every time instead of reusing its own record of earlier grants,
  so the host's saved answer (which it gives without a prompt) decides, and a
  change in Preferences applies.
- Exceptions are given to the store as its persisted sites
  (`setPersistedSiteURLs`, which ITP also keeps from data removal); the
  network process exempts their pages (`NetworkStorageSession.cpp`, and
  `ResourceLoadStatisticsStore.cpp` so that `requestStorageAccess()` there
  resolves without asking).
- Link tracking protection is WebKit's link decoration filtering hook
  (`WebPage::applyLinkDecorationFilteringWithResult`, a no-op off Cocoa):
  for ephemeral sessions it removes the listed parameters from main-resource
  requests of navigations (typed, clicked, scripted).

## Ad and tracker blocking (#318, 2 December 2026)

Summit's own blocker (EasyList, EasyPrivacy) and its settings in
Preferences › Privacy › Trackers and ads are described in
[content-blocker.md](content-blocker.md).

## Fingerprinting protection (#322, #323, 2 December 2026)

Canvas, WebGL, WebGPU and Web Audio read-back carry a little noise of the
site and session; fonts, processor count, screen, languages, voices, sensors
and WebGL/WebGPU strings are reduced to values every Summit shares; and known
fingerprinting scripts lose those APIs entirely. The switch and the per-site
list are in Preferences › Privacy › Fingerprinting. Details, coverage and
limits: [fingerprinting.md](fingerprinting.md).

## Privacy statistics and the Privacy Report (#342, 2 December 2026)

As Brave's new-tab page and Safari's and Vivaldi's Privacy Report do, Summit
shows what its protections did in the last 30 days.

### What the user sees

- The start page has a card under its picture: "In the last 30 days Summit
  blocked N trackers and M ads, saving about X MB", with links to the
  **Privacy Report** and to **Hide** the card. Preferences › Privacy › "Show
  privacy statistics on the start page" hides or shows it again (profile.json
  `showPrivacyStats`, on by default). Until something is blocked the card
  says that the counts will show there.
- **History › Show Privacy Report** opens `summit:privacy-report`, a built-in
  page like History and Bookmarks (one tab, brought up to date when shown or
  reloaded): trackers and ads blocked (a request blocked by a list of
  EasyPrivacy's kind, or an uncloaked alias, is a tracker; by another, an ad;
  the cookie notice and annoyance lists' blocks are neither and are left
  out), the data saved (an estimate),
  cross-site cookies refused by cross-site tracking prevention, tracking
  parameters removed (only once link tracking protection, #324, has removed
  some), pages upgraded to HTTPS; then the 25 most-seen trackers (on how many
  sites each was blocked, how many requests) and the 25 sites with the most
  trackers.
- Clear History (History menu, Preferences › History and Data with a time
  range, an extension's `history`/`browsingData` removal) removes the counts
  too: a range removes every day it touches, since counts are kept per day.

### What is kept, and where

- Only in the profile, in `privacy-stats.json` beside `profile.json`
  (`core/PrivacyStats.h`, shared with Android). Nothing is sent anywhere.
- Only registrable domains ("google-analytics.com", "bbc.co.uk"): never a
  page's or a request's address, path or query. The application has no public
  suffix list, so `RegistrableDomain()` knows the common two-label suffixes
  (second-level names of country domains such as co.uk, com.au, ne.jp, and
  hosting suffixes such as github.io, cloudfront.net); IP addresses are kept
  whole.
- Not for private windows: only normal windows pass the engine's protection
  events (`B_WEBKIT_PROTECTION_EVENT`) to `RecordForStatistics()`
  (`ui/ProtectionEvents.h`, `ui/PrivacyStatsService.cpp`).
- Per UTC day, for the last 30 days (older days are dropped): trackers and
  ads blocked, the data saved estimate, cross-site cookies refused,
  parameters stripped, HTTPS upgrades, dangerous pages stopped (`dangerousBlocked`), fingerprinting
  attempts (`fingerprinting`: script sites that read three or more fingerprinting surfaces on a page,
  #471, the shield's access ledger; shown once there is one); per blocked registrable domain its
  tracker and ad counts and the sites it was seen on; per site its tracker
  and ad counts. A day keeps at most 5000 domains and 5000 sites (and 2000
  sites per domain); its totals count everything.

```json
{"version": 1, "days": [
  {"day": 20789, "trackers": 41, "ads": 12, "bytesSaved": 1323008,
   "cookiesRefused": 9, "parametersStripped": 0, "httpsUpgrades": 2,
   "blocked": {"doubleclick.net": {"ads": 7, "sites": ["example.com"]},
               "google-analytics.com": {"trackers": 30, "sites": ["example.com", "news.org"]}},
   "sites": {"example.com": {"trackers": 25, "ads": 7}, "news.org": {"trackers": 16, "ads": 5}}}]}
```

`day` is days since 1 January 1970 (UTC). The file is written by a
background thread half a minute after a change, at quit, and at once when
Clear History removes counts (a new file renamed over the old one).

### How events are counted

- `blocked` and `redirected` (a `$redirect` stand-in) count as a tracker or
  an ad as `ContentBlockerService::WhyBlocked(url, list).tracker` says (the
  list that most likely blocked it: privacy lists are trackers, ad lists
  ads); `cloaked` (an alias of a tracker's host, #341) is a tracker, named
  by its CNAME's registrable domain rather than the site's subdomain.
- `cookies` counts a cross-site cookie refused, `https` an HTTPS upgrade,
  `stripped` (once #324 reports it) a parameter removal; `hidden` (cosmetic
  hiding) is not counted.
- The data saved is estimated per blocked request from its type, since a
  blocked response's size is never known: script 30 KB, image 15 KB, media
  300 KB, document and child-document 60 KB, style-sheet 10 KB, font 25 KB,
  anything else (fetch, ping, websocket, other) 2 KB.

### Tests

`tests/PrivacyStatsTests.cpp` (`summit_privacy_stats_tests`): registrable
domains, estimates and formatting, counting, the 30-day window, Clear
History's ranges, the file (and names it drops), the report and the card.

## Built-in pages' Content-Security-Policy (#438, 6 December 2026)

History, Bookmarks, the bookmark queries, Reading List, the Privacy Report,
the private and Tor start pages carry `default-src 'none'; script-src
'nonce-…'` with a new nonce each time they are written (`WithPagePolicy` in
`src/core/InternalPages.cpp`): only their own script runs, so a title or
address that escaped wrongly would still be text. Reading List copies (MHTML)
open sandboxed (no scripts, forms or plug-ins, an origin of their own: the
engine's `DocumentWriter`). A feed's channel link is used only when it is
http(s).

Not done: the pages are still `file://` documents in `<profile>/WebKit/Pages` with
their action token in the file; serving them from a custom scheme with the
token kept in memory (as the reader view and feeds are) remains to do.

## Since Last Visit (17 December 2026)

[Since Last Visit](since-last-visit.md) remembers, only for the pages the
person tracks (the page menu's Track Changes, since 18 December 2026; it was
every page visited before), a 53-bit hash of each paragraph as the page was
when tracked or last kept tracked, in `since-last-visit/` beside the profile,
so a later visit can mark what changed. Other pages are not read: the script
asks whether the page is tracked and stops. The first version's files (every
page visited) are deleted when the folder is first read. No text, title or
page content is kept; the files are not synced and not in the profile's
backup copies. Private, Tor and off-the-record tabs never get the script.
Clearing history (all of it or a time range), a site's history and Forget
This Site stop tracking the pages too; pages not visited for the "Stop
tracking pages not visited for" setting (never, by default) stop being
tracked, and there are at most 20000. Because the page's own
scripts can see the marks (its `CSS.highlights`), the memory is also site
data: clearing cookies and site data (Preferences, on quit, Forget When Closed,
bounce tracking protection, `browsingData.remove`) clears it the same way, and
each container has its own, so it can never outlive or link cookie jars.

## Privacy self-test (#473, 6 December 2026)

`summit:privacy-test` (typed in the address field) checks Summit's own
protections without a third-party test site. Summit starts a test server of
its own on the loopback interface only (`127.0.0.1`, a port the system
chooses, a random path; `src/core/PrivacyTest.{h,cpp}`, on the MCP server's
plumbing with a handler of its own) and serves it as two sites,
`http://127.0.0.1:PORT` and `http://localhost:PORT`. The tab goes through
five pages, top-level on one site and then the other, and ends on a table:

| Check | Protected when |
| --- | --- |
| Global Privacy Control | every request carried `Sec-GPC: 1` and `navigator.globalPrivacyControl` is true |
| Tracking parameters | the navigation to the other site arrived without `fbclid`/`gclid` (`keep=1` stays) |
| Referrer | the other site's page and frame got no path of the first site's page |
| Third-party cookies | the embedded site's frame, image and credentialed fetch sent no cookie it had set as a first party, and its frame read none |
| Storage partitioning | the embedded site's frame saw neither its first-party `localStorage` nor IndexedDB value, and its own page later did not see the frame's |
| Cache partitioning | a cacheable script loaded first-party and then as a third party was fetched twice |
| Fingerprinting | canvas and audio read-back differ between the two sites; WebGL names the generic GPU; no installed font beyond the shared ones is found by width; the processor count is 8 |
| WebRTC | ICE host candidates are mDNS names only |

It also shows what a site sees (time zone, languages, `Accept-Language`,
screen, platform, user agent). A check whose setting is off says so instead
of failing. The page names what it cannot test here: HTTPS upgrades (a
certificate Summit trusts for a test name), requests outside the proxy or
Tor (Tor windows cannot reach a server on this computer, so the page says
so there), HSTS/Alt-Svc/HTTP/3 memory, state left after clearing, bounce
tracking. The test's cookies and storage are removed by its last pages; the
server stops a minute after the run, after ten minutes, or at the next run.

Headless: the MCP tool `privacy_test` (`kind` normal or private) opens it,
waits and returns the checks with `failures` (protections the settings turn
on that did not hold); `tools/privacy-selftest.py --url … --token …` runs it
and exits 1 on a failure. The release job installs both packages in a fresh
stock Haiku R1/beta6 VM snapshot. After the extension handshake it checks the
headers on GET and POST and runs this test in normal and private windows.
`--require-all` requires all twelve default protections to be enabled and
pass in the requested window. An incomplete run also stops publication.
Host tests cover the browser's results (`tests/PrivacyTestTests.cpp`) and
the CI checks (`tests/test_privacy_selftest.py`).

The [optional VM run](../tests/privacy-proxy/README.md#disposable-stock-haiku-vm)
checks HTTPS-First, HSTS, Alt-Svc and actual HTTP/3 requests with temporary
trusted names. It also checks SOCKS5 with local name resolution and verifies
that following a link sends no hyperlink auditing ping.

What the page cannot test runs as a lab kit (`tests/privacy-proxy/README.md`,
#473): `tools/privacy-proxy-probe.py` drives Summit over MCP through probe
pages served behind a recording proxy on another machine (normal, private and
Tor windows, Summit's own requests) and lists every request that went around
the proxy; `tools/privacy-session-probe.py` stores an identifier in every store
(cookies, storage, IndexedDB, CacheStorage, service worker, HTTP cache, ETag,
favicon) and checks that Clear History with site data and cache (the MCP tool
`clear_data`, as Preferences › History and Data) and a new private session
leave none, and that canvas and audio fingerprints are the same within one run
of Summit and different after a restart. They stay outside the browser because
telling a proxied request from a direct one needs a second machine and the
browser machine's own packet capture. On the X399 (11 December 2026) every
store was gone after clearing and in the next private session, and the
fingerprints changed after a restart.

## Summit's own connections: switches and consent (#625, 17 December 2026)

Summit lists the requests it makes by itself, not for a page the user opened
(#417, `src/core/OwnConnections.h`). Since #625 each of them can be switched
off, one master switch turns them all off, and a connection that a later
version adds stays off until the user has answered for it (Helium's
"services" model; the idea only, none of its code).

### What the user sees

- **Preferences › Privacy › Summit's own connections** (air/OS; GNOME and
  KDE the same, see linux.md): "Let Summit make its own connections" (the
  master switch), then each connection with a switch, where it goes, when,
  what stops working when it is off ("Off: …") and the other settings that
  also stop it. The connections the user sets up (secure DNS, Proxy time
  zone, Sync, Tor) have no switch of their own here: their settings are the
  switch, and the master switch leaves them alone.
- With a connection off, what asked for it says so with the way back:
  File › Check for Updates… shows "Summit updates is off in Preferences ›
  Privacy › Summit's own connections." with **Open Preferences**; Extensions
  › Check for Updates says the same in its status line (Linux too); the
  Filter Lists and fraudulent-site status lines show it as their error;
  translating into a language without its model, refreshing a feed and the
  password breach check give the same text where they report errors.
- **Consent.** Every connection carries the services schema version that
  added it (`since`); the profile keeps the version the user accepted. A
  connection newer than that is off and listed as waiting. air/OS shows a
  notice in the first window: "Summit can now connect to X for Y. Until you
  allow it, it stays off." with **Allow**, **Keep Off** and
  **Preferences…**; Preferences shows the same with Allow and Keep Off until
  it is answered. Linux shows the sentence in a notice in the first window
  and the buttons in Preferences. Keep Off turns the connection's switch off
  and accepts the schema, so the question is not asked again.
- **Android** (#694): **Settings › Summit's own connections** has the master
  switch and the switches, for the connections there are on Android
  (`OwnConnections` in `SummitCoreJni.cpp`); a new connection is asked about
  in a dialog when Summit starts, and in Settings until it is answered.

### How it works

- `OwnConnection` has an `id`, `since`, `whenOff`, `hosts` (the host names
  the code contacts for it) and `switchable`. `kOwnConnectionsSchema` is the
  newest `since` (1: every connection existing before #625).
- The profile keeps `"services": {"enabled", "acceptedSchema", "off"}`
  (`Profile::services`, an `OwnConnectionChoices`). A profile written before
  #625 accepted schema 1; a new profile accepts the current schema, and
  the first-run setup (#647, docs/first-run.md) asks first: until it is
  finished `HoldOwnConnections(true)` keeps every switchable connection off
  ("X waits until Summit's first-run setup is finished.").
- The front end gives the profile's choices to `SetOwnConnectionChoices()`
  when it reads the profile, before any sender starts, and after every
  change. Senders ask `OwnConnectionAllowed(id)` before each request:
  `UpdateChecker` (air/OS) and `Browser::checkForUpdates` (Linux); the
  extension updaters of both and `runtime.requestUpdateCheck`;
  `FetchExtensionBlocklist`; `safebrowsing::UpdateRevocations` and
  `UpdateFeed` (both front ends, plus their own loops for the status line);
  `ContentBlockerService::UpdateLists` (air/OS, Linux and Android's shared
  blocker); `LinkPrivacyService` and Linux's `Protections`; the translation
  model downloads of both; BeaconDB location; the captive portal probe; feed
  refreshes of both; the password breach check of both. A refused sender
  keeps what it has (lists, models, versions) and asks again on its next
  round.
- **Endpoint scan** (`tools/test_own_connections.py`, ctest
  `summit_own_connections`, workflow `own-connections.yml` on every push):
  every host the code under `src/`, `linux/` and `android/app/src/main`
  names in an `http(s)://` or `ws(s)://` address must be in a `hosts` list
  of `OwnConnections.h` or in `tools/own-connections-named.txt` (hosts named
  without Summit contacting them by itself: namespaces, credits, links the
  user clicks, search engines asked only with the user's searches, each with
  its reason). Example and test names need no entry. Entries the code no
  longer names fail too, so the list stays short.

### Tests

- `tests/CoreTests.cpp`: ids unique, every switch says what stops; the
  master switch refuses every switchable connection and none of the
  others; one switch; a table with a `since` 2 connection: pending, refused,
  Keep Off and Allow; the process-wide gate; `profile.json` round trip and
  a profile from before #625.
- In the air/OS VM: see the #625 comment (network capture of a fresh
  profile with the master switch off; the notice, Keep Off across restarts).

### Not done

- Android lists the connections in its own settings screen (Kotlin) without
  switches; its senders do not ask the gate yet, except the shared blocker,
  which keeps its default (allowed) there.
- No self-hostable relay for these requests (Helium's services origin): a
  separate issue.

