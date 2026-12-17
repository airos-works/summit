# Since Last Visit

When you come back to a page, Summit marks the text that is new or changed since
you last read it. A small counter at the bottom of the page says how many
changes there are and steps through them. You can see at once what happened on
a forum thread, a changelog, a status page, a wiki article, a documentation
page, a job board, an issue or a news story, without rereading the whole page.

It works in Summit on air/OS and Haiku, Linux (GNOME and KDE), Android and
Windows, and it is configured in each one's Preferences (or Settings). It is
on by default, never runs in private, Tor or off-the-record tabs, and never
keeps or sends a page's text: only one fingerprint per paragraph is kept, on
the device.

## Why Summit has it

No current browser does this. Checked in December 2026 against Chrome, Edge,
Firefox, Safari, Brave, Vivaldi, Opera, Arc, Zen, Helium, Orion and Ardia:

- Browsers remember *that* you visited a page (history, the colour of visited
  links) and *where* you were in it (scroll position, "Continue where you left
  off"). None of them remembers *what the page said*, so none can tell you what
  is new.
- Change detection exists only as extensions (SiteDelta Highlight, Distill,
  Visualping, Fresh Eyes). They are opt-in per page, often send the page's
  content to a server, need the page to be watched in advance, and see only
  what you set them up for.
- A few sites mark "new since your last visit" themselves (Hacker News's new
  comment counts, Discourse's "unread" marker, GitHub's "new" timeline), each
  in its own way, only for signed-in users, and only on those sites.

Since Last Visit works on every site, needs no account and no setup, keeps no
text, and is in the browser where you read.

## What you see

On the first visit nothing changes. On a later visit, after you have been away
for longer than the **new visit** setting (30 minutes by default), Summit
compares the page with what it showed last time:

- **Tint.** New or changed paragraphs, list items, headings and table rows get
  a soft highlight (CSS Custom Highlight API: no element of the page is
  changed and its layout stays as it was; see Privacy for what its scripts
  can see).
- **Marks.** Small ticks beside the scroll bar show where the changes are on
  the page, so a long page's new comments can be found at a glance.
- **Counter.** A pill at the bottom right reads "4 changes · since your visit
  2 days ago". **↓** and **↑** (or the arrow keys while it has the focus)
  scroll to the next and previous change and flash it; the counter then shows
  "2 of 4". After nine seconds it shrinks to a dot and the count; a click on the
  count (or the keyboard's focus) opens it again.
- **Mark as Seen** clears the marks and records the page as it is now.
- **⋯** offers **Turn Off for example.com** (the site and its subdomains, until
  it is turned on again in Preferences) and **Hide for This Page** (until the
  next visit).
- When most of a page is new (a news front page, a feed), tinting everything
  would say nothing: the counter reads "Mostly new" instead, without a tint,
  and goes away by itself.

The count is announced to screen readers (a polite live region), the counter
is reachable with the keyboard, the dark counter and the translucent amber tint
read on light and dark pages alike, reduced motion is respected (no smooth
scrolling or animation), and on narrow screens and phones the open counter
spans the bottom edge above the safe area (shrunk, it stays a small pill at
the bottom right).

Text that changes by itself is not counted as a change: relative times ("5
minutes ago", "yesterday"), counts and scores ("137 points", "12 comments"),
clocks and dates. Amounts of money are kept, so a price change is a change.
Navigation bars, site headers and footers, buttons, forms, live regions
(tickers, chat), hidden and editable content are left out.

Content that arrives later (comments loaded as you scroll, a single-page app
that renders after load, a live blog that adds posts while you read) is
compared too. New content that appears *while you are on the page* is not
marked: you are watching it arrive. Changes while you stay, and reloads
sooner than the new-visit gap, count as the same visit, so reloading a page
does not make its marks disappear.

Single-page applications that change their address without loading a new page
(`pushState`) are treated as a new page each time the address changes.

## Settings

The same settings in every Summit, stored in `profile.json` as
`sinceLastVisit`:

| Setting | Values | Default |
|---|---|---|
| Show what changed since my last visit | on, off | on |
| Show changes | tint and marks (`tint`), only marks (`marks`), only the counter (`count`) | `tint` |
| A new visit after | 5 minutes, 30 minutes, 2 hours, 12 hours, 1 day | 30 minutes |
| Remember pages for | 1 week, 1 month, 3 months, 1 year | 3 months |
| Sites where it is off | a list (set from the counter's ⋯ menu) | none |

plus **Forget Remembered Pages…**, with the number of pages remembered.

Where to find them:

- **air/OS and Haiku:** Preferences › Since Last Visit (its own section).
- **Linux, GNOME:** Preferences › General › Since Last Visit (and the "Sites
  where Since Last Visit is off" group below it).
- **Linux, KDE:** Preferences › Since Last Visit (group under Translation).
- **Android:** Settings › Since Last Visit.
- **Windows:** ⋯ › Settings › Since Last Visit (a submenu: the switch, the three
  choices, the sites where it is off, Forget remembered pages…).

Turning the feature off stops the page script at its first message: it reads
nothing and keeps nothing. The pages remembered stay until they expire, so
turning it on again keeps working; **Forget Remembered Pages** removes them at
once, and a Summit started with the feature off forgets them.

## Privacy

- **No text is kept.** Each text block is normalised and reduced to a 53-bit
  hash (cyrb53) in the page. The browser keeps, for each page, at most 8000
  hashes of the visit before and 8000 of the latest, with two times. A page's
  file is a few kilobytes to 128 KB. The hashes cannot be turned back into the
  text; they only say whether a block was there before.
- **On this device only.** Remembered pages are not synced, not backed up with
  the profile's copies, and never leave the device. The script talks only to
  the browser, from a script world of its own (the page's scripts cannot see
  it, call it, read its replies or forge its messages).
- **Not in private, Tor or off-the-record tabs.** The script is not added to
  them at all (and the browser refuses their messages if one got through).
- **Forgotten with history.** Clearing history (all or a time range) forgets
  the pages visited in that range; Forget This Site and a site's history
  forget that site's pages; pages not visited for longer than **Remember pages
  for** are removed a little after start, and there are never more than 20000
  (the least recently visited go first).
- **Kept as site data, too.** The marks are drawn in the page, so the page's
  own scripts can see them: the custom highlight is listed in the page's
  `CSS.highlights`, and the counter's element is in its DOM while it shows.
  A site could therefore learn which of its blocks this browser remembers.
  That is no more than the site could keep in its own cookies, as long as the
  memory never outlives them and is never shared across cookie jars, so it
  doesn't:
  - clearing cookies and site data clears the pages too, in the same way
    (all, a time range, chosen sites, or all but the sites kept signed in):
    from Preferences, from clearing on quit, from Forget When Closed and bounce
    tracking protection, and from an extension's `browsingData.remove`;
  - each container (Firefox's contextual identities, on air/OS, Linux and
    Android) remembers pages apart from the profile and from the other
    containers, as its cookies are apart.

  What the page can't see: the counter's contents (a closed shadow root), the
  times of earlier visits, any other page's memory, and anything at all while
  the feature is off for it (the script stops before reading the page).
- The page key is the address without its fragment and without campaign
  parameters (`utm_*`, `fbclid`, `gclid`, … removed with link privacy's rules),
  so one article reached from different links is one page. The key is stored
  in the page's file to tell pages apart; file names are a hash of it.

## How it works

### The page script

`src/core/SinceLastVisitScript.cpp` (`kSinceLastVisitScript`), shared by every
front end, runs at the end of the document in the top frame of http and https
pages, in a script world of Summit's own.

1. It asks the browser **hello**: off here (setting, site, unrecorded tab) means
   it stops.
2. It waits for the page to load (at most 8 s), to be visible (a background
   tab waits until it is shown) and to settle (no DOM changes for 700 ms, at
   most 4 s).
3. It walks the document (and open shadow roots) and groups text into blocks:
   the nearest `p`, `li`, heading, `tr`, `blockquote`, `pre`, `dd`, `div`,
   `section`... ancestor of each text node. A block's text is normalised
   (lower case, white space folded, relative times to `~`, numbers to `#`
   except money) and hashed; blocks with fewer than three letters are
   ignored. At most 6000 blocks. The walk yields every 8 ms, so a 5000-paragraph
   page never blocks the page for more than one frame; a block whose text did
   not change is not hashed again.
4. It sends **visit** `{first: true, url, hashes}`. The browser answers with the
   indexes of the hashes that were not there at the last visit, and how long
   ago that was.
5. It tints those blocks, places the ticks and shows the counter.
6. It then watches the page (MutationObserver): blocks that appear later are
   sent again as **visit** `{first: false}` (from 3 s to 60 s apart, for at most
   15 minutes and 120 times). A late block is marked only if it is new since
   the last visit *and* is placed before the end of what was there at the
   first scan, or was present at the first scan (content loaded below the
   page's previous end while you read is not "new since your visit", it is
   new now).

**Mark as Seen** sends **seen**; **Turn Off** sends **off**. The messages and
their answers:

| Message | Answer |
|---|---|
| `{type: "hello", url}` | `{on, style}` |
| `{type: "visit", first, url, hashes}` | `{on, style, since, known, fresh}`: `since` the time of the visit compared with (ms, 0 for none), `known` how many blocks that visit had, `fresh` the indexes of the new hashes |
| `{type: "seen", url, hashes}` | `{on}`; the page as it is now becomes what the next visit compares with |
| `{type: "off", url}` | `{on: false}`; the site (CrossSiteCookieSite: `www.` folded) is added to the sites where it is off, its pages are forgotten |

The browser checks that the message's `url` has the same origin as the tab's
committed page (so `pushState` addresses are accepted, other sites' are not),
refuses messages over 512 KB, and treats anything else as "off".

### The store

`src/core/SinceLastVisit.{h,cpp}` (`summit::sincelastvisit`), shared by every
front end:

- `Store` keeps one file per page in `since-last-visit/` beside the profile:
  `<2 hex>/<16 hex>.slv`, named by a 64-bit FNV-1a hash of the page key. The
  file is binary: `SLV1`, the base time, the last time, the key, then the
  base and last hash lists, sorted. It is written to `.new` and renamed.
  Damaged files read as empty.
- `Record()`: on a first report more than the gap after the last one (or with
  the clock gone back), *last* becomes *base* and the report becomes *last*:
  that is a new visit. Otherwise the report is merged into *last* (the same
  visit). Fresh = reported hashes not in *base*. A page never seen before has
  no fresh hashes.
- `MarkSeen()`, `ForgetSite()`, `ForgetVisitedBetween()`, `ForgetMatching()`,
  `ForgetSiteData()` (what clearing cookies clears: chosen sites, a time
  range, all but kept sites), `Prune()` (by age, then the oldest beyond 20000
  pages), `ForgetAll()`, `Count()`. A mutex makes it safe to use from several
  threads.
- A page's store key is its page key, after a partition for a container's
  tab (`container-3 https://…`, `StoreKey()`, `ContainerPartition()`), so each
  cookie jar has its own memory.
- `Handle()` takes a message and the preferences and returns the reply (and,
  for **off**, the site to turn off), so every front end handles messages the
  same way.
- `GapLabel()`, `KeepLabel()` and `kStyles` give the preferences' labels.

The preferences are `SinceLastVisitPreferences` in `src/core/Profile.h`
(`SinceLastVisitOn()` walks a host's parent domains through the off sites).
`Profile::ForgetSite()` removes a site from the off sites.

### Per front end

| | Script installed | Messages handled | Store and clearing | Preferences |
|---|---|---|---|---|
| air/OS, Haiku | `BrowserWindow::AddSinceLastVisitScript()` in `AddPageScripts()` (browser world, top frame, document end), not for unrecorded tabs | `BrowserWindow::SinceLastVisitMessage()` (`src/ui/BrowserWindowSinceLastVisit.cpp`), on a thread; replies with `BWebKitView::ReplyToScriptMessage()` | `SharedProfile::SinceLastVisit()`: `ClearHistory`, `ForgetHistorySince`, `ForgetSiteHistory`, `ForgetSite`, `ForgetHistoryOf` (extensions' browsingData) forget pages too; as site data, `kClearSiteDataRequest`, `ForgetSitesData()` (forget when closed, bounces) and `IssueQuitClearing()` in `src/main.cpp`, and `browsingData.remove` with cookies | `src/ui/SinceLastVisitPreferencesView.cpp` |
| Linux | `SinceLastVisit::pageCreated()` (`linux/common/SinceLastVisit.cpp`), world `summit-since-last-visit` | the same file, on a worker thread; replies on the main thread | `Browser::clearBrowsingData`, `clearOnQuit`, `forgetSite`, extensions' `ClearHistory`; as site data, `Browser::clearWebsiteData()` and `browsingData.remove` with cookies (`forgetSiteData()`); containers by `Tab::container()` | GNOME `AddSinceLastVisitGroup()`, KDE `sinceLastVisitGroup()` |
| Android | `SinceLastVisit.attach()` in `Browser.configure()` (`page.addWorldScript`) | `SinceLastVisitNative.handle()` (`SinceLastVisitJni.cpp`) on a single worker thread | opened with the profile (`SummitCore.open`); `clearHistory`, the extensions' profile store and Forget This Site (`PrivacyJni.cpp`) forget pages too; as site data, `Privacy.clearBrowsingData`, quit clearing and `browsingData.remove` (`SinceLastVisit.forgetSiteData()`); containers by `Tab.container` | Settings › Since Last Visit (`SettingsScreen.kt`), keys `sinceLastVisit*` in `SummitCoreJni.cpp` |
| Windows | `WinSinceLastVisit::install()` into WinSync's content controller (regular windows only), again after Sync empties it | `WinSinceLastVisit::message()` (`windows/SinceLastVisit.cpp`) on the UI thread (the completion listener's) | Clear history (the Windows port has no site-data clearing or containers yet) | ⋯ › Settings › Since Last Visit |

## Limits

- Only the top frame is read: text in frames (embedded comments, some forums)
  is not compared.
- Text in canvases, images and closed shadow roots is not seen.
- A page that rewrites every block's markup but not its text shows no change;
  one that rewords every paragraph slightly shows them all as new (the
  "Mostly new" counter then).
- Pages behind a sign-in are compared like any other page, for the profile
  that visited them; each profile has its own remembered pages.
- The first visit after installing (or after a page expires) shows nothing:
  there is nothing to compare with yet.

## Tests

- `tests/SinceLastVisitTests.cpp` (host, `summit_since_last_visit_tests`):
  page keys, visits and gaps, reloads, later reports, Mark as Seen, the clock
  going back, caps, forgetting (all, site, time range, predicate, site data
  with kept sites, age, count), containers' partitions, damaged files, every
  message type (including hello, unrecorded tabs, other origins, oversized and
  malformed messages), off sites, disabled, the labels, and the profile's
  JSON.
- `tests/SiteForgettingTests.cpp`: `sinceLastVisit` is per-site data and Forget
  This Site removes its off-site entry.
- The page script was checked in a headless Chromium harness with a test
  server (first visit, changed article, reload, next/previous, next day with no
  change, late content in the middle and at the end, marks style, Mark as Seen,
  "Mostly new", a single-page app, a 5000-paragraph page, Turn Off), and timed:
  the longest task on a 5000-paragraph page was 13 ms; Wikipedia's WebKit
  article took 18 ms in all.
- In Summit on air/OS (x86_64, in a VM, with the CI engine): first visit
  recorded with no marks; a revisit after the gap tinted exactly the changed
  paragraphs (CSS.highlights size checked) with ticks and the counter; a
  click on the collapsed counter opened it ("since your visit 6 minutes
  ago"); ↓ scrolled to the change and showed "1 of 1"; Mark as Seen left no
  marks after a reload; ⋯ › Turn Off saved the site in the profile and
  removed its page; the Preferences section showed every setting; clearing
  site data (Preferences' request) and clearing history each forgot the
  remembered page; an address with `utm_source` and a fragment was the same
  page.
- In Summit for Android (x86_64 emulator, Android 16): the first visit was
  recorded (the same page file name as on air/OS); after the gap, a revisit
  tinted the changed paragraphs with ticks and the counter, at phone width
  and at desktop width; Settings showed the section; Clear Browsing Data with
  only cookies and site data (the last hour) forgot the page and kept the
  history; the same page in a Work container tab was remembered apart.
- Linux (`summit-gnome` and `summit-kde`) and Windows (`Summit.exe`) were
  built against CI's engines; they were not run.
