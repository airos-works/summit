# Browser chrome: Home, bookmarks bar, History and Bookmarks tabs, favicons

(Multiple windows, context menus and the Haiku look came later; see
[browser-windows.md](browser-windows.md). The developer tools are in
[developer-tools.md](developer-tools.md).)

Added 26 September 2026. The sidebar (Start Page / Bookmarks / History
buttons and a list) is gone; each of its jobs moved somewhere else.

## What the user sees

- **Home button** (toolbar, after Back and Forward; also View › Home,
  Shift+Alt+H, and History › Home) opens the home page. Edit › Preferences…
  sets it: type an address, or use *Use Current Page* / *Use Start Page*.
  Empty means the built-in start page. The value is kept as typed and resolved
  like the address bar when Home is pressed, so a non-address searches.
- **Bookmarks bar** under the toolbar, as in Safari's Favorites bar. It shows
  bookmarks flagged for the bar, with their icons. Click opens in the current
  tab; middle-click or Alt-click opens a new tab; the secondary button offers
  Open, Open in New Tab, Remove from Bookmarks Bar and Delete Bookmark.
  Bookmarks that do not fit go in a » menu. View › Hide/Show Bookmarks Bar
  (Shift+Alt+B) or Preferences toggle it. (Since 19 October bookmarks are in
  folders, which the bar opens as menus, and can be edited, dragged, imported
  and exported: see [bookmarks.md](bookmarks.md).)
- **Star button** (toolbar) is filled when the current page is bookmarked. It
  offers Add to Bookmarks Bar / Add to Bookmarks, or Remove from Bookmarks Bar
  / Remove Bookmark. The Bookmarks menu has the same commands (Alt+D,
  Shift+Alt+D) and lists up to 40 bookmarks.
- **Bookmarks › Show All Bookmarks** (Alt+B) opens a *Bookmarks* tab: the bar's
  bookmarks, then the others, each with its icon, with a search field. Clicking
  one opens it in that same tab; Back returns to the list.
- **History › Show History** (Alt+Y) opens a *History* tab grouped by day —
  Today, Yesterday, then e.g. "Tuesday, 22 September 2026" — with each page's
  icon, address and time, and a search field. Entries saved before visits were
  timed are grouped under "Earlier". The History menu lists the 15 most recent
  pages (in a container with a history of its own, #1318, that one's) and has
  Clear History….
- **Favicons** appear on tabs, the bookmarks bar and both built-in pages. A
  loading tab keeps its icon with a dot on its corner.

There is one History tab and one Bookmarks tab: the menu commands select an
open one instead of opening another. A built-in page is rewritten when it is
opened, reloaded, selected after something changed, or returned to with Back
or Forward. It does not reload itself while you are looking at it (that would
lose the scroll position and search text); Reload brings it up to date.

## Toolbar icons

The toolbar uses Font Awesome silhouettes converted to native Haiku vectors
(9 October 2026). All controls share a padded 20-point canvas, with individual
optical sizing. The vectors render at the actual display density and use the
current theme's text color, including private windows and disabled controls.
A filled gold star identifies a bookmarked page, an amber triangle identifies
a certificate warning, and Reader mode turns green when active. Native and
flat button appearances both retain pressed and hover feedback.

![Font Awesome toolbar in the native Haiku appearance](screenshots/toolbar-icons.png)

Sources, attribution and regeneration instructions are in
[artwork/README.md](../resources/artwork/README.md). No icon font is required.

As of 9 October 2026, both interface styles omit the Go button. Enter in the
address field still navigates. Downloads opens the folder without an error
dialog when Tracker reports `B_ALREADY_RUNNING`: that status means the existing
Tracker received the folder reference. Native checks in `bundle-b46l7ic6`
verified Enter navigation, the absent Go button and three repeated Downloads
clicks in each style (34 checks total).

## Address field type-ahead

Added 2 October 2026 for [issue #8](https://github.com/jmgasper/summit/issues/8),
working like Firefox's address bar:

- **Completion in the field.** Typing the start of a site you have visited or
  bookmarked completes it in the field: "pul" becomes "pul**setasmania.com/**",
  the completed part selected, so the next key replaces it if it differs and
  keeps it if it matches; Enter goes to the site. "www." is left out unless you
  type it, and a scheme you type limits completion to that scheme. Once the
  text reaches into a path, the next path segment is completed
  ("github.com/jm" → "github.com/jm**gasper/**"). Backspace removes the
  completion and keeps what you typed; completion only happens while typing
  forward at the end, never with spaces (that is a search).
- **Undo and Redo** in the field on air/OS (#770) take back a run of typing, a paste or
  a cut, without the completions (`AddressUndo` in `src/core/AddressField.h`). The
  oldest step is the page's address, and Undo after Escape returns what was typed.
- **Out of the list** (#1365). Shift+Delete on a row removes the page from the
  history and from the typed addresses (`Profile::RemoveSuggestion`); bookmarks
  and open tabs stay. "Never suggest this site" (`neverSuggest`, synced) leaves
  out a site's pages, with its subdomains and bookmarks, and doesn't complete
  its address. Its open tabs still show. Forgetting the site takes it off this
  list, except in a version of Summit that doesn't have it. Clearing the history
  doesn't. On air/OS and Linux both are in a row's menu (on Linux right click or
  the Menu key), and Settings › Privacy has the list of sites.
- **The list under the field** shows what Enter will do (visit the completed
  site or the address typed, or search with the chosen engine), then matching
  pages from history and bookmarks — every typed word must appear in the page's
  address or title — with title, short address and site icon, and a search row.
  Up and Down move through it (the field shows the row's address; moving past
  the ends returns to what you typed), Enter or a click opens the row, Escape
  closes the list and a second Escape puts the page's address back. The list
  closes when the field loses the focus, the window moves or is deactivated.
- **The order of the list (#1330)**, on Windows; the others follow. `AddressRows` in
  `src/core/AddressField.h` makes it for every front end:
  1. What Enter does with the text as it stands: "Go to …" for an address or the
     completed site, a search with the engine's name, an open tab, a result, or a
     command chosen for this text before. If the field completed an address,
     Enter goes there, the search for what was typed is right below, and such a
     command is further down.
  2. Pages: open tabs, bookmarks and history, as many as leave room for the
     rest, and at least four.
  3. The search engine's suggestions, if they are on. They arrive late and go
     in here, or at the end if the chosen row would move.
  4. Commands and settings. They come before the pages if a word of the name
     begins with what was typed, that is three letters or more, and no page's
     address or title begins with it ("new tab").
  5. The search one key away when Enter opens a typed address, then the other
     engines.

  Nothing is there twice.
- **Ctrl+Enter and Alt+Enter** (#824; on Android with a keyboard;
  on air/OS they are the Control and the Command key, which a keymap can swap,
  and a click on a row with the Command key opens a new tab too).
  Ctrl+Enter opens `www.word.com` for one word (`WordAddress` in
  `src/core/Address.h`; without letters that were filled in). Text with a dot, a
  space, a scheme or a port, and a row chosen in the list, open as with Enter.
  Alt+Enter opens what was typed or chosen in a new tab beside this one, in the
  same container and the same kind of window; a row that switches to an open tab,
  runs a command or copies a result does the same as with Enter. Both together
  work too. The keys are in GNOME's Keyboard Shortcuts window and in KDE's
  and air/OS's and Windows' Preferences › Shortcuts, and in Android's list of an
  app's shortcuts (Meta+/).
- **Ranking.** Sites and pages are weighted by how often they were visited
  (history now counts visits, `visits` in `profile.json`) and how recently:
  ×100 within 4 days, ×70 within 2 weeks, ×50 within a month, ×30 within three
  months, ×10 after that. Bookmarks count as one recent visit. Sites whose name
  starts with the typed text rank above pages that only contain it.
- **Where an address leads (#722).** When a typed site lands on another one
  (gmail.com on mail.google.com) within 20 seconds, Summit remembers it:
  typing its start suggests the page it led to. At most 500 per profile, in
  `profile.json` as `typedRedirects`, without the landing address's query;
  the entry then opens the address as typed. Forgotten with the history and
  with Forget This Site, and when the address stops leading elsewhere. Not in
  private or Tor windows, and never synced.
- **E-mail addresses (#722).** `ann@orchard-works.com` offers the site
  orchard-works.com. Mail services everyone uses and local names do not.
  Return still searches.
- **Return goes to an open tab first (#722)**, in Preferences › General (off
  by default, `openTabFirst`, synced): when the typed or completed address is
  open in a tab, or a tab is on the site whose front page was typed, Return
  switches to it.
- **Rows hold still (#722).** Suggestions that arrive late are put around the
  row under the pointer and the selected one. On air/OS an extension's rows
  arrive late, and the search engine's, which only come at the end.
- On Android, what is typed right after Ctrl+L, Alt+D, F6, Ctrl+T or
  Ctrl+Shift+N waits until the address field has the focus
  (`browser/AddressFocus.kt`).
- `src/core/AddressField.{h,cpp}` has these four, with
  `tests/AddressFieldTests.cpp`; its header says how a front end uses them.
- **Suggestions from the search engine (#825).** Off until the person turns it
  on (Preferences › General, on Windows Search, on Android Settings › Search
  engine and home page: *Show suggestions from the search engine*), as what is
  typed then goes to the chosen engine; the
  line under the switch names it. Never in private or Tor windows or in a tab
  off the record, and not synced. `src/core/SearchSuggest.{h,cpp}` decides:
  nothing is sent for addresses and what may become one, paths, names of the
  home network that were visited, bangs and keywords, or what looks like a
  password, a key or a long number. This is a guess: a password that is plain
  words, or the first letters of any, cannot be told from a search. It asks 200 ms after the last key and at
  most twice a second, gives an older request up, and after a refusal (429)
  or repeated errors waits, longer each time, up to half an hour. The request
  is https only, without cookies, by Summit's network settings, and the
  answer has a size limit. At most four rows, marked with the engine's name,
  come after the person's own; what Return does never changes. Answers are
  kept in memory for ten minutes and forgotten with the history. One's own
  engine takes part with its address for suggestions
  (`tests/SearchSuggestTests.cpp`).
- The logic is in `src/core/Suggest.{h,cpp}` (host-tested in
  `tests/CoreTests.cpp`); the list is `src/ui/AddressSuggestions.{h,cpp}`, a
  borderless window floating over the browser window that never takes the
  focus; `BrowserWindow::AddressModified()` drives both from the field's
  modification messages.

### In the sidebar (#1036)

This is air/OS; [linux.md](linux.md) and [windows.md](windows.md) say what is
different there.

*Side of the sidebar* (Settings › General, under *Show vertical tabs in a
sidebar*; `sidebarSide` in the profile, #1378) puts the vertical tabs on the
left, as at first, or on the right, in every window at once. So do the menu of
the sidebar's empty part, View › **Sidebar on the right** and the command
**Move sidebar to the other side**. On the right its left edge is the one to
drag, Compact Mode brings it from the right edge (not while a button is held,
since the page's scroll bar is there), and cards and lists of tabs open to its
left. Developer tools docked beside the page go to the left then, where an
extension's sidebar always is.

*Show the address field in the sidebar* (Settings › General; off at first,
`addressInSidebar` in the profile) puts the field over the tabs while the
vertical tabs are shown and not collapsed, with Back, Forward, Reload, the
bookmark and the downloads button above it. Only the menu bar is then above
the page. Every other button keeps a place:

- The shield, the lock or the warning sign, and the camera, microphone and
  screen icons stay in the field. In a narrow field the site's own part of
  the address stays in view, as in the toolbar (#434).
- Reader, Translate, the feed and the .onion button, the zoom, the VPN
  button, page actions and the badges of a profile or a private window are in
  a line under the field, while they apply.
- Extensions' buttons have the next line, those that do not fit its menu.
- Home and Page tweaks are not shown: they are in the View menu.

The sidebar's edge stops where the buttons need the room.

With the tabs in a row, with the sidebar collapsed, in Focus Mode, in small
windows and in the mobile view all of it is in the toolbar as ever. Moving it
keeps what is being typed. Command+L and F6 reach it in both places, in
Compact Mode with the sidebar sliding in, where the top edge brings the menu
bar alone. *Hide the toolbar while scrolling down* does nothing then. The
suggestions under the field are wider than a narrow sidebar
(`BrowserWindow::PlaceAddress()`).

## Reload and Stop while a page loads (#812, #813, #821)

Reload (Command-R, View › Reload) always reloads. While an address the user
entered is under way it asks for that one again; otherwise it reloads the page
the tab shows. The toolbar's button is Stop while the tab loads, and so are
View › Stop and Escape: in the page, which gets the key too, and in the address
field when nothing typed is left to give up.

A new tab stopped before its first page came keeps the address, and Reload
loads it (`BrowserWindow::ReloadPage`, `AddressToLoad` in
`src/core/PageAddress.h`). A tab that a page opened is `about:blank` until its
page is there.

## Address and tab shortcuts

- Type part of a title or address and choose **Switch to Tab** to return to
  an open page. The tab number distinguishes copies of the same document.
  Group and container names appear where available. Enter on the original
  input keeps its usual behaviour. A tab in another container is only offered:
  Return never goes to it, and the page itself stays in the list, to open here.
- For a single query, choose another provider under **Search with**. The
  next search uses your usual engine. Tor windows keep their onion search.
- Type a **!bang** (`!w summit`, `summit !gh`): the site's own search opens
  without a search engine in between, from Kagi's list that ships with
  Summit. See `docs/bangs.md` (#624), which also describes the private
  windows' search engine.
- Type what you want to do: **commands in the address field** below.
- **Edit › Copy Address**, **Copy as Markdown** and **Copy Link with
  Highlight** (also in the selection's context menu) copy the page's clean
  address, a Markdown link, or a link that opens the page at the selected
  passage. See `docs/link-and-network-privacy.md` (#644).
- Choose **Paste and Go** from the address field menu. On Android, long
  press the address. An explicit HTTP or HTTPS link opens in the current
  tab. Ordinary words stay in the field until you submit them.
- Pin a web page from the tab menu. On Android, use the menu on the tab
  card. After following a link, choose **Back to Pinned Page** to return or
  **Use Current Page as Pin** to change the destination. Session restore
  keeps the last page and the saved destination separately. Unpinning clears
  the destination. On air/OS and Linux, pinned tabs hold their place: see
  [Pinned tabs, tab clean-up and link preview](#pinned-tabs-tab-clean-up-and-link-preview-632-633-645).
- Turn on **Cycle through recently used tabs with Ctrl+Tab** in preferences
  to alternate between the last two tabs. Hold Ctrl and press Tab again to
  go further back, or Shift+Tab to reverse. Release Ctrl to switch, or press
  Escape to cancel. The order resets on restart. This setting starts off
  and leaves the numbered shortcuts and the visible tab order alone.

## Words in menus and buttons (#1049)

On air/OS and Haiku names of commands, buttons and windows are in sentence
case ("Close other tabs", "Save as PDF"), as the system's own programs have
them, and the window with the browser's choices is Settings (Command+,). The
other platforms keep their own ways: these documents use the shared names,
"Preferences" and "Close Other Tabs". Names that come from `src/core` for all
platforms go through `src/core/Wording.h` (`SUMMIT_SETTINGS`,
`PlatformCase()`); pages Summit makes, such as the history, are the same
everywhere.

## The tabs and the bookmarks bar with the keyboard (#1049)

On air/OS. F6 takes the keyboard from the address field to the tabs, the
bookmarks bar (where it has bookmarks) and the page; Shift+F6 goes the other
way, Escape goes back to the page. An outline shows the item that has it, and
the status line its name: a pinned tile or a collapsed sidebar shows only the
icon. Compact Mode keeps the sidebar or the toolbar in sight meanwhile.

| Keys | In the tabs |
| --- | --- |
| Arrow keys | The next tab, pinned tile, folder, bookmark, group, media card button or space that way |
| Page Up, Page Down, Home, End | A page further, the first tab, the last one |
| Return | Shows the tab and gives the keyboard to its page; opens a bookmark, a folder or a group; presses a button |
| Space | The same, and the keyboard stays in the tabs |
| F2 | Edits the name of a tab, a pin or a folder in its row (#1359) |
| Delete | Closes the tab (a pinned one as *When closing a pinned tab* says) |
| Left, Right | In the vertical tabs a group folds and unfolds; Left goes from a tab to its group |
| Menu key, Shift+F10 | The item's menu |

In the bookmarks bar Left, Right, Home and End go through the buttons, Return
opens one and Down opens a folder. Screen readers see every item with its
name and state (`src/ui/ItemAccess.cpp`, air/OS only); where the arrow keys go
is `src/core/KeyFocus.h`, tested in `tests/KeyFocusTests.cpp`.

## Pinned tabs, tab clean-up and link preview (#632, #633, #645)

On air/OS and on Linux (GNOME and KDE); Android has the second of the points
below (#1358). The rules are shared in `src/core/TabHygiene.*` and `src/core/LinkPreview.h`, tested by
`summit_tab_hygiene_tests`.

**Pinned tabs hold their place (#632).**

- Closing a pinned tab (Command+W or Ctrl+W, a middle click, **Close Tab**)
  unloads it and takes it back to its pinned page. It keeps its place and
  waits, faded, until it is selected. Closing its tab keeps the pin in
  the profile. **Unpin Tab** removes it. Preferences › Tabs › **Closing a pinned tab** offers
  *Unloads it and goes back to its page* (the default), *Unloads it* (the
  page it showed stays) or *Closes it*. A tab that cannot be unloaded (with
  Developer Tools open, for example) goes back to its page loaded. A pinned
  tab playing sound or using the camera stops: closing it is the way to
  stop it.
- A link in a pinned tab to another site (by registrable domain, an ordinary
  click) opens a preview over the tab, or a tab next to it when a preview is
  already open. Links within the site stay in the tab. Private windows do
  not apply this.
- A pinned tab that is at another page than its pin has a slash after its
  icon and "not on its pinned page" in its description (#1357, air/OS). A
  click on the icon takes it back; **Return all pinned tabs to their pages**
  in the space's menu does that for all that are shown.
- **Edit Pin…** in a pinned tab's menu gives it its own name and changes its
  page. **Separate from Pin** moves the page it has wandered to, with its
  back list, into an ordinary tab after the pins and takes the pin back to
  its page.
- After a close by the mouse the tabs across the top keep their width while
  the pointer stays over them, so that the next tab's cross comes under it
  (#930). After the last one of the row the others grow to where it ended.
  They get their own width again when the pointer leaves or a tab opens. On
  GNOME libadwaita does this.
- Unloaded tabs are drawn faded, their icons greyed out. On air/OS: in the
  tab strip, the vertical tabs and their pinned tiles, **List All Tabs**,
  the address field's **Switch to Tab** rows and the mobile tab bar, with
  dimmed titles. On KDE: the tab bar (dimmed titles too), the sidebar
  tiles and List All Tabs. On GNOME: the tab bar's icons, the sidebar rows
  (dimmed titles) and tiles; GNOME's List All Tabs menu cannot style its
  items. On air/OS, GNOME and KDE a title is dimmed no more than can be read, 4.5:1
  (#1252, `ReadableFade` in `src/core/SpaceTheme.h`); the icon says the rest.
- A pinned tab whose page counts unread items in its title (`(3) Inbox`,
  `[12] Chat`, `Inbox (5) - Mail`, `3 unread messages`, `• Slack`) shows the
  count as a badge on its tile (a dot when the title only marks that there
  is something new; Linux's horizontal tab bars show a dot and the tooltip
  says the count), and the count is left out of its title. Years, dates,
  times and version numbers are not counts. **Show Unread Count** in the
  pinned tab's menu turns it off for that site; Preferences › Tabs ›
  **Show unread counts from pinned tabs' titles** for all of them.
- The pin's name and page and the tabs' last use survive restarts
  (`WindowSession::pinTitles`, `lastUsed` in the profile).

**New tabs (#1372, air/OS).** Preferences › General › Tabs has where they open:
at the end, next to the current tab, or at the top, below the pins. They can
open in the group of the current tab too. A tab that a page opens stays beside
that page (`BrowserWindow::NewTabIndex`, `JoinGroup`).

**Tab clean-up (#633).**

- Preferences › Tabs › **Close tabs not used for**: Never (the default),
  8 or 12 hours, 1 day, 7 days or 30 days. A tab's last use is when it was last
  selected or left (or opened). Never closed: pinned, grouped and tiled
  tabs, tabs playing sound or capturing, the tabs on screen, tabs an
  extension hid, and private windows' tabs. A tab that hasn't been opened yet
  (a link opened in the background) stays too. One timer per window is set to
  when the next tab falls due (at most an hour ahead, as the clock may jump
  while the computer sleeps), with no polling. The tabs it closes go to
  **History › Recently Cleaned** (the latest 2000, with their space), and
  the notice bar offers **Undo** for 20 seconds. Clearing all history
  clears the list. On Linux the list is in GNOME's History and KDE's Go
  menu, and Undo is a toast (GNOME) or the notice line (KDE). On Windows it is
  in the main menu's History, which can also clear it.
- A space can have a time of its own (#1361, `Space::hours`): as in Settings,
  never, or one of the same choices. It is synced with the space. On air/OS it is
  in the space's menu.
- **The archive's page** (#1355), `summit:archive` (on air/OS also History ›
  Recently Cleaned › Show All), lists them by day with the
  address, the time and the space, and has a search field. Opening one puts it
  back in its space if that is still there, and in the container it was in. When
  a container is deleted, its tabs leave the list. What was cleaned by an older
  version has no container noted and opens without one. Tabs of locked spaces are not shown.
  Private and Tor windows and off-the-record tabs put nothing there. A tab whose
  off-the-record question is still open, or whose https site has not answered
  yet (its answer can ask for no record), is not due for clean-up and stays open
  (`TabRecord` in `src/core/TabHygiene.h`). Clearing history, forgetting a site
  and clearing on quit remove them as before.
  - An older version of Summit opens the profile, shows the latest 100 and
    carries the rest along. What it clears or forgets goes here too, as far as
    its list or the history shows it. Two things can't be seen: a site forgotten
    there, if its tabs are not among the latest 100 and were not in the history
    any more, and a time range cleared that ends before the latest 100. If it
    reopened all of its 100, the older ones go too.
- A tab's menu: **Copy Address** (**Copy Addresses**, one per line, when
  several tabs are selected), **Unload Other Tabs**, **Close Tabs to the
  Left**, **Close Tabs to the Right**, **Close Duplicate Tabs** and **Sort
  Tabs › By Site / By Title**. The same commands (with **New Tab** and
  **Reopen Closed Tab**) are in the menu of the strip's or sidebar's empty
  part, for horizontal and vertical tabs alike. On air/OS and Haiku the tab's
  menu groups such commands, so that it fits a screen 800 points high:
  **Close tabs ▸** (Other tabs, Tabs to the left, Tabs to the right,
  Duplicate tabs), **Unload ▸** (This tab, Other tabs), **Sort and tidy ▸**
  (Sort by site, Sort by title, Tidy tabs), **Move ▸** (To folder, To space,
  To new window, To window, To profile), **This site ▸** (Always open in,
  Mute site, Forget this site…) and, for a pinned tab, **Pinned page ▸** (Use
  current page as pin, Edit pin…, Separate from pin, Show unread count). A
  group in which nothing applies is disabled.
- Duplicates have the same address once the fragment (kept when it is a
  route, `#/…` or `#!/…`) and a trailing slash are left out. The tab kept is
  the pinned, tiled, playing or shown one, else the most recently used.
  The same page in two containers, or off the record and in an ordinary tab,
  is no duplicate: it can have another sign-in there.
- Sorting keeps pinned tabs and tiles in their places; group members sort
  within their group, ungrouped tabs among themselves.
- **Close Other Tabs**, **Close Tabs to the Left/Right** and **Close
  Duplicate Tabs** leave pinned tabs and show **Undo**: the tabs come back
  at their places (on air/OS unloaded, with their back lists and groups;
  on Linux as new pages, without groups and tilings). Tabs reopened from
  Recently Cleaned are new pages.
- Preferences › Tabs › **Open new tabs next to the current tab** (off by
  default; the New Tab command; on Linux a choice of three places, [linux.md](linux.md#spaces-685)) and **Closing a tab goes back to the tab
  that opened it** (off): a tab opened from another and closed before the
  user switched away returns to its opener. With it off, air/OS selects
  the neighbour and Linux keeps its earlier rule (a tab a page opened goes
  back to its opener).

**Link preview (#645).**

- Shift+click on a link previews it (#580's **Preview Link**): the page
  opens over the current tab in the same browsing context and session.
  Preferences › Tabs › **Preview a link with**: Shift-click (the default),
  Option-click on air/OS or Alt-click on Linux, or Off. The engine decides
  this in its navigation policy from the click's modifiers
  (`BWebKitView::SetLinkOpenRules` on air/OS); other modified clicks keep
  their meaning.
- **Open as Tab** keeps the live page as a tab next to its source; **Split**
  makes it a tile to the right of its source (on air/OS through Tab
  Tiling's **Tile with**). Neither loads the page again.
- On GNOME the preview is a card over the dimmed page (a click outside
  closes it), on KDE a framed panel; both have the site, Open as Tab, Split
  and Close, Escape closes them, and the link menu has **Preview Link**.
  They share `src/core/LinkPreview.h` with air/OS. Selecting another tab or
  closing the source closes the preview. The Linux preview applies the
  click rule in the front end's decide-policy handler.

## Tab names, Tidy Tabs, Undo Tab Change (#712, #723, #724, #731)

air/OS and Haiku, `src/ui/BrowserWindowTabChanges.cpp`; the rules are in [tabs-and-links.md](tabs-and-links.md).

- A tab's menu and the Window menu have **Rename Tab…** and **Change Tab Icon…** (an emoji, or one or two letters). The
  tab strips, the tab list, the address field's tab search, Ctrl+Tab and the window's title show them; the page's title
  still finds the tab. A double click on the name of a pin or a folder in the sidebar, or F2, edits it in its row (#1359):
  Return keeps it, Escape doesn't. Where there is no room for a name (tiles, icons) F2 opens the dialog. The name of one of
  the profile's pins is the pin's, so every window shows it. An empty name gives the page's title back. They are saved with the session, stay with a closed tab
  that is reopened and with a tab that moves to another window.
- **Tidy Tabs** (tab menu › Sort and tidy, tab strip menu, Window menu, `tidy tabs` in the address field) sorts loose tabs into groups;
  the notice below the toolbar has Undo. A new group is named after what its tabs share.
- **Undo** and **Redo** of a tab change (Window menu, with the change's name; also Edit › Undo's key while neither the
  address field nor a field of the page has the focus): closed tabs come back unloaded where they were, moved, pinned,
  grouped, tiled and renamed ones go back. A page's own Undo is never taken: the window asks the page whether one of its
  fields has the focus (a focused frame counts as one).
- Closing every tab of the only window opens an empty one. Undo closes it again, unless something was opened or typed in
  it (`CloseStandInTab`, #920); it does not count as a closed tab.
  Undo in its untouched address field means the tabs. If it was used, it goes behind the tabs that are back. Windows:
  `Window::standInUnused()`.
- Preferences › General › **A link to a page that is open**: opens it again (as before), or switches to its tab in this
  window or in any window, for links from other applications and links that open a new tab. Middle clicks, Open Link in New
  Tab and `window.open()` always open one. Private and Tor windows and web apps are left out.

## Tab cards and the tab switcher (#713, #714)

air/OS and Haiku, `src/ui/BrowserWindowTabCards.cpp` and `TabCards.h`.

- Resting on a tab for 0.45 s shows a card below it (beside it with vertical tabs, never over the strip): title, address, a
  picture of the page unless the page is on the screen, whether the tab is unloaded, plays or captures, the memory of its
  web process (and how many other tabs of the window share that process), Pin Tab and Mute Tab. A tab that plays has Play
  or Pause, and its position, which can be moved when the page allows it (#1367). It goes to the next tab at
  once and closes when the pointer is over neither the tab nor the card. **Show Tab Details** in the tab and Window menus
  opens it with the focus, for the keyboard; Escape closes it.
- **Pause all media** and **Mute all tabs** are commands for the address field and for keys (#1367). They mean all windows.
  Mute All Tabs again unmutes the tabs that it muted, not those that were muted before (`BrowserWindowTabCommands.cpp`).
- Ctrl+Tab held for 0.18 s shows the window's tabs as cards; releasing Ctrl selects, Escape cancels, a click picks. A quick
  press shows no cards. The order is the strip's, or the most recently used first with Preferences › General › **Cycle
  through recently used tabs with Ctrl+Tab**.
- Both have a switch in Preferences › General › Tabs (`tabPreferences.hoverCards`, `tabPreferences.switcherCards`).
- Pictures: the web process paints the visible part of the page 288 pixels wide (`BWebKitView::TakePicture()`), 0.7 s after
  its tab was left, so that the next tab does not wait for it, or when a card needs one. They are in memory only, at most
  8 MB a window (the oldest go first), go with the history, and are never taken of private or Tor windows (the engine
  refuses as well) or off-the-record visits.

## Where a window opens (#916)

A saved window keeps its frame and whether it was maximized (`WindowSession::maximized`); the frame is its normal size
then, also while a page is full screen. It opens maximized again and the zoom button leads back to the normal size. A start
that does not bring the last session back takes the place and size of the last window from it.

GNOME and KDE, `linux/common/WindowSize.cpp`: the same, and a new window is as large as the ordinary one used last. Small and
private windows, web apps, pop-ups and a size that an extension or a page asked for change nothing that is kept; a Tor window
always opens with the same size. No window opens larger than the largest screen. Wayland tells no program where its windows
are, so the place is kept on X11 only, and by KDE's Summit only (GTK has no way to place a window). GTK says when a window is
tiled. Qt does not: there a size counts once the window got it in three steps or more, as a drag makes them, or when it is
nearly the one before, and not a jump in one or two steps, as tiling makes it. GNOME itself maximizes a new window that would
cover more than 80 % of the screen.

Windows, `Window::session()` and `Window::create()` in `windows/Window.cpp`: the same with the system's own window placement,
which knows the normal size also of a maximized, snapped or minimized window, and brings back the place on a screen that is
still there. With "Open one new window" the profile keeps the place of the last window and none of its tabs.

A start for a web app alone opens just the app. The last session waits meanwhile (#978): it
stays saved, and opens with the first ordinary window (`LetSessionWait()` in `src/main.cpp`).

## Tabs between windows, and drops (#733, #734)

air/OS and Haiku, `src/ui/BrowserWindowTabMoves.cpp`.

- **Move Tab to Window** (Window menu, tab menu › Move › To window, while there is another window) lists the other windows by the tab each shows;
  **Merge All Windows** (Window menu, address field) brings every other window's tabs into this one. The pages move with
  their history, groups, names and pins. Private windows only take tabs of private ones, and windows with Tor of those with
  Tor; web app windows and pop-ups are left alone, and so are off-the-record tabs.
- **Move Tab to Profile** (tab menu › Move › To profile, with more than one profile) opens the address in the other profile and closes the tab: a
  profile has its own cookies, so the page itself cannot move. Not in private windows.
- Files, links and addresses dropped on the tab strip or sidebar open in new tabs at the line shown there (in the group, when
  dropped between two of its tabs; after the pinned tabs otherwise); on the toolbar, at the end. A drag that rests half a
  second on a tab shows it, for a drop on its page. A dropped extension package (`.crx`, `.xpi`, a `.zip` or folder with a
  manifest) starts the install question of the Extensions window, with its usual rules.

## Commands in the address field (#631)

The address field doubles as a command palette (as Zen's and Arc's
command bars), on air/OS, GNOME and KDE:

- **Commands.** Typing part of a command's name or another word for it
  ("pip", "tor", "reader", "clear history", "translate", "devtools") lists
  the command under the search row, with its keys at the end as the menu
  shows them. Choosing the row (arrow keys and Enter, or a click) runs the
  menu item, so it does what the menu does: Reader View, Picture in Picture,
  Translate Page, New Private Window with Tor, Clear History… and about 40
  more. A command the window cannot run now (a page command without a page,
  New Tor Connection outside Tor windows, Install as App in a Tor window) is
  not offered.
- **Settings search.** Preferences sections are rows too, found by what is
  in them: "adblock", "trackers" or "fingerprinting" offer Privacy Settings,
  "proxy" or "doh" Network Settings, "camera" Site Permissions. Choosing one
  opens Preferences at that section (on Linux, at the page that has it).
  Single settings are rows too (#952), found by the start of a word in their
  name or in another word for them: "filter lists", "spelling language". They
  are those of `src/core/SettingsIndex.cpp` that the platform has, three at
  most, behind the commands that match as well, and Preferences opens with the
  setting in view and marked (#740).
- **Spaces and folders of pins** (#1354). Typing the start of each word of a
  space's or a pin folder's name offers to go there, above the pages
  (`AddPlaces`, three at most). Not in private and Tor windows, and not the
  folders of a locked space. "Go to Space 1" to 9 are commands for keys; typing
  offers them only with their number.
- **Spaces, pins, tabs and tiles** (#1354, air/OS): New Space, Move Tab to
  Space (a menu at the tab), Close Unpinned Tabs of the space, Pin Tab, Add to
  Favorites, Back to Pinned Page, Return Pinned Tabs, New Pin Folder, Unload
  Tab (the next tab is shown), Close Other and Duplicate Tabs, Sort Tabs by
  Site or Title, and the tile to the left, right, above or below. One that has
  nothing to do now is not offered (`BrowserWindow::TabCommandFits`).
- **Learning.** The command chosen for a text is remembered with that text
  (lower case, at most 24 characters, 16 texts per command), weighing half as
  much after 30 days. A command chosen for exactly this text within the last
  30 days moves to the first row, where Enter runs it without the arrow keys.
  Private and Tor windows and off-the-record tabs record nothing; clearing
  history clears what was recorded in that time (`commandPicks` in
  `profile.json`).
- **Calculator.** Arithmetic ("2*(3+4)", "1,000 × 1.2", "2^10", "sqrt(2)")
  shows its result as the first row ("= 14"). Enter copies the result.
  `src/core/Calculator.cpp` evaluates the expression locally. "20% of 50"
  gives 10, "50%" gives 0.5 and "10 % 3" gives the remainder 1. Use "5!"
  for a factorial, "sin(90°)" for degrees or "sin(π/2)" for radians.
  Functions include min, max, pow, log (base 10 or "log(8, 2)"), log2,
  log10, ln, exp, sqrt, cbrt, abs, round, floor, ceil, and trigonometric
  functions. Commas separate arguments in min, max and pow. Use a space
  after a comma in log to distinguish a base from a thousands group.
  A plain number, IP address, version or date stays available for search.
  To subtract the parts of a date, put "=" first or use spaces around "-".
- **Unit conversions.** Enter "5 mi to km", "(30+15) min in hours",
  "100 °C → °F" or "1 GiB to MB" for a local result. Enter copies the number
  and unit. Length, mass, volume, speed, time, temperature and data sizes
  are supported. "Mb" means megabits, "MB" megabytes and "MiB" mebibytes.
  Gallons, pints, cups, fluid ounces and spoons use US liquid measures.
  Specify "UK gal", "UK pt" or "UK fl oz" for Imperial measures.
- **Quick create.** "new doc", "new sheet", "new meeting", "new repo" and the
  like offer the site's `.new` address (doc.new, sheet.new, meet.new,
  repo.new: 19 of them), which opens a new document there.

How it works: `src/core/Commands.{h,cpp}` is the registry (each command's
stable id, label, synonyms, default keys and what it needs: a page, a Tor
window…), the scorer (whole name, then its start, then a word's start, then
letters in order with word starts and runs weighing more; Zen's threshold of
92), the learning and the quick-create table. Front ends map ids to their own
commands: air/OS to the menu items' messages
(`src/ui/BrowserWindowCommands.cpp`, keys from the items), GNOME to its
actions (keys from the application's accelerators), KDE to its menu actions.
`tests/CommandsTests.cpp` covers the evaluator, the scorer, the five commands
above, settings search, quick create and learning.

## Site search and engines of your own (#721)

- Type a site's address or an engine's keyword (`youtube.com`, `w`) and press
  **Tab**: the address field shows **Search YouTube** and what is typed next
  is searched for on that site. Enter with nothing typed opens the site.
  Backspace in the empty field, or Escape, goes back.
- Known sites are the search engines' own, the user's engines and some 8,000
  sites from the list of !bangs (not with bangs turned off). A bookmark whose
  keyword is the same word keeps it, and `!w` is still a bang.
- **Engines of your own** have a name, an address with `%s` where the text
  goes, an optional keyword (`w red oak` in the address field) and an
  optional address for suggestions (see *Suggestions from the search engine*). One can be the usual engine or private
  windows' engine. They are in `profile.json` as `customEngines` and sync
  with Preferences; older versions of Summit leave them alone. An address
  is http or https, has one `%s`, not in the site's name, and no user name.
- A page that offers a search description (OpenSearch) can fill the same
  form. It is fetched only when asked for, at most 64 KB; one that declares a
  document type or entities, or that needs a POST, is refused.
- On air/OS the engines are in Preferences › General, and **Edit › Add Search
  Engine…** (also in the address field's menu) reads the page's description
  or opens an empty form. The description is asked for with the page's own
  session (`src/ui/SessionRequest.h`), redirects are not followed.

`src/core/SiteSearch.{h,cpp}` has the checks, the description's reader and the
address field's state (`SiteSearchMode`); `bangs::ForHost` finds a site's
bang. The header says how a front end uses them. `summit_site_search` tests
them.

## Search in Preferences (#727)

`src/core/SettingsIndex.{h,cpp}` lists every single setting of the desktop
Preferences: a stable id (air/OS's view name, so `FindView(id)` finds the
row), a label, the section that has it (Linux can name another one), other
words for it ("adblock", "restore", "dark", "doh") and the platforms that
show it, with a row's own title where it differs from the label.
`settings::Search(text, platform)` ranks them with the command palette's
scorer: the name first, then other words, then several words in any order,
then everything in a section whose name was typed. The header says how a
front end shows a result and goes to its row. What is typed is not kept.

On air/OS the field is at the top right of the Preferences window (Command-F
from anywhere in it). The results take the place of the section: the arrow
keys choose, Return or a click goes to the setting, which gets the focus and,
for two seconds, a frame around it; Escape goes back to the section.
`src/ui/SettingsSearch.{h,cpp}` finds a setting's view by its id.

On GNOME, KDE, air/OS and Windows the commands that match follow under "Commands",
with their keys (#1275). Choosing one goes to its row in Preferences › Shortcuts, where
the keys can be changed; it does not run the command. Commands without a row
there are left out. `settings::SearchCommands` finds them, for every front end.

`summit_settings_index` checks that ids are unique, that every section exists
in `Commands.cpp` and that each platform's sources still have the row, so a
setting that is added, renamed or removed changes its line in the same
commit.

## Keyboard shortcuts (#642)

**Preferences › Shortcuts** lists Summit's commands (the registry of the
command palette, #631) with their keys, on air/OS (after
Helium's custom shortcuts and Zen's shortcut editor; ideas only):

- **Search** filters by name or synonym ("location" finds Focus Address).
- **Record Keys…** then a key with Command, optionally with
  Shift, Option/Alt or Control: Escape cancels, Backspace clears the
  command's keys. The keys are saved at once, and taken from the command
  that had them (which has none until reset); the line under the list says
  so: "Saved: ⌘N for New Tab. Removed from New Window." An
  extension that had the keys is named too.
  The keys of the system's screen reader (Option+Command with S, F, W, R, X,
  H, K, J, L, D, Up, Down) are refused, and no command has them by default.
- **Protected keys** are refused with the reason: Copy, Cut, Paste, Select
  All, Undo, Redo, Quit, and the tab switching keys (Command+Tab,
  Command+1 to 9).
- **Clear**, **Reset** (the default keys, taken back from another command
  that has them since) and **Reset All…** (asks first).
- **When a page uses them**, per command: *Summit's command* (the page
  never gets the keys: New Tab, New Window, private and Tor windows, Close
  Tab, Reopen Closed Tab), *The page's* (a page that handles the keys keeps
  them; Summit's command runs only when the page leaves them alone: Find,
  Reload, zoom, Save, Print), or *The page's; press again for Summit's*
  (the default for the rest, Focus Address included): the page gets the
  first press, and if it used it the window says "Press ⌘L again to Focus
  Address"; a second press within 3 seconds runs Summit's command and the
  page does not see it (Zen's "use both" idea).
- **Extension Shortcuts…** opens the extensions' shortcuts editor; their
  keys are listed read-only. Summit's keys win over an extension's.

Changes apply at once to every window's menus and keys and are kept in
`profile.json` (`"shortcuts": {"keys": {id: "Mod+Shift+K"}, "policies":
{id: "browser"|"page"|"ask"}}`, only what differs from the defaults;
unknown commands, invalid or protected keys are dropped on load).

How it works: `src/core/Shortcuts.{h,cpp}` has the rules (format "Mod+Shift+
Option+Ctrl+K", parsing, defaults, conflicts, protected keys, policies, the
press-again timer), tested in `tests/ShortcutsTests.cpp`. air/OS:
`BrowserWindow::ApplyShortcutSettings` (`src/ui/BrowserWindowCommands.cpp`)
sets the menu items' shortcuts from the profile (in two passes: BWindow
keeps one shortcut per key, so keys are cleared before any are given);
`DispatchMessage` keeps a Browser-policy key (and a press-again hit) from
the page. The page answers a Command key it did not use with
`B_WEBKIT_KEY_NOT_HANDLED` and one it used with `B_WEBKIT_KEY_HANDLED`,
which starts the press-again notice for an "ask" key. The editor is
`src/ui/ShortcutsPreferences.cpp`.

**Use Arc’s Shortcuts** (#1373, `PlanArcPreset()`) lists the keys that would
change, also the commands that lose theirs, before it changes any. Keys that the
system or Summit keeps are left out and named, such as Arc’s Control+1 to 9 for
spaces where these switch tabs. What was chosen for pages stays. Reset All goes
back to Summit’s keys, not to ones you had set before. On air/OS, GNOME and KDE
the button is beside Reset All. On Linux a command that has Ctrl+Shift+= wins over
Zoom In where + is on the same key; Ctrl+= still zooms (`plusKey()` in
GNOME, `ExtensionShortcutFilter` in KDE). Keys that GNOME’s settings use are left
out as well.

On Linux (GNOME and KDE, [linux.md](linux.md) "Keyboard shortcuts") the
same page and keys, kept in the same profile entry. There a page gets only
the keys of Find (Find Next and Previous go with it), Reload, zoom, Save
(Save as PDF goes with it) and Print first, with the same per-command choice
(#1224); on Windows too (#1308). All others are always Summit's, Focus Address included.

## How it works

- `src/core/Profile.*` — history entries carry `visited` (seconds since the
  epoch), bookmarks carry `bar`, and the profile has `homeURL` and
  `showBookmarksBar`. All are optional in `profile.json`, so older profiles
  load unchanged and older builds ignore them. `Visit` only records http(s)
  pages and says whether it did. Every save keeps the file it replaces as
  `profile.json.1` and the day's first save as `profile-backup-DATE.json`
  (three days; a page removed from the history, or a deleted container, is in
  these daily copies until then, and in no other); a damaged `profile.json` is moved to
  `profile.damaged-DATE.json` (deleted after a week, or by a clearing) and
  the newest readable copy loaded. One entry that is too long, too many or odd
  does not make the file damaged: it is left out, and the file as it was is
  kept once under the same name (#896)
  (`Profile::LoadOrRestore`), which a bar under the toolbar says until it is
  dismissed. The profile folder's `lock` file is held (`flock`) while Summit
  runs (#93, [issue-fixes-2026-10-20-app.md](issue-fixes-2026-10-20-app.md)).
- A profile that cannot be saved (a full disk, on air/OS as on GNOME, KDE and Windows)
  is told once in the window, and once more when saving works again. The save is tried
  again after 1, 2, 4 … at most 30 seconds and with the next change; quitting tries
  once more and asks (**Try Again**, **Quit**) when that fails (#837). Exported
  bookmarks and feeds and an imported feed list are written and read in a thread
  (`src/ui/FileWork.h`); one that cannot be written whole leaves the file there was.
- A save writes a new file (`profile.json.tmp-…`) and renames it. One that was cut
  off, because Summit was killed or the computer went off, leaves that file with
  the whole profile in it. Its name says which save it is (`saves` in
  `profile.json` counts them), how long it is and its checksum: the next start uses
  the newest one that is whole and has a higher count than the profile, not a later
  time, when nobody else saves the profile (`profile.json.lock`) (#908). It removes
  the others when they are older than five
  minutes, and Clear History and Forget This Site remove them at once (#849). Form
  history and the other files the core writes this way are cleaned with their
  first write after a start.
- History keeps no user name and password of an address: a page opened as
  `https://name:password@host/` is recorded as `https://host/`, and so are
  imported pages and the typed addresses that lead elsewhere
  (`WithoutUserInfo` in `src/core/Address.h`). Entries that Summit stored
  before are cleaned when the profile is read, and its copies with the first
  save after that. **Open and closed tabs keep the address as it was opened**,
  with name and password, in the saved session: a tab that comes back has to
  load, and not every platform can ask for them yet (#800). A bookmark keeps
  what it was given.
- `src/core/InternalPages.*` — day grouping (local calendar days, stepped back
  at noon so daylight saving cannot skip one) and the two pages' HTML. The pages
  are self-contained: icons are `data:` PNGs in a `<style>` block, one class per
  distinct icon; hrefs are only emitted for http, https and file URLs.
- `summit:history` and `summit:bookmarks` are real addresses (`ResolveAddress`),
  restored with the session like `summit:home`. The window writes them to
  `<profile>/WebKit/Pages/{history,bookmarks}.html` and loads the file;
  `BrowserWindow::StoredURL` maps the file URL back, so the address bar stays
  empty and nothing reaches history.
- `src/core/Favicon.*` — `.ico` entry choice (closest to 32 px) and DIB
  decoding with the AND mask, area-averaged scaling to 16×16, a stored-deflate
  PNG encoder (no zlib), base64 and the cache key (the host). Other formats go
  through the Translation Kit in `src/ui/FaviconCache.*`, which keeps one PNG per
  host in `<profile>/Favicons/` and falls back between `www.host` and `host`.
- Engine: WebCore already collects `<link rel=icon>` candidates (and
  `/favicon.ico` when a page names none), but the Haiku port never attached an
  icon-loading client, so none were loaded. `IconLoadingClientHaiku` in
  `Source/WebKit/UIProcess/haiku/WebView.cpp` accepts the favicon closest to
  32 px, an SVG one only when there is no other (see "SVG favicons" below) and posts
  `B_WEBKIT_ICON_LOADED` ('wico': `view`, `url`, `iconURL`, `mimeType`, `data`,
  at most 1 MiB) to the view's notification target. The engine fetches it with
  the page's own network session, cookies and cache.
- `summitctl --team ID sidebar` now hides the bookmarks bar so benchmark
  viewports stay full height (`hide-bookmarks-bar` is the same command).

## Tests

`build-host/summit_tests` covers the profile fields, address resolution, ICO
selection and decoding (1- and 32-bit, masks), scaling, PNG output, day
grouping (with `TZ=UTC`) and HTML escaping. A PNG from `EncodePNG` was also
checked with PIL.

On the workstation (bundle `bundle-14gx1mrh`, PGO engine with the icon client)
everything above was driven through VNC with `tools/bench/vnc-input.py`, which
can now use other buttons, hold clicks (Haiku menus ignore 100 ms clicks from
VNC) and type text. Two bugs were found and fixed that way: a History tab that
reloaded itself forever (its own load counted as a history change), and a
refresh that cancelled a click on a History entry.

## Not done

- ~~No bookmark editing (rename, reorder, folders) beyond add/remove and
  bar membership; no drag and drop onto the bar.~~ Done 19 October:
  [bookmarks.md](bookmarks.md).
- ~~History keeps one entry per address (its latest visit), as before.~~ Done 20
  October (#109): an entry keeps its latest visit and the last visit of each
  earlier day it was visited on (60 days at most, `earlier` in the profile), and
  the History page lists the page under each of those days.
- ~~SVG-only favicons are not shown.~~ Done 20 October (below).
- ~~Menus list pages without icons.~~ Done 20 October: the History menu and
  the Bookmarks menu with its folders show each page's site icon (`NewPageMenuItem`
  in `src/ui/Chrome.cpp`, sized to the menu font; a page without one keeps the
  place empty so the labels line up).

## Installed

On 9 October 2026, the X399 desktop launcher
`/boot/home/Desktop/Summit-current.sh` and `/boot/home/summit/Summit-installed`
were updated to `bundle-b46l7ic6`, with the `SkiaCGMiPGO` engine and existing
private Mesa prefix `prefix-20261002`. Summit was restarted with its normal
profile; loaded engine libraries and helper executables were verified against
the new bundle. Installation evidence is in
`.vm/fixes-2026-10-09/install.log`. The five host test suites also pass.

The original 26 September browser UI rollout used `bundle-14gx1mrh`, with
`Summit-current.pre-browser-ui-20260926.sh` as its launcher backup.

## SVG favicons (#110)

A site that offers only an SVG favicon (`<link rel="icon" type="image/svg+xml">`)
shows it in its tab, the address field and the lists, like any other icon.
Haiku has no SVG translator, so the engine offers an SVG icon only when the
page names no other (`IconLoadingClientHaiku` in the engine's `WebView.cpp`
scores it last), and Summit draws it itself with nanosvg (`vendor/nanosvg`,
zlib licence; `RasterizeSvg` in `src/core/Favicon.cpp`) at 32 pixels before it
caches it as usual. Summit falls back to the default icon for SVGs over
256 KiB or those that require more than 4,096 dash transitions, including
dashes outside the visible area. NanoSVG does not read CSS `<style>` sheets,
so an icon drawn only through one (GitHub's dark mode icon) stays the
default. In testing, 15,000 damaged copies of five real favicons went
through it under AddressSanitizer without a fault.

## Back and Forward history menus (#151)

A secondary click on the Back or Forward button, or holding the primary button
on it for half a second, opens a menu of the tab's earlier (or later) pages,
nearest first, each with its site icon and title; choosing one goes straight
there. A middle click on Back or Forward, or Command and a click, opens that
page in a tab beside this one, and on Reload a copy of the tab; with Shift in
front (#1370). History › Back and History › Forward are submenus with the same
entries (Command-[ and Command-] still go one page). On an error page the
page under it heads the Back menu.

The window keeps each tab's list (`Tab::backForward`): it asks the engine
again (`BWebKitView::GetBackForwardList`, answered with
`B_WEBKIT_BACK_FORWARD_LIST`, at most 25 entries each way) whenever the tab's
address, title, loading state or Back/Forward availability changes, so the
menus open at once. An entry is chosen by its identifier
(`BWebKitView::GoToBackForwardItem`), which the engine looks up in the list
when it gets there, so a list that changed in between goes nowhere rather
than somewhere else. `ToolButton::SetMenuMessage` gives any toolbar button
such a menu.

## Save Page As (#152)

File › Save Page As… (Command-S) saves the current page in one of three
formats, chosen in the save panel's Format menu (which also changes the
name's extension):

- **Web Archive (one file)**, `.mhtml`: the page with its images, style
  sheets and frames as MHTML (`multipart/related`), made by WebCore's
  `MHTMLArchive`. Opening it (File › Open File…, or Tracker: Summit lists
  `multipart/related` among its file types) shows the page offline; the
  engine maps `.mhtml` and `.mht` to that type, the only one that loads as an
  archive.
- **Page Source**, `.html`: the main document as the server sent it.
- **Text**, `.txt`: the page's text, frames included.

The engine call is `BWebKitView::GetPageContents(format, reply, identifier)`
(`B_WEBKIT_PAGE_ARCHIVE`, `B_WEBKIT_PAGE_SOURCE`, `B_WEBKIT_PAGE_TEXT`),
answered with `B_WEBKIT_PAGE_CONTENTS`. An archive holds the document as it
is shown (WebCore serializes the current DOM), and an opened archive loads
nothing from the network.

## Web Share (#153)

`navigator.share()` and `navigator.canShare()`, with files, as in Safari
(`WebShareEnabled`, `WebShareFileAPIEnabled`; `SUMMIT_WEB_SHARE=0` hides
them). WebCore asks only after a click or key press and only in secure pages
(https, localhost, file:). Summit shows a menu at the pointer: Copy Link, Copy
Text, E-mail… (a `mailto:` with the title as subject and the text and link as
body, opened as a mailto: link would be) and Save File(s) to Downloads. A
choice resolves the page's promise; closing the menu rejects it with
AbortError. File › Share… and the page menu's Share… show the same menu for
the current page.

The engine sends `B_WEBKIT_SHARE_REQUESTED` (title, text, url, and each file's
name, type and bytes) to views that asked for it
(`BWebKitView::SetShareRequests`); the host answers with
`BWebKitView::AnswerShareRequest`. Other embedders get AbortError at once.

## Reading List (#156)

Pages to read later, as in Safari, each with an offline copy.

- **Adding.** Bookmarks › Add to Reading List (Command-Shift-A: Safari's
  Command-Shift-D is Add to Bookmarks Bar here) and the page menu's Add to
  Reading List add the current page; a link's menu has Add Link to Reading
  List. Only http and https pages; not from private windows. Adding a page
  again moves it to the top, unread.
- **Viewing.** Bookmarks › Reading List lists the unread pages (30, then
  "All N Unread Pages…") and Show Reading List opens `summit:reading-list`, a
  built-in page like History and Bookmarks: Unread and Read sections, a
  search field, and per item Mark as Read / Mark as Unread, Saved Copy and
  Remove, plus Clear Read Items. Its links are `summit-reading-list:` requests
  carrying the run's secret, as the Bookmarks page's are.
- **Read state.** Opening an item from the page or the menu marks it read.
- **Offline copy.** A page added from its tab is saved at once as a web
  archive (`GetPageContents(B_WEBKIT_PAGE_ARCHIVE)`, as Save Page As) in the
  profile's `WebKit/ReadingList/<id>.mhtml` (a page still loading is saved when it
  has loaded). A link added from its menu is not fetched in the background:
  its copy is saved the first time it is opened from the Reading List. An
  item opened while the computer has no network shows its copy; and any load
  of an item's page that fails (no network, the server down or refusing, a
  host not found; not certificate errors) shows the copy instead of the
  error page. A notice above a copy says when it was saved, with Load Live
  Page and Show Reading List.

The list is `readingList` in profile.json, beside the bookmarks: id (hex,
also the copy's name), url, title, and added, read and archived times
(seconds; 0 for unread or no copy). Removing an item deletes its copy. The
windows hear of changes through `SharedProfile::kReadingListChanged`. Code:
`src/core/ReadingList.{h,cpp}` (the list), `RenderReadingListPage` and
`ParseReadingListPageLink` in `src/core/InternalPages.cpp`, and
`src/ui/BrowserWindowReadingList.cpp`.

Not done: link items are not archived in the background (that needs a page
loaded out of sight); copies are not refreshed when a page changes (adding
it again saves a new one); SVG images in a copy stay pending when opened
offline (the engine's archive loading, the same archives Save Page As
writes; PNG images and style sheets load from the archive).

## Compact Mode and Focus Mode (#630)

Two ways to give the page the whole window. This section is air/OS's; GNOME
and KDE have the same two modes, with the differences under "On GNOME and
KDE" below (#686).

- **View › Compact Mode** (Command-Shift-Option-S) hides the menu bar, the
  toolbar, the bookmarks bar and the tabs: the tab row, or the vertical
  sidebar. It is a setting of the browser (`compactMode` in profile.json):
  new windows open compact, and each window's state is in its session.
- **View › Focus Mode** (Command-Shift-F) is for one window, as Orion's: it
  also hides the status line, and the sidebar stays hidden. A 3-pixel strip
  across the top is the way back in. Web apps remember it (`focusMode` of
  the app), so an app can always open in Focus Mode.

The hidden bars come back:

- when the pointer rests (120 ms) in the 6 pixels at the window's top, which
  shows the menu, toolbar, bookmarks bar and horizontal tabs, or at its left
  edge, which shows the vertical sidebar (Compact Mode only);
- on Command-L (the address field takes the focus). Escape twice returns
  the focus to the page, and the bars hide;
- while a menu of the window is open (the menu bar, a button's menu, a tab's
  menu), a sheet such as Name Space is shown, the address suggestions show,
  or a tab is being dragged or the sidebar resized.

They hide again 150 ms after the pointer leaves them (one second when it
leaves the window), unless one of the above holds them. A tab opened in the
background while the tabs are hidden shows a notice at the bottom for 2.5
seconds ("Opened in the background: …").

**Why the page is pushed down.** Revealed bars push the page down (or
right) rather than float over it. Haiku draws sibling views in no set order
where they overlap, and a page shown by direct present (the GPU writing its
frames straight to the screen, #16) draws over any in-window view on top of
it, so an overlay would flicker or vanish under a playing video. Relaying
the window out keeps the page and the bars apart. The cost is a relayout of
the page when the bars come and go.

**How it works.** `src/ui/BrowserWindowCompact.cpp`: a common message filter
sees every pointer move in the window (`screen_where`, so moves over the
page's view count too); a 50 ms timer runs only while an edge is touched or
the bars are shown, and checks the pointer, the holds (menus are found
through app_server's list of the team's windows, as `BApplication::WindowAt`
leaves them out) and the time since the pointer left. Hiding and showing go
through a nesting counter (`ChromeLift`) so that code which shows or hides
the same views (Vertical Tabs, the bookmarks bar, the mobile view, a full
screen page) sees them shown while it works. MCP `tabs` reports each
window's `chrome`: compact, focus, which bars are revealed, the number of
hidden views and the page's rectangle; `tab_control` `pointer` moves the
real pointer for tests.

**Checked** in a QEMU VM (llvmpipe) on 2026-12-18: Compact with vertical
tabs (top edge: menu and toolbar, page moved from y 65 to 126; left edge:
the sidebar, page from x 75 to 295; both hid after the pointer left) and
with horizontal tabs (top edge brought menu, toolbar, bookmarks bar and the
tab row; the left edge did nothing); Focus with the vertical sidebar (the
strip, then menu and toolbar, the sidebar and status line kept hidden);
Command-L revealed with the pointer on the page and two Escapes hid the bars
and gave the page the focus (`document.hasFocus()` true); the File menu
opened from the keyboard kept the bars while the pointer was on the page,
and they hid when it closed; the background-tab notice; quitting and
restarting kept both modes and the window's space. **Not checked:**
flicker with direct present. The VM has no GPU and direct present is not
used on llvmpipe, so whether the revealed bars stay clean over a playing
GPU video was not seen; the design above is why they should. A web app
window opening in Focus Mode was not tried in the VM either (the code path
is the window's own Focus Mode, read from the app's setting).

### On GNOME and KDE (#686)

The settings, the sessions and the rules above are the same (the 6-pixel
edges, the 120 ms rest, 150 ms after the pointer leaves the bars, one second
after it leaves the window). Different:

- **Shortcuts:** Ctrl+Alt+S for Compact Mode, Ctrl+Shift+F for Focus Mode.
  Both are in View, in the command palette and in Preferences › Shortcuts.
- **GNOME floats the bars over the page**: it keeps its size, only the
  sidebar moves it aside. **KDE pushes the page down**, as air/OS does: its
  page is a GL widget among the window's others.
- **By keyboard:** Ctrl+L, Ctrl+T and F10 (the main menu) bring the bars;
  Tab from the address field goes on through the toolbar and also shows the
  sidebar. Escape in the bars goes back to the page, and they hide. In the
  address field the first Escape closes the suggestions, the second restores
  the address and goes to the page.
- KDE's title bar is the window manager's and stays; GNOME's window buttons
  are in the bars and hide with them.
- The notice for a tab opened in the background is GNOME's toast and KDE's
  message line.

**On Windows** (#948, `windows/FocusMode.cpp`) both are in the ⋯ menu, with GNOME's and KDE's shortcuts. The page is
pushed down as on KDE, and Windows' title bar stays.

**How it works.** `src/core/ChromeReveal.h` decides what shows (pointer,
rests, holds, times; `summit_chrome_reveal_tests`).
`linux/common/WindowChrome.cpp` has a window's modes and a 50 ms timer that
runs only while an edge is touched or bars are shown. Each shell's
`BrowserWindowChrome.cpp` reports the pointer and what is in use (the focus,
menus, dialogs, a dragged tab) and shows and hides its widgets. Crossing
events do not count as pointer moves: the toolkits send them, with places
the pointer never was at, when a menu closes.

**Checked** 22 December 2026 in the test container (cage, headless, 1280 x
720), on both shells: both modes with horizontal and vertical tabs and a
bookmarks bar, by pointer and by keyboard alone; both modes after quitting
and starting; a new window opening compact; a web app opening in Focus Mode;
the background-tab notice. 45 screenshots in a row while the bars, and then
the sidebar, came and went four times: the page was drawn whole in all 180.
**Not checked:** a desktop session with a real screen and mouse, touch, and
dragging a tab with the bars hidden.

## Website colours, Page Tweaks and media cards (#643, #637, #646)

- **Website colours** (Preferences › Appearance › *Use website colors for
  the toolbar and the selected tab*, off by default): the toolbar and the
  selected tab take the page's `theme-color`, else the colour at the top of
  the page, with black or white text. Private and Tor windows keep their
  own colours. Details: [dark-mode.md](dark-mode.md#website-colours-643).
- **Page Tweaks**: the paintbrush after the address field, or View › Page
  Tweaks…, sets a site's own look (dark, font, text size, sticky headers,
  copy and paste, editing, hidden elements, custom CSS). See
  [page-tweaks.md](page-tweaks.md).
- **Media and call cards.** With vertical tabs, the foot of the sidebar
  shows a card for the tab that most recently started playing sound and is
  not the selected one: its artwork (the page's Media Session artwork,
  64-pixel, else the site icon), title and artist (else the page's title and
  host), a progress line (not for live streams), and buttons: Close (hides
  the card until the tab plays again), Previous and Next (pages with a
  Media Session), Play/Pause, Mute, and Picture in Picture when the page has
  one video. Clicking the card selects its tab. A tab on a call (camera or
  microphone in use) that is not selected gets a call card with Mute
  Microphone, Turn Off Camera and Show Tab.

  On GNOME and KDE the note in the toolbar has the controls while the tabs
  are above the page; the command **Media Controls** in the address field
  opens it, or goes to the sidebar's cards.

  On air/OS, click the music note in the tab row or choose **View › Media
  Controls**. In mobile mode, choose **Media Controls** in the actions menu.
  The panel lists playing and paused tabs in this window, including the
  selected tab, and calls. Select a row to play or pause, skip ten seconds
  in either direction, seek with the timeline, or change the player's volume.
  **Mute Tab** silences the whole tab independently. **Show Tab** or a
  double-click takes you to the page. The panel keeps the card's track,
  Picture in Picture and call actions.

  The panel checks loaded tabs when opened and refreshes media once a
  second while open. The sliders use the primary audio or video element
  in the main document. Players inside frames and Web Audio can lack
  these controls. Seeking needs a finite duration and a playable range.

  A media card waits until the tab has played for a second (a notification
  sound gets none) and hides while its tab is selected, in Picture in
  Picture or full screen. With the panel closed, only a playing sidebar
  card needs periodic updates. A final check when sound stops distinguishes
  paused playback from a finished clip. Artwork comes from the page's own
  image. `src/ui/BrowserWindowMediaCards.cpp`, drawn by `TabStrip`
  in `src/ui/Chrome.cpp`. Picture in Picture from a card selects the tab
  first (the video's own window needs the page on screen to start); the
  card then hides because its tab is in Picture in Picture.

  GNOME and KDE show the same cards at the foot of the vertical tab list and
  the music button in the toolbar (`linux/common/Look.cpp`,
  `linux/*/BrowserWindowLook.cpp`). Windows shows the media card
  (`windows/SideMedia.cpp`, #1044), with the site's icon and without the
  artwork; a call is in the tab and in the notice under the toolbar.

  Measured on air/OS (QEMU, one minute each): nothing playing, the browser
  used 5 ms of CPU and the window thread none; a tab playing with its card
  shown, 108 ms (73 ms in the window thread, the once-a-second read and
  redraw). GNOME and KDE, nothing playing: 40 ms a minute.

## Find and Replace in text fields (#710)

Shared code: `src/core/FindReplace.{h,cpp}`; the header says how a front end
uses it. It works on the focused input, text area or editable region of the
page (`contenteditable`, `designMode`), in open shadow roots and frames of the
same site. Password fields, and fields marked for passwords, one-time codes or
card numbers, are never read.

- Replacements are made with `document.execCommand("insertText")`, so the
  page's undo takes them back and its `beforeinput` and `input` events fire. An
  editor that takes the event and changes its text itself a moment later
  (tested up to 400 ms) is waited for; one that refuses is reported.
- Replace All goes from the last match to the first, so a replacement that
  contains the searched text is not replaced again. In a small field it is one
  edit and one step of undo; else one step for each match, which the bar's Undo
  takes back together.
- The engine's editing takes 2 to 5 ms for a match in a text area of 87 KB and
  about 25 ms in one of 1 MB. Each call into the page therefore works for a
  fifth of a second; when more than 5 seconds are left, the person is asked
  whether to go on without Undo, which takes 0.1 to 0.4 s for 24,000 matches in
  1 MB.
- A replacement that would not fit the field's `maxlength` changes nothing.
- In an editable region a match can cross bold text or a link, not two
  paragraphs.

Not covered: editors that draw their own text (Google Docs) or keep only the
visible lines in the page (CodeMirror, Monaco).

Checked in Summit for Linux (22 December 2026, headless) in an input, an e-mail
field, a text area, editable text, shadow DOM and a frame, with undo by the page
and by the bar, and with the focus in the browser's own find bar.

On air/OS and Haiku: Edit › Find and Replace… (Command+Shift+Option+F) opens a bar of
two lines at the bottom of the window (`src/ui/BrowserWindowFindReplace.cpp`).
Return finds the next match, Shift+Return the previous one, Return in the
replacement replaces, Escape closes the bar and gives the page's field the focus
back. The bar starts again when another tab or page is shown.

## Search button for selected text (#720)

Shared code: `src/core/SelectionSearch.{h,cpp}`. Off by default
(`selectionSearchButton` in the profile, synced). With it on, selecting text in
a page shows a small Search button of the browser's own under the end of the
selection (above it when it was made upwards); it searches for the text in a new
tab.

- A script in an isolated world waits until the selection has been still for
  about 0.2 s and tells the browser the text and its place. The page cannot see
  that script, its messages or the button.
- No button for text in an editable field, for one character, for more than 300
  characters, for punctuation only, or for a selection made by the page's own
  scripts. It goes away on a press, Escape, and while the page scrolls.
- Text in a frame of another site gets none: the frame does not know where it is
  in the window. Same-site frames and open shadow trees work.

On air/OS and Haiku the switch is in Preferences › General, below the search
engine (`src/ui/BrowserWindowPageTools.cpp`). Pages that are open when it is turned on
have the button after their next load. The search opens in a new tab in the
page's container, in a private or Tor window with that window's search engine.

On Windows the switch is in Preferences › Browsing (`windows/PageTools.cpp`). The
button is a small window of its own that never takes the focus. It goes with the
tab, a new page, another zoom, a moved, resized or inactive window, a menu and the
find bar. It searches as the page menu's *Search with* does: with the window's
own engine, the private one in private windows and the onion service in Tor windows.

## Jump to Selection and Use Selection for Find (#740)

Shared scripts: `src/core/PageSelection.{h,cpp}`. Jump to Selection scrolls the
selection to the middle of the view, through every scroller and same-site frame
around it. Use Selection for Find puts its first line in the find field without
opening the find bar or touching the clipboard. Password fields are never read.

On air/OS and Haiku both are in the Edit menu (Command+E takes the selection for
Find, Command+Shift+J jumps to it). File › E-mail Page Address starts a message
in the system's e-mail application, or the site that handles e-mail links, with
the page's title and its address without tracking parameters. All three are also
commands in the address field. Preferences › General › Tabs › Open pop-up windows
as tabs, and Preferences › Shortcuts › Mouse › Zoom the page with Command and the
mouse wheel, are the two switches.

## Pictures of a page (#711)

Shared code: `src/core/PageCapture.{h,cpp}`: the page scripts, the tiles, the
limits and the file name; the header says how a front end uses them. Capture
Visible Page, Capture Full Page and Capture Area paint the page with the engine,
so the browser's own interface and other windows are never in the picture; video,
canvas and WebGL are (checked in Summit for Linux with software rendering).

- For the full page the page is first scrolled down once, so that it loads what
  it loads only when seen (ten seconds at most). A header that stays on the
  screen is in the picture once, at the top; other boxes that stay, such as cookie
  bars, are hidden, and sticky ones are put where they belong. Afterwards
  everything, the scroll position included, is as before.
- A picture is at most 32,000 pixels high and 100 million pixels large (40
  million on Android). A taller page is not cut silently: the person is asked
  whether to capture its first part.
- The area is dragged with the mouse, or moved with the arrow keys and sized with
  Shift and the arrow keys; Enter takes it and Escape cancels. A page that
  listens for keys and pointers on its own window can hear of these.
- A page that scrolls inside one of its elements (mail, chat) is captured as it is
  seen.
- The engine's calls (`BWebKitView::TakeSnapshot`,
  `webkit_summit_web_view_take_snapshot`, `WKSummitTakeSnapshot`) paint any part of
  the page without scrolling. In an air/OS VM: the view, parts off screen, 1121 x
  4096 points in 0.12 s, canvas and WebGL, 150 % zoom and 200 %
  display scale. The Linux and Windows calls have not been run yet.

On air/OS and Haiku the three are in File › Capture Page and in the address
field's commands (`src/ui/BrowserWindowCapture.cpp`). The picture opens in a small
window with its size, Copy and Save…, which suggests the Downloads folder
(`src/ui/CapturedPictureWindow.cpp`). Copy puts a PNG file on the clipboard and, up
to 25 million pixels, also the plain bitmap that older programs read. While a full
page is taken, a small window with Cancel shows over it; Escape cancels too, and so
does another tab or page.
