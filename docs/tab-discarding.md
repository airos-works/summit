# Unloading tabs (#116, #106)

A background tab can be unloaded: its page and what it holds (the web
process, if no other page uses it, its GPU contexts, tiles and decoded
images) are freed, and the tab keeps its place, title and icon until it is
selected, when its address loads again. Restored sessions' tabs already
waited this way; unloading puts a loaded tab back in that state.

- **Unload Tab** in a tab's menu.
- `tabs.discard(tabId?)` for extensions (Chrome's form): without a tab,
  the least recently selected background tab. The tab gets a new id, as in
  Chrome; `Tab.discarded` (and `status: "unloaded"`) and
  `tabs.query({discarded})` report unloaded tabs, restored-session tabs
  included.

Not unloaded: the shown tab, tabs playing sound, capturing the camera,
microphone or screen or keeping the screen on, Summit's own pages and
extension pages, and tabs with Developer Tools, a crash or load-error page,
Reader view, Picture in Picture or full screen. Unloading keeps the tab's
back and forward lists and where each page was scrolled to (#627): when the
tab is selected again its list comes back, its page loads at the place it
was left, and Back and Forward work as before. Its translation is forgotten.

## How

`BrowserWindow::DiscardTab` (`BrowserWindow.cpp`) puts a new `BWebKitView`
in the tab's card (set up by `AttachPageView`, as `CreateTab` sets up its
views), deletes the old view and sets `Tab::deferredURL`, which
`SelectTab` loads. Before the old view goes, `UpdateSessionState` keeps its
back/forward list (`BWebKitView::SessionState()`, see
[browser-windows.md](browser-windows.md#backforward-lists-across-restarts-627));
`LoadDeferredTab` gives it to the new view with `RestoreSessionState`, which
loads the current entry, and loads the address only when there is no list.
On Linux `destroyPage(tab, true)` keeps the page's
`webkit_web_view_get_session_state()` in `Tab::fState`, which `createPage`
restores, as before. `BWebKitContext::SetBrowserTabDiscarded` tells the
engine's tab registry (`BrowserTabRegistryHaiku::setDiscarded`), which
`WebExtensionTab::isDiscarded` reads. `tabs.discard` sends
`TabsDiscardHaiku`, forwarded as a `B_WEBKIT_BROWSER_DISCARD_TAB` browser
command answered with the new view.

- **By itself when memory is low:** every 5 s (30 s until 6 November)
  the application checks what the RAM has left (free pages and the file
  cache: `max_pages - used_pages`; `BrowserWindow::MemoryIsShort()`, once
  for all windows since #621, each window's own check until then); when it
  is short each window looks at its tabs: below a tenth of the total (and at
  least 512 MiB) it unloads its background tab unseen the longest, if that has been
  at least five minutes, one tab a check while memory stays low, and says
  so in the status line. Until #163 this read `system_info.free_memory`,
  which counts the swap file, so with swap on it never fired while the RAM
  filled. `SUMMIT_UNLOAD_BELOW_MIB` and `SUMMIT_UNLOAD_AFTER_S` change the
  limit and the five minutes; 0 for either turns it off.

- **Before memory runs out:** below half that limit (about 780 MiB on a
  16 GB machine) the longest-unseen background tabs go however
  recently they were looked at, as long as each has been behind for 10 s
  (`SUMMIT_UNLOAD_CRITICAL_AFTER_S`), until their processes' memory covers
  what is missing to the limit, at most four a check and then none for
  10 s while those processes end. Haiku has no out-of-memory killer: on
  6 November the 16 GB laptop froze (it still answered ping,
  but nothing in user land replied) with ten tabs (six of manage.auth0.com at about
  490 MiB of process and 150-250 MiB of GPU memory each, AWS, Proton Mail,
  Confluence) and a few application pages more opened at once. All of
  them had been looked at in the last minutes, so the five-minute (then
  one-minute) rule unloaded nothing, and the 30 s check came too late
  anyway: six new tabs of a heavy site took 4 GB in under 10 s.

- **By itself when memory is getting tight (#172):** below a quarter of
  the RAM left, a background tab unseen for 30 minutes whose web process has
  grown past 1 GiB (resident, without app_server's shared screen buffer) is
  unloaded, the biggest first, one a check; pinned tabs and tabs sharing
  their process with another tab stay. `SUMMIT_UNLOAD_TIGHT_PERCENT` (25),
  `SUMMIT_UNLOAD_IDLE_S` (1800), `SUMMIT_UNLOAD_IDLE_MIB` (1024); 0 turns it off.

Preferences › Browsing › Memory has a switch for it ("Unload tabs left in
the background for 5 minutes when memory runs low", on by default; the
profile's `unloadWhenMemoryIsLow`); the environment variables still
override the limits.

After tabs close or are unloaded (#620), 5 s after the last of a burst and
at most every 30 s, the browser and the network process give the free
memory their allocators hold back to the system (`BWebKitReleaseFreeMemory()`
on air/OS, `webkit_summit_release_free_memory()` on Linux; see
performance.md, 17 December 2026).

Unloading by hand: **Unload Tab** and **Unload Other Tabs** (#633, the tabs on
screen, pinned to the window's tiles, playing, capturing or hidden by an
extension stay) in the tab menu, on air/OS as **Unload ▸** This Tab and Other
Tabs. On Linux (#919) Unload Tab names what would
end with the page (sound, the camera, microphone or screen, typed text; a
running download goes on without it) and asks, with **Unload Anyway**; Unload
Other Tabs and a group's Unload Tabs leave such tabs awake and say how many,
and why. All that applies is named, typed text first: it alone cannot be made
good. Task Manager and the notice about a busy tab ask too, once for all their
tabs. A page that does not answer within two seconds counts as one that may
hold typed text. The reasons and words are shared (`energy::UnloadLosses`,
`UnloadWarning`, `UnloadedText` in `src/core/EnergySaver.h`). Closing a pinned
tab unloads it and takes it back to its pinned page (#632,
`BrowserWindow::ResetPinnedTab`, which calls `DiscardTab(id, true)`: the
user's close also stops a pinned tab's sound or capture). Unloaded tabs are
drawn faded, their icons greyed (`MakeFadedIcon` in `Chrome.cpp`). On
Android a group's Unload Tabs asks and says the same (`TabGroups.unload`).

**Close tabs not used for** (#633, browser-ui.md) closes tabs, unlike
unloading: they go to History › Recently Cleaned. Each tab's last use is
kept in one place for every front end: `Tab::lastUsed` (air/OS) and
`Tab::fLastUsed` (Linux), seconds since the epoch from
`summit::TabUseNow()`, saved per window in `WindowSession::lastUsed`. The
rules are `src/core/TabHygiene.h`: `HygieneTab` describes a tab,
`CleanUpCandidate` says which may close, `TabsToCleanUp(tabs, now, maxAge)`
and `NextCleanUpTime` pick them and the next due time, and
`DueTabs`/`NextDueTime` take another rule (unloading after a time in the
background, #626, can use them).

**By itself while Energy Saver saves** (#626, [energy-saver.md](energy-saver.md)):
on battery (or always, as chosen) a background tab not used for the chosen
time (30 minutes by default) is unloaded, one every 10 s, unless it plays
sound, captures, shows the answer to a sent form, has a form with changes
not sent, is downloading, or its site is on the keep-awake list. **From the
busy-tab notice and the Task Manager** (#640,
[task-manager.md](task-manager.md)).

## Freezing tabs left in the background (#617)

A tab in the background for five minutes is frozen: its page's tasks,
timers, animation frames and dedicated workers stop, as in the back/forward
cache, and its silent media (a muted video playing by itself) pauses. Its
process, memory and connections stay, so selecting it shows it at once and
it goes on where it stopped. The page gets the Page Lifecycle `freeze`
event (on `document`) before it stops and `resume` when it goes on.

- **Waking now and then:** a frozen tab wakes for 10 s every five minutes
  (the timers that fell due run, so mail and chat pages update their titles
  and badges) and freezes again. An extension's message to the tab
  (`tabs.sendMessage`) or a script the browser or an extension runs in it
  wakes it for 30 s. Selecting it (or showing it in Split View) wakes it
  before it is drawn; a navigation wakes it too.
- **Never frozen** (the browser's rules, `BrowserWindow::FreezeExempt` on
  air/OS): tabs on screen (selected, in a shown Split View, previewed),
  pinned tabs (#801), tabs playing sound, capturing the camera, microphone or screen or keeping the
  screen on, Summit's own and extension pages, tabs with Developer Tools, a
  waiting dialog, Reader view, Picture in Picture or full screen, and pages
  of sites allowed to send notifications. Linux's `Browser::freezeExempt`
  checks what its front ends know: sound, capture, Summit's own and
  extension pages, pinned tabs, Reader view, Split View, Picture in Picture
  and the notification permission (Developer Tools are the engine's check).
- **Refused by the engine** (it answers why and the browser asks again a
  minute later): pages that load (the document or any request, `fetch()`
  and uploads included), hold a WebSocket, WebTransport, WebRTC or
  EventSource connection, have an XMLHttpRequest under way, hold or wait for
  a Web Lock, have an IndexedDB transaction open, are inspected (Web
  Inspector, MCP page tools), use a device (WebHID, Web Bluetooth, WebUSB)
  or are driven by WebDriver.
- **Pages that never finish loading** (#801): small requests alone keep a
  page awake for three minutes in the background, or ten when its `load`
  event has not come yet; after that it freezes with them open. A page is
  still loading, however long it takes, while its own document arrives,
  while it sends 256 KB or more, or while a script's `fetch()` has brought
  256 KB or more or is ten seconds old, so an upload, a download and a page
  that waits for news (long polling) go on.
  `SUMMIT_FREEZE_ENDLESS_LOADING=0` turns this rule off.

Preferences › Browsing › Memory has the switch ("Freeze tabs left in the
background for 5 minutes", on by default; the profile's `freezeHiddenTabs`),
as do the GNOME and KDE Preferences › Browsing. `SUMMIT_FREEZE_AFTER_S`
(300; 0 turns freezing off), `SUMMIT_FREEZE_WAKE_EVERY_S` (300; 0: no wakes)
and `SUMMIT_FREEZE_WAKE_FOR_S` (10) change the times; `SUMMIT_FREEZE_TRACE=1`
prints a `[freeze]` line (air/OS) or message (Linux) for each answer, with
the reason a page stayed awake.

### How

`core/TabFreezing.h` (`TabFreezer`, one per tab) decides when to ask; the
window (air/OS) or `Browser::updateFreezing` (Linux) sets one timer for the
next tab whose time comes, never a periodic one. The engine's
`BWebKitView::SetFrozen` (answered with `B_WEBKIT_FREEZE_CHANGED`) and, for
WPE, `webkit_summit_web_view_set_frozen` send `WebPage::SetSummitFrozen` to
the web process, where `WebCore/page/SummitPageFreezing.cpp` checks the
blockers and freezes the page with `Page::suspendActiveDOMObjectsAndAnimations`
(each document's event loop task group: DOM timers, animation frames, the
script runner; dedicated workers, which upstream suspends only for the
back/forward cache); media elements pause their players
(`HTMLMediaElement::suspend`; the page still sees them play, and they go on
when it resumes).
Resuming starts the page's CSS animations. A page that wakes in the background
is still hidden, so `resume()` stops them again (#692). On Windows each such
page kept a core busy for the whole wake; Linux, measured too, showed no cost.
Showing the page starts them, as for any hidden tab.
When a frozen page runs again, for a wake or for good, the timers that fell
due while it was frozen run at once (`dom/EventLoop.cpp` asks
`summitResumingFrozenPage`), not after the time they had left when it froze,
and the alignment of a hidden page's timers, which grows to minutes the
longer it stays hidden, starts again from a second: a ten-second wake runs
what is due.
`WebPage::suspend()` (the back/forward cache's `suspendPage`) was not used:
it detaches the frames and closes connections and locks, and the page would
have to be rebuilt to be shown. WebSockets, WebTransport, WebRTC, EventSource,
XMLHttpRequest, IndexedDB transactions and Web Lock managers note themselves
in a registry while they exist (main thread, documents only), so the check
is a lookup of the page's live ones (`ActiveDOMObject::hasPendingActivity`).

Air/OS's web processes count their main thread's wakeups (`RunLoopHaiku`:
each run loop and timer message), reported with the process's CPU time as
`mainThreadWakeups` and `cpuMs` by the MCP `engine_report` (process part).

Windows (#692): `Application::updateFreezing` in `windows/Freezing.cpp`
drives the same `TabFreezer` through `WKPageSetSummitFrozen`, with Linux's
rules as far as the front end has the features (sound, capture, full screen,
Summit's own and extension pages, the notification permission). The switch is
**Preferences → Tabs → Freeze tabs left in the background for 5 minutes**;
`SUMMIT_FREEZE_TRACE` names a file the answers are added to.

On Android (#1105), `HiddenPages.kt` uses the same `TabFreezer` while Summit
is in front. Android can suspend the app's processes when it goes into the
background. The switch is **Settings → Tabs and appearance → Freeze tabs
left in the background for 5 minutes**.

Summit keeps pinned tabs, the reader, previews, picture in picture, its own
pages and extension pages awake. The same goes for pages playing sound,
holding the media controls, capturing sound or video, uploading, downloading
or allowed to send notifications. Before freezing a page, Summit checks for
edited forms. A page with unsaved input keeps running.

### Android measurements (#1105)

On 27 December 2026 an Android 13 x86_64 emulator with 8.5 GiB of RAM
kept six tabs loaded. The visible tab was idle. Two hidden pages each ran
20 timers at 100 ms intervals, two immediately fetched another small local
file after every response, and one worker spent 20 ms of every 100 ms busy.
The table sums user and system CPU time across all nine Summit processes
over a minute, as a percentage of one core.

| While Summit was in front | CPU |
| --- | ---: |
| Before Android used the freezer | 180.3% |
| After five minutes, timers and worker frozen, both fetch loops still loading | 63.8% |
| After eight minutes, all five frozen | 0.8% |

The three-minute grace period for small requests starts when the engine
first refuses a freeze. The server saw both loops stop. Showing the worker
tab resumed the same document. The host load varied between runs, so these
numbers describe this workload, not an estimate of battery life.

In separate runs an edited form and a page producing sound stayed awake.
An 8 MB upload and a 384 KiB download both finished while hidden and their
tabs froze afterwards. A connected WebRTC data channel kept delivering
messages while hidden on Android 16 (`SUMMIT_FREEZE_AFTER_S=7`).

On Android 13, switching between a worker tab and an idle tab with a
seven-second freeze delay, the median time from issuing the tap on the
worker's card to its `visibilitychange` reaching a local server was 183 ms
frozen and 180 ms awake. Ten switches each, alternating after one warm-up
switch. This includes input delivery and the request. It measures when the
page responds, not when the screen presents the frame.

### Measured (air/OS VM)

`tools/bench/wakeups/wakecount` counted 600 s of CPU time and wake-ups
(threads switched in after blocking) of every Summit process, with the
sites open in background tabs and `about:blank` selected, after 120 s of
rest. These are VM numbers (QEMU, llvmpipe): compare the columns,
not with hardware.

**Before** (Summit CI 20261217.0529, 20 sites, 12 GB VM): the web
processes used 539.5 s of CPU in one run (90 % of a core; one news front
page decoding a muted 1080p video took 501 s of it) and 70.1 s in another
(11.7 % of a core, 1185 wake-ups a second) where that video did not play.

**With freezing** (this change, 15 of the sites, 8 GB VM: the 20 ran it out
of memory; freezing after 60 s for the test, runs in the order on, off,
off, on, 16 tabs and 17 web processes in each):

| 600 s, 15 background tabs | Freezing off | Freezing on |
| --- | --- | --- |
| Web processes, % of a core | 97.6, 98.7 | 12.1, 14.0 |
| Web processes, wake-ups/s | 1502, 1485 | 1118, 1315 |
| The same without the page with paused MSE videos | 311, 284 | 184, 197 |
| Summit, % of a core | 4.8, 4.8 | 4.6, 4.5 |
| All Summit processes, % of a core | 103.6, 104.6 | 17.7, 19.7 |

The muted news video stopped decoding once frozen: its player had decoded
2387 and 2386 frames by the end of the runs with freezing, 22950 and 22996
without (the page still saw it playing); with freezing off it alone took
about 520 s of the 590 s. Most remaining wake-ups are one news page's
seven paused MSE players, whose threads polled 150 times a second each while
paused, frozen or not (#684, since fixed: below); a sports page holding a
WebSocket stayed awake by the rules.

**After #684** (paused MSE players block instead of polling; the same 15
sites, VM and order, 19 December): web processes 327 and 323 wake-ups a
second with freezing off, 183 and 232 with it on (93.3 and 94.1 % of a core
off, 7.3 and 10.8 % on); the news page with the seven paused players went
from about 935 wake-ups a second to 15. Switching back, freezing on: 91-239
ms, the newspaper front page 1925 and 1846 ms for its first switch (off:
1974 and 1103), as before.

**Switching back** (first frame after the tab is shown, ms, four switches
per tab after 70 s in the background, freezing on: frozen tabs):

| Tab | Freezing off | Freezing on |
| --- | --- | --- |
| News site | 319, 162, 145, 227 / 295, 219, 184, 195 | 258, 197, 177, 209 / 239, 141, 251, 179 |
| Documentation site | 300, 235, 148, 233 / 329, 206, 181, 142 | 242, 135, 166, 213 / 266, 197, 178, 154 |
| Newspaper front page | 1229, 190, 312, 694 / 2181, 500, 306, 704 | 1997, 225, 138, 439 / 2252, 310, 155, 506 |

(The first switch to the newspaper page is slow either way.) Frozen tabs come
back no slower.

**Pages that must keep working** (`SUMMIT_FREEZE_AFTER_S=30`,
`SUMMIT_FREEZE_WAKE_EVERY_S=60`, `SUMMIT_FREEZE_WAKE_FOR_S=5`, 200 s in the
background): a chat page on a WebSocket kept counting (never frozen: "awake:
websocket"); a playing music page went on playing (never asked); a 120 MB
XMLHttpRequest upload finished (refused while it ran, "awake: loading",
frozen once done); a page polling with `setInterval` (as mail pages do) froze four
times and woke three, its timer running 2-3 ticks in each 5 s wake, with
`freeze` and `resume` events; a page busy with a timer and a worker stopped
between wakes.

**Linux** (container, `summit-gnome` under headless cage, the 20 sites, 600
s; before: CI 0529; after: CI build of 2f56dba3, freezing after 60 s, runs
in the order off, on, on, off, 21 tabs and 22 web processes in each). WPE
already throttles hidden pages hard, so little is left to freeze:

| 600 s, 20 background tabs | Before | Freezing off | Freezing on |
| --- | --- | --- | --- |
| The 15 tabs that froze, CPU s | 2.2 | 1.1, 1.5 | 0.7, 0.9 |
| The 15 tabs that froze, wake-ups/s | 8.2 | 3.7, 6.5 | 4.8, 7.6 |
| Web processes without the sports page, % of a core | 0.56 | 0.72, 0.73 | 2.80, 0.57 |
| Web processes without the sports page, wake-ups/s | 12.8 | 20.4, 23.6 | 151.8, 23.5 |
| The sports page alone, CPU s | 10.9 | 55.1, 92.8 | 29.6, 121.1 |

Freezing cut the frozen tabs' CPU by about 40 %, a fifth of a per cent of a
core to an eighth; their wake-ups are mostly the web processes' own threads
and did not drop measurably. What remains is pages that stay awake by the
rules: a sports page on a WebSocket ("awake: websocket", 11-121 s, varying
with its live content), a news page playing a video with sound (about 15 wake-ups
a second), a page holding a lock or an IndexedDB transaction. In the first
run with freezing, a shopping page stopped responding while it still loaded,
before it answered the request to freeze (its compositor and the browser
then drew at 60 frames a second, the 2.80 % and 151.8 above); it froze
normally in the second run and did not hang in the others, so the cause is
open. Switching back (ms, four switches each after 70 s in the background;
the third tab's first switch is slow either way):

| Tab | Freezing off | Freezing on |
| --- | --- | --- |
| Fourth tab | 52, 73, 59, 49 / 44, 51, 42, 50 | 72, 39, 35, 40 / 47, 92, 54, 58 |
| Eighth tab | 52, 42, 32, 46 / 46, 45, 49, 48 | 33, 46, 53, 36 / 43, 45, 46, 50 |
| Eleventh tab | 340, 66, 59, 55 / 307, 52, 32, 51 | 343, 48, 39, 53 / 229, 41, 51, 41 |

## Memory Saver on air/OS (#735)

Preferences › Browsing › Memory chooses Off, Moderate, Balanced or Maximum; the line below it says how many tabs that
keeps on this computer. The rules are the shared ones (`core/MemorySaver.h`, [tabs-and-links.md](tabs-and-links.md)).

Every window publishes its tabs with the application's five-second tick (`BrowserWindow::PublishTabsToMemorySaver`):
when each was used, whether it plays, captures, downloads or has an edited form, and its process. About once a minute
`MemorySaverService` adds up the resident memory of Summit's processes, shares each process's among its tabs, and names
the tabs to unload. Their window asks the page whether a form has changes before it unloads the tab. A tab selected
again within 30 minutes of that stays longer the next time. A group's menu has **Unload Tabs**.

`SUMMIT_MEMORY_SAVER_TRACE=1` writes a line for each check; `SUMMIT_MEMORY_MIB=4096` pretends the computer has that much
memory.

## Fixture

`tests/fixtures/extensions/tab-discard/`: install it, read memory during the
first 20 s (three loaded background tabs) and after the discards, and read
the `[discard]` lines.

Verified on the X399 (24 Oct, td116 build): unloading three loaded
background tabs (Wikipedia, haiku-os.org, example.org) let their web
processes exit, and Summit's resident memory went from 490 to 236 MiB
(about 85 MiB a tab). `tabs.discard` answered with new ids, `discarded:
true` and the tabs' addresses; `tabs.query({discarded: true})` listed their
titles; the least recently used tab was chosen without an id; selecting one
loaded it again (`status: complete`); the shown tab and a missing tab were
refused; the tab strip kept the unloaded tabs' titles.

Unloading by itself was checked on the X399 (24 Oct, au116 build) with
`SUMMIT_UNLOAD_BELOW_MIB=10000000 SUMMIT_UNLOAD_AFTER_S=20`: three
background tabs were unloaded within 95 s, one a check, the shown tab kept
its page and the unloaded ones their titles.

The step before memory runs out was checked on the laptop (6 November,
Summit 98f7978 + this change on engine git20261105.1055) with
`SUMMIT_UNLOAD_BELOW_MIB=12000`, so that it acts below 6,000 MiB left: the
owner's ten tabs selected one after the other, 10 s apart. After the
fourth and again after the sixth was selected, the machine went below
6,000 MiB left between two samples and four background tabs were unloaded
each time (the shown one stayed); no 10 s sample saw less than 6,241 MiB
left, and the unloaded tabs loaded again when selected. A first build with
no pause between checks unloaded seven tabs in two checks 5 s apart, as the
first four processes had not ended yet.
