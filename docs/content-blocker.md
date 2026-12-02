# Built-in ad and tracker blocker (#318)

Summit blocks trackers and ads by itself, without an extension, from the
first start, in normal and private windows, containers and web apps. It reads
the same filter lists as uBlock Origin and Brave (EasyList, EasyPrivacy and
uBlock Origin's Unbreak list), turns them into WebKit content rule lists (the
format of Safari's content blockers) and has the engine compile them once into
a bytecode file that every web process maps. Requests are matched in the web
process before they leave it: there is no extension and no round trip per
request.

## What the user sees

Preferences › Privacy › **Trackers and ads**:

- **Block trackers and ads**: Off, **Standard** (the default) or Aggressive.
  - *Standard*: the lists' network rules apply to third-party requests only
    (another site's scripts, images, frames, XHR/fetch, WebSockets, pings,
    media, fonts), so a site's own content is never blocked, as in Brave's
    Standard Shields. Element hiding is limited to the rules written for the
    site shown.
  - *Aggressive*: the network rules apply to first-party requests too, and the
    lists' generic element hiding (some 13 600 selectors such as
    `.ad-banner`) applies on every site.
  - *Off*: nothing is blocked; extensions are not affected.
- How many rules are in use, the lists and when they were updated, and
  **Update Now**.
- **Sites where blocking is off**: a list with Add and Remove. A site covers
  its subdomains (`example.com` covers `www.example.com`); pages of these
  sites load everything from their next navigation. The shield button of #319
  will be the quick way to add one.

When uBlock Origin is installed and enabled while the blocker is on, Summit
says once that both are on and offers to turn its own blocker off ("Turn Off
Summit's Blocker" / "Keep Both"). Both work together: a request either blocks.

## How it works

| Part | Where |
| --- | --- |
| Filter list conversion (ABP/uBO syntax to content rule JSON), list catalogue, cache key | `src/core/ContentBlocker.{h,cpp}` (shared with Android) |
| Lists built into Summit | `resources/content-blocker/*.txt`, resources 1001-1003 in `Summit.rdef` |
| Updater, compile/apply, Preferences view | `src/ui/ContentBlockerService.{h,cpp}` |
| Settings | `profile.json`: `contentBlocking` (`off`/`standard`/`aggressive`), `contentBlockingOff` (sites), `contentBlockingNoticeShown` |
| Engine API | `WebKitView.h`: `BWebKitCompileContentRuleList`, `BWebKitLookUpContentRuleList`, `BWebKitSetContentRuleLists`, `BWebKitRemoveContentRuleList`, `B_WEBKIT_CONTENT_RULE_LIST_READY`; site exceptions are `BWebKitContext::SetSitePermission("content-blocker", site, 0)` |
| Engine side | `UIProcess/haiku/ContentBlockerHaiku.{h,cpp}`, hooks in `UIProcess/haiku/WebView.cpp` |

### Conversion

`contentblocker::Convert()` reads the lists and writes content rule lists:

- **summit-network-1, -2** (parts of at most 60 000 blocks, each with every
  exception, since an exception only cancels rules of its own list; the
  `$important` blocks are in the last part): blocks for any site, then `$genericblock` page
  exceptions, then blocks for some sites (`$domain=`), then exceptions
  (`ignore-previous-rules`), then `$important` blocks, then page exceptions
  (`@@||site^$document`). Order matters: an `ignore-previous-rules` cancels
  the rules before it that match the same load, so a `$genericblock`
  exception spares the site's own rules.
- **summit-hiding**: element hiding (`css-display-none`), generic rules first
  so that WebKit compiles those without conditions into one style sheet shared
  by every page, then `$generichide` page exceptions (which also keep that
  style sheet off the page), then rules with sites (`if-domain`), then
  `$elemhide` and `$document` page exceptions.

What is converted: `||host^`, `|`, `^`, `*` and plain patterns; the regular
expressions WebKit's URL filter parser accepts (no alternation, counted
repetition, lookaround or `\b`; `\d` and `\w` become classes); `$third-party`,
`$first-party` and their aliases, every request type (a rule without types
applies to every request but the page itself and pop-ups, as in Adblock Plus;
`resource-type` is always listed, because a rule without it would also block
top-level pages); `$domain=` (`if-domain`/`unless-domain`; entities such as
`google.*` and non-ASCII names cannot be expressed and are dropped);
`$match-case`, `$important`, `$badfilter`, `@@` exceptions; `##`/`#@#` element
hiding with plain CSS selectors (`:has()` is native in WebKit); uBlock
Origin's `!#if` blocks (Summit is none of the environments they name);
hosts-file lines.

What is left out and counted (`content_blocker` MCP tool, log): scriptlets
(`##+js`), procedural selectors (`:has-text()`, `:upward()`...), HTML filters,
`$redirect`/`$redirect-rule` (their point is the stand-in script; blocking
alone breaks what they fix), `$removeparam`, `$csp`, `$header`, `$replace`,
`$denyallow`, `$to`, `$method`, `$specifichide`, `$document` blocks and a
block of everything (`*$third-party`). With the default lists that is
about 2 000 of 220 000 lines. Cosmetic filtering beyond plain selectors,
scriptlets and stand-ins are #321.

One rule WebKit cannot parse fails the whole list, so the converter only
writes regular expressions it built itself or checked against WebKit's
subset; `tests/ContentBlockerTests.cpp` compiles every generated expression of
the real lists and checks the JSON shape. A list that fails to compile all the
same leaves the lists compiled before in use.

### Compiling and applying

`ContentBlockerService` keeps its state in the profile's `ContentBlocker`
folder: `settings.json` (what was compiled from what, list validators),
`Lists/` (downloaded lists) and `Store/` (the compiled lists,
`API::ContentRuleListStore`). At start it looks the compiled lists up
(milliseconds) and applies them before the first page loads; it converts
and compiles again only when the key (`ConversionKey`: level, list texts,
converter version) changed. The network list has no CSS selectors, so the
engine parses it off its main thread (`CSSSelectorsAllowed::No`); only the
hiding list's selectors are checked on the main thread, as WebKit requires.

WebKit parses and compiles a list whole in the browser's process. The
default lists as one network list took 380 MB more at the peak (X399), as
two parts 230 MB, for 11 % more compiled rules. The memory freed after a
compile stays with mimalloc (WebKit's allocator) until something asks it
again, and the compiling thread is idle by then: 240 MB stayed in the
browser's process (300 MB on the Pi). `ContentBlockerHaiku` does not keep
the store between operations (its work queue's thread ends) and calls
`WTF::releaseFastMallocFreeMemory()` three seconds after a compile, which
brings the browser's process back to where it started (+7 MB).

`ContentBlockerHaiku` adds the active lists to every page's
`WebUserContentControllerProxy` when the page is created (before it loads)
and to every live page when they change, and to each process pool's
controller for service workers. Pages of extensions are left alone. The lists
reach the network process too, which applies them to pings and beacons.

A site the user excepted: the main-frame navigation's website policies
disable Summit's lists by identifier (`ContentExtensionEnablement`), which
leaves extensions' lists (declarativeNetRequest) alone.

Each page counts the requests Summit's lists blocked
(`contentRuleListNotification`), reset when a page commits: view diagnostics
`blockedRequests`, MCP `content_blocker` with a tab.

### Updates

Each list is checked when its `! Expires:` says (EasyList: 4 days; at least
daily, at most fortnightly), not before ten minutes after start, with
`If-None-Match`/`If-Modified-Since`, without cookies (curl, outside any page).
A download that does not look like a filter list (an error page, a truncated
file) or fails is not used; the list Summit has stays. Update Now checks all
of them.

## Measurements (2 December 2026)

X399 (Threadripper, 64 GB), air/OS hrev60207+2966, Summit main 170a2d2d
with this change, engine built without PGO (so scores are below the
packages'), lists of 1-2 December 2026. Kit: `ab.py` (Speedometer ABBA,
fresh profile copy per run), `pageload.py`, `memtest.py`, `abptest.py`,
`breakage.py` in the session's kit (`/data3/airos/summit-blocker/kit`).

**Converting and compiling** (once per list update or level change):

| | Standard | Aggressive |
| --- | --- | --- |
| Blocks / exceptions / hiding rules | 109 185 / 2 594 / 10 253 | 109 266 / 2 594 / 23 889 |
| Converting the three lists | 0.9-1.1 s | 0.9-1.0 s |
| Compiling network (one list) / hiding | 6.8-10.7 s / 1.3-1.4 s | 6.8-8.0 s / 1.5-1.7 s |
| Compiled rules (actions and bytecode), one network list | 32.8 MB + 5.3 MB | 33.1 MB + 5.7 MB |
| Files in the store (with WebKit's copy of the JSON) | 60 MB + 7 MB | 58 MB + 9 MB |

As two network parts (what Summit does): 4.0 + 4.2 s and 36.4 MB of
compiled network rules at Standard; the browser's process during the first
compile: 51 MB at the start, 277 MB at the peak, 57 MB afterwards (one list:
22, 405, 56 MB; before the memory was released: 286 MB afterwards).

At later starts the compiled lists are looked up in milliseconds and the
first page is already blocked (CNN restored at start: 32 requests blocked).

**Speedometer 3.1** (4 runs each, ABBA, fresh profile copies of the warmed
#290 profiles): blocker off 10.23 (sd 0.15), Standard 10.23 (sd 0.04),
uBlock Origin alone 9.90 (sd 0.05). A second set (2 runs each): Standard
10.20, Aggressive 10.25, off 10.25: Aggressive's 13 600 generic selectors on
every page cost nothing measurable either. The blocker costs nothing
measurable; uBlock Origin's request round trips cost about 3 %. (Measure
with accessibility_server stopped: when it runs, as after any use of the
air/OS MCP ui_* tools, Summit mirrors every DOM change and Speedometer falls
to about 8.3.)

**Page loads** (load event, mean of 2 runs; requests blocked by Summit):

| Site | Off | Standard | uBlock Origin |
| --- | --- | --- | --- |
| theguardian.com | 2624 ms | 1834 ms (12) | 3490 ms |
| edition.cnn.com | (no load event in 25 s) | 2998 ms (39-40) | 3078 ms |
| bbc.com/news | 1788 ms | 578 ms (17) | 630 ms |
| nytimes.com | 393 ms | 900 ms (0) | 860 ms |
| reuters.com | 2456 ms | 652 ms (0) | 1462 ms |
| dailymail.co.uk | 12006 ms | 4516 ms (66-69) | 3572 ms |
| wikipedia.org | 736 ms | 726 ms (0) | 733 ms |
| speedtest.net | 1302 ms | 1281 ms (10) | 1321 ms |
| Sum | 21.3 s | 13.5 s | 15.1 s |

**Memory** (ten Wikipedia tabs, 11 web processes, two runs each): system
used memory off 5587/5586 MiB, Standard 5576/5575 MiB; browser process 58
→ 66 MiB; network process 27 MiB either way. The compiled lists are a
read-only file mapping shared by every web process: Haiku counts the file's
cached pages in each process's area (about 56 MiB per web process in
`memory`), but they are one copy in the file cache, not memory each process
uses. With ads (the eight sites above) the blocker saves memory: system used
7.5-7.6 GiB with Standard against 8.7-11.3 GiB with blocking off.

**Adblock Plus test pages** (abptestpages.org with its test subscription as
the only list, Aggressive because the tests are first-party): every page in
scope passes: blocking, domain, element hiding (12/12), image, match-case,
third-party, stylesheet, subdocument, script, XHR, WebSocket, and the
document, elemhide, generichide, genericblock, image, script, stylesheet,
subdocument, XHR and WebSocket exceptions. Element hiding emulation, inline
CSS, remove, rewrite, `$csp` and `$header` fail, as expected (#321).

**Sites:** adblock-tester.com 90/100 at Standard. Sign-in pages of Google
(nothing blocked), Microsoft (2 blocked) and Proton (nothing blocked) work;
YouTube plays (5 requests blocked). CNN's and Vimeo's video players did not
start in these runs with the blocker off too: not the blocker.

**Raspberry Pi 4** (4 GB, air/OS hrev60207+2968, CI packages of 1a39a84f,
one network list): converting 2.8 s, compiling 21.9 s + 3.8 s; the browser's
process went from 80 MB to 410 MB during the first compile and kept it. With
the memory given back and two network parts (7affdc77; CI packages of
d288a5ab): 18 MB at the start, 275 MB at the peak, 59 MB afterwards;
converting 2.7 s, compiling 12.5 + 13.1 s (network) and 4.0 s (hiding). Ten Wikipedia tabs: used memory 2787 MiB off, 2825 MiB Standard;
browser process 47 MiB either way. Page loads, one tab, load event of two
runs (— no load event within 60 s):

| Site | Off | Standard (requests blocked) |
| --- | --- | --- |
| edition.cnn.com | — / — | 19.3 / 19.5 s (29-30) |
| dailymail.co.uk | 33.7 / 31.0 s | 15.1 / 16.6 s (65) |
| reuters.com | 5.5 / 5.1 s | 2.6 / 3.1 s (0) |
| bbc.com/news | 2.0 / 4.2 s | 2.6 / 2.8 s (9-16) |
| speedtest.net | 4.2 / 4.8 s | 4.1 / 4.8 s (8-10) |
| theguardian.com | — / 4.0 s | 4.9 / 4.7 s (12) |

## Licences

EasyList and EasyPrivacy are GPL-3.0-or-later or CC BY-SA 3.0; uBlock
Origin's Unbreak list is GPL-3.0. They are data Summit reads, kept in
`resources/content-blocker` with their sources (README.md there).
