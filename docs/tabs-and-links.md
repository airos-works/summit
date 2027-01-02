# Tabs, links and questions: the shared rules

What every front end shares for #712, #715, #717, #718, #723, #724, #728, #729, #730, #731, #735 and #912. The rules are
in `src/core`, without toolkit types, with tests on the host; each front end shows them and owns its tabs. Which
platform has what is in each issue.

| Feature | Rules | Saved as | Synced |
|---|---|---|---|
| Tab names and icons (#712) | `TabOrganizer.h`: `CleanTabName`, `CleanTabIcon`, `TabLabel` | `name`, `icon` of each tab in the session and in closed tabs (`PageRecord::tabName`, `tabIcon`) | no |
| Order of a strip a front end draws itself: pins, groups (#743, Windows) | `TabStrip.h` | `WindowSession` | no |
| Tidy Tabs, suggested group names (#723) | `PlanTidy`, `SuggestGroupName` | - | - |
| The tab that already shows a link (#731) | `FindOpenTab` | `tabPreferences.switchToOpen`: `off` (default), `window`, `all` | no |
| Undo Tab Change (#724) | `ChangeStack.h` | never | - |
| Link routing (#715) | `LinkRouting.h` | `linkRouting` | yes |
| Gestures, mouse buttons, autoscroll, wheel zoom (#717, #718, #740) | `MouseGestures.h` | `mouse` | yes |
| Startup (#728) | - | `restoreSession`, `startUnloaded`, `startPages` | yes |
| Questions before closing (#729) | `CloseQuestions.h` | `closeWarnings` | yes |
| A form that would be sent again (#912) | `FormResend.h`: `BeforeFormIsSentAgain`, `AskToSendFormAgain`, `FormNotSent` | - | - |
| Muted sites, notification requests (#730) | `SiteDefaults.h` | `mutedSites`, `blockNotificationRequests` | yes |
| Where a new tab opens (#1372) | `TabPreferences::NewTabPlace`, `SetNewTabPlace`, `newTabsInGroup` | `tabPreferences.newTabsNextToCurrent`, `newTabsFirst`, `newTabsInGroup` | no |
| Small windows that close by themselves (#1371) | `TabHygiene.h`: `SmallWindowsToClose`, `NextSmallWindowClose` | `smallWindowHours` | yes |
| Close the unpinned tabs of a space (#1356) | `TabHygiene.h`: `TabsToClear` | - | - |
| A pinned tab that has left its page (#1357) | `Pins.h`: `LeftPin` | - | - |
| The side of the vertical tabs (#1378) | - | `sidebarSide`: `left`, `right` | yes |
| Locked spaces (#1377) | `SpaceLock.h` ([spaces.md](spaces.md#locked-spaces-1377)) | `spaceLocks` | no |
| Memory Saver (#735) | `MemorySaver.h` | `memorySaver` | no |

`Profile::ForgetSite` removes a site from the muted sites, the start pages, the link rules and the rewritten hosts.

Settings that an older version doesn't know stay in the file while it uses the profile, as top-level names of their own.
It would drop them inside a name that it knows. So `newTabsFirst` isn't in `tabPreferences`, and keys, gestures and
buttons for commands of January 2027 are also in `addedCommands`. If the older version gave the gesture or the button to
something else, that stays. `tests/OlderVersionTests.cpp` checks it.

## Sharing tabs between windows (#1037)

Turn on **Show the same tabs in every window** under **Tabs** in the
desktop settings. It starts off and is saved on this device. A new
ordinary window shows the existing tabs. Each window can select a different
tab. When two windows show the same tab, the active window has the live
page. Click the picture in the other window to continue there. The
picture can lag behind changes to the live page.

Opening, closing, reordering or pinning a tab changes the shared strip.
Closing a window passes its pages to the remaining ordinary windows.
The session saves one copy of the strip. Private and Tor windows, web
apps and small windows keep their own tabs.

### Checking a handover

1. Open a page with an input field and type a few words. Leave the form
   unsent and open another ordinary window.
2. Type in the second window. Activate the first window and check that
   both edits are present. Pin the page and check each strip for duplicates.
3. Open another tab, drag it to a different position and check both
   windows. Close the window with the live form and check the survivor.
4. Open a private window and check that the shared pages are absent.
   Restart with session restore enabled and count the tabs.

On Linux run the regular startup test with `SUMMIT_TEST_SHARED_TABS=1`
to check document identity, tab ownership and pinning in both shells.

## Tab names and icons

A name shows in place of the page's title in the strip, the lists of tabs, the tab search and the window's title. It
stays through navigation, moving, unloading, a restart and Reopen Closed Tab, until it is emptied. Sites, extensions
and the history keep seeing the page's own title. The icon is one emoji, or one or two letters, shown in place of the
site's icon.

## Tidy Tabs

Loose tabs of one site go to the group that already holds most of that site's tabs, or, when there are two or more of
them, to a new group named after what their titles share or after the site. Pinned, tiled and playing tabs, tabs in
other spaces and existing groups stay as they are, and a site the person split evenly between groups is left alone.
Everything happens on the device. One Undo Tab Change takes it back.

## Link routing

The first rule that matches a link decides where it opens; links from other applications that no rule catches can have
their own place. Rules apply to links followed in pages only when they say so. An address that a browser and a rule
could read differently (user names, backslashes, percent signs in the host, unusual numeric hosts) matches no rule and
opens as usual. Containers, spaces and profiles are named, so that a synced rule means the same everywhere; a name
this device lacks makes the link open as usual. A rule for a private window has no container or space, so that a
missing name never opens such a link in an ordinary tab. Host rewrites change only the host and are never applied twice.
A link followed in a private or Tor window never leaves it.

## Mouse gestures

Off by default. With the right button held, 24 logical pixels in one direction make a stroke; a gesture is one or two
strokes. A press that never got that far is a right click and reaches the page. Defaults:

| Strokes | Command | Strokes | Command |
|---|---|---|---|
| ← | Back | ↓→ | Close Tab |
| → | Forward | ←↑ | Reopen Closed Tab |
| ↑ | Top of Page | →↑ | New Tab |
| ↓ | Bottom of Page | ↑← | Previous Tab |
| ↑↓ | Reload | ↑→ | Next Tab |

On air/OS and Haiku (`src/ui/BrowserWindowGestures.cpp`) the window sees the
mouse before the page does and holds the right press back until it is one or the
other, so a page never gets a gesture's events. The line is drawn in the page by a
script in an isolated world; the command's name is in a small window over the
page's lower edge. Escape, the wheel, another button or leaving the window
cancels. Buttons four and five go back and forward; Preferences › Shortcuts ›
Mouse changes what each gesture and button does.

## Touchpad history gestures (#1038)

Enable **Swipe with two fingers to go back or forward** in the mouse
settings. A horizontal gesture shows an arrow and a percentage. Move
back below 100% before lifting your fingers to cancel. The indicator
uses no animation. A page without a history entry in that direction
shows no arrow.

The engine reports whether the page or a scroller handled each batch
of events. If either used any movement, the gesture stays on that page.
After scrolling a list to its edge, lift your fingers before swiping
again for history. On a device without an explicit end event a pause
of 300 ms ends the gesture. Summit requires touchpad input that the
system can distinguish from a mouse wheel. The air/OS input server
provides the precise wheel phases for this. Stock Haiku drivers that
report only ordinary wheel notches keep scrolling as before.

`tests/HistorySwipeTests.cpp` checks the direction, distance, cancellation
and outstanding input. The WPE test in `tests/engine/web/history-swipe.html`
also sends horizontal touchpad events through WebKit. On hardware check
both directions at a page boundary, a partial reversal, a nested scroll
area, a page that calls `preventDefault()` on wheel events and a mouse
wheel with tilt buttons.

## A form that would be sent again

A page can be the answer to a form (POST). When Summit has not kept it, Back, Forward and Reload would send the form a
second time, and an order or a payment could happen twice. Summit asks "Send the form again?" first and names the site
the form goes to. Cancel is the default; it sends nothing and leaves the page and the address as they were.

`BeforeFormIsSentAgain` decides from who wanted the load. The person is asked each time. A page's script, an extension
or a connected program gets the same question while the tab is on screen, one at a time in a window; after a no it is
refused without a question until another document shows, so a page cannot ask in a loop. Summit itself never sends a
form: a tab that returns after a restart, is woken or reopened shows "The form was not sent again" with a button that
asks, and a reload Summit does on its own (a changed setting in another tab, a crash, the network) leaves the page as
it is. The same goes for a form in a frame, which then stays empty. WebDriver is not asked, as nobody would answer.

The question goes with its tab, and when the tab is unloaded, stopped, left for another one or goes to another address.

## Memory Saver

Balanced by default. On a machine with 16 GiB it keeps 8 tabs loaded and unloads the ones unused for 20 minutes
beyond that; Moderate keeps 16 (60 minutes), Maximum 4 (10 minutes). Above a quarter of the RAM (1.5 to 3.5 GiB) in
Summit's own processes the heaviest tabs unused for five minutes go, above 35 % (2.5 to 4.5 GiB) those unused for one;
Moderate allows twice that. At most four tabs go at a time. The exceptions are those of
[tab discarding](tab-discarding.md): playing or capturing tabs, downloads, edited forms, private tabs, POST pages and
sites kept awake never unload.

## Groups in groups, and folders of pinned tabs

`TabGroups.h` (#736). A group can be inside another, three levels deep. The
tabs of a group stay together, those of the groups inside it among them
(`Arranged`). The vertical tabs indent the inner groups (`Rows`); the tabs
across the top show each as a group of its own, called "Outer / Inner"
(`FullTitle`). Collapsing a group hides everything in it except the selected
tab. Ungroup moves what is directly in a group to the group around it.

Sorting inside a group uses `SortedTabs` (`TabHygiene.h`) for the order and
`SortedInside` for the places: other tabs and inner groups do not move.

Pinned tabs can be put in a folder, which takes one tile at the place of its
first pin (`Tiles`). A folder goes with its last pin.

Both are kept with the window (`WindowSession::TabGroup::parent`,
`pinFolders`, `pinFolderOf`). Older versions of Summit ignore them and show
the groups side by side.

`TabStrip.h`, which Windows uses, has these rules too: moving, dropping and
sorting tabs and groups, undo, and the session.

On air/OS (`BrowserWindowNesting.cpp`, `TabStripView::NestTabs`): the menu of a
group's label has **Sort Tabs**, **Move Group Into** and **Move Out of**; a tab's
menu has the same commands under **Tab Group**, for the keyboard, and **Add Tab to
Group › New Group Inside This One**. Whatever is done to a group (close, move,
tile, unload) is done to the groups inside it. A tab dragged out of an inner
group is in the one around it. A pinned tab's menu has **Move to Folder** (on air/OS Move ▸ To Folder ▸); in the
vertical tabs a pinned tab can also be dropped on a folder's tile. Rest the
pointer on a closed group's label or a folder's tile, or click the folder, for a
panel that lists its tabs, with a filter (`GroupPanel.cpp`): it takes the keyboard
only when it is clicked. Across the top the pinned tabs of a folder stay side by
side. Extensions see each group on its own, by its own title.
