# Mobile view (air/OS Mobile)

When air/OS Mobile (`MobileShell`) is running, or a 2-in-1 is folded into a
tablet with the shell enabled, Summit's windows switch to a touch layout
built with [Mobile Kit version 5](../src/ui/compat/UPSTREAM.md). The
browser uses the kit's native bars and sheets, a Reader button and a
grid of tabs with a separate private section. The code is
`src/ui/BrowserWindowMobile.cpp`; the desktop's tabs, page views, address
field and history are the same objects in both layouts, so switching back
and forth keeps everything.

## Phone and tablet

| Width | Top | Bottom |
| --- | --- | --- |
| Narrower than 15 touch targets (a phone) | Address field, Reload or Stop | Back, Forward, Share, Bookmarks, Tabs (with the count) |
| Wider (a tablet) | Back, Forward, Reload, address field, Share, Bookmarks, Tabs, New Tab; a row of tabs under it | — |

- The address field is a white plate sunk into the bar, with the lock on the
  left and Safari's purple **Reader** pill on the right when the page can be
  read in Reader. Typing in it hides the bottom bar (the on-screen keyboard
  takes its place) and shows **Cancel**, which puts the address back.
- A blue line along the bottom of the top bar shows the page loading.
- Pages get Chrome on Android's user agent, so sites send their phone
  layouts and play video through Media Source. **Desktop Site** in the share
  sheet asks again with the desktop agent, for that tab only.
- Links opened from other applications open in a new tab without bringing
  the keyboard up; a blank New Tab focuses the address field.

## Tabs

**Tabs** shows a grid of the open pages (two columns on a phone, three on a
tablet), each card with the page's icon, title, ✕ and a picture of the page
as it was last seen. Tap a card to go to it, tap ✕ or swipe the card
sideways to close it. A pinned tab's card has a pin on its picture. Under the grid: **Close All** (asks first), **+** and
**Done**. The grid is also keyboard-driven (arrows, Enter, Delete), also
after a card was closed. It has the tabs of every space; the tablet's row of tabs has those of
the space on show, and choosing a card of another space goes there. A screen reader is told each
card's and each button's name, and which tabs are pinned or not loaded (air/OS only: stock
Haiku has no interface for it).

On a tablet the row of tabs under the bar works like the iPad's: tap a tab,
✕ on the lit tab closes it, and the row scrolls sideways when there are more
tabs than fit.

## Private browsing

The switcher's **Tabs | Private** segments move between the normal window and
the private window. Private tabs live in a private window (as on the desktop),
whose bars are graphite. Choosing **Private** with no private window open
explains what private browsing keeps and forgets; **+** opens the first
private tab. **New Private Tab** is also in the share sheet. Closing all
private tabs ends private browsing and returns to the normal tabs.

## Bookmarks, Reading List and History

**Bookmarks** (the open book) shows one of three lists, chosen with the
segments at the bottom:

- **Bookmarks**: Favorites (the bookmarks bar's folder) and the other
  bookmarks; folders open with a chevron and the back button names the folder
  above. **Edit** shows red buttons to delete bookmarks and folders (a folder
  with bookmarks in it is confirmed first), lets a row be tapped to edit it,
  and offers **New Folder**.
- **Reading List**: unread items, then read ones; opening one marks it read
  (and opens its saved copy when the site cannot be reached).
- **History**: newest first under Today, Yesterday and dates (the last 400
  pages). **Clear** asks before clearing history; **Edit** removes pages one
  by one.

The share sheet's **Bookmark** opens the editor for the page (or its
existing bookmark): name, address and the folder, chosen from a list with a
check mark. Saved bookmarks and other actions are confirmed with a short
message in the middle of the window.

## Settings

**Sync** in a normal window opens [Summit Sync](sync.md) inside Settings.
Select storage, create or join a vault and choose the categories to sync.
Google approval opens in a normal tab. Return to Sync to check the result
or cancel. Back returns to Settings, and Done returns to the web page.
Leaving the form clears any passwords you typed.

**Settings** in the share sheet opens a table like the iPhone's: Search
Engine and Autoplay (each a list with a check mark), Home Page and **Use
This Page as Home Page**, ON/OFF switches for reopening tabs at start,
cross-site tracking prevention, secure connections first, saving passwords,
spelling and reduced motion, then red **Clear History** and **Clear Cookies
and Data** rows (each asks first). **All Settings…** opens the full
Preferences window (extensions, passwords, site permissions, developer
tools).

## Share sheet

The share button opens a sheet rising from the bottom: a grid of actions
(Bookmark, Reading List, Copy Link, Find on Page, Reader, Desktop/Mobile
Site, History, Downloads), then New Tab, New Private Tab, Settings and a red
Close Tab, and Cancel. The downloads panel opens under the top bar at the
window's width.

## Scrolling on Intel tablets

On air/OS x86_64 with an active i915 display, Summit prefers the system's Iris
driver for rendering pages. The packaged Zink driver translates OpenGL to
Vulkan. Reading scrolling frames back through that path on the Yoga's UHD
Graphics 605 often took longer than the display's 16.7 ms frame interval.
The graphics driver is selected when Summit starts, so folding or unfolding
the tablet can keep the same web processes. An explicit EGL vendor setting
takes precedence.

On the Yoga at 1366 × 768 and 60 Hz, four five-second scrolls through the
400-card feed in `tools/bench/pages/scroll.html?manual=1` went from
35.2–38.6 to 56.4–58.4 visible updates per second. The test sent the mobile
touch filter's phased wheel messages at 60 Hz, moving 20 pixels per step.
It counted changes to a narrow gradient on the page by sampling the screen
during the gesture. The median across runs went from 37.1 to 57.9 fps.

## Testing without a tablet

`MobileShell` takes the whole desktop over. To test a phone-sized layout on
any air/OS machine, a stand-in shell is enough: a `BApplication` with the
signature `application/x-vnd.airOS-MobileShell` that answers `'mVpr'` with a
`B_REPLY` holding `"area"` (the rectangle the window should fill). Summit
then starts in the mobile view, filling that area. A running window can be
switched with

```
hey Summit mVch of Window 0 with mobile=bool\(true\)    # or false
hey Summit set Look of Window 0 to 19                   # 1 for the desktop
hey Summit set Frame of Window 0 to "BRect(1380,40,1819,999)"
```

`SUMMIT_MOBILE_TRACE=1` prints what the tab switcher's page pictures were
made from.

## Not done yet

- All Settings… (and typing a home page) is still the desktop Preferences
  window, about 900 pixels wide.
- Swiping a card away needs touch scrolling from `mobile_touch`; it was not
  tried on a touch screen yet.
- Tabs cannot be reordered in the grid or the tablet's row.
