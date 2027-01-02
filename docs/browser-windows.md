# Haiku look, context menus and multiple windows

Added 26 September 2026, on top of the browser chrome in
[browser-ui.md](browser-ui.md).

## What the user sees

### Haiku look (default) and the Safari-like look

Edit › Preferences… › Appearance chooses between:

- **Haiku** (the default, also for existing profiles): tabs drawn with
  `BControlLook` like `BTabView` and WebPositive, directly under the menu bar,
  with a close box on each tab and a new-tab button at the end; below them a
  toolbar of real push buttons (Back, Forward, Reload/Stop, Home), a
  left-aligned address field that fills the width, a Go button, then the
  bookmark star (gold when the page is bookmarked), Downloads and extension
  buttons. Bookmarks-bar items rise as flat buttons under the pointer. Page
  progress is a `BStatusBar` in the status line, which also shows the address
  of the link under the pointer.
- **Safari-like**: the previous flat toolbar with a centred address field,
  the bookmarks bar, then rounded tabs, and a thin progress line.

The choice applies at once to every window and is saved as `interfaceStyle`
in `profile.json`. The Preferences window now belongs to the application, so
there is one for all windows; "Use Current Page" takes the front window's page.

### Context menus

A secondary click on a page shows a native menu built from what was clicked:

| Clicked | Items |
| --- | --- |
| Link | Open Link, Open Link in New Tab (in the background, after the current tab), Open Link in New Window, Download Linked File, Save Linked File As…, Copy Link, Bookmark Link |
| Image | Open Image in New Tab, Save Image As…, Download Image, Copy Image Address |
| Audio/video | Open Media in New Tab, Save Media As…, Copy Media Address (not for streamed `blob:` media) |
| Editable field | Undo, Redo, Cut, Copy, Paste, Force Paste, Select All |
| Selection | Copy, Search for “…” |
| Page | Back, Forward, Reload/Stop, Bookmark This Page, Copy Page Address, Select All |

Shift+right-click shows this menu even on pages that replace it with their
own (#638, Preferences › Browsing › Context Menu, on by default); Force Paste
types the clipboard's text into a field whose page refuses pasting. See
[clipboard-and-drag.md](clipboard-and-drag.md#force-paste-and-shiftright-click-638).

A linked image gets both the link and the image sections. Items that
extensions add with the `menus`/`contextMenus` API follow, under the
extension's name when it has more than one (as in Safari). *Save … As* opens
a save panel in Downloads; the file is downloaded as usual and then moved to
the chosen place.

A secondary click on a tab offers New Tab, Reload Tab, Duplicate Tab, Close
Tab and groups of further commands such as Move ▸ and Close Tabs ▸
([browser-ui.md](browser-ui.md)). A double click on the empty part of the tab
bar opens a tab.

### Many tabs (#135)

The tab bar handles any number of tabs, in both looks, as Firefox does:

- Tabs share the width up to 250 points each and shrink to an icon and a few
  letters (72 points in the Haiku look, scaled with the plain font; 80 in the
  Safari-like look). Below 100 points the close box shows only on the
  selected tab, as in Chrome; a middle click or the tab's menu still closes
  the others.
- Beyond that the unpinned tabs scroll; pinned tabs stay at the start. Arrows
  appear at both ends of the scrolled tabs (faint at an end); a click moves a
  tab, holding one keeps going. The wheel over the bar scrolls it a tab per
  notch (a touchpad smoothly). The bar keeps its own place, so the selected
  tab can be scrolled out of sight.
- Selecting a tab (a click, Ctrl+Tab, the List All Tabs menu, an extension)
  brings it wholly into sight. A tab opened behind the current one comes into
  sight too when both fit; otherwise the arrow on its side lights up (in the
  highlight colour) until it is seen or another tab is selected.
- A tab dragged past an end of the scrolled tabs scrolls them while it is
  held there, and comes wholly into sight where it is dropped.
- **List All Tabs**, the chevron after the New Tab "+", lists every tab of the
  window with its icon and title (playing and muted tabs say so), the current
  one checked; choosing one selects it. The menu lines up with the button's
  right edge and scrolls when it is taller than the screen.

### Tab groups (#106)

Tabs can be grouped as in Chrome and Firefox: a group has a title, one of
Chrome's nine colours and a collapsed state; its tabs are adjacent, after a
label of its colour (its title, or a dot), with a line of the colour under
them. A click on the label collapses or expands the group (a collapsed group
keeps only its selected tab in sight); the label's menu names it, colours it,
opens a new tab in it, ungroups it or closes its tabs. The tab menu's Add Tab
to Group makes a new group or adds the tab to another; Remove from Group takes
it out. Dragging a tab between two tabs of a group puts it in; dragging it over
its group's label or past its last tab takes it out. Pinned tabs are in no
group. List All Tabs lists each group's tabs under its name. Groups are saved
with the session, and extensions see and change them (`tabs.group`,
`tabGroups`): see `webextensions-tab-groups.md`.

Links now also behave as in other browsers: `target=_blank` and
`window.open()` open a tab after the opener (in front); a middle click or
Command-click opens a background tab (Shift brings it to the front); a
`window.open()` that asks for a size opens its own window, sized to the
request (the page gets the width and height it asked for; such a pop-up has
no bookmarks bar and can be as narrow as its menu bar, about 335 pixels), and
keeps its `window.opener`. Pop-ups need a click or key press, and one click
opens one window (#789); pages cannot open windows by themselves. **Open
Pop-up** in the notice of a refused one opens it as a link of that page: in
its container, by its rules and without an opener. Web app windows can be as small as 320×240.

### Multiple windows

- File › New Window (Alt+N), File › Close Window (Shift+Alt+W), Window › Move
  Tab to New Window; Open Link in New Window in the context menu.
- Every window is its own `BWindow`, so the Deskbar lists them under Summit;
  the Window menu lists them too, with the current one checked.
- New windows cascade from the front window. Closing the last tab of a window
  closes the window when another is open. History › Reopen Closed Window
  brings back a closed window with its tabs, not its groups and pins;
  closing the last one, or File › Quit, quits Summit and keeps every window's
  tabs and frame for the next start (see Starting and closing below). A
  start with addresses (a link opened from another application while Summit
  was not running, or `Summit https://…`) brings back the saved windows too
  and opens the addresses as new tabs of the window in front, the last one
  restored; with Start fresh it opens just the addresses (#94).
- A shutdown or restart of the system quits Summit the same way, without the
  downloads question, and the next start reopens its windows (#58).
- Bookmarks, history, the bookmarks bar and the look are shared: a change in
  one window shows in all of them.
- The list of downloads opens by itself when one starts. It then leaves the
  keyboard with the page and goes after 5 seconds, unless the pointer is on it.
  Command+J goes into it. Opened with its button or Command+J it has the
  keyboard, and closes when another window is used.
- Downloads are reported in the window whose page started them. Quitting with
  downloads running asks once, for the whole application (#729).
- Extensions: `windows.create()` opens a real window; commands naming a tab or
  window go to that window, others to the front window; `windows.remove()`
  closes the window unless it is the last one.

### Starting and closing (#728, #729)

Preferences › General › Starting and Closing (`StartupPreferences`):

- **When Summit starts**: *Keep windows and tabs* (`restoreSession`), *Keep
  tabs but load none* (`startUnloaded` too) or *Start fresh*. It holds after
  a normal quit, a shutdown and a crash alike. With *load none* the selected
  tab shows its title, its address and a Load Page button instead of the page
  (`BrowserWindowUnloadedPage.cpp`); selecting a tab, Reload or an address
  loads as usual. Summit's own pages always show.
- **Pages to open at every start** (`startPages`, at most 20), one address a
  line; Use Open Pages takes the tabs of all windows. They open after the
  restored tabs, leaving out those a restored window already has, and not
  after an update's restart or when a web app was started.
- **Open Summit when I log in** is a link in
  `~/config/settings/boot/launch`, not a setting of the profile.
- **Ask before** closing a window with several tabs, closing a tab group, and
  quitting while files download, each with its own switch (`closeWarnings`).
  Cancel is the default button, and Don't ask again counts only when the
  person goes on. Nothing is asked when the system shuts down, in automation,
  for a close an extension or an assistant asked for, or for the last window
  when its tabs come back at the next start.

### Defaults for every site (#730)

Preferences › Site Permissions starts with what a site without an answer of
its own gets: media that start by themselves (`autoplay`, moved here from
Browsing) and **Don't let sites ask to send notifications**
(`blockNotificationRequests`): a request is refused unasked and nothing is
saved, so the site may ask again once the box is cleared. Sites already
allowed or blocked keep their answer; private windows follow the default too.

**Mute Site** in a tab's menu (on air/OS under This Site ▸; `mute-site` in the command list) silences
every tab of the site, now and after a restart (`mutedSites`, by host name).
Unmute Tab lets one of its tabs be heard until it leaves the site. Muted
sites are in the Site Permissions list as Sound: Muted, where Allow or Remove
unmutes them. A private window follows the list but can't add to it.

### What Reopen Closed Tab keeps (#818)

The profile keeps the last 25 closes. The tabs closed in one action (Close
Other Tabs, Close Tabs to the Right, a group) are one close, however many they
are, and Reopen Closed Tab brings them back one after another, the last closed
first; Undo brings all of them back at once. In all at most 4,096 closed tabs
and 1 MiB of addresses and titles are kept.

Each tab comes back to what it was in: pinned (with its own address and name,
and in its folder of pins), in its group and the groups around that, in its
container and in its space ([spaces.md](spaces.md)). An open group of that space
with the same title and color in the same place is taken for the same group;
else the group is made again. The window goes to the tab's space. A tab whose
space is not known (closed before this was kept) or was deleted opens in the
space on show. The front end sets
`PageRecord::closedPlace` (`ClosedPlace`) before `Profile::RecordClosedSession`
and puts the tab there when it reopens it; GNOME, KDE and air/OS do.
`ReopenedWindow()` turns the tabs of a closed window into a window session with
its pins, folders, groups, containers and spaces. A temporary container is not kept: it
ends with its tabs.

In the profile file such a close is one item, a closed window with the places
of its tabs in `indexes` (more than 512 tabs are several items). A version of
Summit from before reads it as a closed window. Private and Tor windows' tabs
are never written. A tab's place is in its item: `pinned`, `pinTarget`,
`pinTitle`, `pinFolder`, `groups` (outermost first), `container` and `space`
(its id), each only when it has one. Versions from before ignore them.

### Back/forward lists across restarts (#627)

Each tab keeps its back and forward lists, and where each page in them was
scrolled to, when Summit quits and starts again, when it is reopened with
History › Reopen Closed Tab (or a closed window with its tabs), and when it
is unloaded to save memory ([tab-discarding.md](tab-discarding.md)). The
page comes back at its place; Back and Forward go where they went before.

- Never kept: private and Tor windows' tabs, off-the-record tabs (#345), and
  the sync sign-in pages (`SyncAuthorizationURL`). Form contents and POST bodies are
  never written (a page sent with a form loads again without it).
- At most 256 KiB per tab: on air/OS the engine keeps the entries nearest the
  current one (older first, then newer) that fit; a larger list on Linux is
  left out and the tab reopens at its address alone. All tabs of the profile
  file together keep at most 4 MiB of lists (5.3 MiB as base64, open windows
  first, then closed tabs newest first); the tabs past that keep their
  address only. With 100 tabs of a dozen entries (4 KiB each) the profile
  file is 0.56 MB; with 100 tabs at the per-tab limit it stays at 5.6 MB.
- Forget This Site and clearing history drop every closed tab's list, which
  could hold the forgotten pages under another address.
- On Android (#694) the same lists come back after a restart (also when the
  system ended the app), with *Undo* after closing a tab and for an unloaded
  page. Private, Tor and off-the-record tabs save none.
- The lists are stored in `profile.json` as written (base64), like the rest
  of the session: main has no profile encryption yet (the private key store
  is on another branch); once it does, they should be encrypted with it.
- Checked on 17 December 2026 in a QEMU air/OS VM over the MCP server
  (`tests/SessionStateTests.cpp` for the file): three pages scrolled to
  5000, 3000 and 1500 px and Back to the second came back after quit and
  start, Reopen Closed Tab and unloading, each at its place, with Back and
  Forward; after scrolling the current page further (3500 px with a script,
  then 5500 px with the wheel) and quitting at once, it came back there; a
  private window's pages and closed tab left nothing in the
  file; 100 restored tabs with real four-entry lists (about 460 bytes each)
  made a 78 KB profile (16 KB without the lists).

## How it works

- `src/ui/SharedProfile.*` owns the profile: every window reads it with
  `Read()` and changes it with `Change()`, both under one lock, and every
  window (and the application) gets `kProfileChanged` with what changed.
  Visits and title updates are saved with the next session save; everything
  else at once. Each window publishes its tabs under its own key
  (`SetWindowSession`), and the profile is saved with the windows in key order.
- `profile.json` gains `windows` (tabs, selection and frame per window) and
  `interfaceStyle`. `tabs`/`selected` still hold the first window, so older
  builds can read the profile, and older profiles load as one window.
- `src/main.cpp` keeps the windows (front first), opens them (`kNewWindow`),
  and runs the quit: windows close one at a time so pages can ask about
  unsaved work; if one stays open, the quit stops. A window's close box asks
  the application (`kCloseWindowRequest`), which quits if it is the last.
- Before a shutdown the registrar sends each application `B_QUIT_REQUESTED`
  with `_shutdown_` and cancels the shutdown on a reply whose `result` is
  false; an application that has not quit after 3 s is killed. Summit's own
  quit answers "not yet" several times (`QuitRequested`), so
  `DispatchMessage` keeps the registrar's request unanswered, writes the
  profile at once and starts the quit. Only a page that keeps its window open
  answers it, with false, which cancels the shutdown as it should.
- Each window keeps its own `FaviconCache`; when one stores an icon, the
  others drop their copy and reread it from disk.
- Back/forward lists (#627): `PageRecord::sessionState` holds a tab's list
  as the engine's opaque bytes; `Profile::Serialize` writes it base64 as
  `sessionState` beside the tab in `windows[].tabs` and
  `closedSessions[].tabs` (never in history, bookmarks or the legacy
  top-level `tabs`) within `kMaxTabSessionState` and `kMaxSessionStateTotal`
  (`src/core/PageRecord.h`); a damaged or oversized one is dropped on load.
  Recently closed tabs and windows share a separate 4 MiB in-memory
  allowance for these lists (#705). The newest sessions get priority.
  Tabs beyond the allowance keep their address and title and reopen by
  address. Saving still gives open windows first use of the file's 4 MiB.
  Forgetting history releases the closed tabs' list buffers.
  air/OS: `BWebKitView::SessionState()` encodes `WebPageProxy::sessionState()`
  on the main thread (format 1 in `WebKitSessionState.cpp`: per entry the
  frame's addresses, title, `history.state`, sequence numbers, scroll
  position, page scale and child frames; at most 1000 entries, 16 frame
  levels), answering nothing for a page whose data store is not persistent.
  `RestoreSessionState()` checks the whole blob on the calling thread
  (`B_BAD_DATA`: the host loads the address instead) and calls
  `restoreFromSessionState` before the tab's first load. `BrowserWindow`
  refreshes `Tab::sessionState` when a load finishes, when another tab is
  selected, and before a tab is closed, unloaded or its window saved, so a
  session save asks the engine nothing. Linux: `Tab::sessionState()`
  serializes `webkit_web_view_get_session_state()` (or the unloaded tab's
  `fState`); `Window::newTab` turns a saved one back into `fState`, which
  `createPage` restores. WPE's encoding leaves out form data and POST bodies
  in Summit (`WebKitWebViewSessionState.cpp`, `USE(SUMMIT)`).
  The current page's place reaches the list while the person stays on it:
  with composited scrolling WebKit learned it only when the page was left,
  so `WebPage::didChangeScrollOffsetForFrame` starts the 300 ms
  scrolled-page timer and `pageStoppedScrolling` sends the item to the UI
  process (`HistoryItem::notifyChanged`, `USE(SUMMIT)`). `SharedProfile`
  counts a changed list as a session change, so the save at quit writes it.
- `TabStrip` (`src/ui/Chrome.cpp`) computes one `Layout` for its width and
  tab count (scroll area, tab width, arrows, New Tab and List All Tabs
  buttons, and where each unpinned tab and group label starts) that drawing,
  hit testing and dragging all use. The scroll offset is in pixels (since tab
  groups: labels are narrower than tabs); the arrows step to the next tab or
  label boundary and the wheel scrolls a tab's width per notch. `SetTabs` scrolls only when
  the selection changes or tabs are added, not on the title and progress
  updates that rebuild the labels all the time; a window still being set up
  (a restored session, before `Show()`) marks no tab for attention. The List
  All Tabs button sends `kTabListMenu` to the window, which builds the menu
  (`ShowTabListMenu`) from its own tabs.
- An open `BPopUpMenu` holds its window's close lock. The page, tab and
  bookmark menus are `CancellableMenu`s that close as soon as their window
  starts closing (found when quitting with a context menu open hung).
- Engine (`Source/WebKit/UIProcess/haiku/WebView.cpp`):
  - The context menu proxy sends `B_WEBKIT_CONTEXT_MENU` with the hit test
    (link, image, media, selection, editable) and the extension items that
    match it, then dismisses WebKit's own menu. The host runs an extension
    item with `BWebKitView::PerformContextMenuExtensionItem(token)`, which
    calls `WebExtensionContext::performMenuItem` as a user action.
  - `API::UIClient::createNewPage` sends `B_WEBKIT_NEW_PAGE_REQUESTED` and
    keeps the opener's configuration and completion handler until the host
    creates a `BWebKitView` with the request identifier (the engine then loads
    the page itself) or calls `BWebKitView::DeclineNewPage`.
  - Link navigations with the middle button or Command are refused and sent to
    the host as `B_WEBKIT_LINK_OPEN_REQUESTED`.
  - `mouseDidMoveOverElement` sends `B_WEBKIT_LINK_HOVERED` when the link
    under the pointer changes.
  - `JavaScriptCanOpenWindowsAutomatically` is off, as on GTK and WPE.

## Tests

`build-host/summit_tests` covers the new profile fields (several windows with
frames, the style, and a profile from an older build). On the workstation the
following were driven over VNC with `tools/bench/vnc-input.py` (whose `key`
command now takes any character and `--mod alt/ctrl/shift`):

- New Window, the Deskbar and Window menu lists, switching windows with both;
- link, linked-image, editable-field and tab menus; Open Link in New Tab;
  Save Image As… (a 330×231 PNG landed under the chosen name); Move Tab to New
  Window;
- `target=_blank`, `window.open()` into a tab and into a sized pop-up window
  (the opener saw a window object), middle click, and a blocked automatic
  pop-up;
- switching between the two looks while two windows were open;
- Quit with three windows and a context menu open, then a restart that
  reopened all three at their places; closing one window, and closing every
  tab of a window.

## Not done

- Tab groups: a group cannot be dragged as a whole by its label (its tabs
  can, one at a time, and `tabGroups.move` moves it), nor moved to another
  window from its menu; closed groups are not in Reopen Closed Tab.

- List All Tabs has no close button per tab and does not scroll itself to the
  current tab when it is taller than the screen; the tab bar does not animate
  its scrolling.

- Dragging a tab out to make a window, or between windows; Move Tab to New
  Window reloads the page there (its back list stays behind).
- No Copy Image (only its address), no Inspect Element.
- The legacy (WebKitLegacy) build was not updated or compiled; it is retired
  since 30 October 2026 (#120): the Makefile and CMake now refuse it.

## Installed

The workstation desktop launcher `/boot/home/Desktop/Summit-current.sh` points
to `bundle-s_6szlm3` (the `SkiaCGMiPGO` engine rebuilt with these engine
changes). The previous launcher is `Summit-current.pre-windows-20260926.sh`.
A Summit already running from another bundle keeps the old interface until it
is restarted. Test launches used `/boot/home/summit/claude-mw-launch.sh BUNDLE`
with the profile `/boot/home/summit/claude-mw-profile`.

## The small window (#716, air/OS)

File › New Small Window (Command+Option+N) opens an empty window with one page, its address and no tabs
(`BrowserWindowSmall.cpp`); File › Open in Small Window opens the page in one. In a small window, Open in Main Window
has the same keys and moves the page as it is into a tab of the frontmost ordinary window. New tabs and middle-clicked links of a small window open
in that window too; a link that opens a page of its own gets another small window. Small windows are not part of the
session, and links from other applications never open in one unless a rule says so.

Its pin, **Keep Above Other Windows** (#841), keeps this window above the others, Summit's own ones too; Preferences ›
General › Tabs has "Keep small windows above other windows" for new ones (`Profile::smallWindowsAbove`, off). Such a
window floats above all (`B_FLOATING_ALL_WINDOW_FEEL`), and is then on every workspace. The system would also put it in
front of Summit's alerts, file panels and lists, so it is an ordinary window while it, or a window of Summit's that shows
no pages of its own, is the active one (`BrowserWindow::LookAbove`, asked again whenever a browser window or the
application becomes active or stops being so).

With several spaces the arrow of Open in Main Window, and File › Open in Space, open the page in the space chosen
(#1371). Preferences › General › Tabs can close small windows that were not used for 6, 12 or 24 hours
(`Profile::smallWindowHours`, never by default; `BrowserWindow::LookAtSmallWindow`): their pages are then under History ›
Recently Cleaned. One that plays, captures or waits for its site stays.

## Where links open (#715, air/OS)

Preferences › Link Handlers has the rules of [tabs-and-links.md](tabs-and-links.md#link-routing), the place for other
links from applications, other names for sites, and a field to test an address (`LinkRulesPreferences.cpp`).
`LinkRouter.cpp` keeps them for every thread and turns names into this computer's containers, spaces and profiles.

- **Links from applications**: every start of Summit hands its pages to the running one, with the signature of the
  application that started it (its parent team; a shell has none). `OpenRoutedLink()` in `main.cpp` opens them.
- **Links between sites**: a clicked link that opens a page of its own is routed by the window; for the others the
  engine asks `RoutesPageLink()` (`BWebKitView::SetLinkRouter`). Private windows and visits off the record keep theirs.
- **Another profile** gets the link with `--routed-link`, so that its own rules do not send it back.
- **Other site names** are put in by the navigation filter (`LinkPrivacyService.cpp`), once a navigation: a site that
  redirects back to its first name is left alone.
