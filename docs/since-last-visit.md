# Since Last Visit

Track a page, and when you come back to it Summit marks the text that is new
or changed since then. A small counter at the bottom of the page says how many
changes there are and steps through them; from there you keep tracking the
page or stop. You can see at once what happened on a forum thread, a
changelog, a status page, a wiki article, a documentation page, a job board,
an issue or a news story, without rereading the whole page.

It works in Summit on air/OS and Haiku, Linux (GNOME and KDE), Android and
Windows, and it is configured in each one's Preferences (or Settings). It is
opt-in, one page at a time: nothing is read or kept of a page you have not
tracked. It never runs in private, Tor or off-the-record tabs, and never keeps
or sends a page's text: only one fingerprint per paragraph is kept, on the
device.

## Why Summit has it

No current browser does this. Checked in December 2026 against Chrome, Edge,
Firefox, Safari, Brave, Vivaldi, Opera, Arc, Zen, Helium, Orion and Ardia:

- Browsers remember *that* you visited a page (history, the colour of visited
  links) and *where* you were in it (scroll position, "Continue where you left
  off"). None of them remembers *what the page said*, so none can tell you what
  is new.
- Change detection exists only as extensions (SiteDelta Highlight, Distill,
  Visualping, Fresh Eyes). They often send the page's content to a server,
  check pages in the background on a schedule, and show their findings in a
  panel of their own rather than on the page.
- A few sites mark "new since your last visit" themselves (Hacker News's new
  comment counts, Discourse's "unread" marker, GitHub's "new" timeline), each
  in its own way, only for signed-in users, and only on those sites.

Since Last Visit works on any site, needs no account, keeps no text, fetches
nothing in the background, and marks the changes on the page where you read.

## Tracking a page

- **Track Changes** in the page's context menu (right-click the page, not a
  link or a selection) starts tracking it: the page as it is now is what your
  next visit compares with. Summit confirms it in the status bar (air/OS,
  Haiku), a toast (GNOME), a notice (KDE) or the notice bar (Windows).
  On Android it is **Track Changes** under **More** in the ⋮ menu. On Windows
  it is **Track changes**, above Reload, and in the ⋯ menu under More tools too.
- The same place offers **Stop Tracking Changes** on a tracked page.
- The tracked pages are listed in Preferences, where each can stop being
  tracked, or all of them at once.

A page is its address without the fragment and without campaign parameters
(`utm_*`, `fbclid`, `gclid`, … removed with link privacy's rules), so one
article reached from different links is one page. Each container (Firefox's
contextual identities, on air/OS, Linux and Android) tracks pages apart from
the profile and from the other containers, as its cookies are apart.

## What you see

When you come back to a tracked page, Summit compares it with the page as it
was when you tracked it (or last chose Keep Tracking):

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
- **Keep Tracking** counts the changes as seen: the page as it is now is what
  the next visit compares with, and the marks go.
- **Stop Tracking** forgets the page and removes the marks.
- **✕** (or Escape) hides the counter and the marks until the next visit;
  the page stays tracked, and the next visit still shows these changes.
- Until you choose Keep Tracking, every visit (and every reload) compares with
  the same earlier page, so the changes are not lost by reloading or by
  leaving without looking.
- When nothing changed, the counter says "No changes" for a few seconds.
- When most of a page is new (a news front page, a feed), tinting everything
  would say nothing: the counter reads "Mostly new" instead, without a tint.

The count is announced to screen readers (a polite live region), the counter
is reachable with the keyboard, the dark counter and the translucent amber tint
read on light and dark pages alike, reduced motion is respected (no smooth
scrolling or animation), and on narrow screens and phones the open counter
spans the bottom edge above the safe area, with Keep Tracking and Stop
Tracking on a second row (shrunk, it stays a small pill at the bottom right).

Text that changes by itself is not counted as a change: relative times ("5
minutes ago", "yesterday"), counts and scores ("137 points", "12 comments"),
clocks and dates. Amounts of money are kept, so a price change is a change.
Navigation bars, site headers and footers, buttons, forms, live regions
(tickers, chat), hidden and editable content are left out.

Content that arrives later on a tracked page (comments loaded as you scroll, a
single-page app that renders after load, a live blog that adds posts while you
read) is compared too. Content loaded below the end of what the page first
showed is not marked: the earlier visit may simply not have loaded it.

Single-page applications that change their address without loading a new page
(`pushState`) are a new page each time the address changes: Summit asks again
whether that address is tracked.

## Settings

The same settings in every Summit, stored in `profile.json` as
`sinceLastVisit`:

| Setting | Values | Default |
|---|---|---|
| Offer Track Changes in the page menu | on, off | on |
| Show changes | tint and marks (`tint`), only marks (`marks`), only the counter (`count`) | `tint` |
| Stop tracking pages not visited for | 1 month, 3 months, 1 year, never (`keepDays`: 30, 90, 365, 0) | never |

plus **Tracked pages**, the list (each with **Stop Tracking**), and **Stop
Tracking All…**.

Where to find them:

- **air/OS and Haiku:** Preferences › Since Last Visit (its own section).
- **Linux, GNOME:** Preferences › General › Since Last Visit and Tracked
  pages.
- **Linux, KDE:** Preferences › Since Last Visit (group under Translation).
- **Android:** Settings › Since Last Visit.
- **Windows:** ⋯ › Settings › Since Last Visit (a submenu: the switch, the two
  choices, the tracked pages, Stop tracking all pages…).

Turning the feature off takes Track Changes out of the menus and stops the
page script at its first message: it reads nothing and keeps nothing. The
tracked pages stay, so turning it on again keeps them; a Summit started with
the feature off forgets them.

### Before 18 December 2026

The first version was opt-out: every page visited was remembered (its last two
visits), with a gap setting ("a new visit after", 30 minutes) and a list of
sites where it was off, set from the counter's ⋯ menu. Those files (`SLV1`)
are deleted when the folder is first read, since none of those pages were
chosen; `gapMinutes` and `offSites` in `profile.json` are ignored.

## Hearing of a change without a visit (#1376)

**Notify Me When This Page Changes…** in the page's menu asks how often (every
hour, 6 hours, day or week) and for what: any change, a text that appears or
disappears, or a price below an amount. Which platforms have it is in the issue.

- **What is fetched.** At the chosen times Summit loads that page out of sight,
  with the sign-in of its container and with the blocker and the site's settings,
  and compares it as above. The site sees a visit. Without a watched page Summit
  makes no such request. It is in the list of Summit's own connections as
  **Watched pages** and ends with that list's main switch.
- **When.** One page at a time, each at most once an hour; not on a metered
  connection, not while the energy saver is on, and not while only Tor windows
  are open. On desktops only while Summit runs. On Android the system may also
  allow it with the app closed: the chosen time is then the earliest, not a
  promise. After a failure the next wait is twice as long, up to a week. Six
  failures in a row are told once.
- **What is told.** One notification for a change; the same one isn't told
  twice, also if it goes and comes back. Text that only disappears is no change,
  as in the marks. A text or a price is told when it becomes so, and again only
  after it was not so. For a price Summit takes what the page says for search
  engines, or the largest one in sight. A page with a clock or a random text
  changes at each check: choose a text for it.
- **What is no change.** An error, a redirect to another site, a page to sign in
  or a page without text is a failure. A check that was broken off, because
  Summit quit or the network went, is neither.
- **Not every page.** Never private, Tor or off-the-record tabs, and no address
  in the local network: a name without a dot, `.local` and the like, or a private
  address. Summit doesn't look up what a name stands for, so a public name that
  leads to a local address is not recognized here. At most 100 pages.
- **What is kept.** The page's address, the choice with the words or the amount,
  the times, the last result and the fingerprints that were told. No text and no
  title. The files are in `since-last-visit/watch`, on this device only.
- **What ends it.** Whatever stops tracking the page: clearing the history or the
  site's data, Forget This Site, Stop Tracking Changes, deleting the container.
  This is also so in an older version of Summit, which doesn't check watched
  pages and otherwise keeps them; only a container deleted there ends its watches
  when this version is back. A watched page is not dropped for not being visited.
- **Locked spaces** (#1377). A notification for a page of a locked space names
  neither the page nor its address, and the list leaves it out.

On Linux (`linux/common/PageWatches.cpp`) the page loads in a view that no window
has, 1280 points wide, in the container's session; what it asks for is refused.
It is read three seconds after it finished loading, or not at all after a minute.
The first look after a start comes after half a minute. Preferences › Browsing
lists the watched pages.

`src/core/PageWatch.{h,cpp}` has all rules; a front end loads the page, runs
`WatchScript()` and shows the notice. The words and the price are looked for in
the page, so that its text never reaches the browser's process.

On air/OS (`PageWatcher.cpp`) the command is in the page's menu, the list in
Settings › General. The page is loaded in a view without a window: it gets no
permission, shows no message, plays no sound, opens no window and saves no file.
One that starts a download while it loads can't be read and counts as a failure.

## Privacy

- **Only the pages you track.** The page script asks the browser whether the
  page is tracked and stops there if not: an untracked page's text is never
  read, hashed or sent.
- **No text is kept.** Each text block is normalised and reduced to a 53-bit
  hash (cyrb53) in the page. The browser keeps, for each tracked page, at most
  8000 hashes of the page as it was when tracked (or kept tracked), with two
  times. A page's file is a few kilobytes to 64 KB. The hashes cannot be turned
  back into the text; they only say whether a block was there before.
- **On this device only.** Tracked pages are not synced, not backed up with the
  profile's copies, and never leave the device. The script talks only to the
  browser, from a script world of its own (the page's scripts cannot see it,
  call it, read its replies or forge its messages). A page cannot make itself
  tracked: tracking starts only from the browser's own menus.
- **Not in private, Tor or off-the-record tabs.** The script is not added to
  them at all (and the browser refuses their messages if one got through);
  their menus do not offer Track Changes.
- **Forgotten with history.** Clearing history (all or a time range) stops
  tracking the pages visited in that range; Forget This Site and a site's
  history stop tracking that site's pages; pages not visited for longer than
  **Stop tracking pages not visited for** stop being tracked a little after
  start, and there are never more than 20000 (the least recently visited go
  first).
- **Kept as site data, too.** The marks are drawn in the page, so the page's
  own scripts can see them: the custom highlight is listed in the page's
  `CSS.highlights`, and the counter's element is in its DOM while it shows.
  A site could therefore learn that this browser tracks the page, and which
  of its blocks were there before. That is no more than the site could keep in
  its own cookies, as long as the memory never outlives them and is never
  shared across cookie jars, so it doesn't:
  - clearing cookies and site data clears the tracked pages too, in the same
    way (all, a time range, chosen sites, or all but the sites kept signed in):
    from Preferences, from clearing on quit, from Forget When Closed and bounce
    tracking protection, and from an extension's `browsingData.remove`;
  - each container tracks pages apart from the profile and from the other
    containers, as its cookies are apart. Deleting a container, or the end of a
    temporary one, forgets its pages. At start Summit forgets those of containers
    that are no longer in the list, as older versions left them, but only when it
    could read the whole list and no lost one lies beside it. A new container
    begins without any. (Not on Android, where containers can't be deleted.)

  What the page can't see: the counter's contents (a closed shadow root), the
  times of earlier visits, any other page's memory, and anything at all on a
  page that is not tracked (the script stops before reading the page).
- Track Changes reads the page in an isolated world on every platform.
- The page key is stored in the page's file to tell pages apart; file names
  are a hash of it, so the folder does not list addresses.

## How it works

### The scripts

`src/core/SinceLastVisitScript.cpp`, shared by every front end. Both scripts
split the page into blocks with the same code (`kBlocks`), so their hashes
compare:

- `PageScript()` runs at the end of the document in the top frame of http and
  https pages, in a script world of Summit's own.
- `TrackScript()` is run once by Track Changes (in an isolated world where the
  engine has one) and returns `{url, hashes}` as JSON text.

The page script:

1. Asks the browser **hello**: off (the feature, an unrecorded tab) means it
   stops for good; untracked means it stops reading, and only listens for the
   page's own address changes (the Navigation API's `navigatesuccess`, or
   `popstate`, clicks and title changes) to ask again.
2. On a tracked page, it waits for the page to load (at most 8 s), to be
   visible (a background tab waits until it is shown) and to settle (no DOM
   changes for 700 ms, at most 4 s).
3. It walks the document (and open shadow roots) and groups text into blocks:
   the nearest `p`, `li`, heading, `tr`, `blockquote`, `pre`, `dd`, `div`,
   `section`... ancestor of each text node. A block's text is normalised
   (lower case, white space folded, relative times to `~`, numbers to `#`
   except money) and hashed; blocks with fewer than three letters are
   ignored. At most 6000 blocks. The walk (a generator) yields every 8 ms, so
   a 5000-paragraph page never blocks the page for more than one frame; a
   block whose text did not change is not hashed again.
4. It sends **visit** `{first: true, url, hashes}`. The browser answers with the
   indexes of the hashes that the tracked page did not have, and when it was
   tracked or kept tracked.
5. It tints those blocks, places the ticks and shows the counter.
6. It then watches the page (MutationObserver): blocks that appear later are
   sent again as **visit** `{first: false}` (from 3 s to 60 s apart, for at most
   15 minutes and 120 times). A late block is marked only if it is new *and*
   is placed before the end of what was there at the first scan, or was
   present at the first scan.

**Keep Tracking** sends **seen**; **Stop Tracking** sends **untrack**. The
messages and their answers:

| Message | Answer |
|---|---|
| `{type: "hello", url}` | `{on, tracked, style}` |
| `{type: "visit", first, url, hashes}` | `{on, tracked, style, since, known, fresh}`: `since` when the page was tracked or kept tracked (ms; 0 when this visit just became the base), `known` how many blocks it had then, `fresh` the indexes of the new hashes; `{on, tracked: false}` for a page that is not tracked |
| `{type: "seen", url, hashes}` | `{on, tracked}`; the page as it is now is what the next visit compares with |
| `{type: "untrack", url}` | `{on, tracked: false}`; the page is forgotten |

The browser checks that the message's `url` has the same origin as the tab's
committed page (so `pushState` addresses are accepted, other sites' are not),
refuses messages over 512 KB, and treats anything else (a `track` message
among them) as "off".

### The store

`src/core/SinceLastVisit.{h,cpp}` (`summit::sincelastvisit`), shared by every
front end:

- `Store` keeps one file per tracked page in `since-last-visit/` beside the
  profile: `<2 hex>/<16 hex>.slv`, named by a 64-bit FNV-1a hash of the page's
  store key. The file is binary: `SLV2`, the base time, the last visit's time,
  the key, then the base's hash list, sorted. It is written to `.new` and
  renamed. Damaged files (and the first version's `SLV1` files) are removed
  when the folder is read.
- The tracked pages' keys are kept in memory once the folder has been read
  (`Load()`, done by each front end on a thread at start), so the menus ask
  `Tracked()` without touching the disk.
- `Track()` (with no hashes, the next visit's become the base), `Untrack()`,
  `Record()` (a visit of a tracked page: the fresh hashes against the base; the
  first report of a load updates the last visit's time), `MarkSeen()`,
  `Pages()`, `ForgetSite()`, `ForgetVisitedBetween()`, `ForgetMatching()`,
  `ForgetSiteData()` (what clearing cookies clears: chosen sites, a time
  range, all but kept sites), `Prune()` (by age unless the setting is never,
  then the oldest beyond 20000 pages), `ForgetAll()`, `Count()`. A mutex makes
  it safe to use from several threads.
- A page's store key is its page key, after a partition for a container's
  tab (`container-3 https://…`, `StoreKey()`, `ContainerPartition()`), so each
  cookie jar has its own tracked pages.
- `Handle()` takes a message and the preferences and returns the reply, so
  every front end answers the page script the same way. `CanTrack()`,
  `IsTracked()`, `TrackPage()` (with `TrackScript()`'s result) and
  `UntrackPage()` are the menus' side.
- `KeepLabel()` and `kStyles` give the preferences' labels.

The preferences are `SinceLastVisitPreferences` in `src/core/Profile.h`.

### Per front end

| | Script installed | Track Changes | Messages handled | Store and clearing | Preferences |
|---|---|---|---|---|---|
| air/OS, Haiku | `BrowserWindow::AddSinceLastVisitScript()` in `AddPageScripts()` (browser world, top frame, document end), not for unrecorded tabs | the page context menu; `BrowserWindow::TrackChanges()` runs `TrackScript()` with `EvaluateJavaScriptIsolated()`, `TrackChangesResult()` stores it on a thread (`src/ui/BrowserWindowSinceLastVisit.cpp`) | `BrowserWindow::SinceLastVisitMessage()`, on a thread; replies with `BWebKitView::ReplyToScriptMessage()` | `SharedProfile::SinceLastVisit()`: `ClearHistory`, `ForgetHistorySince`, `ForgetSiteHistory`, `ForgetSite`, `ForgetHistoryOf` (extensions' browsingData) forget pages too; as site data, `kClearSiteDataRequest`, `ForgetSitesData()` (forget when closed, bounces) and `IssueQuitClearing()` in `src/main.cpp`, and `browsingData.remove` with cookies | `src/ui/SinceLastVisitPreferencesView.cpp` |
| Linux | `SinceLastVisit::pageCreated()` (`linux/common/SinceLastVisit.cpp`), world `summit-since-last-visit` | the page context menu (GNOME `win.track-changes`, KDE's menu); `SinceLastVisit::track()` evaluates `TrackScript()` in the script's world | the same file, on a worker thread; replies on the main thread | `Browser::clearBrowsingData`, `clearOnQuit`, `forgetSite`, extensions' `ClearHistory`; as site data, `Browser::clearWebsiteData()` and `browsingData.remove` with cookies (`forgetSiteData()`); containers by `Tab::container()` | GNOME `AddSinceLastVisitGroup()`, KDE `sinceLastVisitGroup()` |
| Android | `SinceLastVisit.attach()` in `Browser.configure()` (`page.addWorldScript`) | ⋮ › More › Track Changes (`MainMenu.kt`); `SinceLastVisit.track()` with `evaluateJavascriptInWorld` | `SinceLastVisitNative.handle()` (`SinceLastVisitJni.cpp`) on a single worker thread | opened with the profile (`SummitCore.open`); `clearHistory`, the extensions' profile store and Forget This Site (`PrivacyJni.cpp`) forget pages too; as site data, `Privacy.clearBrowsingData`, quit clearing and `browsingData.remove` (`SinceLastVisit.forgetSiteData()`); containers by `Tab.container` | Settings › Since Last Visit (`SettingsScreen.kt`), keys `sinceLastVisit*` in `SummitCoreJni.cpp` |
| Windows | `WinSinceLastVisit::install()` into WinSync's content controller (regular windows only), again after Sync empties it | the page context menu (`windows/PageMenu.cpp`) and ⋯ › Track changes; `WinSinceLastVisit::track()` with `askWorld()` (a world of its own), the outcome in the notice bar | `WinSinceLastVisit::message()` (`windows/SinceLastVisit.cpp`) on the UI thread (the completion listener's) | Clear history (the Windows port has no site-data clearing or containers yet) | ⋯ › Settings › Since Last Visit |

## Limits

- Only the top frame is read: text in frames (embedded comments, some forums)
  is not compared.
- Text in canvases, images and closed shadow roots is not seen.
- A page that rewrites every block's markup but not its text shows no change;
  one that rewords every paragraph slightly shows them all as new (the
  "Mostly new" counter then).
- Changes are found when you visit the page. Only for a page that you chose to
  hear about is anything fetched in the background (below).
- Pages behind a sign-in are compared like any other page, for the profile
  that tracked them; each profile has its own tracked pages.

## Tests

- `tests/SinceLastVisitTests.cpp` (host, `summit_since_last_visit_tests`):
  page keys; nothing kept for untracked pages; tracking, visits compared with
  the base until Keep Tracking, reloads and later reports, Stop Tracking, a
  page tracked with no text, the list of pages, a second store reading the
  same folder, the first version's files removed, caps, forgetting (all, site,
  time range, predicate, site data with kept sites, age, never, count),
  containers' partitions, damaged files, every message type (including
  hello, a page's own `track` refused, unrecorded tabs, other origins,
  oversized and malformed messages), the menus' `TrackPage()` (results as text
  or as a JSON string, other origins, private tabs, junk), disabled, the
  labels, and the profile's JSON (the first version's choices dropped).
- `tests/PageWatchTests.cpp` and `tests/page-watch.mjs`: which pages can be
  watched, times and back-off, a change told once, conditions, failures, two
  starters, broken-off checks, what ends a watch, no text in any file, locked
  spaces, amounts, and the script's words and prices.
- `tests/SiteForgettingTests.cpp`: `sinceLastVisit` is per-site data.
