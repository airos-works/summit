# Summit for Windows

[Download the x64 installer](https://summitbrowser.works/download/#windows) or
open the [Windows release](https://github.com/airos-works/summit/releases/tag/latest-windows)
and choose the **Summit-…-x64-Setup.exe** named in its notes. CI keeps the
20 most recent installers on the release so links from
cached pages continue to work while the website updates.

## Install and update

The development preview targets Windows 10 and 11 on x64. Run Setup as the
Windows user who will use Summit. Setup installs WebKit, the browser and the
runtime libraries together under `%LOCALAPPDATA%\Programs\Summit`. It adds
a Start menu shortcut and offers Summit as a handler for web links, HTML,
XHTML, MHTML (.mhtml and .mht), SVG and PDF files in Default apps. You choose whether to make it your default. For an
unattended installation pass `/S` to Setup.

**The current preview is unsigned in Windows.** An unknown publisher
warning is possible. See the [Code signing policy](#code-signing-policy).
When a release has an Authenticode signature, the
[download page](https://summitbrowser.works/download/#windows) and its
release notes name the expected publisher. Open the installer's
**Properties → Digital Signatures → Details** before running it. Check
that Windows considers the signature valid, that it has a timestamp and
that the signer matches that release. Stop if any check fails. Windows
can also show a separate [SmartScreen reputation warning](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/smartscreen-reputation).

CI signs the SHA-256 manifest with the same release key as Summit on
air/OS. To verify a first download, get SHA256SUMS and SHA256SUMS.minisig
from the same release. Verify the manifest signature using
[minisign](https://jedisct1.github.io/minisign/) and an independently
trusted copy of the [release public key](../src/core/ReleaseSignature.h).
In PowerShell, compare the output of Get-FileHash -Algorithm SHA256 on Setup
to the entry for its exact filename.

The browser checks for updates once a day while regular windows are open.
It waits a random 2 to 60 minutes after startup and checks the saved time
every 60 to 70 minutes. A failed check can retry at the next interval.
Use **Check for updates** in **About Summit** or in Settings to see progress and the result of a manual check. Choosing
**Continue in background** or closing the progress window lets the update
finish silently. **Settings → Automatically install updates** controls
background checks.

**Settings → Summit’s own connections** has a switch for each thing Summit
fetches by itself, with where it goes and what stops without it, and one for
all of them. Automatic requests for updates
and lists use Summit’s shared generic user agent (#417).

The separate update process checks the
minisign signature, compares all four version numbers, downloads a newer
installer over HTTPS and verifies its SHA-256 on disk. After unpacking,
Setup starts the new browser with `--check-runtime`. It checks a WebKit
call and starts the web, network and GPU helpers together to verify their
imports while the browser still has the engine mapped. These checks skip
windows, profile access and connections to a running browser. If any
check fails, Setup stops before changing the selected version. Open tabs
keep using the previous engine until you close all Summit windows and
launch Summit again.

The profile, site data and caches are in `%LOCALAPPDATA%\Summit`, separate
from the versioned program files. Uninstalling from Installed apps preserves
that directory. Quit Summit before uninstalling.

Everything the engine stores is in the `Data` folder there
(`engine/windows/profile-folders.patch`). HTTP/3 is remembered in memory for
each session. Each session also has its own connections, as on air/OS
(`engine/windows/session-connections.patch`). Those without use stay open
for the next page, 256 in all, and close after about a minute, or at once
when the proxy or the network changes (`engine/windows/connections.patch`,
#1094).

## Using the preview

* Ctrl+L selects the address bar. Type a URL or a search, or choose a
  suggestion from your bookmarks and history. [Settings](#settings) has
  the search engines.
* Opening a link from another Windows application sends it to the running
  browser. The launcher can do this without loading WebKit again. If the
  front window is private, the link opens in a regular window.
* `Summit.exe --new-window` and `Summit.exe --private-window` open such a window,
  with an address or an HTML file beside the option in it. The taskbar button's
  menu has both. If Summit was closed, `--new-window` opens the tabs from last time
  too; `--private-window` opens the private window alone, and the tabs from
  last time open with the first regular window.
* Ctrl+T opens a tab, Ctrl+W closes it and Ctrl+Shift+T reopens it. Turn
  on **Settings → General → Restore tabs on startup** to remember windows between runs.
  Restored background tabs wait until you select them to create a WebKit view.
* A tab you have not used for five minutes is [frozen](tab-discarding.md)
  until you select it: its page stops working in the background, unless it
  plays sound, captures, holds a connection, loads or may send
  notifications. **Settings → Tabs → Freeze tabs left in the background for 5
  minutes** turns this off. A window that other windows hide completely
  stops drawing its page after a second and starts again when any part of
  it shows ([how](#hidden-tabs-and-covered-windows-692)).
* Ctrl+H opens the history search. Filter by title, address or local time.
  Each page shows up to 100 visits. Enter opens the selected result.
* Ctrl+D toggles a bookmark, Ctrl+Shift+O shows all of them and Ctrl+Shift+B the
  [bookmarks bar](#bookmarks-936-931). Ctrl+F finds text and
  F11 switches to full screen. Ctrl+J opens the [downloads](#downloads).
* **Print** (Ctrl+P) and a page’s own print button open the Windows print
  dialog. **Save as PDF** writes the page directly, with selectable text,
  web links and links within the document (#934). For **Print** and **Save as PDF** from the browser, a readable
  CSS `@page` size or orientation sets the starting paper (#1023). A choice
  in the dialog takes precedence. Without a size the system’s usual paper
  applies. For a different size or a range of pages, choose
  **Microsoft Print to PDF** in the print dialog.
* Ctrl+S saves the page with its images and styles in one MHTML file, or saves just the source or text. A picture or a PDF is saved as the file it is. Ctrl+U shows
  the page's source with line numbers in a tab of its own (#944); it stays in memory, so after a restart the tab
  says that it is no longer kept.
* Ctrl+Shift+N opens a private window with a separate, ephemeral data store.
  Closing the last private window discards that store. Files you download
  and bookmarks you deliberately add remain on disk.
* Alt+Shift+N opens a [private window with Tor](tor-windows.md#windows-tor-windows-609).
  Its pages reach the web only through the tor that Summit runs for it, in a
  session of their own that ends with the last Tor window. The **Tor** button
  beside the tabs shows the connection and has **New Tor circuits**, **End
  Tor session** and the bridges. Onion addresses open only in Tor windows.
* Protected video plays with [Windows' own PlayReady](windows-playready.md),
  once you allow it for the site, where the service offers PlayReady to
  Summit. A page that asks for Widevine or FairPlay gets a notice that
  Summit for Windows doesn't have them. Tor windows, and windows behind a
  proxy, play no protected video.
* A page can ask for your camera, microphone or screen and make WebRTC
  calls ([details](webrtc.md#windows-606)). Summit asks first, and you can
  remember the answer for the site, except in private windows. A screen or
  window is chosen every time; when the page asks for sound too, a box in the
  same question adds the computer's sound, off unless you tick it (#962).
  While a page captures, its tab has a dot and
  a notice with a **Stop** button shows what it uses. The toolbar menu's
  **Forget camera and microphone choice for this site** revokes a saved
  answer. Tor windows can't use cameras, microphones, screens or WebRTC.
  For TURN over TLS, WebRTC uses the installed Windows server authorities
  and checks the Windows list of distrusted certificates (#1057). The
  verification callback makes no separate network requests to fetch roots.
* Ctrl+Shift+A opens [Manage extensions](#extensions) in a regular window
  (Ctrl+Shift+X until December 2026: 1Password and Proton Pass open with it).
  Alt+X opens the toolbar menu with actions for the current tab.
  **Sidebar** in the main menu lists [extension panels](webextensions-sidebar.md#windows).
  F6 reaches **Close sidebar**, where Left and Right resize the panel.
* **Summit Sync** in the toolbar menu connects your normal profile to an
  [encrypted vault on your drive](sync.md). You can opt in to addresses,
  form history, website passwords and eligible Summit passkeys. Hardware
  keys and credentials from other managers stay outside Summit Sync.
* Summit offers to [save passwords](#saved-passwords) and fills them, with
  or without Sync.
* **Settings → Privacy → Block ads and trackers** switches between standard
  and aggressive rules. **Compatibility** offers the shared presets for sites that
  gate access on the browser name. This changes how the browser identifies
  itself. It cannot supply a missing web API.

This is a native Win32 shell around the same pinned WebKit revision as the
other Summit builds. It shares profile handling, address parsing, search,
history, bookmarks, filter lists, update verification and other browser
logic in [src/core](../src/core). Features in the main README describe the
other ports too. Protected video requiring Widevine or FairPlay is unavailable in
this preview. [WebCodecs](webcodecs.md) and [MediaRecorder](webrtc.md#mediarecorder)
write H.264 with Windows' own encoder, and MediaRecorder AAC too.

**Known playback issue.** Some YouTube videos stop within the first
minute. The embedded player reports error 5. Switching to software
decoding did not prevent it. We reproduced it in Edge on both Windows
guests and in Summit and Edge on a separate Linux workstation.
See the [playback comparison](#youtube-playback-comparison) for
measurements and a local test that works offline.

### When a page cannot be loaded

The page's place says what went wrong and what may help, in the words every
Summit uses (`src/core/LoadError.h`, drawn by `windows/LoadErrors.cpp`, #911):
no such host, a refused or lost connection, a server that does not answer, a
failed secure connection, a proxy that cannot be reached. What the network
library says is shown only as a detail below, for a failed secure connection
and for failures without words of their own. Ctrl+R or F5 tries again. A
screen reader is told the title and the text, and finds both in the window.

Without a network the page is loaded again by itself once a network adapter
has an address: Summit looks every 1.5 seconds while such a tab is open, and
asks nothing outside. A link that becomes a download leaves the page that was
there, or a new tab.

## Tabs

Right-click a tab, a group or the empty part of the strip for their menus. The toolbar menu's **Tabs** has the same
commands for the current tab. The rules are the shared ones of [browser-ui.md](browser-ui.md) (#743); the order of
the strip is `src/core/TabStrip`.

* **Pinned tabs** belong to the profile and are the same in every ordinary window (#1030, `windows/Pins.cpp`,
  `PinStrip.cpp`, `PinMenus.cpp`; the rules are `src/core/Pins`). **Favorites** show in every space, as tiles in the
  vertical tabs; the pinned tabs of the space on show are rows below them, in folders that can hold folders. Across the
  top all are icons, in at most half of the row; the others are behind **More pinned tabs**. A pin has a tab only once
  it is used in a window. Closing one (Ctrl+W, the middle button) ends or unloads its tab and keeps the pin; only
  **Unpin tab** removes it. **Edit pin…** changes its name and page, **Page → Separate from pin** moves the page it
  has wandered to into a tab of its own. A plain click on a link to another site leaves the pinned page where it is
  (#1358, `Tab::leavesPin`): the tab that shows that page comes forward, else the link opens in a preview, or in a tab
  after the pins when there can be none. Links in the site, forms, redirects and a script's own steps stay. The number a mail or chat page puts in its title shows as a badge. Tabs of
  private and Tor windows are pinned in that window only, and a tab that is off the record can't be pinned.
* **Groups** have a name and one of nine colors. Click the header to collapse or expand; drag a tab in or out, or
  drag the header to move all of it. A closed group shows its header and, when one of its tabs is selected, that tab.
* **Groups in groups** (#736), three deep: **Add to group → New group inside this one…** in a tab's menu, **Move group
  into** in a group's, or in the vertical tabs a header dragged onto another one. The vertical tabs indent them; across
  the top each is a group of its own called "Outer / Inner". What is done to a group (close, unload, move) is done to
  those inside it. **Sort tabs** in a group's menu sorts its own tabs only.
* **Folders of pinned tabs**: **Move → To a new folder…** in a pinned tab's menu, **New folder of pinned tabs…** in the
  strip's, or a pin dropped on a folder. A folder's menu names it, changes its icon and color, makes one inside it,
  moves it to another space, takes it apart or deletes it, which **Undo** takes back.
* Rest the pointer on a closed group's header or a folder's tile for a panel of its tabs with a filter
  (`windows/GroupPanel.cpp`). Clicking a folder, or Enter on it, opens it with the keyboard in the filter: the arrow
  keys choose, Enter opens the tab, Shift+F10 has its menu.
* **Rename tab** (F2 in the tab strip) and **Change icon…** in a tab's menu give it a name and an emoji or one or two
  letters (#712). The name is typed in the tab's row (#1359, `windows/RowNames.cpp`), also that of a pin, a folder or a
  group: F2, or a double click on the name of one of those three. Enter and leaving the field keep it, Escape doesn't.
  Where a row has no room for a name, as an icon, a dialog asks. They stay with the tab when it goes to other pages and over a restart, the address field finds the tab
  by its name, and an empty field goes back to the page's title or the site's icon.
* **Tidy tabs** puts loose tabs of the same site into groups with a name from what they share (#723). Pinned and
  playing tabs and split views stay.
* **Close duplicate tabs**, **Sort tabs**, **Unload other tabs** and **Tabs → Close tabs not used for**. Tabs that
  close together can come back with **Undo** in the bar below the toolbar; **Undo** and **Redo** in the strip's menu
  take back moves, pins, groups, names and icons too. Undo leaves out a tab that was off the record, and the message
  counts those that it can bring back. Ctrl+Z and Ctrl+Shift+Z (or Ctrl+Y) do it where no text field
  has the focus and the page does not use the keys itself (#724).
  The tabs that **Close tabs not used for** closed, the latest 2000, are kept in **History → Recently cleaned**
  (`windows/RecentlyCleaned.cpp`, #1041), which lists 40. **Show all** opens the page with all of them by day, their time
  and space, and a search field (#1355). They open as new pages, without their back list, in the space they were in.
  **Clear this list** takes them out of the profile and its copies; so does clearing the history.
  A space's menu has **Close tabs not used for** too: a time of its own, never, or as in Settings (#1361).
* **Unload tab**, here, in Task Manager and in the notice about a busy tab, says what would end with the page (typed
  text, a call, sound) and asks first. **Unload other tabs** and a group's **Unload tabs** leave such tabs awake and say
  how many (#919, `windows/Unloading.cpp`).
* After a close by the mouse the tabs across the top keep their width while the pointer stays over them, so that the
  next cross comes under it (#930).
* **Spaces** (#1033, [spaces.md](spaces.md)) are named sets of tabs: **Spaces** in the Summit menu, or in the menu of
  the strip's empty part, lists them, makes new ones and goes to the next (Ctrl+Alt+PgDn) or the one before
  (Ctrl+Alt+PgUp). **Current space** renames, colors, orders and deletes the one on show; its tabs then go to the first
  space and stay open. **Move tab to space** is in a tab's menu. The strip has the tabs of the space on show; the
  others stay open behind it. Private and small windows have no spaces.
  **New space…** is also in the Tabs menu and in Settings → Tabs.
  The foot of the vertical tabs has a mark for each space (its icon or first letter) and a **+** for another one; the
  **New tab** button below it has its name. A click shows the space, a right click opens its menu, and where there
  isn't room for all of them **All spaces** lists them. Showing icons only, there is one mark, which opens the list.
  A tab, a pin or a folder of pins dropped on a mark goes to that space, and **Undo** brings it back (#1360). Resting on
  the mark for 0.6 s while dragging shows the space, so that it can be dropped at a place in it.
  **Close unpinned tabs** in a space's menu (#1356) leaves the tab on show, and those that play or use the camera or
  microphone; the others are in **Recently cleaned**, and **Undo** brings them back.
* **A pinned tab that left its page** (#1357) has a dot on its icon, and "at another page" in its accessible name. A
  click on the icon goes back to the pin's page, as does **Back to pinned page** in its menu. A favorite's tile has the
  dot only: a click shows its tab. **Return all pinned tabs to their pages** is in a space's menu.
* What the menus of tabs, pins and spaces do are commands too (#1354, `windows/TabCommands.cpp`), to be found in the
  address field and given a key in Settings → Shortcuts. None has one at first.
  The space's color tints the sidebar, except in high contrast. A sideways swipe or a tilted wheel over the sidebar
  goes to the next space. **Theme…** in a space's menu gives
  its sidebar a gradient of up to three colors, with an angle, a strength and a grain; the dialog shows it in light and
  in dark. A rule for links can name a space, a live folder can belong to one, and the MCP server's `tabs` says each
  tab's `space`, whether it is `in_strip`, and the window's `spaces`.
* Horizontal tabs share the title bar (#1267). Drag a free part of the strip to move the
  window or double-click it to maximize or restore. On Windows 11, hover over Maximize
  for Snap layouts. [Caption.ps1](../tests/windows/Caption.ps1) checks the three buttons
  via UI Automation in a restored window.
* **Vertical tabs** keeps a separate title bar and puts the tabs in a sidebar. Drag its edge
  to change the width, or below the smallest width for icons only.
  **Side of the vertical tabs** in Settings → Tabs and in the strip's menu puts it at the right (#1378), with all it
  has; an extension's panel stays at the left.
* **The address field in the sidebar** (#1036, `windows/AddressInside.cpp`; Settings → Tabs, **Show the address field in
  the sidebar**, off at first, `addressInSidebar` in the profile): with vertical tabs that show their titles, the sidebar
  begins with Back, Forward, Reload and the Summit menu, and the address field below them. The page has the window's
  height, but for the bookmarks bar, Find and notices, which are above it. The other buttons take the free room beside
  Reload, those that do not fit a row below the field; Home is on its key (Alt+Home). Suggestions go on over the page.
  With icons only, in Focus Mode and in a window too narrow for it the toolbar is back by itself, and text that is being
  typed stays. In Compact Mode the field comes with the sidebar, and with Ctrl+L.
* **Mute site** in a tab's menu turns a site's sound off in every tab; Settings → Sites has the list, and the
  default for media that play by themselves (#730). **Media that play by themselves** in the same menu is the site's own
  answer, which goes before the default, holds for the frames in its pages and is listed under **Site permissions**
  (`windows/Autoplay.cpp`). Private tabs keep only a site's refusal, Tor tabs no answer.
* **Settings → Tabs → Go to the tab that already shows a link** (off, this window, all windows) counts for plain
  clicks and for links from other apps, never for private windows (#731).
* **Move tab to new window**, **Move tab to window** (by the page each shows) and **Merge all windows** take tabs along
  with their page, back list, groups, folders and split views; so does dragging a tab out of the window or onto another. Tabs
  never go between ordinary, private and Tor windows (#733). Tabs that are not loaded stay so, and extensions keep
  knowing a tab by the same id: the window that gets it tells them first.
* **Settings → Browsing → Memory Saver** unloads the heaviest unused tabs by this computer's memory (#735, rules in
  [tabs-and-links.md](tabs-and-links.md)). It counts all that each process has allocated, in RAM or not; a tab's card shows what is in RAM, as Task Manager does.
  `SUMMIT_MEMORY_MIB` pretends to have that much, for tests. A group's menu has **Unload tabs**.
* Resting on a tab shows its card (#713) and holding Ctrl+Tab the tabs as cards (#714), as on air/OS and Linux
  ([browser-ui.md](browser-ui.md)): `TabCards.cpp`. **Show tab details** in a tab's menu opens the card with the focus.
  Pictures of pages come from the engine's `WKSummitTakeSnapshot` when a card needs one, 480 x 300 pixels, 8 MB in all,
  in memory only; with an engine that lacks it the cards show the site's icon.
  The card of a tab that plays has Play or Pause, and a slider for the position where the page lets it move (#1367).
  The commands **Mute all tabs**, which unmutes them when it runs again, and **Pause all media** are for every window.
* **Settings → Tabs → Where new tabs open** has the end, next to the current tab, and the top below the pinned tabs.
  **Open new tabs in the group of the current tab** is off at first (#1372).
* **Settings → Shortcuts → Mouse** has mouse gestures (off by default), what each gesture and the two side buttons
  do, zooming with Ctrl and the wheel (#717, #740), and scrolling by pressing the middle button on a page (#718, on by
  default: [scrolling.md](scrolling.md)). While the right button is held the page gets nothing; a plain click is passed
  on when it is released.
* **Jump to selection**, **Use selection for find** and **E-mail page address** are in the Page menu and among the
  commands of the address field, and can have keys. **Search with** the window's own search engine is in
  the menu of selected text. Typing "wheel" in the address field also finds the switch for the wheel zoom. Pop-up
  windows always open as tabs on Windows, so there is no switch for them (#740).
* Drop a file on an upload area or file field to give it to the page. A file the page declines
  opens in a new tab and leaves the current page in place (#913, #1069). On the tab strip, files and
  links open where they are dropped. A `.crx` or `.xpi` package opens the extension manager's
  installation question (#734).
* Drag a card within a page, or drag text, links and images between a page and another program.
  Escape cancels the drag. [drag.html](../tests/windows/drag.html) reports the events, transferred
  text, custom data and the number of bytes it could read from a dropped file.
* A page that asks for a folder (`webkitdirectory`) gets one from the dialog, after
  Summit said how many files it holds and which site gets them. Links are left out.
* Ctrl+click or the middle button opens a link in a tab behind the current one, in the same group. A speaker shows
  a tab that plays sound; click it to mute.
* **Keyboard**: F6 goes from the address field to the tabs and the page. In the tabs, the arrow keys move, Enter
  shows a tab, Space shows it and stays, Delete closes, Shift+F10 opens the menu, Left and Right collapse and expand a
  group in the sidebar. Ctrl+Shift+PgUp and PgDn move the current tab.
  While a warning or an error is shown in place of a page, the address field has the keyboard, Tab goes to the buttons
  above it, and the arrow keys move between them.

Pins, groups, back lists and the last use of each tab are saved with the session. Private and Tor windows save
nothing. Site icons are fetched by the page itself (so a site can keep an icon on another host from it) and kept in
`%LOCALAPPDATA%\Summit\Icons` until you clear the history; Tor windows show a letter.

The selected tab keeps its saved Back and Forward list while extensions start, even if Summit closes
during the wait. After 20 seconds the tab can load without the extensions (#1114). With a running
extension, a restored background tab gets a page for the tabs API, but no web process until it
loads (#1312). Tooltip windows are created on demand.

Screen readers and other UI Automation clients see the strip as a tab list with its state (pinned, group, unread
count, muted, not loaded) and the toolbar's buttons (`windows/Access.cpp`).

### Downloads

Files go to the Downloads folder of Windows, or the one chosen in **Settings
→ General → Downloads** (#954); a second file of a name becomes "name (2)". With
**Ask where to save each file** a dialog comes first. A chosen folder that is
gone or cannot be written to is said, and the usual one is taken. Names that
Windows reserves, and shortcuts that a folder would read by itself (`.lnk`,
`.url`, `desktop.ini`), are saved under a name that does nothing.
The first download says once where files go. A page's second download without a
click or a key in between waits for "SITE wants to download multiple files", as
on Linux (#436). Every file keeps Windows' mark of where it came from before it
can be opened; from a private or Tor window the mark has no address.

The **Downloads** button comes into the toolbar with the first download. A
meter under its arrow, and on Summit's button in the taskbar, shows how much
of the running downloads has come; it moves back and forth while a size is
not known. The button and Ctrl+J open the list, which also shows by itself
for five seconds when a download starts or fails. A row has the name, how
much has come, the speed and the time left, and buttons to pause and cancel it, go on,
show the file in its folder, try again or take the row off the list. A download that
ended before its server answered has a row as well, with the reason. A click on a
finished download opens it. Programs, scripts and other files that can run
ask first, and so does every file from a Tor window. A finished row can be
dragged to a folder, the desktop or another program, which gets a copy of the
file (`windows/DragFile.cpp`, #1040). Drop it on a file field to upload it or
on the tab strip to open it. To check a page drop, use **Download a test file**
in [drag.html](../tests/windows/drag.html). Drag the same row onto **Drop here**
and the file field. The page should report `drop matched` and `input matched`,
and the original should still be in Downloads.

The list keeps the last 100 downloads in `downloads.json` in the profile.
Private windows' downloads are never written there. They leave the list when
the last private window closes, those of Tor windows with the last Tor window;
the files stay. One that still runs goes on in the session it began in, tor
with it, and leaves when it ends. A Tor window's files come over https first,
and a question names the host before one comes over http
(`windows/SecureFiles.cpp`). **Clear history**
clears the list as well if you say so; the files stay, and so do paused downloads. It
also empties Back and Forward of the open tabs; the pages that show stay.

A paused download goes on from where it stopped (#955, `windows/ResumeDownloads.cpp`), and
so does one whose connection was lost: that one by itself, after 2 to 120 seconds, seven
times without new bytes at most. Ending Summit pauses what downloads, and only asks about what cannot
go on later. What has come is in "name.ext.download" beside the place of the
file, until then; Cancel and "Remove from the list" remove it. The rest is asked for with the
file's ETag or date, so a file that has changed comes again from the start and is
never mixed with the old one. A server that gives neither, or sends no parts of
files, lets the download start over. Private and Tor windows' downloads can be paused as
well, but not longer than their last window is open.

### Split view and link preview

A window can show several of its tabs at once, as on the other desktops ([tab-tiling.md](tab-tiling.md), #744): drag a
tab onto the middle of another one, or onto a side of the page ("Drop to split" shows where it goes), choose
**Split with** in a tab's menu, **Split View** in the address field, or **Open Link in Split View** on a link. The
tabs stand together in the strip with a line between them. The pane with the accent border is the one the toolbar
goes by; click a pane or press Ctrl+Alt+] and Ctrl+Alt+[ to change it. Commands go to the pane on the left, on the
right, above or below (#1369). Drag the gap between panes to resize them, and
double-click it for equal sizes. The menu's **Split view** has the arrangements, **Open links in the other pane**,
**Separate this tab** and **End split view**. Split views are saved with the session, and Undo takes them back.

Shift+click on a link shows its page over the current one. **Open as Tab** (Ctrl+Enter) and **Split**
(Ctrl+Shift+Enter) keep the page without loading it again; **Close**, Escape or a click beside it end the preview.
Settings › Tabs › **Preview links with** changes the click or turns it off.

The code is in `windows/Split.cpp` (over `src/core/TabTiling`), `windows/Preview.cpp` and `windows/PageMenu.cpp` (the
page's menu).

## Sign-in by HTTP

A server or proxy that asks for a name and password by HTTP (Basic, Digest) gets a question over the tab that loads from
it (#800, `windows/SignIn.cpp`), with the rules and words of `src/core/HttpSignIn.h`. It names the server that asks, not
the page on the screen, quotes the server's own words as such, and says when the connection is not encrypted. A picture
or frame of another site gets no question; its own answer shows in its place. **Cancel** shows the server's own page,
and the tab does not ask for that server again until it loads a page after another key or click. For an https address
behind a proxy there is no such page: the proxy's answer is never shown as the site's, the load just fails. A tab behind
another asks when it is shown. A name and password in an address are taken out of it and only fill in the question of
that server. Nothing is saved: the engine keeps an answer in memory until Summit quits, private windows for themselves.
Link previews do not ask.

## Links for other programs

A link for another program (`mailto:`, `tel:`, the ones that start a meeting) opens that program after a question (#815,
`windows/ExternalLinks.cpp`), with the rules and words of `src/core/ExternalLinks.h`. The question names the site that
asks and the program Windows has for the link. **Always allow** holds for that site and kind of link, only after a
click, and is listed in **Settings › Sites › Site permissions**; private and Tor windows do not offer it, and neither
does a frame of another site, whose question names that site. A page that tries by itself gets one question. Schemes
whose programs take instructions (`search-ms:`, `ms-msdt:` and the like) are never handed on. The address goes to
`ShellExecuteEx` as one argument with everything escaped that could end it, up to 2048 characters. Without a program a
notice says so. No page is loaded in any of these cases, and a restored tab never starts a program.

## A profile that another program holds

A virus scanner or a backup can hold `Profile.json` at a start (#817). Summit then shows its latest copy, says so and
writes nothing. It looks every 30 seconds whether the file can be read again and then offers **Restart Summit**.

## The answer to a sent form (#912)

Back, Forward and Reload to a page that answered a form (POST) ask before the form is sent again, when the answer is not
kept any more (`windows/FormResend.cpp`; the rules and words are `src/core/FormResend.h`). Cancel is the default, and
the question ends without an answer when the tab stops, goes elsewhere or is not shown any more. A tab that comes back
after it was unloaded, or after a restart, never sends its form by itself: it says so, and has a button.

## After a crash

When Summit itself crashes, it leaves a note in `%LOCALAPPDATA%\Summit\Crashes` (`windows/CrashNotes.cpp`): the exception's
code, the code addresses of the crashed thread, and the names of the program files these are in. Windows' own error report and
dump go on as before. The next start makes a report of the note (`src/core/CrashReport`), removes the note, and says in the bar
under the address field that Summit ended unexpectedly. **See Report…** shows the whole report; **Open the Form…** there opens
GitHub's form for a new issue with it filled in. GitHub gets the report with that address, and it is public once the form is
submitted. Nothing is sent before that button. The report has no memory, no addresses or titles of pages and no folders of the
computer. It is asked about once, never in a private or Tor window, and **Ask to send a report after a crash** in Settings →
General switches it off. There is no note when Windows ends the program at once (a failed stack or call check), and none of a
page that crashes: that one says so in its tab.

## Pins of the profile (#1030)

Ordinary windows share the [pins of the profile](spaces.md). In vertical tabs the favorites are tiles at the top.
Below them are the space's pinned tabs as rows with their folders, a line, and
the ordinary tabs; all of it scrolls together. Across the top and with icons
only, a pin is its icon and a folder is an icon that opens a panel with its
pages. The pins take at most half of the row across the top; the others are in
the panel of "More pinned tabs".

- A pin gets its tab when it is used. Until then it has a number of its own
  (`Window::pinKey()`), which its tab gets later, so that the keyboard focus and
  an open card stay with it. `Window::listed()` says what lists show of it.
- `windows/Pins.cpp` applies core's rules to the windows, `PinStrip.cpp` lays the
  pins out, draws and drags them, and `PinMenus.cpp` has their menus. Every
  drag has a menu item. Whether a tab may become or change a pin is decided by
  `Window::mayPin` alone.
- All changes go through `Window::pinCommand()`, and each is one step of Undo
  with the tabs that it moved.
- A list of places can be older than the profile's pins for a moment, so take a
  pin from its place (`PlacedPin::pin`), not from the profile by the place's id.
- A pin's row has a close button only while its page is loaded, when it is
  selected or under the pointer. It ends the tab and keeps the pin.
- Import from another browser can read another browser's sidebar from its file
  (#1039). `windows/SidebarFile.{h,cpp}` reads it in a thread, applies
  `src/core/SidebarImport` and keeps what Undo needs; `Import.cpp` has the page.
  Arc's list of links, "Arc Data Export.md", is read too; it doesn't tell
  pinned and open tabs apart, so the window offers **As open tabs** (#1364).
  Selecting either file from **Import from a file** opens the same
  preview as the Arc entry or dropping the file. Importing bookmarks skips the sidebar. An open tab
  that came with it is closed by Undo until its page is loaded.
- To a screen reader a folder is a group that is open or closed, and a pin says
  "pinned" or "favorite", its folder, and "not loaded" while it has no tab.
- **Open all** in a folder's menu loads its pages and shows the first; it asks
  before more than ten. **Copy links** there, in the menu of a space and of a
  group puts a list in Markdown on the clipboard, and **Export spaces…** in the
  Spaces menu writes a file of bookmarks (#1363, `windows/PlaceLinks.cpp`).

## Locked spaces (#1377)

**Lock this space…** in a space's menu gives it a lock; [spaces.md](spaces.md#locked-spaces-1377) has the rules. Windows
Hello or the Windows password opens it (`windows/IdentityCheck.cpp`), never a click alone: an account without a password
can lock nothing. Settings → Privacy has when it locks.

- `windows/SpaceLocks.cpp`: a window never shows a locked space. When the lock falls shut it goes to another one, sound in
  the locked tabs is paused and Picture in Picture ends. One space always stays without a lock.
- `Tab::lockedAway()` is what every list of tabs asks, and `Window::select()` refuses such a tab with a message that offers
  to unlock. So the title of the window, its preview in the taskbar and Alt+Tab never have a page of a locked space.
- A start shows another space before anything loads.

## Busy tabs

A tab in the background that keeps a processor core busy for two minutes brings up a notice with **Unload tab**, **Keep
running** (quiet for two hours) and **Always for this site** (#820). The setting is under **Browsing**.

## Share

**Share…** in the Summit menu under Page and in the command list, **Share Link…** and **Share Selection…** in a page's
menu open Windows' share dialog (#816). Addresses go as they are copied.

Every address that is copied, mailed or shared goes without tracking parameters and without a name and password (#822,
[the rule](link-and-network-privacy.md)). Where that differs from the address, the menus of a tab and of a link also have
**Copy original address** and **Copy Original Link**, and the message after copying has a **Copy original** button.

A site's Share button (`navigator.share()`) opens the same dialog after a click, for the page in the active window. The
page learns whether something was shared or it was cancelled; for the entries that Windows opens in a browser, such as
Gmail, Windows says cancelled. Files stay in Summit's memory until the chosen program
reads them. In private windows `navigator.canShare()` says no for files, since Windows may write a copy; Tor windows'
pages cannot share. The engine's part is `engine/windows/share.patch`.

## Address field

The address field follows the page that is shown. In a narrow field without the
focus the scheme and the path go first (`AddressForRoom`). Where the site's name does not fit either, it is cut in front, only at
a dot: "…example.net" for login.shop.example.net. A name that is too long by itself is cut in its middle, "notpa…al.com", so
that no cut makes another site's name of it.

At its start is the connection of that page (#937): a lock when it is encrypted and its certificate was verified, an open
lock and **Not secure** for plain http, and a red sign with **Not secure** when the certificate could not be verified. An
onion site in a Tor window has the lock too; a page of this computer, a file and an empty page have none of them. It is
always about the page that is there, not about one that is on its way, and it is gone while an address is typed. The
icon is a button with a name for screen readers. The rules and words are `src/core/Connection.h`.

The icon opens the site's panel (`windows/SitePanel.cpp`):

* what the connection is, and **Certificate** with whom it was issued to and by, its dates and its SHA-256 fingerprint;
* how many trackers and ads were blocked on the page, which goes on counting while the page loads;
* the site's own choices: **Compatibility mode** (nothing is blocked and no extension runs there), the shields, the level
  of the blocker, cross-site cookies, cookie notices, Only HTTPS, media that play by themselves, Reader view, and staying signed in
  when Summit clears data as it quits. The site's pages load again with a change, except a page that answers a form;
* the answers the site was given to its questions (camera, location and so on), which can be removed one by one;
* **Forget this site…**: after a question, its cookies, stored data and cache, its history, what you typed into its
  forms, its finished downloads in the list and all its choices are removed. Its saved passwords stay.
  Its open tabs load again, signed out; that is no visit, also after a restart, so history and icons stay without the
  site until the person goes somewhere in the tab ([link-and-network-privacy.md](link-and-network-privacy.md)).

Private and Tor windows show the connection and the count only. The choices that the other desktops have and Windows
does not follow yet are not in the panel: fingerprinting protection, scripts, tracking
parameters, the user agent and web fonts of one site. The engine's part is `engine/windows/site-panel.patch`.

A page on the lists of fraudulent and malicious sites, and one that the filter lists block whole, does not open (#901,
`windows/SiteWarnings.cpp`; [safe-browsing.md](safe-browsing.md), [content-blocker.md](content-blocker.md)). A red page in
its place says why, with **Go Back** and **Visit This Site Anyway** in the bar above it. The address is looked up before
the engine has it, so nothing is asked of its server or of a name server first: for typed addresses, links, redirects,
Back, restored tabs and links from other programs. A listed frame is not loaded, and a listed download is stopped.
**Settings → Privacy** has the switch, the age of the lists and **Update now**.

When a site's certificate could not be verified, a page in place of the site says what is wrong with it (#938,
`windows/Certificates.cpp`; the rule and the words are `src/core/CertificateWarning.h`). **Continue…** in the bar above
it asks once more and then loads the site, for a router or a network drive at home; **Show Certificate…** shows what the
site sent. This counts for that host and exactly that certificate: in ordinary windows for a week, with a list under
**Settings → History and data → Accepted certificates** to take it back; in private and in Tor windows until the last of them
closes, and only in memory. Another certificate for the host asks again and says that it changed. The address field
shows **Not secure** on such a page. There is no way on where the site allows none (HSTS), for a revoked certificate or a
distrusted issuer; frames and what a page embeds never ask, and fail unless that certificate was accepted before.

The list under the field has the rows of the other desktops, from the same rules
([browser-ui.md](browser-ui.md), #742): visited pages and bookmarks with their site icons, open tabs (**Switch to
Tab 3**), a sum's result (Enter copies it), commands with their shortcuts, **New Google Doc** and the other quick
create rows, [!bangs](bangs.md), and last a search with another engine for once. A command chosen for some text before
is first the next time, and Enter runs it. Shift+Delete on a page of the history removes it there; a right click also has
**Never suggest this site** (#1365), which Settings → Privacy → **Sites never suggested** lists and takes back. With **Show suggestions from the search engine** on (Settings, Search; off
at first), the engine's own suggestions come at the end ([the rules](browser-ui.md), #825;
`windows/SearchSuggestions.cpp`).

* The up and down arrow keys choose a row, Enter opens it, Alt+Enter opens it in a new tab. Ctrl+Enter opens
  `www.word.com` for one word; with Alt too, in a new tab (#824). Click opens a page here;
  Ctrl+click or the middle button behind this tab. Escape closes the list, and a second time restores the address.
* F5 and Ctrl+R reload also while the tab loads: the address in the field. The button is Stop then, as is Escape, also
  while a page waits for the blocking lists. A new tab stopped before its first page came keeps the address, and
  Reload loads it. One that a page opened and can write into stays `about:blank` until its page is there.
* Back, Forward and Reload with the middle button or Ctrl+click open that page, or a copy of the tab with its history, in
  a tab behind this one; with Shift too, in front (#1370). While the page loads the last button is Stop.
* The field's menu has **Paste and go**, or **Paste and search** when the clipboard has no address. Line breaks in a
  copied address are left out.
* A site being typed is completed in the field while typing forward, not after deleting, pasting or during an input
  method's composition.
* When the text is a site that can be searched ("youtube.com") or an engine's keyword, the field says
  **Tab: Search YouTube**. Tab starts that search; Backspace in the empty field leaves it.
* Where a typed address really led is remembered (`src/core/AddressField.h`), and forgotten with the history.
  Private and Tor windows show nothing from history and remember nothing.

`windows/Palette.cpp` is the list, an owner-drawn list box whose rows have text for screen readers.
`windows/Commands.cpp` maps the ids of `src/core/Commands.cpp` to this window's commands: a command Windows gets is one
line there, and its keys follow the registry and the profile (`src/core/Shortcuts.h`). The lists for !bangs and
**Copy Clean Link** are built into `Summit.exe` (`windows/Data.rc.in`).

## Link rules and small windows

**Settings › General › Links** says where links open (#715). The rules are the shared ones of `src/core/LinkRouting.h`
([tabs-and-links.md](tabs-and-links.md)) and are synced; `windows/Links.cpp` carries them out.

* A link of another application asks the rules, then the tab that shows it, then the browser window used last. **Open
  links from other applications in** is for those no rule fits.
* A rule marked **Also links from one site to another** is asked too when a click in an ordinary window leaves the site.
* **Sites to replace** change an address before it loads, but not in redirects, Back, Forward, Reload and forms. WebKit's
  C API does not tell a redirect, so one is taken for it when it comes while a page is on its way and nothing was pressed
  since.
* A rule can open its links **In container** (see [Containers](#containers-1032)), by the container's name.
* Windows does not say which application a link comes from, and Summit has no profiles here. Rules from another device
  that name one, or a container or space this computer lacks, are kept, shown with the name, and leave the link where
  it would open anyway. One for a private window opens it there whatever else it names.

A small window (#716) has one page and its address, without tabs: **New small window** (Ctrl+Alt+N) in the Summit menu under More tools
to search from, **Open in small window** in a tab's menu, **Open Link in Small Window** in a page's. What it opens in a
tab goes to the browser window used last. **Open in main window**, the button beside the address, moves the page there as
it is; a right click on it lists the spaces to open it in. **Close small windows not used for** in Settings › General
closes them after 6, 12 or 24 hours (#1371, off at first), not one that plays or has something typed in it; their pages
are in **Recently cleaned**. Small windows do not come back at the next start. The code is `Window::compact`.

**Keep above other windows** (#841), the pin beside it and in the Summit menu, makes this small window topmost
(`Window::setAbove`). "Keep small windows above other windows" in Settings › General (`Profile::smallWindowsAbove`,
off) does it for new ones. A small window and Settings opened from such a window are topmost too, or they would open
behind it; menus, dialogs and extensions' pop-ups belong to the window and are above it anyway. In a very narrow window
the pin is only in the menu.

## Containers (#1032)

A container's tabs keep cookies, site storage, the HTTP cache and connections of their own, as on the other desktops
([linux.md](linux.md)); a new profile has Personal, Work, Banking and Shopping. They need an engine with
`WKSummitCreateContainerStore`, `WKSummitExtensionsSetContainers` and `WKSummitExtensionsAttachContainer`
(`engine/windows/platform/ExtensionsWin.h`), which `Summit.exe` looks up when it starts. With an older one, and with
`SUMMIT_CONTAINERS=0`, nothing in Summit shows containers.

* **Opening tabs in one**: **New container tab** in the Summit menu and in the menu of the strip, a right click on the
  **+** button (or the menu key on it), and **Open Link in** in a page's menu. Links, pop-ups, duplicates, split views
  and downloads stay in the page's container, and a session comes back in its containers. A window that a page opens
  for a site with a rule follows the rule. With an engine that has `WKSummitNeedsEngineWindow`
  (`engine/windows/new-window.patch`), a window opened from a sandboxed frame stays in the page's container instead.
* **How a container tab looks**: a dot of the container's colour at the tab's icon, a ring for a temporary container, and
  its name before the address. That name is a button with the tab's container menu. Screen readers hear the container
  with the tab's name.
* **Temporary containers** have a random name and colour. They go with their data a few seconds after their last tab; a
  closed tab keeps its for two minutes, for **Reopen closed tab** and Undo, and a running download keeps it too. At the next start
  those of the last run are deleted, and the tabs of a restored session get new, empty ones.
* **Reopen in container** in a tab's or a pin's menu loads the page's address again with the other container's cookies. The list
  behind Back does not go along.
* **Always open this site in** keeps a site and its subdomains in one container, with the rules of
  `src/core/ContainerRules.h`. A page of the site that would load elsewhere opens in a tab of its container, once: that
  tab's redirects stay there until the person goes on in it. Back, Forward and Reload are not moved. A form is not sent
  again; a message offers the address in the container.
* **Settings › Containers** has the container for new tabs (New tab, Ctrl+T and the + button only), the list with
  **New Container**, **Edit**, **Clear Data** and **Delete**, and the sites. A synced rule for a container that is
  missing here waits, and is shown so.
* Private and Tor windows have none. Clearing cookies and site data, also when Summit quits, clears every container.
  Tracking prevention, the sites with cross-site cookies and the proxy hold for all. Passwords, history (unless the
  container has its own), bookmarks and extensions are the profile's.
* **Own history** (#1318, Settings › Containers, off at first). The pages visited in the container's tabs, their
  suggestions, where typed addresses led and what is typed into forms are then the container's alone. Turning it off asks
  whether its pages go to the shared history or are deleted; Cancel is the default. The History window then has a choice
  (all, the shared one, or one container's) and a column with the container. Clear history clears all of them unless one
  is chosen; clearing on quit and Forget this site cover all, and deleting the container deletes its history. It is not
  synced, and neither are the open tabs of such a container. Extensions see the shared history only, but clear all.
  `windows/ContainerHistory.cpp` decides which history a tab's pages belong to.
* **A space's container** (#1033): **Container for new tabs** in a space's menu comes before the choice in Settings. A new
  space takes the container of the tab on show. A pin keeps its container by name ([spaces.md](spaces.md)).

`windows/Containers.cpp` keeps the list, the stores, the rules and how long temporary ones last; `ContainerMenus.cpp`
has the menus and what the window paints, `ContainerPreferences.cpp` the page in Settings. The engine keeps
`Containers\containers.json` in the profile, since extensions change it as well (`contextualIdentities`), and one folder
for each container beside it. A store is made when its first tab loads, with a network process of its own. A tab
whose container cannot be opened stays empty.

## The list of pages behind Back and Forward

Holding Back or Forward for half a second, a right click on it, or the menu key while it has the keyboard lists the
pages before or after this one (#829), nearest first, with their icons (`Window::stepsMenu`).

## Tabs from other devices

With **Open tabs** on in [Summit Sync](sync.md#open-tabs-725) and the vault unlocked (#725):

* **History › Tabs from other devices** in the Summit menu, or the command in the address field, lists each device's
  tabs. Type to search, choose with the arrow keys, and open with Enter. **Remove from list** takes a device you no
  longer use out of the vault's list.
* **Send to device** is under **Page** in the Summit menu, in a tab's menu and in a link's.
* A tab that arrives opens in the background, with a message that shows it. While only private or Tor windows are open
  it waits, also over a restart, and a notification says so: click that, or open an ordinary window.

Private and Tor windows take no part. The code is `windows/DeviceTabs.cpp`; its dialog is made in code on
`windows/PanelDialog.h`, which new dialogs can use too.

## Live folders

**Tabs › New live folder…** in the Summit menu, the menu of the tab strip, or the command in the address field adds a
folder of GitHub or GitLab pull requests or issues below the vertical tabs (#737). What it lists and when it asks is in
[live-folders.md](live-folders.md).

* Click a row to go to its tab or open one; a tab that is off the record is left alone. Ctrl+click, the middle button
  and Ctrl+Enter open it in the background.
* From the tabs, Tab goes to the folders; the arrow keys, Enter, Left and Right work there, and Esc goes to the page.
* The menu of a row or folder refreshes, edits and removes it.
* **Hide drafts** leaves out pull requests that are drafts. A folder can also show the newest entries of a feed that
  Summit follows; it asks nothing of the site (#1368).

The code is `windows/LiveFolders.cpp`: `LiveFolders` makes the requests for the whole application, and `LiveList` is
one window's list, a tree view so that screen readers know it. A folder counts as hidden while its window is
minimized, on another desktop or wholly behind others. WebKit's C API does not give out cookies, so
`src/core/EngineCookies` reads the ones for the site from the engine's own store (`Data\Cookies.sqlite`).

## Bookmarks (#936, #931)

Bookmarks are in folders, **Bookmarks Bar** and **Other Bookmarks** at the top, as on the other platforms
([bookmarks.md](bookmarks.md)). Synced folders arrive as folders.

* **Ctrl+Shift+O**, or **Bookmarks › Show all bookmarks** in the Summit menu, opens the shared page: search, folders, renaming,
  editing, dragging and deleting. What you change there, in the menus and on the bar can be taken back with **Undo** in
  the message that follows.
* The **Bookmarks** menu has the folders as submenus, 300 entries in each at most; the page has all of them. Ctrl and a
  click open an entry behind the tab. **Open all in tabs** is at a folder's end.
* **Edit bookmark…** (also a right click on the star) has the name, address, folder, tags, keywords and description.
  **Bookmark all tabs…** asks for the name of a new folder and where to put it.
* The **bookmarks bar** under the toolbar shows the folder of that name once there is something in it. A click opens an
  entry; Ctrl or the middle button opens it in a new tab; a folder opens as a menu; what does not fit is behind the arrow
  at the end. Drag entries to move them or put them into a folder, and drop tabs and links on the bar to bookmark them.
  A right click has open, edit, move and delete. Ctrl+Shift+B, **Bookmarks › Bookmarks bar** and Settings › Tabs
  show or hide it.
* With the keyboard: F6 to the toolbar and the arrow keys to an entry; Enter opens it, Shift+F10 has its menu, with
  **Move left** and **Move right**, and Delete deletes it.
* Bookmarklets run in the web page that is shown.

The page is a file in the profile (`Pages`), written again each time it loads and removed when Summit closes: the engine's
interface for Windows has no addresses of an application's own. Its changes are links with a word that is made at each
start and that only the page knows. Code: `windows/Bookmarks.cpp`, `windows/BookmarkBar.cpp`.

## Reading List, Feeds, Privacy Report and the first setup (#945)

The pages are the shared ones, in tabs, and are opened from the menu and by
their names in the address field.

* **Reading List** (menu › Bookmarks, `summit:reading-list`): Ctrl+Alt+D, the menu
  and a link's menu add a page; Sync shares the list. Opening an entry marks it as
  read. Each page is saved for reading offline as MHTML in the profile's `ReadingList` folder: one added from its tab at once, a link when it is first opened from the list (`windows/OfflineCopies.cpp`). Private windows add nothing.
* **Feeds** (menu › Bookmarks, `summit:feeds`): a page with a feed has a button in the
  address field, which shows the feed before you follow it; with several it has
  a menu. A feed's own address shows the same. Followed feeds are fetched in the
  background, also into folders and with a notification from Windows when you
  want one; OPML files are read and written. See [feeds.md](feeds.md). Private
  windows have no button.
* **Privacy Report** (menu › More tools, `summit:privacy-report`): the trackers, ads and cookies
  stopped in ordinary windows in the last 30 days, kept in `privacy-stats.json`.
  Clear History clears its counts for the same time. Refused cookies and trackers
  behind another name of the site are not counted on Windows yet.
* **The setup** ([first-run.md](first-run.md)) comes over the first window of a new
  profile, and again with Settings › General › Run setup again. Summit fetches nothing by
  itself until it is answered. A profile of an earlier Summit does not get it, nor
  a start with `--no-first-run` or `--private-window`. The file `setup-pending`
  beside the profile says that it was not finished.

## Websites as apps (#947)

Menu › Page › Install as app… reads the page's web app manifest (name, start
address, scope, icon), or its title and icons, and asks. The site is then in the
Start menu with its own icon, and opens in a window of its own:

* The window has Back, Forward and Reload and the page's title, no tabs and no
  address field. Outside the app the title begins with the site's name.
* A clicked link to a page outside the app opens in a browser window, and so does
  what the page opens in a new tab. Redirects, as for signing in, stay.
* It is a program of its own on the taskbar and can be pinned there. Starting it
  again brings its window forward. Started alone, it opens without the tabs from
  last time; these come with the next browser window.
* It uses the profile's sign-ins. Private and Tor windows can't install apps.

Its menu, Settings › Browsing › Web apps and Windows' Settings › Apps remove it,
with its shortcut and icon; what the site keeps on the computer stays. The
uninstaller of Summit removes the shortcuts of all apps.

The shortcut starts `Summit.exe --app=ID`. The code is in `windows/WebApps.cpp`.
The page draws the icon in its own process, so Summit decodes no picture from
the web itself.

## Import from another browser

**Bookmarks › Import from another browser…** in the Summit menu, or the command in the address field, brings over
bookmarks and history, open tabs, passwords and cookies (#726). Only bookmarks and history are ticked to begin with, and
nothing is read before you press **Import**. What was there stays as it is.

* Chrome, Edge and other Chromium browsers lock newer passwords and cookies to themselves, and Chrome its open tabs too.
  Summit cannot read those and says what it left out. Export the passwords there as a CSV file and choose it with **Import from a file…**; delete
  the file afterwards, because anyone can read it.
* A running Chrome or Edge keeps its cookies to itself. Close it first.
* Where the other browser searches with something else, the last page says so and offers it, as **Use Kagi** for example.
  Only that button changes Summit's search engine, and private windows keep theirs (#827).
* Choose **Arc, from a file** to import spaces, folders, favorites, pinned tabs and open tabs
  from `StorableSidebar.json`. The bookmarks import skips this file. Use **Undo import** to remove
  unchanged items and close imported tabs that you haven't used.
* **Import from a file…** also takes an exported bookmarks page, a `Bookmarks` file or a `places.sqlite`.

What is read and what is left out is in [bookmarks.md](bookmarks.md#passwords-cookies-and-open-tabs-from-another-browser-726).
The code is `windows/Import.cpp`. WebKit's C API cannot set a cookie, so `StoreCookies` in `src/core/BrowserImportStore.cpp`
writes them to the engine's cookie store (`Data\Cookies.sqlite`), and only in the form of it that it knows.

**Export bookmarks…** in the Summit menu under Bookmarks writes all of them to a file that every browser, and the import
above, can read (#823).

## Page features

The Summit menu's **Page** has what can be done with the page shown (#745), and its **More tools** what is used now and
then: the menu itself must fit on a small laptop's screen at 150 %.

* **Find and replace** (#710, `windows/ReplaceBar.cpp`) in the Summit menu under More tools opens a bar for the text field of the page
  that has the focus: Enter for the next match, Shift+Enter for the previous one, and in the lower field Enter to replace.
  **Match case**, **Whole words**, **Replace all** and its **Undo** have Alt keys. The page's own undo takes
  replacements back too. Password fields and fields in frames of other sites are left alone.
* **Captures** (#711): **Page › Capture › Capture visible page**, **Capture full page** and **Capture area** in the
  Summit menu, or the same commands in the address field, take a picture of a page, from the rules of
  `src/core/PageCapture`. A full page is scrolled through first, so that pictures that load late are in it, and its fixed bars show once. An area is dragged with the
  mouse, or moved and sized with the arrow keys (Shift sizes) and taken with Enter. A bar above the page then has
  **Save…**, **Copy** and **Close**; Escape or **Cancel** stops a capture under way. A page that is too tall for one
  picture asks whether to take its first part. The bar and its picture stay with the tab, also when it goes to
  another page, until they are closed; a new page ends a capture under way. Pictures are PNG files in the screen's own
  pixels; nothing is written before **Save…**.
* **Pasting a picture** (#775): a picture on the clipboard, a PNG or a bitmap, goes into a text field that takes
  pictures and to pages that take pasted files, as `image.png`. HTML on the clipboard goes before it.
* **Reader view** (Ctrl+Alt+R, or the book at the end of the address field) shows an article without the rest of its
  page: [reader-mode.md](reader-mode.md).
  A right click on the book has its colors, font, width and text size (#1366); Settings → Browsing has them too. They
  are for all articles, also those that are open.
* **Page Tweaks** (#637, `windows/PageTweaks.cpp`): **Use the tweaks of this site** turns them off and keeps them.
  Besides the font and the text size there are letter case, tint, contrast, brightness and saturation (#1362).
  **Export…** writes a site's tweaks to a file, **Import…** reads one for the site of the window; a script in it stays
  off until **Run on this device** is ticked and applied.
* **Notify me when this page changes…** (#1376, `windows/PageWatches.cpp`) in the page's menu asks how often and for
  what. The page is loaded in a window that is never shown, without sound, and the answer is a notification of Windows.
  Settings → Browsing lists the pages with the last result. [since-last-visit.md](since-last-visit.md) has the rules.
* **Picture in Picture** (Ctrl+Shift+P, the button on a video, its context menu, or the page's own button) shows a
  video in a small window above all others. The page moves there with it, so its tab shows a note until the video is
  back: [picture-in-picture.md](picture-in-picture.md#on-windows-745).
* **Media controls** (the note in the toolbar while something plays, or the Summit menu under More tools): play and pause, ten seconds
  back and forward, a timeline, the player's volume, Mute tab, Picture in Picture and Show tab for each tab of the
  window that plays or was paused. It finds a page's player as air/OS does (`src/core/MediaControls.h`), so players in
  frames and Web Audio have only Mute tab.
* **What plays behind the tab on show** (#1044, `windows/SideMedia.cpp`) has a card at the foot of the vertical tabs:
  title, artist or site, how far it is, and play or pause, mute, Picture in Picture for a page with one video, and the
  track before and after where the page offers Media Session handlers (#828). A
  click on the card shows its tab, its cross hides it until it plays again. It comes after a second of sound, stays while
  the player is paused, and is not there with icons only.
* **Windows' media controls** (#828, `windows/SystemMedia.cpp`): the panel beside the volume, the lock screen and the media
  keys show and steer the tab that began to play last, also with Summit in the background or minimized. They show the page's
  title and site, with play, pause and the position. For private and Tor windows Windows is told only "Summit is playing",
  with play and pause. They go when the tab closes, leaves the page or its player ends; the short sound of a message shows
  nothing. A page that has a Media Session shows its own title, artist and picture there, and next and previous when it handles
  them. The picture is the one that the engine loaded for the page, sent as a small PNG; Windows fetches nothing. The names of
  the page's actions and the picture are open only to Summit's own script world (the shared engine patch). A
  player in a frame of another site and Web Audio cannot be steered, so they are left out.
* **Translate page** (or the button in the address field when a page is in another language) translates it on this
  computer: [page-translation.md](page-translation.md#on-windows-745).
* **Dark pages** shows sites without a dark version dark while Windows' app mode is dark:
  [page-tweaks.md](page-tweaks.md#dark-pages-every-site-without-a-dark-version-739).
* Pages follow Windows' dark mode (`prefers-color-scheme`), except in Tor windows.
* Windows, lists and dialogs follow it too. With a contrast theme they take the system's colours, private and Tor
  windows included; otherwise the accent colour chosen in Windows marks what is selected, made darker or lighter
  where it could not be read (`src/core/ReadableColor.h`). `windows/DialogLook.cpp` has the message boxes and
  questions: use `showMessage` and `showTaskDialog`, as Windows' own stay light in dark mode. A dialog opens over the
  page (`dialogPlace`), never over the toolbar, the tabs or the sidebar: a page that asks something must not hide where
  one is.
* A toolbar menu opens at its button. Each letter is underlined once in a menu (`src/core/AccessKeys.h`), and menus and
  tips show the keys chosen under Settings → Shortcuts (`windows/MenuLook.cpp`).
  **Use Arc’s shortcuts…** there lists the keys that would change and those that are left out before it changes any (#1373).

### Touch (#906, #910)

[touch.html](../tests/windows/touch.html) shows page and inner scroll positions, zoom, pointer type,
clicks and cancellations. The Windows 10 tests used injected touch and pen input at 200% display
scaling. A 320-pixel drag scrolled the page by 145 CSS pixels without clicking. The test also
covered dragging a card after a long press. A physical touchscreen and pen remain untested.

* **One finger** scrolls and glides on after a flick. The innermost box that can go that way has the whole drag. At
  its end the next drag moves what is around it, unless `overscroll-behavior` keeps it there. A box with scroll
  snapping comes to rest at a snap point. A new finger stops the glide, and that tap clicks nothing.
* **A tap** clicks, two quick ones double-click. **A long press** selects the word under the finger, which can then
  go on to select more. The page's menu comes when the finger is lifted, elsewhere than on text too.
* **Two fingers** zoom the page up to five times about the point between them, and move it. Ctrl+0 undoes it.
* **A pen** uses Windows' mouse handling for clicks, selection and dragging. Pointer events identify the pen.
* Swipe the **tab strip** horizontally or the **sidebar** vertically. A tap selects on release.
  Settings, Sync, download rows and field suggestions use Windows pan gestures.

Pages get pointer events of type `touch` and a `pointercancel` when scrolling begins. The window
recognizes the gesture in `engine/windows/platform/TouchInputWin.cpp`. The page reports what
`touch-action` allows and handles scrolling in `TouchPageWin.cpp`.

Windows also sends touch events after the corresponding pointer events. A non-passive listener
can prevent scrolling during `touchstart` or `touchmove`. Once scrolling starts, the page gets
`pointercancel` and `touchcancel`. Preventing `touchend` suppresses the tap's click. Add
`?prevent=touchmove` to the test page and drag outside the boxes, then repeat with
`?prevent=touchmove&passive` to compare the two behaviours.

The Windows digitizer determines whether pages see `ontouchstart` and the maximum number of
contacts in `navigator.maxTouchPoints`. Tor windows always report zero and hide the attribute.

## Settings

Ctrl+comma, **Settings** in the toolbar menu or a settings row of the address field opens the window (#746). It
has the sections of the other desktops for what Windows has: General, Search (default and private engine, !bangs, your
own engines), Tabs, Browsing (the toolbar that hides while scrolling, the
Search button at selected text, dark pages, automatic Picture in Picture, text size, text cursor, reduced motion, more contrast), Privacy (blocker and
its exceptions, WebRTC), Network (proxy, Tor bridges), Sites (autoplay, permission answers, muted sites and zoom levels), Languages, Autofill and sync,
Since Last Visit, Shortcuts, History and data, Compatibility, and Developer. A change counts at once.

* **General** has what a start opens (the windows and tabs of last time, the same with no page loaded until its tab is
  selected, or one new window), pages to open at every start, and Summit in Windows' list of startup apps (#728).
* **Browsing → Check spelling while typing** uses the Windows spelling service on this
  computer. **Spelling language** lists the installed dictionaries. Right-click an
  underlined word to replace it, ignore it for this session or add it to the Windows
  dictionary. Password fields are excluded. [Test fields](../tests/windows/spelling.html) (#943).
* **Ask before** (#729): closing a window or a group with several tabs, and quitting while files download. Cancel is the
  default answer; nothing is asked when Windows shuts down. Reopen closed tab brings back a window closed while
  another stayed open, and a group that was closed whole. A tab comes back pinned, in its folder of pins and in its
  groups, also after a restart (#818): `TabStrip::PlaceOf()` and `PutBack()`.
* A profile that cannot be saved (a full disk) is told once in the window, and once more when saving works again; when
  Summit quits, in a dialog. Summit goes on trying by itself (#837).
* The field at the top searches titles and the other names people use for a setting ("adblock"). Enter goes to the
  first result and marks it.
* Ctrl+F goes to that field, Ctrl+Tab to the next section, Tab through the settings; Escape or Ctrl+W closes.
* **Add Search Engine** (a command of the address field) adds the engine a page describes itself (OpenSearch, #721):
  the page fetches its own description, and the dialog shows it before anything is kept.
* What a field or a dialog does not take stays there, with the reason in a sentence under it, and a screen reader says the
  sentence, each time (#839). `sayProblem()` (`windows/Access.cpp`) speaks it; `askForm()` takes a check for its fields.
* **Privacy → Filter lists** (#907) has every list Summit offers, with its kind, rules and last download: the space bar
  or the check box turns one on or off. A list is added by its address or from a file, updated and removed there.
  **My filters** are the person's own rules, one per line. The lines Summit does not apply are listed with the reason;
  Return on one goes to it. Rules count after **Apply**, from a page's next load, once they are compiled (some 30
  seconds); the dialog and the Privacy page say while that is being done. Private windows use the same lists.
  The dialogs are `windows/FilterLists.cpp`, their texts `src/core/FilterListText.h`, for every platform.
  The list for Windows' language is offered once, in a bar of the window (not in private windows or with blocking off).
* **Block Element…** (#907) is the last line of a web page's menu. It outlines what is under the pointer: a click or
  Return picks it, ↑ and ↓ take a larger or smaller part, Escape ends. The dialog has the rules that match the element;
  the rule can be edited and tried on the page before it goes to My filters, from a private window too, as on the other
  platforms. The picker (`resources/content-blocker/picker.js`) runs in a script world of its own and takes only real
  input, so a page can neither call it nor pick in the person's place. The hint floats over the page: a bar would move
  the page under the pointer. `windows/BlockElement.cpp`; the rules are `src/core/BlockElement.h`.
* **Shortcuts → Change…** records the keys you press and says which command loses them.
  Ctrl and Alt on the left type what AltGr types, "ń" with Ctrl+Alt+N on a Polish keyboard for example. Where they type a
  character in the layout in use they are no shortcut of Summit or an extension, and cannot be chosen (#1302).
* **When a page uses the same keys** (#1308) lets you choose whether a page or Summit gets a shortcut first.
  By default, a focused page gets Ctrl+F, Ctrl+G, Ctrl+Shift+G, Ctrl+R, Save, Print and zoom first.
  Summit runs the command if the page leaves the key alone, takes more than a second to answer or loses its process.
  You can also set a command to run on a second press. F3 and F5 always go to Summit, along with the address
  field and tab and window shortcuts. Extension commands keep their own shortcuts. The address and Find fields
  keep their usual editing keys.
* **Network → Proxy** counts for pages, in private windows too, and for sync, updates, filter lists, language files and
  live folders. A proxy that fails is an error; nothing goes out without it instead. Windows' proxy
  is the server and the exceptions of Settings → Network & internet → Proxy; a change there
  counts at once, whichever program made it and whether or not Summit is in front. WinHTTP runs a setup script for each address
  (#879) or discovers one automatically if enabled and no server or script was specified. A script error
  stops the request. The error page offers to skip this script, and Settings can undo that choice.
  Summit uses the first HTTP proxy returned. Sync checks each storage host before connecting and stops
  if the hosts require different proxy servers. Tor windows always use Tor.
  Both `ws://` and `wss://` use CONNECT through an HTTP proxy. If the proxy asks for
  credentials only when opening the tunnel, Summit asks once and retries that tunnel.
  **Another proxy for private windows** accepts an HTTP server or a
  `socks5://` server. Leave it empty to follow the ordinary proxy. A separate
  server replaces the ordinary proxy and its exceptions in private windows.
  It does not affect Tor windows, ordinary tabs or background services.
  [The loopback fixture](../tests/windows/socket-proxy.py) also checks SOCKS and bypass rules (#1001).
  A proxy from Settings also keeps calls behind relays; Windows' own does not.
  `SummitUpdate.exe` reads the choice from the profile and resolves scripts
  on each request, including redirects. Run [proxy-script.py](../tests/windows/proxy-script.py)
  on the test PC and pass the URL it prints to `AutoProxyTests.exe` to check
  per-host routes, missing scripts and sync without changing Windows settings.

`windows/Preferences.cpp` is the window: rows of ordinary Win32 controls, so that screen readers and high contrast
work. `windows/PreferencePages.cpp` has the settings, one row each with the id of `src/core/SettingsIndex`. A setting
belongs in the index with `W` too, or the test `summit_settings_index` and the address field do not know that Windows
has it.

### Secure DNS (#949)

In **Network → Secure DNS**, Automatic upgrades a recognized Windows resolver to DNS over HTTPS.
If the lookup fails it can retry with the system resolver. Off keeps the system resolver.
Choosing Cloudflare, Cloudflare with malware blocking, Quad9, Mullvad, Google, NextDNS or a custom
HTTPS endpoint uses that resolver without fallback for public hostnames. NextDNS needs its
configuration ID and Custom needs a valid address before the selection takes effect.
Local names still use the system resolver. Proxies resolve the names they carry and Tor keeps its own route.

The Windows app uses the shared provider list in `src/core/NetworkSettings.cpp`. It passes
the endpoint and bootstrap addresses to each ordinary and private store and disables speculative
lookups while secure DNS is active. The same route is supplied to Summit's own transfers and sync.

### Fingerprinting protection (#949)

**Privacy → Protect against fingerprinting** is the protection of [fingerprinting.md](fingerprinting.md): the same noise,
reduced values and known scripts, and a list of sites without it. Private windows, Tor windows and off-the-record visits
protect every site, whatever the setting and the list say. A change holds for a page when it loads again.

`windows/Fingerprinting.cpp` gives each session its choices (`WKSummitSetFingerprintingSite`), and
`engine/windows/fingerprinting.patch` adds the protection and the site's salt to each main-frame navigation. Every
session has a secret of its own, so the same site reads other values in a private window.

On a page that is told it runs on a Mac, Control arrives as `metaKey`, as on Linux: such pages wait for the Command key.
Editing keeps the same keys, and AltGr still types.

Protected pages can use common Windows system fonts and downloaded web fonts. The font filter
also covers CSS local sources. **Blend in** sends the Safari on macOS user agent to protected
pages unless you selected a compatibility preset. It uses US English across the process pool,
including sites on the exceptions list. Reload open pages after changing it.

### Hardened mode (#1297)

**Privacy → Hardened mode** has the three choices of [hardening.md](hardening.md#hardened-mode-456): only sites I
choose, unfamiliar sites, every site. The site's panel switches it on or off for one site. Private windows and
off-the-record visits follow the same choices, but know no familiar sites; Tor windows are always hardened. A change
holds for a page when it loads again; the site's workers end at once.

`windows/Hardened.cpp` gives each session its choices (`WKSummitSetHardenedSite`, `engine/windows/hardened-sites.patch`).
A hardened page gets a process of its own that starts with `-lockdown` (`engine/windows/hardened.patch`).

### HTTPS only and Global Privacy Control (#949)

When HTTPS-First upgrades an HTTP address, including one reached by a redirect, the connection
and TLS handshake have about three seconds. Once connected, a slow response gets the ordinary
timeout. An explicit HTTPS address never falls back to HTTP. See the
[loopback test](../tests/windows/https-first.py) for #1170.

**Privacy → Always use HTTPS** sends http addresses over https, those of links, redirects and downloads too. When a site
does not answer there, a page says so and offers the http one; the choice holds for that host until Summit is closed, in
a private window until the last private window closes. A site's own choice that sync brings (**Only HTTPS** in the other
platforms' shield) goes before the switch. Tor windows always work like this. The rules are those of
`src/core/HttpsOnly.h`; `windows/HttpsOnly.cpp` follows them. Hosts of the local network load over http as before.

**Privacy → Tell websites not to sell or share my data** is on unless it is switched off, and always on in private and
Tor windows: `navigator.globalPrivacyControl` in pages and their workers, and `Sec-GPC: 1` with the requests of https
pages. Unlike on air/OS, plain http pages send no header: the engine adds it for secure origins only. The choice goes with
each navigation (`windows/Autoplay.cpp`), so a change holds for the pages loaded from then on.

### Cross-site cookies (#758)

**Privacy → Prevent cross-site tracking** is on unless it is switched off, and always on in private and Tor windows.
It is WebKit's tracking prevention, with the same rules as on air/OS: what a page embeds from another site gets no
cookies in its requests and none in `document.cookie`, except partitioned ones (`Partitioned`). Pages of a site under
**Sites allowed cross-site cookies** are left alone, in normal windows.

A frame that calls `document.requestStorageAccess()` makes Summit ask (`windows/StorageAccess.cpp`). A remembered answer
is under **Sites → Site permissions**; any other lasts until the tab is closed. Private windows remember nothing.

### Notifications and location (#942)

A site may show notifications once you allow it; the question comes when its tab is looked at
(`windows/SiteQuestions.cpp`), and **Allow** can be pressed after 0.7 seconds, so that no click meant for the page
lands on it. The answers are under **Sites → Site permissions**, are those of the other platforms
([site permissions](site-permissions.md)) and reach open pages at once. **Block requests to send notifications** refuses
sites that were not allowed before.

* **Notifications** (`windows/WebNotifications.cpp`) appear as Windows notifications with the site's name and icon,
  also those of a service worker. A click opens the tab; one with the tag of an earlier one replaces it. They go when
  Summit quits: there is no push, so nothing arrives while Summit does not run. The name, the icon and the switch in
  Windows Settings belong to `HKCU\Software\Classes\AppUserModelId\airOS.Summit`, which Summit writes with the first
  notification and Setup takes away. Private and Tor windows show none and do not ask.

* **Location** (`windows/Location.cpp`) uses the Windows location service after permission.
  If desktop apps cannot use it, Summit explains the Windows setting and returns a denial to the page.
  A frame of another origin cannot use the site's permission. Private windows forget the answer
  when closed. Tor windows refuse without asking.

### The local network and this computer (#909)

A page of a public site that connects to a device on the local network, or to a program on this computer, waits until
you answer. Nothing is sent before that: the engine looks at the address the connection really reached and stops there
(`engine/windows/local-network.patch`). This covers loads, frames, redirects, page downloads, service workers and WebSockets, with the
rules of [link and network privacy](link-and-network-privacy.md). A page on the local network keeps its own files.

`windows/LocalNetwork.cpp` asks, once its tab is looked at. A remembered answer is under **Sites → Site permissions**
as **Local network devices** or **Programs on this computer**, and taking it back there counts from the next connection
on. See [the loopback test](../tests/windows/local-network.py). An answer that is not remembered lasts until the tab is closed, in a private window until the window is closed.
Closing the question refuses until the next page. Tor windows refuse without a question.

## Clear when Summit quits

Under **History and data**, **When Summit quits, clear** has History, Downloads list, The cache, and
Cookies and site data (#819). Sites that stay signed in keep their cookies and data, and so do extensions. Summit waits
up to two seconds for the engine when it quits. What is not finished by then, or never began because of a crash, a kill or Windows shutting down, is
cleared at the next start before the first page loads: `clear-on-quit.json` beside the profile notes it from the start on
(`src/core/QuitClearing.h`). With nothing chosen there is no such file. The tabs that were open come back as always.

## Saved passwords

After you sign in to a site, Summit asks whether to save the password (#935): **Save**, **Update**, **Never for this
site** or **Cancel**. When you choose the field of a saved account, it asks which one to fill. No page gets anything
before that, and a frame of another site or a page without https never does. Private and
Tor windows neither save nor fill. All of this works without Summit Sync. If Sync is connected and locked, passwords
wait until you unlock it.

**Settings → Autofill and sync** has the switch, the sites you never want to be asked about, and:

* **Saved sign-ins**, also in the toolbar menu: search, show, copy, edit and remove passwords, and remove passkeys.
* **Check passwords** finds weak and reused ones. If you tick it, it also asks Have I Been Pwned which are known from
  data breaches; only the first 5 characters of a password's SHA-1 hash leave the computer.
* **Import** and **Export** use the CSV files of Chrome, Edge and Firefox. An exported file is clear text that only your
  Windows account can open; delete it when you are done.

**Who can see them.** `sign-ins.bin` in the profile folder is encrypted with DPAPI for your Windows account. That
protects it from other accounts and from someone who takes the drive. It does not protect it from programs that you
run: they can ask Windows for the same key. Before Summit shows, copies, edits or exports a password, Windows asks who you are:
with Windows Hello or, where that is not set up, with your Windows password. The answer counts for one minute and for
that window. An account without a password only gets a click, and the list says that anyone at the computer can see them. Filling asks Windows Hello where it is set up. A copied password leaves the clipboard after 30 seconds and
when Summit quits, and stays out of the clipboard history and the cloud clipboard. The debugging server (MCP) has no
command for saved passwords.

**When Windows cannot open them any more.** The key belongs to the account, so a profile copied to another
computer, or a Windows password that was reset from outside, leaves a file that nobody can open. Summit never
overwrites it. Settings says so and offers **Start a new list**, which keeps the old file as `sign-ins-old-1.bin`.
With Sync the passwords come back, and nothing is deleted on your other devices (#961).

### Addresses and cards

The same page has **Fill in addresses and cards**, **Saved addresses** and **Saved cards**. Sending a form offers to save
what is new, and choosing a field of a form offers the saved entries. Private and Tor windows do neither.

* Addresses are in `Profile.json`, as on the other platforms, and Windows does not encrypt them. They sync with
  **Addresses and form history**.
* Cards are in `cards.bin`, encrypted as passwords are (`src/core/LocalCards.h`). They never sync, and the security code
  is never saved. A page gets a card only over https, after you chose it and, where Windows Hello is set up, after Hello. The
  lists show the last four digits only. If Windows cannot open the file any more, **Saved cards** offers a new list and
  keeps the old file as `cards-old-1.bin`.
* What you type into other fields is remembered unless **Remember what you type into forms** is off. **Clear form history**
  forgets all of it, and Shift+Delete on one value forgets that one. **Clear history** forgets the values last used in the
  chosen time, and **Forget this site** those last used on the site. **When Summit quits, clear** has them as a choice of
  their own, off at first. While they are synced, each of these says that they go from the other devices too (#1321).

### The list under a field

Saved sign-ins, addresses, cards and what was typed before are listed right under the field (`windows/FieldList.cpp`,
#968). The keyboard stays in the field. Typing goes on there and narrows the list, Down and Up choose, Enter fills what they
chose, and Escape closes the list. Enter without a choice is the page's. A page can neither read nor click the list, and
clicks in its first 0.4 seconds do nothing, as a page could put a field under a click meant for something else.

**Copy link with highlight** and **Read aloud** (#948, `windows/SmallCommands.cpp`) are in the page menu, for a selection
in its context menu, and in the address field. The first makes a link that scrolls to the selection (text fragment). The
second reads the selection or the article with Windows' own voices on this computer, in the page's language where there
is a voice for it; the same command, another page or closing the tab stops it.

A field for a new password gets **Use a strong password** there (#953, `src/core/PasswordSuggestion`): 20 characters, or
what the site's `passwordrules`, `minlength` and `maxlength` allow. It goes into the field and its repetition and is saved
without a question when the form is sent. Not in sign-in forms, in private windows, where saving is off or on sites never
to be asked about; **Suggest strong passwords** in Settings switches it off.

## Debugging tools and summit-cli

Settings > Developer turns on the same MCP server as on air/OS and Linux
([mcp.md](mcp.md)): the switch, the port, **Only from this computer** (on),
**Also in private and Tor windows** (off), **Ask before a new client acts**
(on), the clients allowed always, a new access token, and **Copy client
configuration**. With **Only from this computer** off, Windows' firewall may
ask about Summit too. The `SUMMIT_MCP` environment switches do not exist here.

While a client acts, the address field shows stripes and a robot, whose tip
names the client and which opens these settings. The tabs it acts in have an
orange dot, and in such a tab the field has a **Stop** button, which ends the
client's session and closes the tabs it opened for itself.

The tools have Linux's names and arguments: `summit_info`, `tabs`, `open_tab`
(without `lean`), `containers`, `open_window`, `navigate`, `tab_control`,
`evaluate` (in the page's own world), `dom`, `snapshot`, `select_option`,
`click`, `type_text`, `press_key`, `scroll`, `screenshot`, `content_blocker`,
`extensions`, `processes`, `threads`, `cpu` and `memory`. The tools that need
the Web Inspector's protocol (`console`, `network`, `timeline`, `heap` and the
like), logs, stacks, downloads, bookmarks and settings are not there yet.
Clicks, keys and the wheel are window messages to the page's window, with the
keys said to be held set for that time, so the page sees trusted events. They
need the tab on screen; elements named by ref, role, text or label also work in
other tabs, by script. `summit_info` says with `isolated_world` whether the
engine runs the tools' own scripts apart from the page's.

`type_text` and `press_key` answer once the page has had the keys (the engine
hands them over one by one), so a click or a script that follows finds the
text. `click` takes `button`, `count` and `modifiers` for named elements too;
where the element is covered or its tab is not on screen, only a plain click
works. Each `summit-cli` command is a session of its own that ends with it, so
the robot shows only while the command runs.

A tab is not frozen while a client acts in it, and its page keeps drawing when
another window, such as the client's terminal, covers Summit.

Setup puts `summit-cli.exe` beside Summit, in
`%LOCALAPPDATA%\Programs\Summit`. It is one file and not on the `PATH`:

```powershell
& "$env:LOCALAPPDATA\Programs\Summit\summit-cli.exe" tabs
```

CI starts the installed program (`tests/windows/Install.ps1`): `--version`,
`--help`, a wrong command and a call without a profile by their exit codes, and
all commands against a server of the test's own (`CommandLineTests.exe`).

Windows PowerShell 5.1 drops the double quotes inside an argument: write
`eval "document.title + '!'"` with single quotes in the script, and the JSON of
`call` with `\"`.

The code: `windows/Mcp.cpp` (the server's settings, the question, what the
window shows), `windows/McpTools.cpp` (the tools), and the shared
`src/core/Mcp*.cpp`, whose HTTP server runs on Winsock here.

## Extensions

1. Open an extension's page in the Chrome Web Store or on Firefox Add-ons
   (both are in the **Extensions** menu) and choose **Install Extension**,
   which Summit shows on the page (#900). In **Extensions → Manage
   extensions**, **From a store link** takes the address of such a page and
   **Install from file** a package from disk. By default Summit requires a
   Chrome Web Store signature on a CRX3 package or a Mozilla signature on an
   XPI; for a package from a store always, and it has to be the extension of
   that page. Private and Tor windows offer nothing.
2. Check the publisher verification, extension name, identifier, version,
   requested permissions and websites. A site grant covers the whole site,
   even when the extension automatically runs a script on only some
   pages. Cancel to leave the installation unchanged. If you approve,
   reload open pages where you want the extension to run.
3. Open **Extensions** on the toolbar to choose an action for this tab.
   Extensions have no access to private windows. The
   [Windows API notes](extensions.md#windows) list current limitations.
4. Running extensions from the two stores are looked up once a day, and at
   once with **Check for updates**. A new version that asks for no more access
   installs by itself; one that does waits for **Review update**. **Update
   automatically** turns this off for one extension. A newer file of the same
   extension can be chosen as well. Installing a new version of Summit keeps
   extensions and their settings in the profile.
5. **Disable** stops the extension and keeps its settings for **Enable**.
   **Remove** asks before deleting its package and saved settings.
   Reload open tabs to clear changes a script has already made to a page.

For local development, **Developer mode** also accepts unsigned ZIPs, XPIs
and CRX3 packages without a verified store publisher. Use only packages
you trust. An unsigned package can claim another extension's identity.
Turning this option off restores the signature requirement for new
installs and updates. It does not disable packages you already approved.
A broken signature still fails in developer mode. Summit stores its own
copy and refuses to start a changed package.

## Building on Linux

The [Actions workflow](../.github/workflows/windows.yml) builds and
publishes on the self-hosted `airos-summit-windows` runner at 192.168.1.93.
Between those jobs a clean Windows runner installs and exercises the
result. The Linux build host needs no running VM or display. A local
Windows VM is useful for compatibility, graphics and playback testing.

The Windows jobs have their own queue on the Summit server. Signing
and website updates can proceed during a build for another platform.
The installer job still takes the shared WebKit lock for compilation.
The existing Windows build directory has its own lock for local and
CI builds.

The GitHub Actions runner belongs to the Summit repository and uses
only the label `airos-summit-windows` (`--no-default-labels`). It runs
as `ghrunner` in `builds.slice`. Its installation and work directories
are `/data1/runner/summit-windows` and
`/data2/airos/runner-work/summit-windows`. To check the service, run

```sh
systemctl status actions.runner.airos-works-summit.airos-summit-windows.service
```

Use a dedicated empty directory on a local filesystem with room for two
sparse source trees, build products, the SDK, dependencies and compiler
cache. A full parallel build needs tens of GiB of RAM. Reduce
`SUMMIT_WINDOWS_JOBS` on smaller hosts. The bootstrap invokes xwin with
`--accept-license` to download the Microsoft Visual Studio C++ headers,
runtime and Windows SDK. Review the applicable Microsoft license terms
before using it. Keep the SDK and toolchain on the build host.

Install Go 1.26 or newer for the sync helper and lyrebird. Point `SUMMIT_GO` at the
Go executable if needed. On the x86-64 Ubuntu builder, the host dependencies include

```sh
sudo apt-get install build-essential git curl rsync zip unzip tar xz-utils \
    ca-certificates python3 python3-jinja2 python3-yaml ruby perl gperf bison flex \
    cmake ninja-build ccache minisign gh clang-20 llvm-20 lld-20 nasm nsis libssl-dev \
    gcc-mingw-w64-x86-64-win32 meson pkg-config autoconf automake libtool
export SUMMIT_WINDOWS_ROOT="$HOME/build/summit-windows"
export SUMMIT_WINDOWS_JOBS=8
tools/windows/ci-build.sh "$PWD/out/windows"
```

A local build defaults to version 0.1.0.1 and does not publish anything.
CI sets the third and fourth components from the workflow run number
and attempt. Each build performs these steps.

1. Run the host tests for history, release signatures and update selection. Apply
   [the shared engine patch](../engine/patches/0001-haiku-port.patch)
   to the [pinned upstream](../engine/sources.lock.json), then apply
   [the Windows overlay](../engine/windows/port.patch),
   [the bindings for saved details and passkeys](../engine/windows/sync.patch),
   [the WebExtensions bindings](../engine/windows/extensions.patch)
   [the Tor session's network process and proxy](../engine/windows/tor.patch) with
   [its web processes' time zone, language and timers](../engine/windows/tor-process.patch),
   [WebRTC with camera, microphone and screen capture](../engine/windows/webrtc.patch),
   [the calls for the browser's own tools in pages](../engine/windows/page-tools.patch)
   and [pages that survive the end of the GPU process](../engine/windows/gpu-recovery.patch):
   a page sends the GPU process only what changed, so after a crash or a lost
   update the page is asked for all its layers. A frame does not wait for a GPU
   process that ended, and the browser tells the page when its request for a new
   connection went to one: Windows leaves the pipe open then, and the page stood
   still for 15 seconds (#752). Canvases do not wait for an ended process
   either; that part is in the shared patch. A page that closed could end every
   other tab in its web process, because the message that releases its layers can
   overtake its last update: such an update is now skipped. After a page had
   closed, the end of the GPU process ended the web process it was in, too:
   the closed page's part was still in the list of those to be told (#1102,
   [its patch](../engine/windows/graphics-end.patch), applied after the others). [Printing](../engine/windows/print.patch)
   takes the PDF of the pages that Linux uses (#934). Then apply
   [a new profile's first page on a slow disk](../engine/windows/first-start.patch)
   (#797) and [touch](../engine/windows/touch.patch) (#906).
2. Bootstrap the pinned Windows SDK, x64 C++ runtime, LLVM support
   library, WebKit's vcpkg dependencies and the media libraries. The
   SDK download cache has a list of package hashes. The overlay OpenSSL
   port supplies the Windows libraries built on the Linux host.
   Other ports in [tools/windows/ports](../tools/windows/ports) replace those
   of the pinned vcpkg where a newer version is needed.
   [stage.py](../tools/windows/stage.py) asks the libraries that unpack what a
   site sends for their versions, and makes no installer with an older one.
   [build-zip.sh](../tools/windows/build-zip.sh) checks the pinned libzip
   source digest and links the static library with the same zlib as WebKit.
   [build-tor.sh](../tools/windows/build-tor.sh) cross-builds `tor.exe` and
   `lyrebird.exe` for the Tor windows with MinGW-w64 and Go (see
   [Tor windows](tor-windows.md#windows-tor-windows-609)); it is skipped
   while its revisions and source digests are unchanged.
3. Reuse the engine when the last successful build has matching inputs
   and a Ninja dry run reports no work. Otherwise acquire the shared
   WebKit build lock for configuration and compilation. Use clang-cl, Ninja and
   lld-link to build the engine and helper processes. WebKit uses
   Release optimizations, JavaScriptCore with FTL, WebAssembly, Skia
   and ANGLE. The build uses mimalloc and commits pages of libpas's
   compact heap on demand. It retains output directories and source timestamps
   for incremental rebuilds. The engine lock is released before packaging.
4. Build the native shell, launcher, updater, rclone helper and diagnostics.
   Stage the transitive x64 DLL imports, WebKit resources, filter lists,
   notices, and `tor.exe`, `lyrebird.exe` and Tor Browser's built-in
   bridges in the version's `Tor` folder (both programs may import only
   Windows' own DLLs). A missing non-system DLL or writable ICU data section
   fails the build. NSIS creates one compressed offline installer.
5. On a GitHub-hosted Windows runner, verify the checksum, install the
   artifact and run the native tests against the installed DLLs. Exercise
   the installed sync helper on a disposable loopback WebDAV server. Launch
   Summit twice on a loopback page that checks layout, canvas, WebAssembly,
   locale data, timer scheduling and persistence across restarts with
   software graphics. Decode AVIF and JPEG XL and check the pixels.
   Encode and decode PNG, JPEG and WebP using canvas and an image element.
   Play the same H.264 clip as a file and via Media Source and sample
   the decoded colour with canvas. Append fragmented MP4 audio with
   Opus on the first launch and FLAC on the second. Pass a third link
   through the launcher to the open browser and check that it sees the
   existing tab's storage.
   Uninstall and check that the profile is unchanged.
   Each successful Windows test job reports download and installation
   sizes, Setup duration, both launch times to the second animation
   frame, the median delay of a 1 ms timer scheduled by a microtask,
   the time to open a link in the running browser, and scaling
   timings on CPUs with SSSE3. It also records the
   memory used to create isolated WebKit and JavaScript contexts and
   times a JavaScript workload with a known checksum. The job checks
   pixels and functional results. Times in the run summary vary with
   runner load and CPU features.
6. On main, download the same tested artifact on the build server,
   sign SHA256SUMS and check it against the browser's public
   keys before publishing the rolling **latest-windows** release. CI
   then runs the shared website updater with `WEBSITE_RELEASE=latest-windows`.
   The site reads the asset named and hashed in this build's release
   notes, validates the source commit, builds and checks the pages,
   then deploys the download link. Use the commit in the notes for
   source builds. If workflows changed on main during the build, GitHub
   can refuse to move the rolling source tag. CI reports a warning and
   continues the website update with the published build's commit.

### Hidden tabs and covered windows (#692)

`windows/Freezing.cpp` freezes hidden tabs and stops drawing covered
windows, by the rules of the other front ends
([tab-discarding.md](tab-discarding.md),
[performance.md](performance.md#18-december-2026--covered-windows-stop-drawing-on-airos-619)).

- **Freezing** goes through `WKPageSetSummitFrozen` (port.patch).
  `SUMMIT_FREEZE_AFTER_S`, `SUMMIT_FREEZE_WAKE_EVERY_S` and
  `SUMMIT_FREEZE_WAKE_FOR_S` change the times, and `SUMMIT_FREEZE_TRACE`
  names a file each answer is added to.
- **Covered windows.** Windows tells an application nothing about windows
  over its own, so Summit works it out from the z-order, as Chromium does:
  the window's visible frame less those of the opaque windows above it.
  Windows' accessibility events (`SetWinEventHook`: windows moved, shown,
  hidden, minimised, cloaked) say when to look again, at most five times a
  second, or every 20 ms while a page waits to be drawn again. A window on
  another virtual desktop and every window of a locked session count as
  covered. Pop-up, layered and see-through windows do not cover anything,
  apart from the taskbar.
- After a second the shown page is told that it is not visible
  (`WKViewSetIsVisible`), as in a minimised window, and its own window
  keeps the last frame. `WKViewSetIsInWindow(false)` alone keeps
  animation frames running on the Windows port. A window with a page
  that captures keeps drawing. `SUMMIT_COVERED_DRAWING=1` turns this
  off, and `SUMMIT_COVERAGE_TRACE` names a file for its changes.

Measured on 22 December in a Windows 11 virtual machine with software
graphics, on a build server busy with other builds: compare the columns, not
with hardware. One window with a page that draws every frame, all of
Summit's processes, 30 s each, in per cent of a core:

| | Shown | Covered | Minimised |
| --- | --- | --- | --- |
| Before (0.1.183.1) | 101, 117 | 135, 109 | 0.3, 0.7 |
| Now | 96, 118, 107, 101 | 1.6, 0.5, 0.7, 0.6 | 0.4, 0.3, 0.2, 0.2 |

A split view of two such pages used 0.5 % covered, and a locked session 0.6 %;
both drew again afterwards.

In five uncoverings each, screen grabs about 50 ms apart went from the
covering window straight to the page, never to an empty one, and as soon as
before.

18 background tabs (15 live sites and three test pages), an empty tab in
front, freezing after 60 s for the test, 300 s, once with freezing off and
twice with it on: the web processes used 108 % of a core with freezing off,
57 % and 50 % with it on. A news page with a video was most of it: 96 % off
and 22 % on in the run that recorded each process. Watched alone, it went
from about 70 % of a core to 10-15 % once frozen. A sports page holding a
WebSocket stayed awake, by the rules. The web processes' context switches did
not fall: 5,100 a second off, 10,300 and 7,700 on. Switching to a tab took
121-1458 ms with freezing off, 42-2392 ms with it on (six switches a run,
medians 192 ms, and 111 and 112 ms).

The same on 23 December in four more runs, off and on in turn: the web
processes used 73 % and 75 % of a core with freezing off, 30 % and 25 % with
it on. Context switches again did not fall: 1,303 and 785 a second off, 1,438
and 738 on. Most came from shops and news pages, which catch up while they are
awake. The first frame after a switch came after 123 and 84 ms (medians) with
freezing off, 65 and 128 ms with it on.

The context switches of these runs are not reliable: the script subtracted
the totals of threads that had ended, which made the figures with freezing
off too low on 23 December. Whether wake-ups fall is still open.

**The browser process at rest.** With two or more pages open it woke 62 to 79
times a second, even minimised, in builds with and without freezing. The view's
`SetTimer` for the active state ran while `CreateWindowEx` was still making
its window. Without a window handle that starts a timer of the thread, which
nothing can stop. `WebView::updateActiveStateSoon` now does nothing until
there is a window. Wake-ups of the browser process a second, one plain page
and a blank one, 12 s a sample, pointer on the window:

| | Before (two builds) | Now |
| --- | --- | --- |
| Shown, after the second page was opened | 62 to 79 | 12 to 14 |
| Minimised | 67, 77 | 0.1 |

What is left while the window is shown are the tooltip controls, which look
for the pointer about ten times a second each while it is on the window.

### Memory of hidden tabs

A web process that has shown no page for two minutes releases its memory: a
full garbage collection, compiled JavaScript, caches and free heap pages. Its
pages also give up their layers' textures in the GPU process and send them
again when they are next shown. It does so again every ten minutes while it
stays hidden, but not while it plays sound or captures. Set
`SUMMIT_HIDDEN_PROCESS_RELEASE_S` to change the first delay in seconds (0
turns this off).

The allocator gives back whole free pages by itself. The release also returns the memory inside free blocks of 8 KiB
and more, and takes over what ended threads left behind (mimalloc keeps a page while one block in it is used): 15 to
20 % of what it holds for a page. `SUMMIT_MALLOC_RELEASE_LOG=1` prints this to stderr for each thread;
`SUMMIT_MALLOC_KEEP_FREE_BLOCKS=1` turns the return of blocks off.

A paused video in a hidden page gives up its decoder after five seconds (see [Media sources](#media-sources)), and with
it 40 to 70 MB of surfaces. A silent video that a page starts again by script while it is hidden goes on playing, as on
cnn.com.

JavaScriptCore touches the whole stack of a thread when it starts, because compiled code can skip Windows' guard page.
The pages stay committed but leave the RAM again, 7 MB for each page process and each worker.

The GPU process then flushes Direct3D, which otherwise keeps what was let go of until something is drawn again. Six
hidden 4K pages with a few layers each took 479 MiB of its memory before and 133 MiB after.

WebKit's processes are console programs, and Windows gave each a hidden console: a `conhost.exe` of 6 MB for every
tab. They start without one now.

When Windows says that memory is low, each process releases what it can once, and looks again after a minute. (WebKit
asked Windows again at once. The answer stays the same while memory is low, so every process ran in a circle and lost
a handle each time, millions in all.)

`tests/windows/TabMemory.ps1` opens the same pages in Summit or Edge with an
empty profile and records the memory of the whole process tree over time, in a window of the same size.
`-Settings '{"memorySaver":"off"}'` keeps every tab loaded, and `"contentBlocking":"off"` gives Summit the same content
as Edge.

### Drawing of composited pages

A page with layers (video, WebGL, transforms, fixed parts) is put together in the GPU process and drawn straight into
its window (`engine/windows/compositor.patch`). Tiles without a pixel have no texture. Opaque tiles are drawn without
blending, and what lies wholly under them, or outside the changed part, not at all. ANGLE's surface has the
orientation of the window, which saves a copy of the whole window. An empty layered page at 3840×2160 went from 31 to
60 frames a second on an Intel N100 with this.

Windows takes the finished frame from the GPU process without a copy (`engine/windows/flip-present.patch`, a change to
ANGLE: a flip model swap chain with three buffers). Before, the desktop copied the whole window at every frame, too
much for an integrated GPU at 4K and 60 frames a second. A window that Windows also draws on in the old way can't have
such a swap chain, so these pages have a window of their own over the browser's
(`engine/windows/picture-window.patch`): it is shown when its first frame is there, it takes no input, and it goes when
the page no longer has layers. The old way is still taken where the processor draws (no graphics driver) and where
Windows refuses the swap chain. The variable `SUMMIT_FLIP_PRESENT` set to `0` before the start switches it off, should
a driver show faults.

### Media sources

WebKit handles network requests and provides bounded input to the decoders.
The Windows port reuses Summit's segmented media parsers for MSE, HLS and
DASH. [The media build script](../tools/windows/build-media.sh) contains
the source URLs, hashes and configure options for the dynamically linked
LGPL build of FFmpeg. Matching FFmpeg and nv-codec-headers source archives
are available on the Windows release. The installer includes license notices
in the active version's Licenses directory.

For fragmented MP4, the Windows adapter translates the
[Opus configuration box](https://opus-codec.org/docs/opus_in_isobmff.html)
to the decoder's OpusHead format. For
[FLAC in MP4](https://github.com/xiph/flac/blob/master/doc/isoflac.txt)
it reads the channel count and full sample rate from STREAMINFO.
The media type checks accept the MP4 codec names `Opus` and `fLaC`
and their lowercase forms.

For WebM, `MediaSource.isTypeSupported()` checks explicit codecs.
`addSourceBuffer()` and `changeType()` can also accept a bare WebM
type and use the codecs from the initialization segment.

Hardware decoding uses D3D11VA or NVIDIA NVDEC. AV1 uses D3D11VA where the
adapter has it and dav1d elsewhere. `navigator.mediaCapabilities` answers
`powerEfficient` for the formats and sizes the adapter decodes, by which
sites choose a codec.

Pictures decoded with D3D11VA stay on the GPU. The web process converts each
to BGRA with the adapter's video processor, into one of three textures that
it shares with the GPU process, and the compositor draws that texture as
the video's layer (`VideoSurface`, `VideoLayerWin`). The page isn't painted
for a new picture and no pixels are copied to system memory, except when a
canvas, a screenshot or WebGL reads the video. NVDEC, software decoding and
H.264 up to 640×360, which is decoded in software, go through system memory
and are painted. So does every video after three pictures in a row that the
GPU process could not show. Set `SUMMIT_VIDEO_COMPOSITING=0` before launch
to compare with the painted path. XAudio2 provides audio output. At normal speed the
audio worker sends the converted samples straight to XAudio2. When
the speed changes and `preservesPitch` is enabled, the worker loads
FFmpeg’s atempo filter on demand. It accounts for the samples buffered
by the filter when scheduling audio against the video clock. A page
can opt out of pitch preservation. Rates outside 0.25× to 4× mute the
sound.

When a page connects a media element to Web Audio, the player supplies stereo samples to the
graph. The graph can send them to a WebRTC call through `createMediaStreamDestination()` (#957).
Use [rtc.html](../tests/windows/rtc.html) with and without `?element` to measure both ends of a call
using a FLAC file or an oscillator. The test needs a click and uses no camera or microphone.
For an unattended data channel test, open `probe.html?run=call&rtc=1` on the
local test server and check the log with `tests/windows/results.py LOG call --rtc`.
Use a direct network with the default WebRTC policy. Windows automatic proxy
detection can stay on when the network has no proxy script. The two peers
must exchange a message without revealing a host address.

The audio worker opens XAudio2 while the video decoder prepares the
first picture. The playback clock waits up to one second for both.
When playing audio alone, the worker gets up to five seconds if the
sound device is still opening. A device failure releases the wait.
Muted video can start without opening the device.

Audio and video workers use one-shot high-resolution timers while waiting
for a sample's presentation time. A pause, rate change, seek or shutdown
can interrupt the wait. This avoids polling the clock between the last
whole millisecond and the deadline. If Windows cannot create the timer,
the worker falls back to the sample queue's condition variable. Set
`SUMMIT_PLAYBACK_TIMER=0` before launch to compare the fallback.

For diagnosis set the
`SUMMIT_VIDEO_DECODER` environment variable to `d3d11va`, `nvdec` or
`software` before starting the browser. The browser can fall back to
software on unsupported hardware.

For H.264 at up to 230,400 pixels per frame (640×360), automatic
selection uses one software decoding thread when the track has no
active GPU device. This keeps small previews from starting a GPU.
A track that changes resolution can keep using its active device.
Forcing a backend overrides this size preference.

During a seek or a loop, the video worker reuses its device. Three
seconds after the decoder drains or is flushed, it gives up the idle
device so a discrete GPU can return to its low-power state. A paused
file or Media Source video in a hidden page can release its hardware
decoder after five seconds. A page suspended in the back/forward cache
can release it as soon as WebKit asks to reclaim resources. The last
image stays available. Playing again can incur the cost of reopening
the decoder.
Set `SUMMIT_HIDDEN_VIDEO=1` to compare with hidden video suspension disabled.

When Windows only offers a software display adapter, Summit paints pages
in the web process to avoid copying full-size frames to another process.
WebGL and video decoding remain independent. A compute-only NVIDIA adapter
can still accelerate video. To compare rendering paths on the same machine,
set `SUMMIT_GRAPHICS_MODE` to `local` or `accelerated` before launching.
Skia selects its CPU drawing routines at runtime so older processors can
use the baseline code. Set `SUMMIT_SKIA_CPU_FEATURES=0` to measure that
baseline on a newer CPU. During local software painting the decoder can
also prepare a smaller copy at the display size, up to 2,097,152 pixels,
while retaining the original frame for canvas. On CPUs with SSSE3, the
worker uses fixed weights for exact half and two-thirds reductions,
including 4K to 1080p and 1080p to 720p. At one third size, such as
4K to 720p, each output pixel lines up with a source pixel. The worker
can sample just the middle row of each three and copy the centre pixel
of each group. At one quarter size it averages the middle four pixels
in each 4×4 block. The tests compare these results with Skia's linear
filter byte for byte.

For 4:2:0 video, the worker can convert rows in small blocks as it
scales them. At less than half height it converts only the one or two
rows needed for each output row, including when a pair straddles two
different rows of colour samples. It keeps the original
CPU planes for resizes and snapshots. If a canvas requests frames
repeatedly, the worker returns to preparing full-size images ahead of
time. Use `SUMMIT_VIDEO_SCALE=0` to disable the reduced copy.

The browser snaps the displayed video and its clip to device pixels
after layout. A caption, for example, can place a video partway down
a CSS pixel. Snapping the final position lets the worker prepare the
display size in that case too. At 125% or 150% display scaling, partial
repaints start on the same pixel grid as a full-window repaint. Rotated,
skewed and subpixel transforms still use Skia to sample the original.

For repeated paints the browser can reuse a read-only view of the web
process's shared buffer. It checks that the two handles refer to the
same Windows object and validates the bitmap layout on every update.
Each backing store keeps at most one mapping, up to 16 MiB, for one
second after the last update. To measure without reuse, set
`SUMMIT_REUSE_MAPPING=0`. Quit all Summit windows before changing overrides.

The Windows loader brings in ANGLE, the AVIF, JPEG XL and WebP libraries
and the FFmpeg libraries on first use. For example, a page showing AVIF
loads the decoder in its web process. A WebGL canvas can load ANGLE in
the graphics process. The browser and network processes can avoid both.
All these files ship with Setup. The staging step verifies the imports of
delay-loaded DLLs along with the ordinary imports.

`engine/windows/platform/DelayLoadWin.cpp` loads them, in place of the C
runtime's helper. With that helper, the first call of a function in one of
these DLLs could get wrong numbers. lld 20.1.8 saves the call's first two
floating point arguments where the helper may write. WebGL models came out
black (#958). `tests/webgl-first-calls.html`, opened as the first page after
a start, checks these calls. Every line must end in "right".

### Code signing policy

**The Windows preview has a signed update manifest and an unsigned
installer.** [Authenticode.json](../windows/Authenticode.json) selects
that policy explicitly. A missing or unknown policy stops the build.
Summit verifies the minisign signature and rejects rollbacks in both modes.

Summit has selected [SignPath Foundation](https://signpath.org/) for the
Windows installer, subject to approval. The proposed arrangement is
“Free code signing provided by [SignPath.io](https://about.signpath.io/),
certificate by [SignPath Foundation](https://signpath.org/)”.
For an approved release, expect **SignPath Foundation** as the Windows
publisher. Check the release notes for your exact filename, since the
release also retains older installers.

[Project maintainer @jmgasper](https://github.com/jmgasper) is the committer
and reviewer and the proposed signing approver. Before enabling signing,
require MFA for GitHub and SignPath, review outside contributions, and
require manual approval of each signing request against the source commit,
workflow and installer version. Only Summit Setup is in scope. See the
[privacy policy and connections to third parties](https://summitbrowser.works/privacy/)
and [Windows network settings](#install-and-update).

### Installer signing in CI

The [Foundation terms](https://signpath.org/terms) require a verifiable
build. The [GitHub integration](https://docs.signpath.io/trusted-build-systems/github)
requires GitHub-hosted jobs through submission for open source projects.
Summit currently cross-compiles WebKit and builds Setup on a self-hosted
runner. Moving just the submission to a hosted job would leave the build
ineligible. Confirm a supported build arrangement with the Foundation
or move the complete build to hosted runners before enabling signing.

1. Have the Foundation review the [workflow](../.github/workflows/windows.yml),
   bundled components and [artifact configuration](../windows/SignPath.xml).
   Submit a ZIP containing only the final NSIS installer at its root.
   Set `version` to the four-part build version. Windows CI checks the
   filename, product, company and versions against these restrictions.
2. Restrict signing to `airos-works/summit` on `main`. Use the approved
   trusted build integration to submit the artifact for manual approval.
   Require SHA-256 Authenticode and a SHA-256 RFC 3161 timestamp.
   The current [runner adapter](../tools/windows/authenticode.py) expects
   `summit-authenticode INPUT OUTPUT` in the signing directory. It cannot
   establish SignPath build provenance on its own. Feed only the returned
   Setup into the checksum step. A failed or denied request must stop
   publication. Keep credentials out of the build and artifacts.
3. Obtain the signing certificate independently from the approved project.
   Review its Windows simple name and SHA-256 fingerprint over the DER
   certificate. Set `mode` to `required`, `publisher` to the exact name
   and `certificateSha256` to the 64 lowercase hex digits in the same
   change that enables the integration. Review renewals the same way.
   Remove the preview notices after verifying the first signed download.

The build hashes Setup after signing. Before executing it, the Windows
job checks the checksum and filename. In signed mode, it also requires
a valid embedded signature, matching publisher and certificate, a
timestamp and successful [SignTool verification](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/signtool)
of every signature. The installer test returns the verified hash and
publisher. Publication compares them again, signs the manifest and
verifies it against the browser's release keys. For a signed build, CI
downloads the public installer, manifest and signature and compares them
byte for byte before updating the website.

#### Check a published release

On clean Windows 10 and 11 x64 systems, install SignTool from the Windows
SDK and put [minisign](https://jedisct1.github.io/minisign/) on PATH.
Use a trusted checkout of the source commit in the release notes. Download
the named Setup, SHA256SUMS and SHA256SUMS.minisig together into a new
directory. Substitute the announced version in this PowerShell command.

```powershell
./tools/windows/Test-Installer.ps1 -Published -BuildDirectory C:\Downloads -Version 0.1.176.1 | Format-List
```

`-Published` checks the manifest against the browser's release keys and
requires a signed comment for this Windows version. CI omits it before
publication because the manifest is signed only after installation tests.
For the signed rollout, require `Valid`, `Timestamped` set to `True`, the
approved publisher and the exact SHA-256 on the download page. An unsigned
preview reports `NotSigned` and cannot satisfy the rollout check.

Record the OS build, installer version, hash, publisher, timestamp result
and any SmartScreen warning separately. Test a fresh install. In another
account with the previous version, save a bookmark, run **Check for updates**,
restart and verify the new version and saved bookmark. Keep the results
for both systems on [#602](https://github.com/airos-works/summit/issues/602).

### Optimization of the engine (#611)

CI links the engine with ThinLTO (`SUMMIT_WINDOWS_LTO=thin`; set it to
nothing for a plain link) and compiles it with the Clang profile that
[pgo.json](../engine/pgo.json) names as `windows-x86_64`. The profile is
fetched by its SHA-256; a download that fails or does not match ends the
build. A manifest without that key gives an engine without a profile. A
`build-engine.sh` run by hand uses neither unless `SUMMIT_WINDOWS_LTO` and
`SUMMIT_WINDOWS_PGO` are set. [pgo.md](pgo.md#windows-clang-cl-611) says how
to train a new profile.

Speedometer 3.1 on 24 December 2026, twelve rounds with the three builds in
rotating order, in a Windows 11 virtual machine with software drawing on a
busy build server. The scores are far below those of a real computer; only
the comparison counts.

| Engine | Mean score | Against the plain engine, per round (95 % interval) |
| --- | ---: | --- |
| Plain (CI, 0.1.373.1) | 3.03 | |
| ThinLTO | 3.17 | +8.4 % (-6.1 to +29.8), median -2.8 %: not proven |
| ThinLTO and the profile | 4.18 | +43.0 % (+25.1 to +65.0), faster in all twelve |

The profile without ThinLTO was not measured, and none of the three on a
physical computer with this cross-build.

The first launch with a new profile isn't slower: over 30 more alternating
rounds the page's title showed after a median of 1.33 s, against 1.56 s for
the plain engine (paired median -7.8 %, 95 % interval -20.4 to +1.1). An
earlier test of 40 rounds closed the browser 9 seconds after its start. Three
first launches of the optimized engine, within two minutes, had not reported
by then; counted as slow, the paired median was -3.1 %.

The PDBs beside the engine's DLLs name the functions of a stack as well as
those of a plain build, inlined ones included. Use `llvm-symbolizer` (it
looks for the PDB beside the DLL); lldb showed only export names, which are
wrong for functions that are not exported.

The installer grows from 103.0 to 107.0 MB. The two large DLLs take about
22 minutes to link with an empty ThinLTO cache on the busy server (plain:
about one), and about 7 after a change of one file in `WebKit2.dll`. The
cache is `thinlto-cache` in the engine's build folder, at most 20 GB.

## Building on Windows

Release builds come from the Linux cross-build above.
[tools/windows/native-build.ps1](../tools/windows/native-build.ps1) runs
the same steps on a Windows x64 host for development, profiling and
benchmarking. It uses the same pinned inputs and patches. It also applies
[native-host.patch](../tools/windows/native-host.patch) for a host without
symbolic-link rights. The staged copy in `<Root>\run` runs with the
third-party DLLs of an installed Summit.

```powershell
powershell -ExecutionPolicy Bypass -File tools\windows\native-build.ps1
powershell -ExecutionPolicy Bypass -File tools\windows\native-build.ps1 -Step engine,stage
```

Use a short root such as the default `C:\sw`, because WebKit's paths
exceed the 260-character limit under deep folders. `-EngineDir` and
`-RunDir` keep a second build beside the first for A/B runs.

After building the engine and app, stage the Windows tests with the same
DLLs as Summit. Running them from the build directory can load an older
system copy of `MSVCP140.dll` even with Summit first on `PATH`. Choose
a dedicated run directory, since staging mirrors the runtime into it.
`-StageTests` builds and copies the tests. Run each from the staged copy.

```powershell
powershell -ExecutionPolicy Bypass -File tools\windows\native-build.ps1 -Step stage -StageTests -RunDir C:\sw\run-tests
C:\sw\run-tests\ProfileTests.exe
C:\sw\run-tests\RunLoopTests.exe
C:\sw\run-tests\ScaleTests.exe
```

The engine supports Clang profile-guided optimization and ThinLTO
(`SUMMIT_WINDOWS_PGO` and `LTO_MODE` in `OptionsWin.cmake`). To train a
profile, build an instrumented engine, stage it and run
[pgo-train.ps1](../tools/windows/pgo-train.ps1). The training runs
Speedometer 3.1 and merges the counters into one `.profdata`. Then build
with the profile:

```powershell
powershell -ExecutionPolicy Bypass -File tools\windows\native-build.ps1 -Step engine,stage -Pgo generate -EngineDir C:\sw\engine-pgogen -RunDir C:\sw\run-pgogen
powershell -ExecutionPolicy Bypass -File tools\windows\pgo-train.ps1 -Exe C:\sw\run-pgogen\Summit.exe -Speedometer C:\src\speedometer-3.1 -Out C:\sw\pgo\summit-windows-x64.profdata
powershell -ExecutionPolicy Bypass -File tools\windows\native-build.ps1 -Step engine,stage -Pgo C:\sw\pgo\summit-windows-x64.profdata -Lto thin -EngineDir C:\sw\engine-pgo -RunDir C:\sw\run-pgo
```

The profile depends on the source and the compiler, not on the host.
Ninja does not track the profile's contents, so give each new profile a
new name. Each instrumented DLL writes its counters every 10 seconds,
because helper processes exit without running exit handlers.

On a four-core Intel N100 with Windows 10, Speedometer 3.1 scored 9.0
with the plain local build and about 12 with PGO and ThinLTO. With the
engine changes in [port.patch](../engine/windows/port.patch), the score
is about 14; Microsoft Edge scores about 15 on the same machine.

`-X86Level v2` or `v3` (`SUMMIT_WINDOWS_X86_LEVEL`) lets the engine's C
and C++ code assume a newer CPU. Release builds keep the plain x86-64
baseline. On the N100, x86-64-v2 scored 13.85 against 13.77 for the
baseline, over five interleaved runs each.

## Interop on Windows

[`tools/interop-live/run.py`](../tools/interop-live/run.py) runs the labelled Interop tests from wpt.live without
WebDriver. On 23 December 2026 it ran 4866 of the 5218 tests in a development engine; the others need WebDriver. Edge 159's
and Safari Technology Preview 259's results are the ones on wpt.fyi. Every test Summit did worse in was run again in a
window of its own (with pop-ups allowed), and then in Edge with the same runner: 86 that Edge failed there too say
something about this setup, not about Summit, and are left out. Summit has the best of up to three tries.

| Mean of the areas, same tests | Summit | Summit, classic scroll bars | Edge 159 | Safari TP 259 |
| --- | ---: | ---: | ---: | ---: |
| 2024 (17 areas) | 95.4 | 97.2 | 97.8 | 98.8 |
| 2025 (18, without WebRTC) | 98.8 | 99.1 | 99.9 | 99.4 |
| 2026 (20) | 92.4 | 92.6 | 98.4 | 99.6 |

These are not official scores: areas tested mostly through WebDriver have few tests here (pointer events 2 of 42). Classic scroll
bars are `SUMMIT_OVERLAY_SCROLLBARS=0`, as in the runs on air/OS. Where Summit on Windows is behind:

* WebTransport (0; Edge 87): not in Summit for Windows.
* WebRTC (72, Edge 93) lacked local candidate resolution at the time of the run. Two tabs can now
  connect without camera or microphone permission ([details](webrtc.md#windows-606)).
* View transitions (95), backdrop filters (95), highlights (96), `font-size-adjust` (91).
* Scrollbar styling (62; 92 with classic scroll bars): Summit's scroll bars lie over the page and take no space.

## Reproducing the Windows tests

### Window and dialog checks (#1277)

On Windows, serve the [dialog test page](../tests/windows/dialogs.html) with
`python -m http.server 18980 --bind 127.0.0.1 --directory tests/windows`.
In a separate PowerShell session, set `$env:SUMMIT_TEST_MOCK_CAPTURE = '1'`
and start a fresh Summit test process. Open
`http://127.0.0.1:18980/dialogs.html`. WebKit supplies test devices so the page
can reach the real permission question on a PC without a camera.

On Windows 10, check the following in light, dark and high contrast.

* At 100%, check the tab strip, toolbar icons, vertical tabs (Ctrl+Alt+V),
  main menu (Alt+F), Settings (Ctrl+,), Alert and Prompt.
* At 100% and 150%, choose **Camera and microphone**. Check that the whole
  question, checkbox and both buttons are legible and the initial focus
  is on **Don’t allow**. Dismiss without remembering the answer.

These checks passed on Windows 10 build 19044 with High Contrast Black
for the contrast run. The capture check covers the question only.

### Build and installation tests

On the Linux builder, run `tests/windows/engine-cache.sh` to check that
a cache hit skips the queue and a missing output or changed configuration
requires the shared build lock. The test uses a temporary Ninja project.
Run `tests/windows/publication.sh` to check rollover, rollback protection
and installer retention with a local temporary key and simulated releases.
It also checks the order of signing and hashing, a missing or failed
signer, a publisher mismatch, replacement of the tested file and manifest,
and differences in files downloaded after publication.

To run the CI installation test manually, copy the build output (including
the Tests directory), `tests/windows`, `tests/sync/run.py`,
`tools/windows/Test-Installer.ps1`, `windows/SignPath.xml` and
`windows/Authenticode.json` to a clean Windows test account with Python 3
on the path. Keep the repository
directory structure. In PowerShell run
`./tests/windows/Install.ps1 -BuildDirectory C:\build -Version 0.1.0.1`,
substituting the build's actual path and version. The test leaves its user
profile in place and refuses to replace an existing installation or profile.

**MP4AudioTests.exe** checks the Opus channel map, byte order and
pre-roll, 96 kHz FLAC and incomplete decoder configuration boxes.

**AudioTempoTests.exe** checks duration and pitch on independent
600 Hz and 900 Hz stereo channels at ten speeds from 0.25× to 4×.
It also checks that changing speed clears buffered audio.

**PlaybackTimerTests.exe** checks an elapsed deadline, a wakeup before
and during a wait, reuse after interruption and the fallback path.
It also checks the remaining paint budget and replays two late video
sequences, one paced at 60 fps and one arriving in a burst.

The image tests check the dimensions and colour of a 16 × 16 red square.
For canvas output they also check the MIME type to catch an unexpected
fallback to PNG. To regenerate the two input files, run

```sh
ffmpeg -f lavfi -i color=red:size=16x16 -frames:v 1 -c:v libaom-av1 \
  -threads 1 -still-picture 1 -crf 0 tests/windows/red.avif
ffmpeg -f lavfi -i color=red:size=16x16 -frames:v 1 -pix_fmt rgb24 -threads 1 \
  -f image2pipe -vcodec ppm - | cjxl - tests/windows/red.jxl -d 0 --num_threads=1
```

The installation test includes a one-second solid red clip and a
half-second FLAC tone. It checks the file's duration and decodes
the tone with Web Audio without requiring speakers on the CI runner.
It also appends MP4 versions of the tone in small chunks through
Media Source and checks the final time of each muted track. To
regenerate the clips from the repository root, run

```sh
ffmpeg -f lavfi -i color=red:size=160x90:rate=10 -t 1 -an -pix_fmt yuv420p \
  -c:v libx264 -threads 1 -g 5 -profile:v baseline -level 3.0 \
  -movflags +empty_moov+default_base_moof+frag_keyframe tests/windows/red.mp4
ffmpeg -f lavfi -i sine=frequency=1000:sample_rate=24000 -t 0.5 -ac 1 \
  -sample_fmt s16 -c:a flac -compression_level 8 -metadata_header_padding 0 tests/windows/tone.flac
ffmpeg -i tests/windows/tone.flac -map_metadata -1 -movflags +empty_moov+default_base_moof+frag_keyframe \
  -frag_duration 150000 -c:a libopus -b:a 24k -ar 48000 tests/windows/opus.mp4
ffmpeg -i tests/windows/tone.flac -map_metadata -1 -movflags +empty_moov+default_base_moof+frag_keyframe \
  -frag_duration 150000 -c:a copy -strict -2 tests/windows/flac.mp4
```

Generate short synthetic clips with an FFmpeg installation that includes
x264, x265, VP9 and AV1 encoders. The test server binds to loopback and
prints the browser's JSON results.

```sh
tests/windows/make-media.sh /tmp/summit-clips
python3 tests/windows/serve.py /tmp/summit-clips | tee /tmp/summit-results.jsonl
```

With QEMU user networking on that same machine, open
`http://10.0.2.2:18993/?run=first&bench=1&play=all`. The page exercises
storage, JavaScript, canvas, WebGL 2, audio, layout and video. For video,
check the start and end reports, decoded pixels, dimensions and frame
counts. Check the run from a second terminal.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl first --bench
```

Give each run a unique name. Add `&seek=1` to seek into each clip and pass
`--seek` to the checker. Add `&timing=1` to sample animation and video frame
intervals during playback. This adds per-frame JavaScript overhead.
To exercise the periodic memory monitor, generate clips with
`SUMMIT_LONG=1` and use `?run=continuous&long=1&play=long`. The clip loops
the 1080p recording seven times and samples frame intervals. To check for
a half-second pause, pass `continuous --long --play long --max-gap-ms 500`
after the report path. To include 4K H.264 at 60 fps and 10-bit HEVC at
30 fps, generate clips with `SUMMIT_UHD=1`, add `&uhd=1` to the URL and use
`--uhd`. Use `--max-drop-percent` to set a per-clip threshold. The elapsed
playback times include startup. Click **audio** to exercise the audio device
and **Full screen** to test the page's fullscreen API. In a new private
session the previous storage value should be absent.

To check the sound delivered to a Windows audio device, open
`?run=pitch&sound=1&rate=1.5`. Click **file** and then **mp4**,
letting each clip finish. Each six-second clip should play in about
four seconds. The tone in a recording of the output should stay at
440 Hz. Add `&pitch=0` and repeat to hear it rise to 660 Hz.

For a sustained 4K test, generate the fixtures with both `SUMMIT_LONG=1`
and `SUMMIT_UHD=1`. Open `?run=uhd&uhd=long&play=uhd,main10&timing=1`.
Each 12-second clip repeats the same three seconds four times. The
maximum gap includes the time from the last callback to the end of
playback so a frozen picture still fails the check.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl uhd --uhd --play uhd,main10 --max-gap-ms 500 --max-drop-percent 10
```

Host load matters, particularly when decoding 4K video in software.
In one run the four-vCPU Windows 10 guest dropped 13 of 720 H.264
frames and 6 of 360 HEVC frames. With 16 compilers busy on the host,
the same guest dropped 99 H.264 frames playing the clip at 960×540.
The eight-vCPU Windows 11 guest with the Tesla P4 dropped 18 H.264
and 6 HEVC frames in a separate run. These samples include display
and scheduling costs. See the decoder-only comparison below for CPU
time on the same hardware.

To isolate delays in painting, open
`?run=paint&uhd=long&play=uhd&timing=1&paintload=1`. The page spends
24 ms on its main thread every 137 ms during measurement. That crosses
different points of the 60 Hz refresh cycle. Compare with the same URL
without `paintload`, using another run name. Check both with `--uhd`,
`--play uhd`, `--max-gap-ms 500` and `--max-drop-percent 10`. Keep the
window maximized throughout. The video callbacks, animation callbacks
and count of unpainted frames measure different parts of playback.

To stress the decoder at double speed, open
`?run=fast&uhd=long&play=uhd&rate=2`. A 60 Hz display cannot show every
frame at 120 fps. Check that the clip finishes in about six seconds
and that frames keep arriving throughout playback. To compare the same
stream with all H.264 pictures decoded, launch Summit with
`SUMMIT_MSE_SKIP_DISPOSABLE=0`.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl fast --uhd --play uhd --rate 2 --max-gap-ms 500
```

For full-resolution canvas checks, set `SUMMIT_CAPTURE=1` when generating
the clips and open `?run=canvas&capture=1`. The test compares 50 captures
of the same detailed 1728×972 picture across startup, size changes, a pause,
a seek, repeated frame callbacks, a mirrored view and a loop back to
the start. If a sample lands during the loop seek, the test waits up to
five seconds for the seek to finish before reading the image.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl canvas --capture
```

Open `/svg-text.html` on the test server to check text that is painted
both to a canvas in the web process and for the page in the GPU process.
Both boxes must show two lines when the title becomes `SVG text ready`.
The glyph cache separates recording and drawing contexts in the shared
engine patch. Reusing a text blob across the two used to end the web
process. The [air/OS check](gpu-process.md) uses the same
fixture.

To check the pixels on screen, use the same clips and open
`/alignment.html?fit=fill` on the test server. Reset page zoom, press F11
and wait for the ready message. Capture a lossless screenshot of the
whole desktop at its native resolution, with the pointer away from the
two videos. The checker needs Pillow and at least 840 CSS pixels of
viewport width. It compares every displayed pixel and checks for paint
outside the boxes. Repeat with `fit=cover` and `fit=contain`, passing the
same mode to the checker. Test at both 100% and 125% Windows display
scaling to cover fractional layout and partial repaints.

```sh
python3 tests/windows/check-alignment.py desktop.png fill
```

For a tab visibility test open `?run=hidden&background=1`. When the
page asks, press Ctrl+T, wait 15 seconds and press Ctrl+W. Leave the
test visible for another two seconds. The checker compares animation
callbacks and timer counts before, during and after the tab was hidden.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl hidden --background
```

Open `?run=network&network=1` to exercise media loading events. The
server delays the first MP4 range for 4.5 seconds and then tries a
similarly slow transfer in small chunks. Only the first request should
fire `stalled`. The test also pauses each MP4, HLS and DASH clip long
enough to check that idle time with data buffered causes no stall,
then checks that playback resumes.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl network --network
```

For Media Source playback, try `?run=open&open=1&play=mp4,webm` and
check the report with `open --play mp4,webm`. The page leaves each
MediaSource open for 4.2 seconds after appending data. It checks
that the browser does not report a network stall while the page
controls when to append the next segment.

To test adaptive playback, set `SUMMIT_SPLICE=1` when generating the clips
and open `?run=splice&splice=1`. The first test replaces the end of an
H.264 track with VP9 at a different resolution. The next two tests
check that the video clock crosses a 110 ms gap, waits at a 500 ms
gap and continues after a seek into the second range. The last two
hold the page's main thread for 1.5 seconds across the end of the
first range. Both must stop at about 2.083 seconds. One resumes on
a seek across the gap, the other on appending more data to an open
source.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl splice --splice
```

To check sustained playback while segments arrive, use
`?run=stream&stream=1&play=av1,mp4,webm&timing=1`. The page fetches
another segment when at most 21 seconds remain buffered. Each clip
plays for at least 105 seconds in Media Source sequence mode.
For the longer test with a seek, see the
[playback comparison](#youtube-playback-comparison).

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl stream --stream --play av1,mp4,webm
```

To check GPU power and Back navigation, start Summit with just one
playing tab at `http://10.0.2.2:18993/resume.html?run=resume`. It
pauses, navigates away for 15 seconds and returns via Back. A
`passed` result checks the restored time and image, a resumed frame,
a seek and the end of playback. Try again with `&mse=1` for Media Source
or `&long=1` for the longer file. On NVIDIA hardware run
`nvidia-smi dmon -s pumc -o T` in the guest to observe decoder activity,
memory, clocks and power during playback, while away and after the end.

For a full-screen video measurement, visit
`?run=screen&long=1&play=long&fullscreen=video` and press Space when
**Play video in full screen** becomes available. Let the clip finish.
The checker verifies the dimensions reported to video frame callbacks,
the playback statistics and that the video stayed full screen until the end.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl screen --long --play long --video-fullscreen
```

For startup timing, close Summit and run [Startup.ps1](../tests/windows/Startup.ps1)
in an interactive Windows test account while the same server is running.
It starts the installed launcher five times, waits for the test window,
samples memory and CPU and closes that window. Each launch adds a history
entry and can add a restored tab. Use a separate test profile. The server
reports milliseconds from launch to inline script execution (`loaded`) and
to the second animation frame (`frames`). This includes the local HTTP
request. It does not measure when pixels reached the display. The PowerShell
table sums working sets across processes, including shared pages in each.
For a multi-tab sample, run `./Startup.ps1 -Samples 3 -Tabs 8`. Each run
starts Summit once, opens seven more links in that process and waits
for each tab's second animation frame before moving on. The server
numbers these pages consecutively, so iterations 1, 9 and 17 include
startup. `PrivateMiB` sums private commit across the browser and WebKit
processes. It includes memory Windows has promised but may never have
to page in.

#### Testing extensions

Use a disposable Windows account. Prepare the
[reading light fixture](../tests/fixtures/extensions/windows-action)
and start the loopback test server on the QEMU host.

```sh
python3 tests/windows/extension-fixtures.py /tmp/reading-light
python3 tests/windows/serve.py --port 19605 /tmp/reading-light
```

Copy the three ZIPs into the guest. Visit
`http://10.0.2.2:19605/extensions.html?run=light` (use `127.0.0.1`
when serving on Windows itself). The page reports its initial title
and subsequent changes to the server.

1. Open **Manage extensions** and check that Summit refuses `light.zip`
   by default. Turn on **Developer mode** in the test account. Try the
   same file, check the storage and website access, and cancel. The
   installed list should still be empty.
2. Install `light.zip`, reload and check for **Cool light**. The title
   should end in `win` after the worker replies. Choose
   **Toggle reading light** in the toolbar menu. Check for **Warm light**.
   Open the same URL in a private window and check for **No reading light**.
3. Close Summit, run a newer Summit installer, then reopen the page.
   The extension should still be enabled with **Warm light** selected.
   Update it with `update.zip`. Check that the new `tabs` access is
   shown. Cancel once, then approve. Reload and check for version 2.0
   and the saved colour. The title should end in `win active tab` once
   the background worker finds the sender using `tabs.query`.
4. Disable, reload, quit and relaunch. Check that the page stays
   unchanged. Enable again and reload. Update to `popup.zip` and check
   that the action opens a popup displaying the saved colour. Remove
   the extension, reload and relaunch. No content script or action
   should remain. Turn off **Developer mode**.

On Windows 10 and 11, upgrading between local Summit builds 0.1.104.1
and 0.1.105.1 preserved the setting. Reinstalling the extension after
removal started with **Cool light** again. Both guests showed a Mozilla
signature for Old Reddit Redirect 4.0.0 at review and rejected a copy
with a changed manifest. Replacing the installed reading light archive
outside Summit also stopped it from loading on the next launch.

For comparable launch and idle measurements, use one ordinary tab with
session restore off. Run this in the guest from the test script directory,
first without any extension and then with `light.zip` enabled. Close
Summit before each series and give each run a distinct name.

```powershell
.\Startup.ps1 -Server http://10.0.2.2:19605 -Run bare -Samples 4 -IdleDelaySeconds 60 -IdleSeconds 15
```

The startup page is outside the content script's match list. The delay
allows time for startup tasks such as indexing the filter lists. The script
measures processor time as a percentage of one core and sums private
commit and working sets at the end of the sample. It skips the idle
reading if the set of browser processes changes during that interval.

On both guests, enabling the reading light added one idle process and
about 22 MiB of private commit. These are medians from four launches per
configuration of the same local x64 build (0.1.104.1), with an untimed
visit before each series. Each guest used one profile with content blocking
on, session restore off and browser update checks off. We timed each launch
from the call to the launcher until the second animation frame on the
local HTTP page. The other columns describe the idle sample.

| Guest | Extension | Launch (ms) | Processes | Private (MiB) | Working set (MiB) | CPU, one core |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Windows 11 | None | 671 | 3 | 140.8 | 179.4 | 0.16% |
| Windows 11 | Reading light 1.0 | 797.5 | 4 | 162.9 | 205.9 | 0.05% |
| Windows 10 | None | 622.5 | 3 | 143.4 | 160.4 | 0.00% |
| Windows 10 | Reading light 1.0 | 780 | 4 | 165.0 | 190.9 | 0.00% |

Both guests ran on QEMU/KVM with standard VGA and writeback disk
caching. Windows 11 had eight virtual CPUs and 6 GiB of RAM. Windows 10
had four virtual CPUs and 5 GiB. The four Windows 10 launches with the
extension took 808, 752, 661 and 2,399 ms. The table includes the slow
launch. The sample is small and CPU readings near zero are limited by
the guest's timer resolution. Summed working sets can count shared
pages more than once.

#### YouTube playback comparison

On 16 December 2026 (UTC) we tested signed out on one network, using
fresh profiles on two Windows x64 guests and a separate physical
Linux workstation. These are the last observed playback positions
in seconds before the player stopped or reset, before the clock
fix below. We retried runs that failed to start or were interrupted
by the OS. The one position marked † reached the seek and advanced
at least ten more seconds. Every other embedded run reported player
error 5. A watch page reset or stopped progressing without providing
a numeric player error.

| System | Browser | A watch | A embedded | B watch | B embedded |
| --- | --- | ---: | ---: | ---: | ---: |
| Windows 10 | Summit automatic | 60.08 | 60.02 | 74.47 | 163.78 † |
| Windows 10 | Summit software | 69.02 | 98.84 | 73.74 | 41.61 |
| Windows 10 | Edge | 40.83 | 38.16 | 27.36 | 29.34 |
| Windows 11 | Summit automatic | 60.01 | 48.83 | 60.06 | 47.92 |
| Windows 11 | Summit software | 60.00 | 43.88 | 60.06 | 60.09 |
| Windows 11 | Edge | 40.13 | 37.72 | 27.14 | 28.74 |
| Linux | Summit | 37.25 | 40.51 | 41.92 | 43.58 |
| Linux | Edge | 41.21 | 38.82 | 41.15 | 41.67 |
| Linux | Chrome for Testing | 38.79 | 38.86 | 40.94 | 41.82 |

The [individual measurements](windows-playback-2026-12-16.csv) include
the first observed wait after playback began and the last positive
position before reset or timeout. Times, buffered ranges and seek
targets are in seconds. A blank wait means the player reset or
stopped without a captured wait event. `mediaStatus` counts replies
by HTTP status. `failed` lists resource errors without a response.
Sample C is the local AV1/Opus control. Retests use the corrected
clock.

We sampled the video element in the player frame, logged source
buffer types and counted response statuses from the media host.
Most runs used AV1 and Opus. Summit on Linux used VP9 and Opus.
The last range in Edge and Chrome covered 0–60 seconds, well past
the failure, with HTTP 200 responses and occasional 204s. All four
repeat runs in Edge on Linux also stopped early. Summit on Linux
had almost the same range and saw some 403s on watch pages. The
embedded failures there occurred with only 200s. No consistent
HTTP failure or numeric `video.error` accompanied the player reset.
A 200 alone tells us little about what the player received.

Summit on Windows 11 usually ran out of buffered data at 59.99 s.
In the software run of B on the watch page, an earlier wait at
52.30 s with 52.10 s buffered preceded a brief recovery. We saw six
resource failures with code 6 in that run. The guests dropped many
frames, even 3,813 of 3,929 in the run that reached the seek. All
four local segmented AV1/Opus controls on the same guests advanced
through the two-minute seek. The failures in several independent
players leave the cause of the live interruption unresolved. The
same network was common to all of these tests.

A separate Summit problem affected the reported time. On Windows 10
the watch page for B reported 73.74 s with only 59.99 s buffered
when we used software decoding. A busy page could delay the playback
timer until the clock had passed the end of a buffered range.
With the [splice test](../tests/windows/probe.html)
above, Windows 11 advanced to 3.22 s across a gap and 2.90 s on an
open source with only 2.083 s buffered. The clock now stops at the
next gap that requires waiting, even between timer ticks. Both cases
stopped at 2.083 s on Windows 10, Windows 11 and air/OS and resumed
after a seek or refill. Windows 11 and air/OS also played the local
AV1 and VP9 streams through a seek at two minutes to the end.
On Windows 11, the live embedded
player still reported error 5 at 50.63 s with automatic decoding
and 49.76 s with software decoding. Both had 59.99 s buffered.

**Repeating the comparison**

Use a fresh, signed-out test profile for each run and keep the tab in
front. Use the [test server](../tests/windows/serve.py) above. The
embedded test needs an HTTP origin. Opening the HTML file directly
can produce a different error.

1. Open [sample A](https://www.youtube.com/watch?v=YE7VzlLtp-4) and
   [sample B](https://www.youtube.com/watch?v=aqz-KE-bpKQ) separately.
   Play each for two minutes at normal speed, seek forward 32 seconds,
   then check for at least ten more seconds of moving video.
2. Open `http://10.0.2.2:18993/youtube.html` in QEMU. Use
   `127.0.0.1` on the server itself. Choose a sample and press
   **Start muted**. The [test page](../tests/windows/youtube.html)
   prints the YouTube player state changes, error code and last
   playback position. It attempts the same seek automatically.
3. Repeat in Edge on the same machine. For each Summit run close
   all windows first. Compare the default with
   `SUMMIT_VIDEO_DECODER=software` set before launch. Repeat on
   another machine or network. Record startup failures separately.
4. At the first interruption record the most recent nonempty
   `video.buffered` ranges, `currentTime`, `video.error?.code`,
   track codecs and media HTTP status codes. Capture these in the
   player frame or with a diagnostic build. The parent page cannot
   read the cross-origin video element. A player reset clears the
   ranges. Keep only numeric results and codec names. Omit URLs,
   headers, account details and playback IDs.

For an offline control with the same timing, use the synthetic clips
from `make-media.sh` and open `/?run=local&stream=1&seek=1&play=av1`
on the test server. The page appends successive segments until it has
at least 180 seconds of AV1 and AAC. It plays for two minutes, seeks
forward 32 seconds and plays to the end. The check rejects a missed
target or fewer than ten seconds of progress after the seek. Use
`webm` in place of `av1` in both commands to exercise VP9 and Opus.
Regenerate older clips before comparing browsers. Some versions of
FFmpeg produced an empty AV1 configuration or out-of-order WebM
timestamps with the old script. Either could stop Edge before the
first frame.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl local --play av1 --stream --seek
```

#### Software playback quality (#1011)

[Fixed video](../tests/windows/fixed-video.html) measures the same H.264
stream across browsers. Serve it with a 24-second fragmented 1080p60
`hd.mp4` on loopback. Use `SUMMIT_VIDEO_DECODER=software` and
`SUMMIT_GRAPHICS_MODE=local` for a software run. Keep the window visible.
The page queries Media Capabilities before and after the timed interval.
Append `?busy` to delay paints on purpose.

For software Media Source video, a two-second sample missing over a fifth
of its frames makes the corresponding size, codec and frame rate report
`smooth: false`. A slower rendition stays eligible. The observation expires
after six seconds or on recovery, flush or teardown. The player chooses
whether to change streams.

#### Media Source tests (#603)

Use the [WPT checkout at ad65e3da](https://github.com/web-platform-tests/wpt/tree/ad65e3da226065fbc12c9fe4f61bea408f5bbf1d).
The [runner](../tests/windows/mse-wpt.py) checks the list of 70
`media-source/` HTML documents used to test Windows 0.1.66.1. This
sample excludes six other documents. Keep the checkout intact,
including the media files and the WPT harness.

```sh
wpt=/path/to/wpt
git -C "$wpt" rev-parse HEAD
# ad65e3da226065fbc12c9fe4f61bea408f5bbf1d
python3 tests/windows/mse-wpt.py "$wpt" >mse.jsonl
```

Open `http://10.0.2.2:18613/?run=win11` in a fresh Summit profile in
QEMU. Use `127.0.0.1` on the host. Allow autoplay and keep the page
in front until it displays the totals. Stop the server and check the
last line for `"complete": true`. Add `--focus` to the server command
to run 12 timing, track and API documents plus
[four Summit checks](../tests/windows/mse-selection.html) for URL
selection and readiness. They record the order, elapsed
milliseconds and media ready state for the end-of-stream case.
Use `--repeat-selection 170` on its own to run just the four checks
in 170 new frames. Replacing and immediately revoking a URL can
expose a lost event listener only after many loads.
Each line includes the harness status and failed subtests for one
document. A runner timeout means the harness did not report within
20.4 seconds. It contributes zero checks to both counts. Even a passing setup
check can be followed by a harness error.

For a portable check of MP4 timing, track language, parser state
across appends and reset, and a malformed edit list, use the same
fixture and the patched engine source.

```sh
p=/path/to/WebKit/Source/WebCore/platform/graphics/haiku
c++ -std=c++20 -I"$p" tests/EngineMP4TimelineTests.cpp \
  "$p/FragmentedMP4ParserHaiku.cpp" -o /tmp/summit-mp4-test
/tmp/summit-mp4-test "$wpt/media-source/mp4/test.mp4"
```

**Results on x64**

| System and build | Passed / reported | Harness errors | WPT timeouts |
| --- | ---: | ---: | ---: |
| Windows 11 0.1.66.1 | 370 / 390 | 2 | 2 |
| Windows 10 0.1.66.1 | 371 / 390 | 2 | 2 |
| Windows 11 0.1.96.1 | 370 / 390 | 2 | 2 |
| Windows 10 0.1.96.1 | 371 / 390 | 2 | 2 |
| Windows 11 updated | 389 / 390 | 2 | 1 |
| Windows 10 updated | 389 / 390 | 2 | 1 |
| air/OS before | 352 / 390 | 2 | 2 |
| air/OS updated | 372 / 390 | 2 | 2 |

The Windows 0.1.96.1 measurements used the installed lab build.
The updated tests used a copy with the rebuilt `WebKit2.dll`.
No document hit the outer timeout. The 55 codec queries passed
on Windows. The air/OS results also include failures for codec support,
changes of type and a timeout when seeking during a pending seek.

The shared fixes preserve a frame whose end rounds to the append
window boundary, including frame 22 of the 24 fps test (0.958333 s
instead of 0.791667 s). Very short frames no longer evict the sync
sample just because their timestamps fall within one microsecond.
Shrinking the duration below the playhead starts a seek. A network
or decode error after metadata leaves the ended source attached
until the element is cleared or reloaded.

Assigning a Media Source URL to `src` now keeps the selected source
and its listeners alive for that load if the script immediately
revokes the URL. A native reference alone lost three `sourceopen`
events in 90 repeats on Windows 11. With pending activity covering
the selection task, Windows 10, Windows 11 and air/OS each passed all 680
checks in 170 repeats. A new load cannot resolve the revoked URL.
`SourceBufferList` still supports indexed access. Its getter is
anonymous, so it no longer exposes an `item()` method.

The Windows and air/OS MP4 parser applies the track edits before
computing ranges and sequence offsets. In `mp4/test.mp4` video starts
at 0.095 s and audio at zero. Removing data preserves coverage from
overlapping, reordered frames. The parser supplies track kind and
language and remembers an unfinished media segment so changes to
`mode` or `timestampOffset` throw until parsing finishes or is reset.

In the eight-microsecond `last-frame-dimensions` video, Windows 11
could report `ended` with the initial 320-pixel picture. On air/OS,
`videoWidth` could still be zero when the metadata was available.
Both ports now use the track dimensions until the first picture and
wait for the last queued picture and size notification before reporting
the end. A dropped picture can delay the event by up to 500 ms.
When the renderer needs a new size or has no picture yet, the limit
is three seconds. One of the Windows 11 repeats took 545 ms from
`play` to `ended`.

Both Windows guests now pass the two last-frame checks. Both also
passed all seven playback tests, all seven seek tests and five splice
and refill cases. These checks allow dropped frames.

Two Windows 10 repeats stalled 2.60 s and 1.62 s into a six-second
progressive H.264 file. The installed version also timed out in a
single-file test at 1.46 s. The local server logged two requests for
that file during the single-file timeout. Two further single-file runs
of the updated player fetched all seven ranges and finished in 6.30 s
and 6.33 s. The installed player then finished in 6.38 s.

We repeated the seven-clip runs after restarting the disposable
Windows 10 VM with host writeback caching. The installed player
dropped 183 and 241 of 360 frames in that file. The two updated
runs dropped 77 and 180. All four reached the end. These results
do not establish the cause of the stalls. See
[video under load](#video-under-load-600) for more measurements.

**Remaining results**

- `mediasource-endofstream` can time out waiting for
  `canplaythrough`. The listener is installed after `endOfStream()`.
  In a Windows 11 trace the element already had enough data and
  fired the event at 343 ms, before the call at 344 ms. The extra
  test listens before appending. On air/OS it recorded
  `canplaythrough` at 21 ms,
  `updateend` at 22 ms and `endOfStream()` at 22 ms. The element
  reported `HAVE_ENOUGH_DATA` at every step. On Windows 11, we also
  saw the opposite order. The call came at 27 ms with metadata only,
  and `canplaythrough` followed at 29 ms with enough data. In 170
  repeats, the event preceded the call 14 times on each Windows guest and
  every time on air/OS.
- `mediasource-correct-frames` and its `after-reappend` variant
  check a tone against the video. Both ports lack a Web Audio
  source for this player. The analyser found no peak at a step
  expecting 659.3 Hz. The reported −5.9 Hz comes from a bin index
  of −1. A harness error here leaves the playback check inconclusive.

**Checking the actual output**

Use the [output page](../tests/windows/mse-output.html) to play the
same tracks directly through the device. With the test server running,
open `/mse-output.html?run=boxes` and press Play. Repeat with
`/mse-output.html?run=again&reappend=1` to append the audio again
after 2.5 seconds. Each second, one more box should turn white and
the pitch should rise by one semitone, from 440 Hz to 659 Hz.
The page reports the box count, media clock and frame timestamps,
any gaps in the row of lights, and the dropped frame count. Capture
the screen and audio independently to check the notes.

In four runs at 100% display scale, covering both modes on Windows 10
and 11, the canvas and virtual display showed all eight states in
order. We sampled the screen every 180 ms and measured the dominant
frequency in the middle of each state at the virtual audio device.
The final tones were between 655 and 659 Hz. On Windows 10 after
the reappend we measured 608 Hz during one interval that should have
been 622 Hz. Sampling the display every 54 ms produced larger gaps
and shorter recordings. These observations confirm audio output but
leave the analyser and precise A/V sync unverified.

#### Video under load (#600)

A timing trace on Windows 10 found that 62 of 64 missing H.264 frames
had made it to the player but were replaced before a paint. The other
two were disposable pictures skipped during catch-up. On Windows 11 we
also saw long gaps between decoder calls and late timer wakes. During
some of the longest stalls even an independent sampling process paused
for over a second. These measurements cannot attribute those pauses to
the GPU or identify the cause of the original Windows Update incident.

At normal speed the video worker gives a pending paint up to 12 ms
to take the previous picture. It waits less when late or when frames
are closer together. It skips the wait if two pictures are unpainted.
The worker still skips readback of frames over 80 ms late, with one
exception. To keep a frozen picture moving it can show a frame up to
300 ms late if both the media clock and video timestamp have advanced
at least 100 ms since the last update. This bounds the number of GPU
transfers during catch-up.

We compared a build from 6a95560a with the same build plus the timing
change. Both used the same compiler and the same synthetic clips on a
shared host. Windows 10 had four vCPUs, 5 GiB and software decoding.
Windows 11 had eight vCPUs, 6 GiB and a Tesla P4 for NVDEC. Both used
virtual displays, maximized windows, 100% scaling and a 606×341 video
area. The page measured 1280×649 on Windows 10 and 1280×641 on Windows
11. We alternated build order and started each run with a fresh browser
process. The background threads ran integer arithmetic at normal
priority in a separate process, starting when the browser window
opened and stopping when the page reported completion.

Each run played 12 seconds of 4K H.264 at 60 fps followed by 12 seconds
of 4K Main 10 HEVC at 30 fps. The two numbers separated by a slash
are H.264 and HEVC, respectively. Arrows go from the control to the
changed build. Drops are totals across the runs per build. Gaps are
maxima in milliseconds. CPU seconds are means for Summit and its WebKit
children. We sampled the processes and NVML approximately every 500 ms
between each clip's start and end reports. The final three columns
describe the changed build.

| Windows and decoder | Busy threads | Runs per build | Drops | Video gap | Animation gap | CPU seconds | Decoder use (%) |
|---|---:|---:|---|---|---:|---|---|
| 10 auto | 0 | 1 | 2 / 1 → 0 / 0 | 108 → 83 | 55 | 24.8 / 22.9 | – |
| 10 auto | 2 | 3 | 36 / 0 → 272 / 12 | 76 → 148 | 86 | 24.2 / 20.1 | – |
| 10 software | 0 | 3 | 42 / 7 → 20 / 42 | 215 → 634 | 617 | 25.2 / 23.2 | – |
| 10 software | 2 | 3 | 44 / 0 → 231 / 2 | 77 → 122 | 114 | 23.1 / 17.6 | – |
| 11 auto | 0 | 1 | 15 / 0 → 16 / 0 | 97 → 138 | 130 | 10.6 / 6.8 | 48 / 24 |
| 11 auto | 5 | 2 | 50 / 0 → 24 / 0 | 215 → 129 | 129 | 6.8 / 5.0 | 48 / 20 |
| 11 nvdec | 0 | 1 | 10 / 0 → 10 / 0 | 139 → 102 | 92 | 9.9 / 6.3 | 48 / 24 |
| 11 nvdec | 5 | 3 | 48 / 0 → 120 / 1 | 147 → 941 | 508 | 6.8 / 4.5 | 46 / 23 |
| 11 software | 0 | 1 | 11 / 2 → 19 / 1 | 120 → 149 | 149 | 36.6 / 28.6 | 0 / 0 |
| 11 software | 5 | 2 | 10 / 21 → 15 / 3 | 346 → 184 | 174 | 22.2 / 18.8 | 0 / 0 |

The totals include the three Windows 10 failures against the 500 ms
and 10% limits. In two H.264 repeats the changed build dropped 249
and 199 pictures with host CPU averaging 99% and 72%. Both reached
over 99% host CPU during a parallel link. Their controls averaged
16% and 14%. Another repeat lost 42 HEVC frames and had a
634 ms gap with the host disk array at 100% utilization. The animation
callback gap was 617 ms and two consecutive samples from a separate
process were 779 and 936 ms apart. The monitor normally polls about
every 500 ms. These are different host conditions despite identical
guest workloads. The last Windows 10 pairs with two busy threads
dropped 18 → 23 frames with automatic selection and 18 → 25 with
software selection on H.264.

One Windows 11 NVDEC repeat lost 79 of 720 H.264 pictures. We saw
a 941 ms video gap, a 508 ms animation gap and a simultaneous 1,309 ms
gap in the independent monitor. It also failed both limits. Across
the 52 runs these four failures all occurred with the change. The
intermittent stalls under load remain open.

All seven standard clips played and passed the same timing limits on
both systems. All seven also passed with seeking. With the additional
`paintload` test, two runs of H.264 in opposite order dropped 63 → 25
frames on Windows 10 and 118 → 73 on Windows 11. The longest video
gap rose from 73 to 111 ms and 230 to 239 ms respectively. The
change can save pictures without shortening an unrelated pause.

To isolate late output we used a separate diagnostic build. During
seconds four to five the video worker waited until each decoded
picture was 120 ms late before deciding whether to show it. We compared
the old and new rules in both orders with the same delay. On Windows 10
the four gaps across H.264 and HEVC went from 1,019–1,123 ms to
188–215 ms. On Windows 11 with NVDEC they went from 1,042–1,107 ms to
188–228 ms. One new H.264 run still missed the 10% limit by two
frames. The release build has no injected delay.

Between five and ten seconds after playback, Summit and its helpers
used 0–0.6% of one core. The P4 reported 0% decoder and GPU use.
In two extended runs per build, board power returned below 10 W
after 4.3 seconds in the control and 38–39 seconds with the change.

We repeated the extended test twice more per build with an independent
thread waking every 15 ms and extra NVML queries. All four passed. The
largest video gaps were 480 and 360 ms with the control and 132 and
243 ms with the change. In those same runs the longest intervals
between wakes were 435, 293, 150 and 247 ms. In all four runs the P4
reported no compute contexts and 88 MiB of device memory in use by the
first idle sample. Power fell below 10 W after 6–36 seconds with the
control and 14–36 seconds with the change.

##### Thread priorities and where playback falls behind (18 December)

WebKit gives its threads a quality-of-service class; on Windows these were
ignored and every thread ran at normal priority, so a busy program of normal
priority competed equally with video decoding and the compositor. Threads
that ask for `UserInteractive` now run at above-normal priority and
`Realtime` threads at the highest normal priority. FFmpeg's frame threads,
which WebKit does not create, raise themselves to above normal when they
first allocate a picture. `SUMMIT_THREAD_QOS=0` turns both off for
comparisons.

`SUMMIT_MEDIA_TRACE=<file>` makes the file and media-source reader append its
requests, completions, waits and queue state to a file, with a status line
each second. `SUMMIT_VIDEO_THREADS=<n>` overrides the number of decoder
threads.

Both guests ran 0.1.9302.1 with the same uhd test as above (12 seconds of 4K
H.264 at 60 fps, then 12 seconds of 4K Main 10 HEVC at 30 fps), software
decoding unless noted, in ABBA order: two runs idle and two with busy threads
(five on Windows 11, two on Windows 10) per setting. Windows CI and other
builds were running on the host, at load averages of 14 to 67 on its 56
threads. Drops are totals over the four runs of 720 and 360 frames each;
gaps are the largest between video frames in milliseconds.

| Windows 11, software | H.264 drops | HEVC drops | H.264 gaps | HEVC gaps |
| --- | ---: | ---: | --- | --- |
| Normal priorities (`SUMMIT_THREAD_QOS=0`) | 243 | 21 | 79–721 | 94–265 |
| Raised priorities | 51 | 41 | 97–189 | 116–344 |

With the P4, NVDEC dropped 2 and 15 H.264 frames with normal priorities and
9 with raised ones under load; automatic selection dropped 5 idle and 24
under load, and no HEVC frames. The first NVDEC playback after the guest
booted took 6.2 seconds to start, later ones 0.6 to 1.2 seconds. That one
run ran past the page's time limit.

Windows 10 (four vCPUs) cannot decode this H.264 clip in software in real
time. Each run dropped 82 to 544 H.264 frames with either setting, and five
of eight ran past the time limit while the decoder still had seconds of
video queued. The reader trace shows where it falls behind. Early on the
reader waited for bytes: each 1 MiB range took 0.2 to 1.1 seconds to arrive
while the decoder used the guest's CPUs, although the local server sent each
in a few milliseconds. After that the bytes were there and the decoder could
not keep up: 68 to 210 packets waited for room in the renderer's queue. The
four decoder threads each used about 40% of a vCPU. In three further runs,
eight decoder threads dropped 162 and 114 frames against 408 with four.
These Windows 10 runs were made during the hour after a boot while Windows
servicing kept the guest busy (see the #599 measurements below), so they
are only an indication.

Between five and ten seconds after playback, Summit and its helpers used
0 to 0.06 seconds of CPU time in all of these runs.

##### More decoder threads and skipping the loop filter (18 December, evening)

An experiment gave 4K H.264 and HEVC two software decoder threads per vCPU,
up to eight, and skipped H.264's and HEVC's loop filter on non-key pictures
while the video output ran more than 30 ms late. It was built as 0.1.9401.1
and compared with the same build set back to the shipped behaviour
(`SUMMIT_VIDEO_THREADS=4`, `SUMMIT_SKIP_LOOP_FILTER=0`) in ABBA order with the
uhd test, two runs per setting. Drops are summed over the two runs:

| Guest, decoder, load | H.264 drops, experiment | H.264 drops, shipped | Largest H.264 gaps (ms), experiment / shipped |
| --- | ---: | ---: | --- |
| Windows 11, software, idle | 28 | 33 | 98–120 / 95–132 |
| Windows 11, software, five busy threads | 61 | 26 | 275–302 / 97–106 |
| Windows 11, NVDEC, idle | 19, one run late to start | 32 | 107–137 / 88–101 |
| Windows 11, automatic, idle | 42 | 38 | 79–155 / 59–191 |
| Windows 10, software, idle | 855, one stall | 610 | 301–854 / 128–333 |
| Windows 10, software, two busy threads | 1,140 | both stalled | 1,153–1,531 / – |

HEVC Main 10 dropped at most 10 frames per pair on Windows 11 with either
setting. The NVDEC "stall" was the first NVDEC playback since the guest
booted: it took 5.4 seconds to start, then played smoothly (video frame
intervals p95 19 ms, largest 90 ms), and the page's time limit ran out at
11.6 of the clip's 12 seconds. The decoder threads do not apply to NVDEC.

The experiment did not help on Windows 11 and made playback under load
worse; on Windows 10 the results were within the run-to-run spread. It was
not merged.

Windows 10 with four vCPUs cannot decode 4K H.264 at 60 fps in software in
real time. DecoderBench, which decodes the 12-second clip (720 pictures) as
fast as it can and reads each picture back, managed 45 to 102 fps with four
threads and 62 to 87 fps with eight in alternating runs. It used 24 seconds
of CPU time for the 720 pictures, 33 ms a picture, and the readback and
conversion took 7 to 12 ms a picture more. Playback also needs its own
conversion, painting and the page, so there is no headroom left at 60 fps.
The guest runs on a shared host, so these numbers vary widely.

The Windows 10 clip suite (seven clips, software decoding, no added load) ran
three times on the same build with the experiment turned off for these
clips. The third run passed. In the first, the first clip dropped 79 of 360
frames; in the second, `hls` had a gap over 500 ms and `dash` dropped 37 of
179 frames. Windows servicing kept the guest disk 150 to 200% busy during
these runs.

##### The first hardware decoder and the second range (19 December)

Creating the first CUDA device after Windows starts takes three to six
seconds on the Tesla P4, and a new web process takes about 0.7 seconds more
for its own. Playback waited for it. The device is now created on a thread
of its own. Video up to 1080p starts in software if the device is not there
within 150 ms and moves to it at the next key frame: the software decoder's
pictures are drained first, and a device that fails leaves the track in
software. Larger video still waits for the device: in software, 4K60 H.264
dropped 113 of 720 frames before the move after a boot and 149 in a warm
process, with pauses of 1.2 to 1.4 seconds, because software decoding at
that size falls behind and takes the CPU from the page. A device that failed
once is not tried again in the same process.

The uhd test on Windows 11 with NVDEC, first playback after a restart and
then again in a new browser process (start is the time from the play request
to the first frame, in milliseconds):

| Build | First after restart | Warm |
| --- | --- | --- |
| 0.1.9402.1, waits for the device | 3,711, 9 H.264 drops | 937 |
| 0.1.9403.1, software first at every size | 1,181, 113 drops, 1.4 s pause | 483, 149 drops |
| 0.1.9404.1, software first up to 1080p | 4,152, 10 drops | 752, 1 drop |

Automatic selection (D3D11VA first, which this adapter does not offer) gave
3,805 and 910 ms with 0.1.9402.1. HEVC Main 10 started in 291 to 461 ms in
all runs, because by then the process has its device.

For UHD files (#1147) the reader can queue 24 MiB or 1,152 compressed
packets, up from 8 MiB or 384. A 4K60 HEVC film at 16 Mbit/s consumes a
1 MiB range in about half a second. Under load we saw that range take
1.79 seconds on loopback. The larger queue lets the reader use the time
before copying begins. It does not allocate any extra decoded surfaces.

To repeat, put a 12-second 4K60 HEVC file named `uhd60.mp4` and
`tests/windows/copy-playback.html` in the clips directory of
`tests/windows/serve.py`. Open the page on loopback and click the picture.
Compare runs without copying and while copying the program folder on
disk and receiving 120 MB of program files over the network. The server
logs dropped frames and maximum gaps in both animation and video callbacks.
Set `SUMMIT_MEDIA_TRACE` to a writable log path before launching Summit to
compare range completion times with an empty packet queue.

The file reader used to ask for the next 1 MiB range only when the demuxer
needed its bytes. With the CPUs busy decoding, each range took 0.2 to 1.1
seconds to arrive although the server sent it in a few milliseconds, and the
decoder waited. Now the reader keeps one range ahead: the next request goes
out when the previous one completes, and the demuxer takes its bytes from the
range already read (`window from read-ahead` in the reader trace).
`SUMMIT_READ_AHEAD=0` turns this off for comparisons. On Windows 11 with
software decoding, two runs each in alternating order with 0.1.9403.1:

| Read-ahead | H.264 drops | Largest H.264 gaps (ms) | HEVC drops |
| --- | --- | --- | --- |
| Off | 64, 24 | 240, 160 | 0, 2 |
| On | 7, 12 | 65, 81 | 1, 0 |

With 0.1.9404.1, which has both, at matched conditions on the same day:

- The uhd test on Windows 11 with five busy threads passed with NVDEC (15
  H.264 drops, largest gap 150 ms), automatic selection (11, 117 ms) and
  software decoding (19, 96 ms). HEVC Main 10 dropped none.
- The standard clip suite passed twice on Windows 11 (automatic selection, at
  most 9 drops per clip) and twice on the clean Windows 10 guest (software,
  at most 1 drop per clip). 0.1.9402.1 on the same Windows 10 guest passed
  once and failed once: its first clip dropped 72 of 360 frames.
- Between five and ten seconds after playback, Summit and its helpers used 0
  to 0.06 seconds of CPU time, and the P4 reported 0% GPU and decoder use and
  9 MiB of memory, at 7.1 to 7.6 W (24 W in one sample just after a run).

Windows 10 with four vCPUs still cannot decode 4K60 H.264 in software in real
time (see above). That is the guest's limit, not a stall.

#### First launch after an update or restart

For a restored page or an external link, Summit starts the first web
process while it creates the native window. For HTTP and HTTPS it also
starts the network process for the same data store the tab will use.
Navigation still controls when DNS and the page request start. The home
page needs neither process. Other tabs stay unloaded until selected.

Use a disposable Windows test account with no existing
`%LOCALAPPDATA%\Summit` directory. Run the local server above and time
one cold launch followed by five repeats in the same installation.
Run the following commands separately, each with a fresh test profile.

```powershell
.\Startup.ps1 -Samples 6 -RestoredTabs 1 -Trace -Run single
.\Startup.ps1 -Samples 6 -RestoredTabs 8 -Trace -Run restored
```

These runs seed a saved session and open the browser without a URL.
The selected tab reports the time to its second animation frame. The
interval also includes writing the small local session file. Background
tabs have a different run name ending in `-bg`. Check for zero such
requests until selecting a background tab. Compare the first sample
after installing an update with a separate first sample after rebooting.
Keep the other five samples together for the repeat median.

With `-Trace`, creation times are relative to launch. The five stage
durations cover DLL loading and C runtime startup before `wWinMain`,
Windows and profile setup, WebKit context and graphics setup, browser
services, then restoring windows and starting navigation. The script
collects the timing file from the test profile and removes it.
The disk counter measures reads across the whole guest until the test
title appears. On a shared VM host, record storage activity there too.
Check `NetworkProcessesObserved` if the network process creation time
looks high. The script samples processes while waiting for the window
title. `FirstNetworkCreatedMs` records the earliest one it saw in this
installation. `WebKitNetworkProcessCreatedMs` reports the surviving
process, which can be a replacement. A process that exits between
samples can be missed.

##### Startup measurements (#599)

We found two delays. On Windows 11 with one saved page, the launcher
created the browser at 670 ms but it spent another 17,179 ms getting to
`wWinMain`. The web and network processes started at 18,616 and
18,786 ms. After moving the runtime check into Setup and starting the
processes earlier, the three creation times were 234, 487 and 519 ms.
The check adds work to the update and cannot keep DLLs warm across a
reboot.

On Windows 10 we also traced a network process replacement. The process
created a connection in 63 ms, but the browser received the reply 7,250 ms
later, after its six-second timeout. Answering the cookie policy query
opened SQLite on the reply path. Reading the same policy directly from
the cookie jar let the network process send the reply in the same clock
tick as connection creation. Cookie reads and writes still open the
database. We observed one network process per launch in all 78 tests
on the updated build.

We used separate QEMU test accounts with 4 vCPUs and 5 GiB on Windows
10 and 8 vCPUs and 6 GiB on Windows 11. We installed over a copy of
0.1.68.1 in a test directory, leaving the registered browser alone.
Each pair shows the baseline and the change. Each first launch has five
repeats. The update and restart runs use fresh test profiles with seeded
tabs. The saved-data runs also copy the same existing test data directory
before each first launch. The installed runs use the same binaries again
without running Setup or restarting Windows. The solo reboot runs start
Windows 10 with the Windows 11 guest shut down. Pre-entry includes DLL
loading and C runtime startup. Host busy is the shared disk array's mean
busy percentage during the first launch, sampled once a second.

| After | Windows | Tabs | Second frame (ms) | Repeat median (ms) | Pre-entry (ms) | Guest read (MiB) | Host busy (%) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Update | 10 | 1 | 22715 → 20716 | 675 → 2052 | 140 → 103 | 1.0 → 99.1 | 100 → 100 |
| Update | 10 | 8 | 2512 → 17845 | 614 → 2181 | 1233 → 96 | 0.1 → 138.8 | 98 → 96 |
| Update | 11 | 1 | 20014 → 1607 | 656 → 627 | 17179 → 82 | 217.3 → 1.7 | 97 → 100 |
| Update | 11 | 8 | 6132 → 2175 | 681 → 776 | 3900 → 64 | 204.7 → 7.4 | 98 → 95 |
| Saved data | 10 | 8 | 14012 → 6541 | 876 → 822 | 12662 → 135 | 103.4 → 43.5 | 100 → 100 |
| Saved data | 11 | 8 | 17209 → 686 | 686 → 595 | 14961 → 77 | 205.9 → 0.6 | 55 → 61 |
| Restart | 10 | 1 | 15248 → 38206 | 857 → 1862 | 9739 → 17352 | 132.4 → 176.3 | 86 → 100 |
| Restart | 10 | 8 | 7321 → 26369 | 895 → 807 | 893 → 18260 | 121.5 → 168.3 | 100 → 100 |
| Restart | 11 | 1 | 7396 → 6390 | 880 → 696 | 3075 → 2573 | 158.3 → 144.2 | 96 → 98 |
| Restart | 11 | 8 | 5744 → 9940 | 1090 → 594 | 1532 → 4883 | 121.8 → 165.2 | 100 → 100 |
| Installed | 10 | 8 | 9604 → 1150 | 610 → 651 | 1985 → 48 | 110.6 → 0.0 | 93 → 70 |
| Installed | 11 | 8 | 3512 → 1290 | 659 → 606 | 1073 → 97 | 107.9 → 0.7 | 95 → 58 |
| Solo reboot | 10 | 8 | 15773 → 24202 | 932 → 908 | 9336 → 8829 | 153.9 → 253.4 | 89 → 96 |

Checks during Setup took 4.4 to 32.1 seconds with the shared array
busy 95–100% of the time during the subsequent fresh-profile launches.
The saved-data comparisons took 6.0 seconds for the check on each guest.
Total Setup time went from 43.3 to 41.1 seconds on Windows 10 and from
47.8 to 55.6 seconds on Windows 11. Setup time is outside the launch
figures.

First launches still vary with storage activity. For example, Windows 10
read 138.8 MiB across the guest in the slower eight-tab update run
compared with 0.1 MiB in the original run. Even with the same saved data,
one repeat on the updated Windows 10 guest took 14.2 seconds. The change
reduced the delay before browser code ran after an update.

Both eight-tab launches after reboot with the two VMs running were
slower in the second run. The host array was busy throughout, but its
mean read throughput fell from 128 to 31 MiB/s during the Windows 10
test and from 55 to 17 MiB/s during
the Windows 11 test. On Windows 10 the browser spent 18.3 seconds getting
to `wWinMain`, before any of the new startup code ran.

For the solo reboot comparison we waited for three consecutive
five-second intervals with at most 10 MiB read and 12 MiB written by
the guest in each. The web process started at 10,950 and 10,453 ms,
but the guest read another 99.5 MiB in the second test. Compiler jobs
were also running on the host. The tests do not establish a consistent
speedup after reboot. We have no measurements on a physical Windows PC.

No background URL was requested in the timed launches. In separate
eight-tab checks, selecting tab two caused the second request and raised
the process count from three to four. After 15 seconds idle on the first
tab, total private commit went from 106 to 107 MiB on Windows 10 and
stayed at 107 MiB on Windows 11. Summed working sets went from 134 to
135 MiB and from 147 to 148 MiB respectively. An alternating Windows 10
comparison of process startup alone gave repeat medians of
639 and 622 ms across ten samples per build. Both used 195.5 MiB of
private commit and 2.6 CPU seconds at the earlier 1.5-second sample.

##### Content blocker and Defender (17 December)

A Defender performance recording on the Windows 10 guest, during an update
and an eight-tab run with a fresh test profile, found `Summit.exe` behind
2,652 scans taking 126 seconds in all, 2,574 of them on `.tmp` files in
`%TEMP%`. WebKit's rule compiler wrote each intermediate NFA to a temporary
file and mapped it. Compiling Summit's lists made thousands of these files,
some tens of megabytes, and Defender scanned each one when it closed. On
Windows the NFA now stays in memory. During the same 150-second recording on
Windows 11, Summit's scans went from 1,876 taking 31.3 seconds to 77 taking
5.9 seconds, and `.tmp` scans from 1,837 to 21.

That did not shorten these launches. A fresh profile has no compiled lists,
so each launch in the test starts compiling them at once, and the window
stage then takes seconds. The same Windows 11 test with
`SUMMIT_CONTENT_BLOCKER=0` shows the difference:

| Windows 11, 8 tabs, fresh profile | First launch (ms) | Repeats (ms) | Window stage (ms) | Network process created (ms) | Private commit (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| NFAs in temporary files | 12,804 | 1,215–4,726 | 464–6,340 | 634–6,146 | 199–256 |
| NFAs in memory | 9,431 | 2,829–8,192 | 1,798–6,714 | 2,002–6,927 | 250–265 |
| Content blocker off | 1,670 | 551–885 | 164–345 | 235–827 | 107 |

The first launch is the time to the selected tab's second frame; one of the
five repeats in the first row and three in the second reported no frame time.
Private commit was sampled while the lists were still compiling, when the
in-memory NFA is counted and a mapped file was not. No background tab made a
request in these runs. The host was also running other builds, to different
degrees, during all three.

So on a new profile the first list compile, which is ours, was the dominant
delay.

##### Prepared lists and held pages (18 December)

Since 23 December the package brings the lists compiled, and Setup does this
only if they are missing (#802, see `docs/content-blocker.md`, *Lists compiled
ahead*).

Setup now compiles the lists once, after its runtime check, by running
`Summit.exe --prepare-blocker` at below-normal priority with a three-minute
limit. The result goes to `content-blocker\Prepared` beside the browser. A new
profile copies those compiled lists and their keys instead of compiling them;
the usual check against the profile's own lists follows 15 seconds after the
start, as for any profile. If Setup could not prepare them, the profile
compiles them as before.

The browser no longer looks the lists up or compiles them before its first
window. The content blocker starts once the windows exist. Until its lists are
in use, a page's navigation waits in the policy decision and then goes ahead
with them, so no page loads unprotected; after 60 seconds without lists pages
load anyway. The startup trace's second line records the restored page's web
and network process starts, the first navigation and when it went ahead.

Compiles now write their temporary file beside the lists in the profile's
`ContentBlocker\Store` instead of `%TEMP%`, and the next start removes one
that a quit cut short. Old unfinished compiles in `%TEMP%` (eight letters or
digits and `.tmp`, at least 4 KiB, older than an hour, whose 64-byte header is
still the placeholder) are removed 30 seconds after a start, at most 100 files
checked per start. The Windows 10 test account went from 352 such files to
none. Quitting eight seconds after a first launch, during the compile, left
a 22 MB `ContentRuleList….tmp` in the store; the next start removed it.

Windows 11 guest, eight restored tabs, startup test with fresh test profiles
except where noted. The host was running other builds during all of these.
Times are from starting the launcher, in milliseconds.

| Windows 11 | Second frame, first launch | Second frame, repeats | Window stage | First page held | Private commit (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| After the update, prepared lists | 10,878 | 2,325–3,756 | 1,106–2,021 | 1,452, then 0 | 169–196 |
| Again, new profile | 2,367 | 1,730–2,665 | 1,138–1,286 | 0 | 176–189 |
| Content blocker off | 2,649 | 1,774–3,335 | 1,091–1,369 | 0 | 125–126 |
| No prepared lists (fallback) | 26,104 | 2,433–2,630 | 1,201–1,332 | 23,951, then 0 | 179–198 |
| First launch after a reboot | 16,918 | 1,841–2,522 | 1,168–1,690 | 2,901, then 0 | – |
| Existing profile, one page, after a reboot | 15,963 | 2,493–4,362 | 907–1,297 | 1,760, then 0 | 169–190 |
| The same after another reboot | 6,645 | 1,691–5,351 | 1,125–1,338 | 777, then 0 | 179–189 |

A new profile with prepared lists now starts as fast as one without the
content blocker. In the previous round its first launch took 9.4 seconds and
its repeats 2.8 to 8.2 seconds. The window stage no longer depends on the
blocker. In the first row the first launch also ran the newly installed web
process and DLLs for the first time. In the fallback the window opened at the
usual time, but the first page waited 24 seconds for the compile, as designed.
After the reboot the page waited 2.9 seconds while the profile copied and
loaded the prepared lists with Defender's cache cold. An existing profile
only loads its lists, and waited 0.8 and 1.8 seconds after two reboots. The
first launch after a reboot read 195 to 255 MiB across the guest, against at
most 19 MiB for repeats. Most of its time came after the navigation went
ahead and varied from 6.6 to 16 seconds. A Defender recording of the faster
of those launches found 6.0 seconds of scanning in Summit's processes over
150 seconds, mostly the list sources (`ublock-filters.txt` 0.53 s,
`easylist.txt` 0.36 s) and DLLs, while Windows' own drivers and resource
files took longer. Those first launches are a cold Windows start, not
Summit's code; the pages' wait for the lists is the part that is ours. It is
the cost of not loading pages without protection, and it is zero once the
lists are in memory.

Setup took 181 seconds on Windows 10 and 193 seconds on Windows 11, with both
guests installing at the same time; preparing the lists took about two
minutes and one minute of that. Updates install in the background while the
browser runs, so this does not delay a launch.

Windows 10 measurements in this round are not comparable. Its evaluation
licence has expired, so Windows shuts down an hour after each boot, and during
that hour Windows servicing (`TiWorker`), Defender and the search indexer kept
the guest's disk 190 to 300% busy; the guest later stopped to install
updates. The window stage took 5 to 38 seconds with
the content blocker on and 5 to 31 seconds with it off. The time went to
starting the web and network processes, not to anything in Summit.

A second Windows 10 round on the evening of 18 December (0.1.9401.1, which
has the prepared lists and the `%TEMP%` clean-up) booted the guest with the
same CPU and memory limits as before, signed in and started after the update
installation the guest insisted on. Three runs of six launches each, eight
restored tabs, fresh test profiles:

| Windows 10, 8 tabs | Second frame, first launch | Window stage | Web process call returns | Network process call returns |
| --- | ---: | ---: | ---: | ---: |
| First run after boot | 13,468 | 493, then 7,352–8,688 | 3,992–6,078 | 6,207–8,791 |
| Second run | 9,266 | 7,135–7,912 | 3,601–4,524 | 7,219–8,291 |
| Content blocker off | 8,484 | 7,295–19,848 | 3,806–5,149 | 7,426–20,018 |

The first launch after the boot spent 5.8 seconds loading DLLs and waited
4.0 seconds for the lists; every later launch had its lists at once
(`NavigationHeldMs` 0). The remaining delay is the same with the content
blocker off: on this guest, `WKContextWarmInitialProcess` and asking the data
store for its network process each return 3.5 to 4 seconds after Windows
created the process. Sampling the browser's main thread every 25 ms showed it
in a kernel (`Executive`) wait for those seconds. Windows was not slow to
create processes in general at the same time: a small test program that calls
`CreateProcess` as WebKit's launcher does (same executables, inherited
handles, a new command line each time) took 13 to 20 ms, and PowerShell
took 2 to 210 ms. Windows servicing and Defender kept the guest disk 430 to
520% busy throughout (`MsMpEng` had used six minutes of CPU since the boot).
We have not found what the wait is, so this is still open. On Windows 11 the
same stage takes 1.1 to 2.0 seconds. The `%TEMP%` clean-up found no unfinished
compiles left on either guest (119 and 69 files of the name pattern, none
with the placeholder header).

##### A new profile on a slow disk (23 December, #797)

With the guest's disk limited to 120 reads and 40 writes a second (about a
mechanical disk), the first page typed into a new profile came 9 to 19 seconds
after Enter with an idle processor. Three things added up: the 44 MB of prepared
lists were copied into the profile; the network process made its cookie
database on its main thread, in several commits that each waited for the disk;
and since it did not answer for six seconds meanwhile, the browser ended it and
started another one, which began again.

The lists are hard links now, the cookie database is made in one commit
([first-start.patch](../engine/windows/first-start.patch)), and a network
process is not taken for hung in its first 30 seconds. With the same limit five
new profiles took 1.1, 1.1, 1.5, 2.0 and 6.8 seconds, second starts 0.2 to 1.6.
A network process that stops answering later is still replaced (tried by
suspending it). The host ran other builds during all of these.

##### What the Windows 10 process starts wait for (19 December)

A kernel trace of one of those Windows 10 launches (file I/O, file system
filters, Defender's events and CPU samples once a millisecond) shows what
the `Executive` waits were: Windows loading DLLs and Defender scanning the
files as they were opened.

- Windows 10 loads a program's DLLs on loader worker threads, and the main
  thread waits for them in an `Executive` wait. Defender's file system filter
  scans each file before its open completes.
- Each scan took 50 to 120 ms in Defender's engine, but the requests waited
  in its queue for up to 5.6 seconds. Summit's main thread waited 5.6
  seconds to open `Profile.json` and a loader thread 5.5 seconds for
  `jpeg62.dll`. The network process waited 4.6 seconds for its `salt` file
  and then 4.7 seconds for `altsvc-cache.txt` before it could answer the
  browser. The browser's threads waited 15.4 seconds for scans in all, 7.1
  of them on the main thread.
- One of Defender's real-time protection threads (`MpRtp.dll`) used a whole
  vCPU from the moment Summit started until 37 seconds later. Defender
  checked Summit's unsigned files for signatures and sent cloud reports
  (`IsSignedFile`, `GetHashes(ValidateTrust)`, `spynet_report`). Windows
  servicing (`TiWorker`) deleted 1,101 files in the same minute.
- Before it started the web process, the main thread spent about a second
  on Summit's own setup with a cold disk: 460 ms preparing Windows Hello for
  Sync (`UserConsentVerifier`, `twinapi.appcore.dll` and `ncrypt.dll`), then
  the extension service and loading `WindowsCodecs.dll`.

Summit's own work before the first page was the smaller part. Most of the
time went to Defender, and some of it to creating the processes: the old
record had the first web process created at 332 ms, but `CreateProcess` only
returned on the main thread at 4,140 ms, and the network process was created
only after that.

##### A clean Windows 10 guest and Defender (19 December)

The Windows 10 guest was reinstalled from Microsoft's Windows 10 Enterprise
LTSC 2021 evaluation ISO (build 19044.1288), as downloaded from the
Evaluation Center. That image's evaluation period has already ended: it
installs, but `slmgr /dlv` reports `TIMEBASED_EVAL` with status
`Notification` (0xC004F009, grace time expired), activation fails, and the
licensing service shuts Windows down about an hour after each boot. Nothing
was done about that. Runs were kept within the hour after a boot. The
update service installed the servicing stack, the Defender platform
(4.18.26110.10) and signatures, and the .NET rollup. The September 2026
cumulative update could not finish within an hour before Windows shut down,
in two tries, and was left out. Then automatic updates, the update, search
and delivery optimization services and scheduled maintenance were turned
off.

Startup.ps1 with eight restored tabs, six launches after a restart (the
first is the cold one), 0.1.9402.1, without and with a temporary Defender
exclusion of Summit's program and profile folders and its four executables,
which was removed afterwards. Times are milliseconds from Summit's start to
the first navigation's policy request:

| Guest | Defender | Cold | Warm (5 launches) |
| --- | --- | ---: | --- |
| Windows 10, 4 vCPUs | on | 29,449 | 8,105–12,684 |
| Windows 10, 4 vCPUs | Summit excluded | 3,865 | 378–604 |
| Windows 11, 8 vCPUs | on | 4,008 | 1,149–1,675 |
| Windows 11, 8 vCPUs | Summit excluded | 2,611 | 451–594 |

On Windows 10 without the exclusion, each `CreateProcess` for the web and
the network process took four to five seconds during startup, one after the
other. The same call from a test program, for the same executable, outside
Summit's startup, returned in 10 ms, with or without handle inheritance,
from the desktop or a service session. A Defender performance recording
of a warm run counted 195 scans of Summit's files taking 12 seconds in all.
`WebKit2.dll` (1.2 s), `JavaScriptCore.dll` and `libcrypto-3-x64.dll` were
scanned once each and then served from Defender's cache. Its cloud requests
took 0.1 to 0.5 s each. Neither explains a process creation waiting five
seconds, and Defender's own log says nothing more about it. Defender is
what makes the difference, so it is reported here as Windows' part.
Signing the executables and DLLs (Authenticode) is the usual way to get
Defender to trust them. That needs a code signing certificate.

Off the main thread: an experiment that was not merged. Two test builds
created WebKit's processes on another thread, so that a slow `CreateProcess`
would not hold up the browser, and started the first page's web and network
processes before the content blocker, Since Last Visit, Sync and the
extension service. 0.1.9403.1 created the processes in parallel, 0.1.9404.1
one at a time in the order asked for. The window was ready at once, but on
Windows 11 the first navigation came later:

| Build | Windows 10, warm | Windows 11, warm |
| --- | --- | --- |
| 0.1.9402.1, on the main thread | 8,105–12,684 | 1,149–1,675 |
| 0.1.9403.1, parallel, other thread | – | 1,214–4,486 |
| 0.1.9404.1, in order, other thread | 5,541–7,357 | 5,384–6,799 |

Sampling the threads showed why. On the main thread, `CreateProcess`
returned 0.44 s after Windows 11 had created the web process. On another
thread, while the browser went on to open its window, the new process's
first thread waited 3 to 3.3 seconds to run. Created in parallel, the network process ran at once and the web
process still waited. With the Defender exclusion both builds started their
processes at once and navigated in about 0.4 seconds, so this wait is
Defender's as well. Windows 10 gained 3 to 5 seconds and Windows 11 lost 4,
so both changes were left out. The patches are kept with the #599 notes.
Where the time goes was traced afterwards (next section).

##### Where the first launch waits, traced (19 December)

The Windows Performance Toolkit of the October 2026 ADK (10.1.28000.3481,
from Microsoft's ADK download page) decodes the Windows 11 26H2 guest's
kernel events, which the 26100 toolkit could not. `xperf` recorded process,
thread, loader, context switch, ready-thread and file events, with stacks
for context switches, ready threads, file creation and process creation,
over launches of 0.1.9404.1 (the off-main-thread build) with eight restored
tabs and a new profile. Two things held up the first navigation:

- **Defender's process-creation check.** `CreateProcess` for the web
  process waited 778 ms inside the kernel, after Windows had created the
  process and before it returned: `NtCreateUserProcess` →
  `PspCallProcessNotifyRoutines` → `WdFilter.sys` → `FltSendMessage`,
  until `MsMpEng.exe` answered (`FltpFilterReply`). Meanwhile Defender read
  `Summit.exe` 21 times and ran AMSI memory scans. Until it answers, the new
  process stays "Initialized", not yet resumed: the state the sampler saw
  for 3 s in the off-main-thread builds. On the main thread the same check
  holds up the browser instead. Nothing Summit does between its calls
  changes it; with Summit excluded from Defender it is gone.
- **Creating the cookie database.** On a new profile the network process's
  main thread spent 1.4 s (1.9 s in another run) in SQLite
  `FlushFileBuffers` on `Cookies.sqlite`, its WAL and its journal, while the
  web process and the browser waited for it. `CookieJarDB` sets
  `synchronous=NORMAL` only after creating its tables, indexes and schema
  version, so each of those statements commits with a flush. This happens
  once per profile.

A run with the test server stopped also waited 2.2 s for a refused TCP
connection (Windows retries a refused connect before failing it); that was
the test's fault and those runs were not used.

Setting `synchronous=NORMAL` right after opening the cookie database cuts
a new database's flushes from 11 to 6 (strace on Linux, same statements;
the rest come from creating the WAL file and the auto-vacuum `VACUUM`), and
an existing one no longer flushes when it removes the last session's
cookies. It was tried as 0.1.9405.1 (main plus that change, built locally)
against main's CI build 0.1.154.1 (dd8d7fc2). Startup.ps1 ran with eight
restored tabs, six launches each, the first with a new profile. The two
builds alternated in one guest session without restarts (A/B/A or B/A/B,
three runs each, leaving out the first run after each install).
Milliseconds to the first navigation's policy request:

| Guest | Defender | New profile, 0.1.154.1 | New profile, with the change | Warm, both (typical) |
| --- | --- | --- | --- | --- |
| Windows 10 | Summit excluded | 713–730 | 505–599 | 0.35–0.65 s |
| Windows 11 | Summit excluded | 712–886 | 678–802 | 0.4–0.8 s |
| Windows 10 | on | 5,776–9,368 | 5,769–7,097 | 7.1–8.1 s |
| Windows 11 | on | 1,412–7,593 | 1,859–2,150 | 1.0–2.0 s |

Only Windows 10 with Summit excluded was clearly faster, by about 170 ms on
a new profile. On Windows 11 the difference was within the noise, and with
Defender on, both guests varied by seconds between launches and drifted
during a session (Windows 11's warm launches went from 1.7 to 1.1 s in one
run of the comparison). The 1.4 to 1.9 s of flushing in the traces did not
show up as a difference of that size. As the change did not make both
versions measurably faster, it was not merged. The patch is kept with the
#599 notes.

What remains is Defender's: with Summit excluded the warm launches navigate
in about half a second on both guests. Defender trusts signed programs
from reputable publishers; Authenticode signing of Summit's executables
and DLLs is the usual way to make its checks cheaper, and whether it
removes the process-creation wait can only be measured with a certificate
(#602).

#### Display scaling

When testing display scaling, leave a normal window near the bottom
right of the desktop. Switch between 100% and 125% in Windows Display
settings and restore the session. Check that the window controls and
the bottom of the page are accessible. Repeat in F11 mode. The viewport
should fill the screen at each scale, and a click on a button near the
edge of the page should still reach that button.

To resize a native window during playback, maximize Summit, reset page
zoom and open `?run=narrow&play=file&resize=1`. While the clip plays,
press Win+Down to restore a smaller window. Let it play there for a
second and press Win+Up to maximize it again. Repeat with `play=hevc`
and a different run name.
The probe records the viewport, video box and media timestamp on the
first video frame at each new size. The checker requires playback to
advance at the narrower size and again at the original size.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl narrow --play file --resize
```

For the physical display check, keep page zoom at 100% and use a fresh
run name for each clip with `&resize=1`. Move the playing window from a
100% screen to a 125% screen and back. Leave it on each screen until the
picture advances. The probe records the device pixel ratio on video frame
callbacks even when the CSS viewport stays the same.

```sh
python3 tests/windows/results.py /tmp/summit-results.jsonl monitors --play file --scales 100 125 100
```

For a single 125% display use `--scales 125`. Add `--resize` only when
also testing narrowing and restoring the window. Record audio sync and
the Video Decode counter separately.

For #1342, start the test profile with an empty tab and keep it open.
Use the PID of that Summit window's main process. In a separate Windows
PowerShell window, start the sampler, wait for three samples, play the
clip, then close just the video tab and collect at least three more.
Save the probe JSONL, the decoder name from the player trace, display
inventory, times of the moves and tab close, and audible sync observations
with the CSV. Record the test profile's PID separately from any other
Summit session.

```powershell
.\tests\windows\VideoDecode.ps1 -BrowserId $testBrowser.Id -Seconds 30 |
    Export-Csv -NoTypeInformation -Path monitors-file.csv
```

The counter path uses English Windows names. The interval is approximately
one second plus query time. The sampler checks for new child processes and
engines each time. Compare the same adapter and engine over time. Status
0 or 1 with a numeric value is a reading. A missing instance or unavailable
sample cannot establish zero utilisation. In a standalone control, starting
a D3D11VA decoder under an already sampled process produced 23.8–26.0%
on one decode engine. Its counters disappeared when the decoder exited.
The browser tab-close test still needs a physical two-display session.

#### Display adapters and decoder selection

Copy **DecoderBench.exe** from `$SUMMIT_WINDOWS_ROOT/app` to a test directory
with the staged DLLs and clips. Run it in the interactive desktop session
that will run Summit. In PowerShell, record the display driver and the
adapters visible to the decoder.

```powershell
Get-CimInstance Win32_VideoController | Format-List Name,DriverVersion,VideoModeDescription
.\DecoderBench.exe --adapters
```

Find the adapter with an attached output for the test window. Check its
resolution and scale against Windows Display settings. The tool measures
the [DPI of a hidden window](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getdpiforwindow)
on each attached output. It lists software and
headless adapters too. Where D3D11 video is available, it checks H.264,
HEVC Main and Main 10, VP9 profile 0 and AV1 profile 0 at 1920×1080
and 3840×2160. A positive configuration count means the driver advertises
that combination. Verify the decoder with a clip at the target resolution
and bit depth.

Use a fresh PowerShell session with `SUMMIT_VIDEO_DECODER` unset. Test
the same file in each mode, including the reopen after the first pass.

```powershell
foreach ($clip in 'h264.mp4', 'hevc.mp4') {
    .\DecoderBench.exe $clip --repeat
    .\DecoderBench.exe $clip D3D11VA --repeat
    .\DecoderBench.exe $clip software --repeat
}
```

The first command uses automatic adapter selection. `--repeat` reopens
the decoder on the same device as a seek would. A forced backend test
exits with code 8 if the frame comes from a different decoder. Check the
reported backend, frame count and sampled RGB sum on each pass. Repeat with
a clip the adapter cannot decode and verify automatic fallback.
Throughput and process CPU time cover decoding, GPU readback, conversion
to BGRA and pixel sampling.
Time to first frame also includes decoder and device initialization.
These measurements exclude network, page layout and painting. For a
meaningful comparison use the same clip and machine and repeat both tests.
The browser itself can also be tested with the GPU detached.

##### Virtual display checks (#604)

The Windows 10 and 11 x64 guests ran separately with a 1280×800
Microsoft Basic Display Adapter. Windows 10 build 19044 used four
virtual CPUs and driver 10.0.19041.868. Windows 11 build 26300 used
eight virtual CPUs and driver 10.0.26100.1.
DXGI listed the Microsoft Basic Render Driver (1414:008c) with one
attached output and a second software adapter without an output.
Neither provided a D3D11 video device. The P4 was detached for these
tests. See [#600](#video-under-load-600) for the separate NVDEC trials.

The decoder benchmark read the same 1080p H.264 (60 fps) and HEVC Main
(30 fps) files as the page. Automatic selection used software. The
frame counts and sampled RGB sums agreed with explicit software decoding
on both passes, including a 90-frame 640×360 AV1 control. Forcing
D3D11VA returned 8 on each clip. The pairs below give the first pass
and the reopen, in that order.

| Windows | Clip | Frames | RGB sum | Auto first frame (ms) | Software first frame (ms) | Auto CPU (s) | Software CPU (s) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | H.264 | 360 | 285861987 | 53.6 / 17.3 | 34.2 / 18.0 | 3.141 / 2.766 | 3.312 / 2.703 |
| 10 | HEVC | 150 | 118774619 | 62.6 / 21.8 | 38.7 / 20.4 | 1.391 / 1.281 | 1.422 / 1.328 |
| 11 | H.264 | 360 | 285861987 | 884.3 / 26.2 | 28.3 / 27.0 | 4.094 / 3.516 | 3.109 / 3.406 |
| 11 | HEVC | 150 | 118774619 | 118.8 / 23.1 | 41.7 / 41.2 | 1.500 / 1.281 | 1.703 / 1.562 |

On Windows 11 the first automatic H.264 open took 884 ms just after
boot. Repeating the suite after the playback tests took 118 ms to the
first frame and 34 ms on reopen. Both runs fell back to software.
The timing varied enough that the initial delay needs more samples.

The browser used the 0.1.96.1 shell and the engine from a67b43ba in a
fresh profile for each test. With browser zoom reset, the Windows
100% and 125% settings gave 1280×800 and 1024×640 CSS pixels in
full screen. The table reports dropped frames out of 360 for H.264
and 150 for HEVC. Each maximum is the longest video callback gap
for either clip. There was one run per cell. Background tasks varied.

| Windows | Scale | Window H.264 | Window HEVC | Max (ms) | Full screen H.264 | Full screen HEVC | Max (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | 100% | 57 | 23 | 127 | 110 | 6 | 396 |
| 10 | 125% | 5 | 2 | 108 | 21 | 5 | 199 |
| 11 | 100% | 7 | 0 | 96 | 26 | 0 | 250 |
| 11 | 125% | 0 | 0 | 93 | 90 | 0 | 147 |

All 16 clips finished. Four exceeded 10% dropped frames. The longest
video or animation callback gap was 396 ms. The eight full-screen
captures contained the six color bars in a centered 1280×720 picture.
The F11 fill, cover and contain comparisons matched at both scales.

Each completed canvas test checked 49 reads of a 1728×972 picture.
The first Windows 10 attempt at 125% timed out on the seek after nine
reads. H.264 then failed to start and HEVC played to the end. A separate
connection to the guest also timed out. Both retries passed the canvas
and clip seek checks. We could not isolate the cause of the first stall.
The separate window resize check observed advancing video timestamps
at the smaller size and on return to the original size for both clips
on each system and scale. In these resize runs H.264 lost 69 and 46
frames on Windows 10 at 100% and 125% respectively. On Windows 11 it
lost 4 and 8. HEVC lost 2 and 8 on Windows 10 and none on Windows 11.

The [Media Source output check](#media-source-tests-603) showed all
eight box states and seven pitch changes in each of eight trials,
including four where the page appended the audio again. We sampled
the screen about every 180 ms, then checked the corresponding part
of the virtual audio recording with 160 ms Hann windows. The median
pitch change relative to the midpoint between neighboring screen
samples ranged from 59 ms early to 69 ms late across trials.
This coarse check can reveal missing or badly displaced notes.
It cannot establish precise audio sync.

##### The Tesla P4 as a WDDM adapter (#604)

These results come from a virtual machine. The guest has a P4 in WDDM
mode and no physical display. They exercise D3D11VA decoding on a real
D3D11 device, but not presentation on a monitor.

A separate Windows 11 build 26100 guest had eight virtual CPUs, 8 GB of
memory and the P4 passed through, with NVIDIA driver 582.99.
`nvidia-smi -fdm 0` answered "Not Supported" with this data-center
driver. On the P4's display adapter class key we set `AdapterType` from 2
to 1 and `FeatureScore` from 207 to 209, and added
`GridLicensedFeatures` = 7. After a restart, `nvidia-smi` reported WDDM.
We restored the three values and TCC mode after the tests.

`DecoderBench --adapters` listed the P4 first, with 22 D3D11 decoder
profiles and an attached 1280×800 output at 100% but no monitor. The
Microsoft Basic Render Driver had the virtual display's own output.
H.264, HEVC Main, HEVC Main 10 and VP9 profile 0 had configurations at
1920×1080 and 3840×2160. The AV1 format query failed, as Pascal has no
AV1 decoder. Each pair below gives the first pass and the reopen.
Automatic selection chose D3D11VA for every H.264 and HEVC clip. The
D3D11VA columns give these automatic runs. Forced D3D11VA decoded
within 10% of their frame rates.

| Clip | Frames | D3D11VA fps | Software fps | D3D11VA CPU (s) | Software CPU (s) | D3D11VA first frame (ms) | Readback (ms/frame) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| H.264 1080p60 | 360 | 127 / 131 | 301 / 322 | 2.72 / 2.72 | 4.06 / 3.94 | 672 / 40 | 6.7 |
| HEVC 1080p30 | 150 | 160 / 168 | 271 / 272 | 0.91 / 0.91 | 1.88 / 1.92 | 1130 / 39 | 4.8 |
| H.264 2160p60 (`h264-4k.mp4`) | 180 | 37 / 38 | 122 / 118 | 4.78 / 4.63 | 5.17 / 5.58 | 536 / 89 | 24.7 |
| H.264 2160p60 (`high-4k.mp4`) | 180 | 39 / 41 | 77 / 84 | 4.61 / 4.38 | 8.34 / 7.34 | 635 / 102 | 23.5 |
| HEVC Main 10 2160p30 | 90 | 34 / 37 | 60 / 62 | 2.56 / 2.41 | 5.38 / 5.17 | 459 / 103 | 26.4 |
| AV1 640×360 (automatic: software) | 90 | — | 703 / 598 | — | 0.41 / 0.31 | — | 0.2 |

In the first four rows the frame counts and sampled RGB sums were
identical for D3D11VA and software. For HEVC Main 10 they differed by
0.04% (283131786 and 283238115). The D3D11VA path converts from P010
and the software path from planar 10-bit, so we expect different
rounding. The pictures have not been compared pixel by pixel. Forcing
D3D11VA on AV1 exited with 8, and automatic selection fell back to
libdav1d with the same sum as software. The readback column
covers copying each decoded picture from the GPU and converting it.
On this VM the copy limits D3D11VA to 34 to 41 fps at 4K, below the
clips' 60 fps for H.264. Hardware decoding used less CPU time than
software for every H.264 and HEVC clip. In the guest, `nvidia-smi dmon -s u` showed
the decoder at 38 to 45% during forced D3D11VA runs and 0% before and
after.

Summit 0.1.9003.1 played the probe page in a fresh profile for each run,
at 100% scale in a 1136×593 CSS pixel view. We ran each test once.
During the runs the host's load average was about 16 from an engine build and
three other guests. The table gives dropped frames and the longest video callback gap.

| Clip | D3D11VA (automatic) | Software (`SUMMIT_VIDEO_DECODER=software`) |
| --- | --- | --- |
| H.264 1080p60 | 117 of 360, 263 ms | 88 of 360, 125 ms |
| HEVC 1080p30 | 18 of 150, 239 ms | 12 of 150, 147 ms |
| H.264 2160p60 | 117 of 180, 171 ms | 139 of 180, 500 ms |
| HEVC Main 10 2160p30 | 27 of 90, 147 ms | 70 of 90, 1180 ms |
| AV1 640×360 (software in both) | 11 of 90 | 13 of 90 |

The decoder ran at 11 to 19% during H.264 1080p playback, 3 to 8% for
HEVC and 17 to 42% at 4K. It returned to 0% when each clip ended.
Every clip finished with its color check passing. At 1080p both paths
dropped many frames. Animation frames had a 35 ms median interval with
either decoder, so the page was limited by the loaded guest rather than
the decoder. At 4K the hardware path dropped fewer frames and had much
shorter gaps. Repeat both comparisons on an idle host before drawing
conclusions about 1080p.

##### Physical Intel UHD display at 4K (#604)

The [desktop runs reported in #604](https://github.com/airos-works/summit/issues/604#issuecomment-8067924136)
used the CI engine from a308dad12, a test-profile application from the
same revision and 100% scaling. Three trials per setting ran in random
order. The switch controlled presentation. These trials did not force
a particular decoder.

| Full-screen playback | Frames dropped with the change off | With it on |
| --- | ---: | ---: |
| 2160p60, 720 frames | 311, 303, 301 | 40, 29, 42 |
| 1080p60, 360 frames | 139, 103, 101 | 19, 19, 19 |

In a window the corresponding 1080p60 counts were 29, 16, 24 and 15, 6, 4.
The HEVC 1080p30 clip played all 150 frames in a window both ways.

**Decoder tests on 28 December.** Windows 10, Intel UHD 8086:46d1,
driver 31.0.101.4502, one attached 3840×2160 output at 192 DPI (200%).
At both 1080p and 2160p the driver offered nine H.264 configurations,
six each for HEVC Main and Main 10, and five each for VP9 and AV1 profile 0.
DecoderBench ran on the interactive desktop with the 0.1.761.1 DLLs.

Each cell gives **automatic / forced D3D11VA / software** for the first
pass of one run with `--repeat`. Automatic selected D3D11VA for these four
clips. All three modes decoded every frame on both passes.

| Clip | Frames | Frames/s | Process CPU (s) | First frame (ms) |
| --- | ---: | --- | --- | --- |
| H.264 1080p60 | 360 | 71.5 / 69.6 / 419.0 | 2.156 / 2.781 / 2.891 | 98.5 / 164.5 / 17.4 |
| HEVC 1080p30 | 150 | 64.6 / 87.0 / 406.9 | 0.641 / 0.625 / 1.234 | 155.6 / 86.8 / 19.7 |
| H.264 2160p60 | 180 | 25.3 / 24.2 / 104.8 | 2.078 / 2.172 / 5.562 | 720.1 / 675.0 / 60.5 |
| HEVC Main 10 2160p30 | 90 | 31.1 / 30.3 / 71.6 | 1.031 / 1.109 / 4.609 | 236.8 / 220.4 / 100.5 |

Sampled RGB sums matched across all passes and modes for the first
three clips (285861987, 118776189, 570095576). Main 10 gave 283131786
on the GPU and 283238115 in software, as on the P4. The 640×360 AV1
clip fell back to libdav1d (90 frames, sum 7221481 on both passes).
Forcing D3D11VA there returned 8 despite the advertised profiles at
larger sizes.

Readback and conversion alone took 35.7 ms per automatic 4K H.264
frame. That exceeds the 16.7 ms budget for 60 Hz. During a separate
forced run the Video Decode counter rose from 0 to 23–25% and read
0% in all three one-second samples after exit. One sample at process
teardown was invalid. This measures the standalone decoder. Browser
frame loss, seeking, canvas reads, resizing, sound sync, activity after
closing the video and 125% and multiple-display presentation still need
a browser session on the physical output.

##### Full-size D3D11VA readback (#1343)

On 29 December the same physical Intel UHD 8086:46d1 (31.0.101.4502,
3840×2160 at 200%) ran the 180-frame H.264 2160p60 clip twice per mode.
Full-size NV12 conversion now reads a CPU-readable D3D11 staging texture
directly into the BGRA image. This saves an intermediate copy of both
planes. The first automatic pass used 411,788 KiB private working set
versus 423,256 KiB before. Reduced paint that keeps the original planes,
P010 and the composited video path keep their existing handling.

| DecoderBench, first / reopen | Readback + conversion (ms/frame) | Frames/s | CPU (s) | First frame (ms) |
| --- | ---: | ---: | ---: | ---: |
| Automatic before | 35.2 / 34.7 | 27.5 / 27.9 | 1.859 / 1.703 | 238 / 127 |
| Automatic after | 35.2 / 33.6 | 27.6 / 28.9 | 1.719 / 1.656 | 155 / 92 |
| Forced D3D11VA before | 34.8 / 32.5 | 27.9 / 29.7 | 1.938 / 1.656 | 175 / 132 |
| Forced D3D11VA after | 31.9 / 32.0 | 30.3 / 30.3 | 1.656 / 1.672 | 153 / 92 |
| Software before | 9.3 / 8.9 | 96.6 / 104.5 | 5.562 / 5.547 | 69 / 56 |
| Software after | 9.0 / 9.0 | 104.3 / 104.0 | 5.547 / 5.734 | 58 / 58 |

Automatic selected D3D11VA. All passes gave 570095576. In the four direct
passes submission averaged 0.009–0.010 ms/frame, blocking `Map` 22.5–25.3 ms
and libyuv 8.9–9.9 ms. For a separate diagnostic build, bracket
`CopySubresourceRegion` with D3D11 timestamp queries inside one disjoint
query per frame. Read them after unmapping, discarding disjoint samples.
All 180 samples per pass were valid. GPU intervals averaged 15.17 / 14.83 ms
automatic and 14.19 / 15.61 ms forced, within CPU waits of 24.26 / 23.65
and 22.72 / 24.92 ms respectively. The wait includes the transfer and
queued work such as decoding. Adding the GPU interval again double counts it.
An earlier direct run gave 30.1 / 33.7 ms automatic and 33.9 / 34.5 ms
forced overall. The timing varies and still exceeds 16.7 ms.

Run `DecoderBench.exe clip.mp4 D3D11VA --verify --repeat` separately
from timing. It compares every BGRA byte with the retained-plane path
from the same decoded surface. Both passes matched on H.264 2160p and
1080p, HEVC 1080p and HEVC Main 10 2160p (1,380 direct NV12 frames
and 180 Main 10 controls). The earlier Main 10 GPU/software checksum
difference and AV1 software fallback reproduced. Forced AV1 returned 8.

The player translation unit compiled. These numbers cover DecoderBench
only. Reopening the decoder does not exercise browser seeking. Browser
startup, CPU, displayed drops, canvas, seek and A/V sync still need a
physical test-profile run. On this visit only one output was attached,
there was no audio output and an existing Summit session was left running.

##### Other decoder and scaling benchmarks

To compare automatic selection with a forced device for a small clip,
generate a six-second preview and run each command in a new process.

```powershell
ffmpeg -f lavfi -i testsrc2=size=320x240:rate=30 -t 6 -an -pix_fmt yuv420p -threads 4 -g 30 -c:v libx264 -preset veryfast -crf 20 -movflags +faststart preview.mp4
.\DecoderBench.exe preview.mp4 --repeat
.\DecoderBench.exe preview.mp4 NVDEC --repeat
```

On the Windows 11 guest with the Tesla P4, automatic selection reached
the first frame in 3.5 ms with a private working set of 4,360 KiB.
NVDEC took 333 ms and 119,144 KiB on its first pass. Both decoded all
180 frames with the same sampled RGB sum. The cost of opening a
device varies with the GPU and driver.

To include scaling, specify the display width and height. Use a width
of at least two pixels and a size smaller than the frame in both dimensions.
The worker also handles odd widths, such as a 475×267 video in a
resized window. If a sample rounds to the last source pixel and needs
edge clamping, the browser falls back to Skia. On an
SSSE3 machine, compare full conversion followed by scaling (`--eager`)
to the worker's reduced paint (`--paint`). The latter requires a
supported 4:2:0 layout. The sampled RGB sums should match. Neither
measurement includes the window compositor.

```powershell
.\DecoderBench.exe high-4k.mp4 NVDEC --eager 1920 1080 --repeat
.\DecoderBench.exe high-4k.mp4 NVDEC --paint 1920 1080 --repeat
```

On the Windows 11 guest with the Tesla P4, the two commands produced
the same sampled RGB sum. Across four passes each, including device
reuse, the full conversion averaged 60.7 frames/s and 2.75 seconds
of process CPU time per clip. The reduced paint averaged 100.8 frames/s
and 1.53 CPU seconds. Private working set fell from 280 to 229 MiB.
This measures the decoder and conversion in isolation on a shared host.

Each run times the same private working set query that WebKit uses for
periodic memory pressure checks. This is a separate measurement with the
device still open. On the Tesla P4, scanning committed pages in a Windows
11 VM took 864–972 ms per query with NVDEC active. Windows can report the
private working set directly on newer systems. On older systems Summit
counts resident pages without scanning the device's address space.

For a local reference, we ran the 360-frame 1080p60 `h264.mp4` fixture with
`--repeat` on an eight-vCPU Windows 11 guest (Xeon E5-2680 v4 host, Tesla P4
in TCC mode, driver 582.99). Both decoders returned the same sampled RGB sum.

| Decoder | First frame, initial / repeat | Frames/s, initial / repeat | Process CPU seconds, initial / repeat |
| --- | ---: | ---: | ---: |
| NVDEC | 344 / 71 ms | 329 / 366 | 0.77 / 0.80 |
| Software | 38 / 35 ms | 312 / 291 | 3.92 / 4.38 |

Here, NVDEC saved about 81% of the CPU time over both passes. Starting
the device cost about 300 ms on the first frame. Use the playback tests
above to measure what reaches the screen under a given workload.

For software H.264 and HEVC at 1920×1080 pixels or more, Summit can use
four frame threads on a four-core PC. Smaller frames keep the lower
thread count to limit the extra frame buffers. On the four-vCPU Windows
10 guest with AVX2, FMA and BMI2 disabled, we measured the following
medians over four runs of each three-second fixture in DecoderBench.
The sampled RGB sums matched with both thread counts.

| 4K fixture | Threads | Frames/s | Process CPU seconds | Private working set |
| --- | ---: | ---: | ---: | ---: |
| H.264 | 2 | 48.7 | 7.08 | 155 MiB |
| H.264 | 4 | 107.3 | 6.05 | 217 MiB |
| 10-bit HEVC | 2 | 31.2 | 5.51 | 253 MiB |
| 10-bit HEVC | 4 | 67.9 | 4.91 | 336 MiB |

**ScaleTests.exe** checks the video worker's output against the bundled
Skia implementation, byte for byte. It compares the reduced paint with
a full conversion for five 4:2:0 layouts, including odd dimensions and
negative strides. It also checks fallback for CPUs
without SSSE3, unsupported sizes and short buffers. Run
`ScaleTests.exe --bench` to time the scaling step separately from
decoding and drawing. The test alternates the order of the two paths
and reports the median of seven batches of twelve frames.

| QEMU guest | Frame conversion | Skia | Video worker |
| --- | --- | ---: | ---: |
| Windows 11 | 1080p to 720p | 5.17 ms | 0.73 ms |
| Windows 11 | 2160p to 1080p | 12.12 ms | 4.61 ms |
| Windows 10, AVX2, FMA and BMI2 disabled | 1080p to 720p | 16.97 ms | 0.82 ms |
| Windows 10, AVX2, FMA and BMI2 disabled | 2160p to 1080p | 39.27 ms | 4.85 ms |

These are sample timings on a shared build host. The normal CI test
checks pixel equality without setting a timing threshold.

**RunLoopTests.exe** checks the Windows event loop against the installed
JavaScriptCore DLL. It moves a timer deadline after delivery has been
queued, then reschedules it 20,000 times. It also fills the test thread's
message queue and verifies that a task and timer submitted from another
thread each run exactly once after the backlog drains. A final check
wakes a sleeping event loop with a new, earlier deadline.

The WebKit main thread uses the same event loop for page timers. For
waits under 15 ms the loop can sleep on a reusable high-resolution timer
or wake on Windows messages. If Windows cannot provide that timer, it
waits for messages with a timeout of at least 1 ms. The browser keeps
the existing 300 ms grace period for releasing the 1 ms timer resolution
used by short waits.

On both launches, `startup.html` schedules timers inside other timer
callbacks until the browser applies its nesting delay. It then requests
two 1 ms timers per callback, first directly and then from a microtask.
The microtask starts a fresh chain. At least once in 12 attempts its
timer must run first. CI records the median delay without requiring
the host to meet a fixed latency target.

**UpdateTests.exe** and **SignatureTests.exe** exercise the shared release
logic on Windows. **HistoryTests.exe** checks filtering and pagination
with 122,000 visits. **ProfileTests.exe** checks Unicode paths, atomic file
replacement and profile recovery. **TrustTests.exe** takes HTTPS URLs and
expects a valid certificate chain unless the argument starts with `!`.
Run **CompactHeapTests.exe** in a separate process per layout. It fills
the reservation from each end and checks Windows' initial and final
commit charge, including space reused for alignment.

```powershell
0..3 | ForEach-Object {
    .\CompactHeapTests.exe $_
    if ($LASTEXITCODE) { throw "Compact heap layout $_ failed" }
}
```

To measure memory use, run each context in a fresh process with the same
set of DLLs. The JavaScript test also runs four checked iterations of a
sort and allocation workload.

```powershell
.\ContextBench.exe webkit
.\ContextBench.exe jsc
```

In Windows 11 QEMU tests with the same harness before and after the
compact heap change, private commit at WebKit context creation fell from
193,428 to 61,760 KiB. At JavaScript context creation it fell from 205,232 to
74,192 KiB. Resident working sets stayed within 1 MiB of the earlier values
(about 39 MiB and 43 MiB respectively). These are single-process startup
measurements. A loaded browser has several processes and also allocates
memory for page content, graphics and decoded media.

The ICU data DLL contains about 30 MiB of constant locale data. Marking
its data section read-only avoids a private commitment for this table
in each process. To isolate that change, we ran the same browser from
the same folder in QEMU, replacing only `icudt77.dll`. The two copies of
the locale table had identical SHA-256 hashes. These are medians in MiB
from three runs of the eight-tab test above, with ten processes per run.

| Guest | Private commit before | Private commit after | Summed working sets before | Summed working sets after |
| --- | ---: | ---: | ---: | ---: |
| Windows 10 | 1,175 | 861 | 783 | 783 |
| Windows 11 | 1,195 | 892 | 819 | 819 |

The benefit is a lower charge against the system commit limit. The
physical working sets barely changed.

## Off-the-record visits (#902)

A site that people may need to hide from someone with access to their computer
is not shown at once: the tab asks **Visit Off the Record**, **Visit
Normally** or **Go Back**, before anything is sent to the site. **Reload Off
the Record** in the tab's and the page's menu does it for any site. The visit
is one tab, with what it opens on that site, in a session in memory; a mask in
the address field names the site and ends the visit. Nothing of it reaches
History, suggestions, the session, closed tabs, Undo, icons, zoom, passwords,
sync, extensions, or saved answers. docs/off-the-record.md has the rules.
