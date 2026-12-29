# Fraudulent and malicious website warnings

Issues #150 and #435. Summit warns before showing a page that is on a list of phishing
or malware sites, as Safari ("Warn when visiting a fraudulent website"),
Chrome and Firefox (Google Safe Browsing) do.

## What the user sees

- A page on a list is replaced in its tab by a red warning: "Deceptive Website
  Warning" (phishing) or "Dangerous Website Warning" (malware), why, the
  address, and two buttons. **Go Back** (also the toolbar's Back button)
  returns to the page the tab had, which never went away, or the home page in
  a new tab. **Visit This Site Anyway** loads just that address
  until Summit quits. Changing the path, query, scheme or port leaves warnings
  active. A fragment change still counts as the same address.
- Preferences › Security: "Warn about fraudulent and malicious websites" (on
  by default), when the lists were last brought up to date, how many entries
  they have, **Update Now**, and the lists' sources.

## The lists

Summit checks for updates hourly, starting ten seconds after launch when
any list is missing. All three feeds use [signed digests](updates.md#signed-runtime-lists-526).
The release carries the hashes of the publishers’ files. Browsers fetch the
lists directly from their publishers and store only sorted hash prefixes in
the profile’s `SafeBrowsing` folder. Checking an address sends neither the
address nor a prefix of its hash to anyone.

| List | Source | Terms | Size |
|---|---|---|---|
| phishing | [Phishing Army](https://phishing.army/) `phishing_army_blocklist.txt` (domains; aggregates PhishTank, OpenPhish, CERT.PL, urlscan.io and others) | free for personal and individual use, no extra restriction from Phishing Army | ~150,000 domains, 1.1 MB compressed, expires every 4 h |
| phishing URLs | [malware-filter](https://gitlab.com/malware-filter/phishing-filter) `phishing-filter.txt` with page addresses from OpenPhish, IPThreat and PhishTank | [CC BY-SA 4.0 and upstream terms](https://gitlab.com/malware-filter/phishing-filter#license) | about 24,000 distinct page rules on 16 December 2026, every 12 h |
| malware | abuse.ch [URLhaus](https://urlhaus.abuse.ch/) online malware URLs, as [malware-filter](https://gitlab.com/malware-filter/urlhaus-filter) republishes them (`urlhaus-filter-online.txt`, mirror on github.io) | CC0 (URLhaus data) / CC0 + MIT (malware-filter) | ~110,000 addresses and hosts, 1.4 MB compressed, every 12 h |

These direct sources were evaluated on 1 November 2026.

- URLhaus's own downloads (`/downloads/text_online/` and the rest) answer
  410 Gone; its exports now need a free abuse.ch account's Auth-Key
  (`https://urlhaus-api.abuse.ch/v2/files/exports/KEY/…`). A field for a
  user's own key could be added; malware-filter needs none.
- OpenPhish's community feed: its terms allow personal research only and
  forbid "customer protection" and "automation" without written consent.
- PhishTank's `online-valid.csv` still downloads without a key (10 MB), but
  PhishTank asks applications to register a key, and registration has been
  closed for years; Phishing Army already includes it.
- The local page list works without a Google Safe Browsing API key or relay.

## How it works

- `src/core/SafeBrowsing.{h,cpp}` (tested on the host,
  `tests/SafeBrowsingTests.cpp`): Safe Browsing's URL canonicalisation (lower
  case host without port, user or fragment, percent-escapes resolved
  repeatedly, IPv4 addresses in any spelling as four numbers, dot segments and
  repeated slashes gone) and its lookup expressions (the host and its last 5
  to 2 names, times the full path with and without the query and the first 4
  folders). List lines can be hosts, hosts-file lines, addresses or Adblock
  `||host/path^$all` rules. The domain and malware lists use lower-case
  expressions in `phishing.bin` and `malware.bin`. Each entry stores the first
  eight bytes of SHA-256.
- `phishing-urls.bin` uses the same prefix length. A rule must have a path
  beyond the root or a nonempty query. Summit compares the exact canonical
  host and path, preserving case in the path and query. A rule with a query
  requires that query. A rule without one applies to that path with any query.
  For example, a rule for `shared.example/SignIn` also covers
  `shared.example/SignIn?from=mail`. It leaves `shared.example/signin`,
  `shared.example/SignIn/other` and `sub.shared.example/SignIn` alone.
  Wildcards, exceptions and host-only rules in this feed are ignored.
- `src/core/SafeBrowsingUpdater.{h,cpp}` (`tests/SafeBrowsingUpdaterTests.cpp`) keeps the lists, their schedule, the
  switch and the lookup for Windows (#901), whose windows and texts are in `windows/SiteWarnings.cpp`. air/OS
  (`src/ui/SafeBrowsingService`) and Linux (`linux/common/SafeBrowsing`) have their own code for the same.
- `src/core/SafeBrowsingUpdate.h` handles signed updates for all
  ports. A production download with fewer than 1,000 distinct entries
  leaves the last good copy in place. Validators apply only to the first
  publisher and only after successfully loading the corresponding cache.
  `src/ui/SafeBrowsingService.{h,cpp}` supplies the air/OS transport,
  updater thread, `settings.json` and Preferences › Security.
- Where a tab loads an address (`BrowserWindow::LoadIn`, `AskBeforeContact`),
  Summit asks before the engine has it: the engine connects to an address at
  once, before it asks about the navigation. The rule and the order of the
  questions (off the record, dangerous, blocked by a filter list) are
  `src/core/BeforeContact.h`'s. A listed address gets no connection and no
  name lookup, neither typed, restored nor opened by an extension. The first
  page of a start waits at most half a second for the lists kept from last time.
- The engine (`BWebKitSetNavigationCheck`, `B_WEBKIT_HAS_NAVIGATION_CHECK` in
  `WebKitView.h`) asks the browser about every main-frame http(s)
  navigation and each of its server redirects in
  `decidePolicyForNavigationAction`, before the request is made, and (#435)
  every frame's too. A listed one is ignored and the view's target gets
  `B_WEBKIT_NAVIGATION_BLOCKED` ("url", "reason", "source_url", "redirect",
  "frame"); the window shows the warning for a page and a notice for a frame
  (`src/ui/BrowserWindowSafeBrowsing.cpp`).
- Downloads (#435): a download whose address is listed is cancelled when it
  starts, with a notice. Pages, frames and downloads stopped are counted in
  the Privacy Report ("Dangerous sites and downloads stopped").
- Scripts, images, style sheets and XHR go directly to the network process.
  They bypass the browser’s local checks. Checking those requests would
  require moving the lists, updater, exceptions and setting into that
  process. A false positive could silently break a page. Phishing checks
  focus on pages and frames, and payload URLs on navigations and downloads.
  The [look-alike notice](saved-passwords.md) (#423) also works locally.
- With an engine without the check, the window stops a listed page when the
  tab's state first names it (before it commits) and shows the same warning.

## Linux

The same lists, checks and warning (#483, `linux/common/SafeBrowsing.cpp`):

- The lists are downloaded every hour as Summit's own requests
  (`Protections`' `DownloadBlockList`: the generic user agent and
  Preferences' proxy, as the blocker's lists) into
  `~/.local/share/summit/safe-browsing` (`phishing.bin`, `phishing-urls.bin`, `malware.bin`,
  `settings.json`, the same formats as air/OS's).
- `Browser`'s `decide-policy` handler checks every navigation of a page or
  frame, server redirects included, before the request is made. A listed page
  is replaced by the red warning (`SafetyWarningPage`, loaded as the page's
  alternate HTML, so the address field keeps the listed address) with
  **Go Back** (the previous page, or the home page in a new tab) and **Visit
  This Site Anyway** (only this address allowed until Summit quits). Its two links
  (`summit-safety:back` / `:visit`) carry a random token that only the tab
  showing that warning takes; the page has no scripts (its CSP allows none).
  A listed frame is not loaded; a download from a listed address is
  cancelled. The warning page's visit is not recorded in the history.
- Preferences › Privacy › Security (GNOME) and the Protections group (KDE):
  the switch, the lists' state and **Update Now**.
- Stops in normal windows count in the Privacy Report.
- The same test variables as on air/OS (`SUMMIT_SAFE_BROWSING_TEST_URLS`, the
  `_FEED` ones).

## Android

Settings › Security › **Warn about fraudulent and malicious websites**
controls local checks and periodic downloads. The worker in
`browser/SafeBrowsing.kt` reads cached hashes on startup, checks for
updates hourly and retries a failed refresh after 30 minutes. The first
navigation waits only for the cached read. An empty profile has no
coverage until the first lists arrive.

WPE calls `WebPageClient.shouldCancelNavigation` before HTTP(S) loads,
including app loads, redirects, forms, history and subframes. A blocked
frame leaves its parent in place. For a blocked page, a native dialog in
that tab offers **Go Back** and, for a GET, **Visit Anyway**. This allows
one GET of the same address in that tab. Form submissions cannot be
replayed. Summit separately cancels listed downloads before saving them.
Only normal tabs contribute to the Privacy Report.

## Tests

- `SUMMIT_SAFE_BROWSING_TEST_URLS="phishing:http://host/phish/ malware:http://host/x.html"`:
  addresses (or hosts) treated as listed, so the warning can be seen without
  visiting a malicious site. Never load real listed addresses in tests;
  `amiprotected.it` is Phishing Army's harmless test domain.
- Use `--testing` with `SUMMIT_SAFE_BROWSING_PHISHING_FEED`,
  `SUMMIT_SAFE_BROWSING_PHISHING_URLS_FEED` or
  `SUMMIT_SAFE_BROWSING_MALWARE_FEED` to point the updater at local test
  lists. A single valid entry suffices and HTTP is allowed.
- `stderr` says each list update ("safe browsing phishing list updated from …:
  N entries", "unchanged"), each warning and each "visiting … despite".
