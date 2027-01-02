# Comparing Summit for Mac with air/OS

The Mac app is a development build. Use the [Apple build and testing
instructions](apple.md) for the engine requirements and packaging steps.
This checklist tracks visible behavior. Sharing a profile setting or a
C++ implementation does not by itself establish that a Mac user can use it.

## Tabs and windows

The reference is the air/OS window in `src/ui/BrowserWindow.cpp` and its
companion files. See [the desktop interface](browser-ui.md),
[tiling](tab-tiling.md), [groups and links](tabs-and-links.md) and
[unloading](tab-discarding.md).

| air/OS behavior | Mac implementation | Remaining checks or differences |
| --- | --- | --- |
| Horizontal and vertical strips | **View → Vertical Tabs** (⌘⌥V). Drag the sidebar divider or use **Collapse Sidebar** (⌘⌥B). Settings can put the address field in the expanded sidebar. | Check pointer resizing, keyboard focus, narrow windows and multiple displays. Compare hover expansion, icon and badge behavior. |
| Compact and Focus modes | **View → Compact Mode** (⇧⌥⌘S) reveals the top and side separately. **Focus Mode** (⇧⌘F) keeps the sidebar hidden. ⌘L follows the address field. Both modes persist in each restored window. Background links show a brief notice when tabs are hidden. | macOS keeps its title bar and system menu. Compare pointer behavior across displays, keyboard pane cycling and notices when opening an entire folder. |
| Opening links | ⌘-click opens links in the background beside the opener in click order. Add Shift to select the new page. Settings can put a new blank tab next to the current tab and return to the opening tab on close. | Compare physical middle-click, link previews, pop-up sizing, cross-site routing and pin boundaries. |
| Switching to an open page | **Settings → Switch to an open page** defaults to Off. Choose the current window or any ordinary window in this profile. Try a primary click on a link that opens a new tab and a web address from another app. | Compare links inside frames and minimized windows. A destination in another container follows its routing rule. |
| Tab selection | Control-Tab and Control-Shift-Tab cycle through shown tabs. ⌘1 to ⌘8 select by number and ⌘9 selects the last. Search in the address field to switch to an open tab. | Check shortcut dispatch while typing in a web page. |
| Tab cards | Hover or choose **Show Tab Details**. Hold Control-Tab for a switcher with optional most-recently-used order. In-memory previews exclude private and visible pages. The details card shows a web process's footprint when available. | Check the shared-process count with multiple windows. Mute Tab silences the entire WebKit page. Verify pointer transitions between tabs and cards, and keyboard focus. |
| Names, icons and groups | Use **Tabs → Rename Tab and Change Icon** or **Add Tab to Group**. Group headers collapse, retain the selection, and offer color, name, nesting, sorting, ungroup and close actions. Drag a tab onto a header to add it. Drag a whole group to reorder, nest or move it to another window. | Compare pointer targets in both strip orientations and close/reopen of whole groups. |
| Finding a tab inside a group | Hover a folded header or choose **List Tabs in Group**. Filter by words in a title or address and press Return to switch. Subgroups keep their folded state. | Compare pointer transitions, VoiceOver and moving between windows. Pin folders still use the separate pinned list. |
| Cleanup and undo | **Tabs → Tidy Tabs** uses the shared website and title rules. Undo and redo cover tab names, icons, grouping, sorting and tiling changes. A 20-second Undo notice reopens a regular group or batch. Reopen Closed Tab is separate. | Compare undo of pins, multiple changes and redo of close operations with `BrowserWindowTabChanges.cpp`. |
| Two or four pages | **Window → Tiling → Tile With** adds a page. **Tile Four Tabs** makes a grid of four consecutive tabs. On a group header choose **Tile Group** for its first four members. Switch between grid, stacked and side by side. | Core tests cover up to sixteen pages. Four is the largest live layout in the automated Mac test. |
| Split entries and custom arrangements | Adjacent tiles in one group share a strip entry. Drag onto the center of another tab to join, or to its leading or trailing quarter to reorder. Drop on a page edge to split there. Drag the gap to resize. | Verify actual pointer targets, edge preview, pinned tabs, nested groups and full-screen transitions. The preview and drop share the air/OS relative edge calculation. |
| Focus, follower and restoration | Click a pane or press ⌘⌥[ or ⌘⌥]. **Follower Mode** routes ordinary link clicks to the next pane. Regular sessions save groups, splits, proportions and the leader and follower. | Verify modifier keys, fragments and download links. Right-click a link to open it in a tiled tab or create or reuse a follower. Compare a full layout and links with custom site menus. |
| Spaces, windows and pins | Separate windows, named spaces, container routing, persistent pins, favorites and pin folders. Pinned pages have three close policies and per-site unread badges. | Compare unused pins across windows, nested folders and pin visibility when switching spaces. |
| Moving and merging windows | Move a live tab via **Window**, its context menu, or a drop on another window's tab strip. Merge windows showing the same browsing mode. Private windows keep new tabs private. | A merge moves all tabs of the matching mode into the current space. Source splits dissolve. Check mixed windows, full screen, download pause and resume, and closed-window restoration. Cross-profile moves remain open. |
| Small windows | **File → New Small Window** (⌘⌥N), **Open in Small Window**, **Open in Main Window** and the pin in the address bar. | Compare Spaces, full screen, other apps, placement and file panels across displays. |
| Task Manager | **Window → Task Manager** (Shift-Escape) lists the browser, WebKit processes and unloaded tabs across windows. Double-click a row to show the first tab. Reload, Unload and End Process act on the selected row. | Compare non-tab workers, extension pages and recovery of shared network and graphics processes. |
| Background power warnings | The shared two-minute rule and two-hour quiet period apply across Mac windows. The notice offers Keep Running, Always for This Site and Unload. | Exercise sustained activity on battery, minimized windows, sites with workers and media capture. |
| Memory use | **Settings → Memory Saver** uses shared limits and keep-awake sites. Group and tab menus unload idle pages. Reselecting a tab restores its in-memory WebKit history when available. | Check sustained real pressure, screen sharing, wake locks, open inspectors, fields inside frames and pages with application-specific drafts. GPU and networking processes are outside the footprint total. Compare automatic freezing separately. |

### Spaces

Compare [Apple space controls](apple.md#spaces-on-mac-iphone-and-ipad)
with [air/OS](spaces.md). Move a grouped split pane with a half-completed
form to a new space with a separate container. Undo and redo the move.
Check the draft, Back list and group, then check that a fresh tab uses
the new container. Switch back after opening a background tab and a
private tab. Neither should displace the last selected regular tab.

Check one switch per sideways trackpad swipe, vertical scrolling, the
footer in a narrow sidebar, VoiceOver and a three-color theme in both
appearances. Increase Contrast should hide the gradient. See [container behavior](apple.md#containers-on-apple).

Create a space with a separate store and sign in to a test site. Open a
second space from that tab. Verify both share a sign-in. Set the first
space to Default, then reopen a grouped pane in a temporary container.
Check that the split and group survive while the Back list and sign-in
are empty. Close and reopen within two minutes, then test expiry and
session restore. Check the same operations on a background tab, a pin
and a link in another frame. Enable **Separate History** on the store
used by both spaces. Check suggestions and frequent sites in each window
and after relaunch. Try clearing only that history. Test cancelling a
merge, then merging and deleting with different test sites. Compare
standalone container management and per-container proxies with air/OS.

### Small windows and links

Compare [the air/OS small window](browser-windows.md#the-small-window-716-airos)
and `BrowserWindow::OpenLinkInTiledTab`. Press ⌘⌥N to open a small window
with its address field focused. The toolbar pin applies to this window.
**Settings → Keep small windows above other windows** sets the default for
new ones. When pinned, the window joins all macOS Spaces. The window
temporarily lowers for Summit panels. Check switching to another app and
back with a panel open.

Use **File → Open in Small Window** to open a copy of the active address.
Type a draft there and press ⌘⌥N again. **Open in Main Window** moves
the live page into a regular tab in a window in the same browsing mode.
Check the draft and Back. A link asking for a new window stays small.
⌘-click opens a tab in the main window. Small windows stay out of merges,
external link destinations and saved sessions.

Right-click a web link, including one inside a frame. Choose **Open Link
in Tiled Follower Tab**. The originating page should stay selected.
Right-click another link there and choose **Open Link in Follower Tile**.
The same second pane should navigate. **Open Link in Tiled Tab** creates
a split without assigning a follower. Small windows omit the tiling commands.
Private links keep their browsing mode. The Mac gets the link and link
policy from the bundled WebKit menu delegate. Check extensions' menu
actions, download links and custom site menus separately.

### Tab context menu

The reference for a right-click is `BrowserWindow::ShowTabMenu`.
On Mac see `TabActions`, `TabBatchMenu`, `TabGroupMenu`, `MoveTabActions` and `TilingMenu`.
Check the menu on a background tab as well as the selected one. The page
affected should be the one under the pointer.

| air/OS action | Mac status |
| --- | --- |
| Duplicate, pin, favorite, rename, icon and tab details | Duplicate opens the address beside the original tab or split, with the same space, container and privacy mode. It starts a new back history. **Separate from Pin** keeps the live view and back list. **Use Current Page as Pin** retains the folder and custom name. **Edit Pin** changes the saved address and title. Compare link previews and concurrent edits across windows. |
| Group, move between windows or spaces and tile | Available, including Reopen in Container and temporary tabs. Check behavior across windows and after a restart. |
| Reload, copy, send to device, sort, tidy and reopen closed | Reload targets the clicked tab. Copy Addresses uses the selected tabs in strip order when the clicked tab belongs to the selection. Sort by Website, Sort by Title and Tidy Tabs apply to the active space and browsing mode. Reopen Closed Tab keeps up to 20 regular pages. Compare send to device. |
| Unload and close | **Tabs → Close Tabs** and the tab menu offer other tabs, either side and duplicates. Vertical tabs use Above and Below. **Unload Other Tabs** skips visible panes. Mac asks for confirmation. **Undo Closing Tabs** restores positions, groups and splits for the last batch, with in-memory history when available. Check timed cleanup of unused tabs separately. |
| This Site and media commands | Mute Tab and Mute Site are in the tab menu. The View menu also offers Picture in Picture. Compare automatic picture in picture, forgetting a site and page-specific playback controls. |

Bulk close and unload stay in the clicked tab's space and privacy mode.
Side and other-tab closes keep pins. Duplicate cleanup uses the shared
URL rules separately in each container and keeps pins, tiled pages and the
selected tab. Both duplicate cleanup and unloading check WebKit playback,
camera and microphone state. Check screen capture separately. A changed
document or a newly opened tab is excluded when confirming the action.

### Selecting several tabs on Mac

In either strip, ⌘-click tabs to toggle them. Shift-click to select the
visible range starting at the active tab. Try two nonadjacent tabs, then
four tabs. Right-click a selected tab and choose **Copy Addresses**,
**Group Selected Tabs** or **Tile Selected Tabs**. The grouping command
requires unpinned tabs. Two selected pages go side by side. Larger
selections use a grid, up to sixteen pages. Click one tab normally to
clear the additional selection. Closing the active page selects the first
remaining highlighted tab.

The selection stays within one window, space and privacy mode. It lasts
only in memory. The Mac uses the same highlight update and address joining
functions as air/OS. See `BrowserWindow::SelectAfterRemoval`, the
activation handler in `BrowserWindow.cpp` and the copy action in
`BrowserWindowTabHygiene.cpp`. Check extension selection events and
dragging multiple tabs separately.

The Mac smoke test sends Command-click and Shift-click to visible tab
buttons using AppKit events. Using the global keyboard state lost these
modifiers and selected only one tab. A separate pointer test in the
optimized app tiled two nonadjacent tabs, then grouped four tabs, collapsed
and expanded the group, and used **Tile Group**. Moving the top divider
resized just that pair. The focused lower pane retained its draft and
the address field continued to show that pane's URL.

### Switching to an open page

Load a form and type a draft. From another page, click a link that opens
that address in a new tab. With the preference enabled, Summit should show
the live tab with the draft intact. Repeat with a link to a section of
the page. A route starting with `#/` stays separate. Try ⌘-click, a private
tab, and a different container. Each should leave the original tab alone.
On Mac also try moving the original page into a second ordinary window
and compare **In This Window** with **In Any Window**.

Mac follows `BrowserWindow::GoToOpenTab` for external web addresses and
ordinary links opening new tabs. On iPhone and iPad the switch applies
to the current window and includes ordinary links followed within a page,
as on Android. The shared `FindOpenTab` ranks matches by window, exact
address and last use. Explicit new-tab commands, forms and scripted
window creation keep their normal behavior.

## Bookmarks

Compare [the air/OS library](bookmarks.md) and the menu, star and folder
handlers in `src/ui/BrowserWindow.cpp`. Mac uses a sheet for the library.
Closing it returns to the current page. The Mac menu shows up to 300 items
per level, including the top level where air/OS limits Other Bookmarks to 60.

| Behavior | Mac checks |
| --- | --- |
| Bar and sidebar | Toggle **View → Bookmarks Bar** with ⇧⌘B. Resize until the overflow menu appears. Switch to vertical tabs and collapse the sidebar. Check another window and quit and reopen to check persistence. |
| Adding and editing | ⌘D saves in Other Bookmarks. ⇧⌘D adds to the bar. The star lists the saved folder and offers editing and moving. Search with ⌘B by title, address, tag, keyword or description. Try a tag containing a comma in quotes. |
| Bookmark All Tabs | Save regular pages from all spaces in the current window in a dated folder under Other Bookmarks. Duplicate addresses get separate entries. Existing bookmarks stay in place. Private tabs and Sync authorization URLs are excluded. |
| Moving and deleting | Drag the handle beside a row to a folder's center or to the line above or below another item. A folder cannot move into itself. The options menu also offers moves. Delete a populated folder, confirm and choose **Undo Delete** before changing bookmarks again. Undo lasts only in memory and a bookmark sync change clears it. |
| Folder menus | Try a nested folder and an imported Firefox Places search. **Open All in Tabs** opens up to 50 direct web pages in order. The first becomes active. Check the privacy mode and container of the new tabs. |

The Apple core test checks saved folders and metadata across a profile
reopen, editing two items with the same URL, protected roots, undo and
smart results. The browser test passes tab and link drops to the handlers,
checks editing a page already filed in a folder and opens local pages
in private tabs. A separate Mac pointer test moved a bookmark from the
bar into Other Bookmarks and then into a nested folder in the library.
Deletion and undo restored the folder and its child.

Still to compare are site icons, middle-click, keyboard navigation,
dragging from tabs and external applications onto the bar, and browser
history import. Imported bookmarklets and file links can be kept for
editing and export. The Apple menus do not run them. Saved Places
queries are separate from the live project folders on air/OS.

## Tests to repeat

1. Open four distinct pages in a regular window. Group them and make a
   subgroup containing the last two. Collapse it with its last page
   selected. Cycle backward and check that the hidden page is skipped.
2. Expand the group, tile all four and change focus. Check the address,
   history and find controls against each page. Resize the grid and switch
   to an unrelated tab and back. Quit and reopen while the grid is visible.
3. Untile one page and close the focused page. Stack the remaining pair
   and move the divider. Try Undo and Redo. Open a private tab and verify
   it cannot join the regular group or split. Check again after relaunch.
4. Enter text in a form, move the tab to a new window and try Back and
   Forward. Drop a second tab on its strip. Group and tile the two pages.
   Move the header beside another group, undo, redo and drag it onto
   the middle of that header. Try the same gestures with vertical tabs.
   Drag the group back to the original window. Check focus, both panes
   and the draft. Move it back and use Merge All Windows. Verify
   selection, group nesting and content.
   Repeat in private browsing and check that no private page is restored.
5. Select a phrase in a web page. Copy a link with a highlight from Edit
   and open it in a fresh tab. Check the selected passage, existing URL
   fragment and removal of tracking parameters. Compare Copy Address,
   Copy Clean Link and Copy as Markdown with tracking removal turned off.
6. Enable Compact Mode with vertical tabs. Rest the pointer at the left
   edge. Move away and try the top edge. Repeat with Focus Mode enabled.
   Only the top should return. Use ⌘L, type a command, dismiss suggestions
   and the address field with two Escapes, and press ⌘L again. Submit a URL
   in an empty tab and use the arrow keys to scroll without clicking the
   page. Repeat with the address in the sidebar and a suggestion selected.
7. With another tab to the right, ⌘-click two links. The new pages should
   sit between the original tabs, in click order. Enable **Return to the
   opening tab on close**. Shift-⌘-click another link and close its tab.
   Check that the opening page is selected. Repeat after visiting a third
   tab. Closing the new page should now use the ordinary neighboring tab.

`tests/WindowTabsTests.cpp` covers the layout model, invalid joins, missing
tabs, space boundaries, removal of private metadata and undo with tabs
opened or closed in the meantime. Window transfers cover a rejected move,
a tab leaving a grid, duplicate pins, folders and nested groups. `tests/AppleCoreTests.mm` writes a
temporary profile and opens it again. It checks tab labels, sidebar state,
nested groups, selected tab, splitter position, follower assignment and both
tab-opening preferences. The opener checks include switching to a third
page and removing the parent.

The debug smoke test in `apple/Smoke.swift` uses local fixture pages on
Mac and iPad. It reads the DOM of each page, checks that four attached
web views occupy distinct rectangles, and checks the two resized frames
after closing and separating pages. On Mac it sends movement events to
the window's tracking view and checks cancellation, the two reveal edges,
pane geometry and the address field's first responder. The form test
checks the handoff to the web view after address submission. This leaves the
system pointer alone. A private page receives ⌘-clicks on ordinary links
and links targeting a new window. The test checks the order of opened
tabs, the shared private store, a background notice, ⇧⌘-click selection,
return on close and exclusion from the saved session. It also sends mouse
events directly to the leader web view and checks that only the follower
navigates. The switcher checks cover deferred selection, cancel, recency, background
previews and clearing the cache. The window test moves a live document
between native windows, checks a DOM edit and Back, merges nested groups,
and completes a private download after moving the tab. The small-window
test checks focus, floating level, a new browsing context, session
exclusion, private links and a live move to the main window. It sends
right-clicks to WebKit, reads the proposed native menu before AppKit
starts tracking and invokes the follower actions on a framed link.
Check actual pointer selection and dismissal separately. The tab layout
test sends modifier clicks to the strip. The area capture check sends
a drag to the web view. Other menus, keyboard shortcuts and dragging tabs
between windows still need separate checks.

## Address field commands

Of the 115 browser commands in `src/core/Commands.cpp` referenced by
`src/ui/BrowserWindowCommands.cpp`, 102 have an address field entry and
handler on Mac. This count includes Settings, whose title comes from a
macro. It excludes settings subpages, calculations and quick-create
addresses. It measures source coverage. Availability depends on the
current page, privacy mode and open tabs.

In addition to window and tab actions, try Print, Bookmark This Page,
Add to Reading List, Copy Clean Link, Copy Address, Copy as Markdown
and Copy Link with Highlight. The tests check the sharing rules and the
selection on a loaded document without overwriting the system clipboard.

Clear History in the address field asks before clearing the profile's
shared and separate histories and recently closed tabs. Test cancellation first. The remaining
13 command IDs fall into these groups.

| Area | Missing from the address field |
| --- | --- |
| Privacy and routing | New Private Window with Tor, New Tor Connection for This Site, Lock Private Windows, Privacy Report |
| Spaces and tabs | Lock This Space, Lock All Spaces, Close Unpinned Tabs of This Space, Return All Pinned Tabs to Their Pages, Recently Cleaned |
| Page actions | Translate Page, Notify Me When This Page Changes |
| Data and sites | Import from Another Browser, Install as App |

The new [source checkpoint](apple-handoff.md) adds directional pane commands,
double-click to equalize a divider, and a choice of sidebar side. In a
nonuniform grid, check which pane shares the most edge with the selected
one and that focus stops at the outer boundary. Compare both sides in
Compact Mode, including resizing and switching while editing a form.

## Live folders

Compare [air/OS live folders](live-folders.md) with **File → New Live
Folder**. Check creation starting from horizontal tabs and from a narrow,
collapsed sidebar. Try a global folder and one limited to the active space.
Test review requests, assigned issues and GitLab projects. Check keyboard
selection, the manual refresh limit, editing, cancellation and removal.

Apple uses the active regular container for the list and its links. Compare
two accounts in separate containers and verify that closing a private tab
does not disrupt the regular list. Clear Website Data and confirm that
previously fetched rows disappear. Check the [Apple transport and refresh
notes](apple.md#live-folders). Use system-trusted certificates for GitLab.

## Feeds

Compare [the air/OS reader](feeds.md) with **Bookmarks → Show Feeds**.
Open a site with one feed and one with several. Follow an RSS feed, then
an Atom or JSON Feed in the same folder. Search for a single author and
mark only the results read. Change the interval, quit and reopen offline,
then export OPML and import it into a fresh profile. Check that removing
a subscription asks first and gives the number of posts.

Apple uses the shared discovery script, parser, store and reader pages in
a separate sheet. Original links open in a browser tab. YouTube uses
the shared Watch on YouTube fallback. The Apple transport uses system
network settings. Check site icons, notification delivery, podcast
playback and Apple network policy separately on hardware.

## Page Tweaks

Compare **View → Page Tweaks** and the paintbrush with the
[air/OS panel](page-tweaks.md). Try a light page, a site that declares a
dark theme and a page with an image and a fixed header. Verify that changing
the text size leaves the page zoom alone, and that a second tab on the same
host updates. Save a tweak in a regular tab and check the read-only view
in a private tab. Check the [script approval steps](apple.md#page-tweaks)
and try Reset Site and Undo Reset.

Mac uses a host-matched user sheet for the main navigation and matching
frames. Check pages with frames on other hosts and restored history entries
separately. The mobile CSS fallback has different colour and sizing behavior.

## Search engines

Compare **Edit → Add Search Engine…**, the page menu and the address
command with the [air/OS flow](browser-ui.md#site-search-and-engines-of-your-own-721).
Only the Edit menu and Settings offer manual entry on private tabs.
Test a site that advertises OpenSearch and a site without a description.
Cancel before saving and check the list. Change an engine from another
window with its editor still open. Saving the old version should fail.
Try [site search](apple.md#site-search) with the address field at the
top and in the sidebar.

## Read Aloud

Use **Edit → Read Aloud**, the page menu or the address command. Compare
with **Start speaking** on air/OS. Select a paragraph, then try **Read
Selection Aloud** from the context menu. Try the same in a text field and
a same-origin frame. With no selection, the Apple app looks for visible
article or main text before falling back to the body. It skips form controls
during page reading. Compare mixed languages, long pages, Reader, offline
copies and selections in a tiled window. Check that **Stop Reading**,
a tab switch and navigation end the reading.

## Developer tools

The Mac **Develop** menu uses the bundled Web Inspector in a regular
tab. **View Page Source** opens the main frame's loaded resource in
Sources. The air/OS source viewer has a separate window. Compare opening
the inspector on a tiled page, docking on different sides, switching
between windows, selecting an element, viewing the console and inspecting
a page after it navigates. Private pages, Reader and Sync authorization
pages are excluded from these commands. Close the inspector and immediately
close its tab, then repeat while closing the whole window. The Mac smoke
test checks that the tab detaches immediately and the inspected view
survives a pending reply from WebKit, then gets released. Check developer
extensions separately.

**Develop → Enter Responsive Design Mode** (⌥⌘R) resizes the focused
page inside its pane. The device and browser choices use the same code
as Windows and Linux in `linux/common/Responsive.cpp`. Compare against
[the air/OS behavior](developer-tools.md#responsive-design-mode).
Try a custom size, rotate it and switch between two tabs. Each tab
keeps its own choices. The next tab to enter the mode starts with the
last choices made in that window. Test with the inspector docked and
undocked, a non-default site zoom and several tiles. A docked inspector
shares the requested area with the page.

## Page capture

Use **File → Capture Page** or enter **Capture Visible Page**, **Capture
Full Page** or **Capture Area** in the address field. Only the active pane
is captured. Drag a rectangle or start a selection with the arrow keys.
Use Shift to resize, Option for one-point steps, Return to take it and
Escape to cancel. The preview offers Copy and Save as PNG.

The Mac uses the same preparation, area picker, sizing limits, truncation
question and filename as `BrowserWindowCapture.cpp`. WebKit's Mac snapshot
API clips to the viewport. Full pages use WebKit's document PDF renderer
one rectangle at a time and Core Graphics paints those rectangles into
the image at the display scale. Compare fonts, video, WebGL, animation
and wide pages separately. Accelerated layers can be absent from the
result. A page that scrolls within a panel captures the visible panel.

## Selection, editing and export

- Use Selection for Find and Jump to Selection run the same isolated
  scripts as air/OS. The Mac keeps the search string in the tab and
  clears it on navigation. air/OS keeps it in the window.
- The Mac Find and Replace bar uses the shared field targeting, matching,
  replacement, progress and undo code. An Apple content world must use a
  distinct name. The engine adds an element access option to names with
  the `summit-` prefix that conflicts with Apple's public world constructor.
- The Mac smoke test selects a heading, reads a text area selection,
  replaces two whole words with case matching on, undoes the edits and
  checks password exclusion. Repeat manually with a rich editor, an
  iframe, a long replacement and a page that changes the text on input.
- After loading a fresh page, open Edit without changing tabs or clicking
  the address field. Find and Replace and the copy commands should be
  available. The smoke test checks for the window update on completion.
- For the focused pane the test checks the archive's main resource,
  HTML heading, visible text and text in the PDF. Mac archives use
  `.webarchive`. air/OS writes MHTML. HTML on Mac serializes the current
  document, which can differ from the original response. Check large
  pages, complex print layouts, external sharing services and network
  drives separately.

## Form resubmission

The Apple navigation delegate uses the same `FormResend.h` decisions as
air/OS. It holds WebKit's resubmission until the user answers. The dialog
identifies the destination host and port. Changing a blocking setting skips
the reload on a POST result. The local test counts an initial submission
and one confirmed repeat. Check history navigation after eviction, a
background tab and a page with frames separately.

## Other desktop comparisons still open

| Area | Reference and scope |
| --- | --- |
| Browser chrome | Compare editable shortcuts, toolbar customization and page context actions with [the desktop interface](browser-ui.md) and [window behavior](browser-windows.md). |
| Navigation and pages | Check link rules, gestures, site search, reader, feeds, translation, page capture, page tweaks and selection tools against the corresponding `BrowserWindow*.cpp` handlers. |
| Protection and identity | Compare site permissions, blocking exceptions, containers, saved sign-ins, [passkeys](webauthn-passkeys.md), [VPN](vpn.md) and Tor. Apple account setup and signed-device checks remain separate. |
| Extensions and Sync | Compare the store and update lifecycle, permissions and supported APIs with [desktop extensions](extensions.md). Check real sync providers and recovery separately from the two-profile local test. |
| Media and graphics | Repeat protected playback, seeking, output and sustained hardware decode checks on target machines. See [the media test notes](apple.md) for the limits of the local playback result. |
