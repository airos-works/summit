# Spaces (#629)

Spaces are named sets of tabs in a window, as in Arc and Zen: "Work",
"Personal", "Reading". A window shows one space at a time; each space has
its own tabs, a colour that tints the tab sidebar, an icon, and optionally a
container its new tabs open in. Favourites appear in every space.

The desktop controls below apply to air/OS, Haiku, GNOME, KDE and Windows.
On [Android](android.md#spaces-and-pins), open the tab screen.

## What the user sees

- **The sidebar's foot.** With View › Vertical Tabs on, the bottom of the
  sidebar shows a round mark per space (its icon, or its name's first
  letter) and a **+** that makes a new one. The window's space is drawn
  filled; a click on another mark switches to it, and a secondary click
  opens the space's menu. On Windows the marks are square with round corners,
  like its tabs. Collapsed, the sidebar shows the window's space
  alone: a click lists every space and New Space. The space's colour tints
  the sidebar.
- **View › Spaces** lists the spaces (choose one to switch), **Next Space**
  and **Previous Space** (Command-Option-Right and Command-Option-Left:
  Control-Command-arrows switch air/OS's workspaces; on GNOME and KDE
  Ctrl+Alt+Page Down and Ctrl+Alt+Page Up, as those desktops use Super with
  the arrows; Preferences › Shortcuts changes them), **New Space…** and
  **Current Space ▸** (the space menu below). The menu works with the tabs
  across the top too, where there is no foot. Typing "next space" in the
  address field offers the two as well.
  Windows has all this as **Spaces** in the Summit menu and in the menu of the
  tab strip's empty part, with Ctrl+Alt+Page Down and Page Up.
- **A sideways swipe** (two fingers on a touchpad, a tilted wheel) over the
  sidebar goes to the next or previous space, one space per swipe.
- **The space menu**: Rename… (name and icon: an emoji or a letter or two),
  Color ▸ (the nine tab group colors, or none), Theme… (below),
  Container for New Tabs ▸
  (no container or one of the containers), Move Space Left / Right, and
  Delete Space. The last space cannot be deleted; a deleted space's tabs go
  to the first space. On Linux a notice offers Undo, which brings the space
  back at its place with its tabs.
- **Theme…** (#1035) gives a space one to three colours of
  your own, which run over the vertical tabs' sidebar in the angle you choose,
  with a strength and a grain. The dialog shows the sidebar in light and in
  dark colours beside each other, as it will be: where a theme would make text
  hard to read it is shown weaker, and a line under the picture says so. With
  the address field in the sidebar the theme runs behind its row too. No
  Theme takes it off again, and so does choosing a colour. With a high
  contrast setting no theme shows.
- **Tab menu › Move ▸ To Space ▸** (Linux: **Move Tab to ▸**, with the
  windows) moves a tab to another space or a new one. A moved tab leaves its tiling (on GNOME and KDE its group too). Pinned tabs are not moved: they show by
  their container (below).
- **Dragging to a mark** (#1360, air/OS) moves a tab, a pin or a folder of pins
  to that space, or to a new one over the **+**. The mark is outlined. Resting
  on it for 0.7 s shows the space, and the drag goes on there to a place in
  its list. With a tab go the others that are selected (extensions can select
  several). One step of Undo.
- **New tabs** open in the window's space. New Tab (Command-T, the **+**)
  opens in the space's container when it has one, else in the container
  chosen in Preferences › Containers. Links opened from a page keep that
  page's container, and addresses from other programs follow the container
  rules, as without spaces. A container can have a history of its own
  (Preferences › Containers, not on Windows yet); the spaces that use it share
  that one.
  A new space starts with the container of the tab on show and a colour no
  other space has.
- **Switching** shows the tab of that space selected last, or opens a new
  tab when the space has none. Selecting a tab of another space in any way
  (Switch to Tab in the address field, Ctrl-Tab in recently used order,
  List All Tabs, an extension's `tabs.update({active: true})`) switches to its space first. Command-1…9, Ctrl-Tab in strip order and the
  tab after a closed one stay in the space.
- **Closing several tabs** (Close Other Tabs, Close Tabs to the Left or
  Right) takes only the tabs on show in the strip: those of other spaces and
  those an extension has hidden stay (#766). Undo puts a closed tab back in
  the space it was in.
- **Close unpinned tabs** in a space's menu (#1356) closes its tabs but
  the pinned ones and those that play or capture, with Undo; they are under
  Recently Cleaned.
- **Pinned tabs** belong to a space. Mark one as a favourite to see it in every space.
  The same pins appear in each ordinary window. Folders may contain other
  folders. Existing pins become favourites unless their container already
  limits them to a single space. With Preferences sync on, other devices
  receive the folders, favourites and web pins. Local files stay local.
- **One space.** Until a second space is made, every tab is in a space
  called Home and the foot shows its mark and the +. Making a space saves
  Home as a real space with the tabs already open in it.
- Private, Tor, web app and pop-up windows and the air/OS mobile view have no
  spaces. Their strip shows every tab.

## Background behaviour

A space that is not shown keeps its tabs open in the background: they are
tabs that are not selected, exactly like a tab further along the strip, so
everything Summit does with background tabs applies to them: they are told
they are hidden (`document.visibilityState` is "hidden", animation frames
stop), the compositor and memory releases of hidden pages apply, and
unloading when memory is low may unload them. They are not hidden in the
extensions' sense (`tabs.hide()`): extensions see them as ordinary tabs.

## How it works

- `src/core/Spaces.{h,cpp}`: the list and its rules, without toolkit types.
  A space is `{name, icon, color, order}` by an id (12 hex digits; the
  default space is "home" on every device, so two devices that each make a
  first space share one Home). `OrderedSpaces` sorts them (a profile
  without spaces has one unsaved Home), `ResolveSpace` maps a missing or
  deleted id to the first space, `SpaceAfterChange` says which space an open
  tab names once the list has changed, `TabInSpace` decides what a strip shows,
  `NeighbourSpace` wraps around, and Add/Rename/SetColor/SetIcon/Move/Remove
  edit the list (never the last space; at most 32).
- `src/core/Profile`: `spaces` (id → space) and `spaceContainers` (id →
  container: containers are this device's) in `profile.json`; each window's
  session has `tabSpaces` (parallel to its tabs, empty for the first space)
  and `space` (the one it shows). A closed tab keeps its space too
  (`ClosedPlace::space`), and Reopen Closed Tab brings it back there. Its
  group is looked for in that space only: one with the same name in another
  space is another group.
- **Themes** (#1035, `src/core/SpaceTheme.{h,cpp}`; each platform shows them,
  `src/ui/SpaceThemes.cpp`, `linux/{gnome,kde}/SpaceThemes.cpp`, `windows/SpaceThemes.cpp`): one to three colours, an angle, a strength and a grain.
  In memory a theme is part of its space (`Space::theme`, `SetSpaceTheme`),
  so deleting, undoing and renaming take it along. `PaintTheme` turns it into
  the gradient that a sidebar in given colours shows: every text on it has a
  contrast of 4.5:1, or no less than without a theme where that is lower. For
  text at full strength it lowers the theme's strength, and faded text (tabs
  without a page) becomes less faded. `ReadableFade` is the measure for faded
  text on a sidebar without a theme. High contrast themes show none.
  - The space's `color` becomes the one of the nine nearest to the theme's
    first colour, which versions without themes show. The theme names that
    colour too: when the space has another one, it was chosen later, and the
    theme is dropped.
  - `profile.json` has them apart, in `spaceThemes` (space id → theme), as an
    older version writes a space again without what it doesn't know. Versions
    that carry unknown settings of the file along (from bf14754bc on) keep
    them. The older ones drop them; the profile then notes that they are lost
    (`spaceThemesLost`), so that the next sync brings them back instead of
    deleting them everywhere. Without sync they are gone.
  - Limits: when one device renames a space while another gives it a theme,
    the later space record wins whole. If that is the one without the theme's
    colour, the theme is lost. And a colour changed away and back in an older
    version between two syncs leaves the theme, as nothing shows that it was
    gone.
- **Locks**: see [Locked spaces](#locked-spaces-1377).
- **Hours** (#1361, `Space::hours`) after which unused tabs of the space close.
  They are in `spaceHours`, apart like the themes, and go with the space. If a
  version from before 25 December 2026 drops this or another setting of January
  2027 from the file, the next sync brings it back (`Profile::lostSettings`).
- **Pins of the profile** (#1030, `src/core/Pins.{h,cpp}` on all platforms):
  favourites, which every space shows, and pinned
  tabs of one space, in folders that can hold folders (8 deep, 2000 pins).
  `Profile::pins` keeps them by id. A window has a tab only for the pins that
  were used in it, and `WindowSession::pinIDs` says which; it draws the others
  from the profile (`PinRows`). `LoadPins` is what one start does,
  `WindowsForSaving` what is written. `MakePins` makes them once of
  the windows' pinned tabs, with ids taken from what they are, so that two
  devices that do it apart have one set. `PlacePins` works out what is shown
  where: two devices can change folders at the same time, and a folder that is
  gone, inside itself or too deep is put right there and never written back.
  `PlanPins` brings an open window in line. On desktop `FitPins` gives every
  pin a tab, 500 tabs a window at most, and the older keys of the session
  (`pinned`, `pinTargets`, `pinFolders`…) are still written, for a version of
  Summit without pins.
- **Sync**: spaces are a Preferences setting kept as one record per space
  (`s/spaces/<hash of id>`, as site settings are), so two devices can add,
  rename or delete different spaces; containers are not synced. A remote
  deletion of every space leaves the unsaved Home.
  Pins are one record each too (`s/pins/<hash of id>`); files and pages of
  extensions stay on their device. The first sync of a device's pins takes the
  vault's and adds its own, and deletes nothing: also after an older version
  had the profile for a while, or when the profile was lost (#1031).
- air/OS: `src/ui/BrowserWindowSpaces.cpp` (switching, the menus, moving
  tabs, the name sheet), `InStrip()` in the strip's labels, numbers, Next and
  Previous Tab and the tab after a close, `FollowTabToSpace()` in
  `SelectTab`, and the foot in `TabStrip` (`src/ui/Chrome.cpp`: `FootRect`,
  `SpaceRect`, `DrawSpaces`, the sideways wheel). Windows hear of changes to
  the list as settings changes. MCP `summary`/`tabs` report each tab's
  `space` and `inStrip` and the window's `spaces`.
- GNOME and KDE share `linux/common/Spaces.cpp`: `Window::inStrip`,
  switching, moving tabs, following a selected tab to its space, the
  session, and the edits of the profile's list (`Browser::renameSpace` and
  the like). Tab numbers, Next and Previous Tab, Close Other Tabs and the
  tab after a close go through `stripTabs()`. An interface shows what
  `WindowDelegate::spacesChanged` says: KDE
  (`linux/kde/BrowserWindowSpaces.cpp`) hides the other spaces' tabs in its
  `QTabBar`; GNOME (`linux/gnome/BrowserWindowSpaces.cpp`) keeps their pages
  in a second, hidden `AdwTabView`, as an `AdwTabBar` shows every page of its
  view. A tab moved to a new window opens there in its space.
- Windows: `windows/Spaces.cpp` (#1033). `Window::inStrip` says what the strip
  shows, and everything that goes by the strip asks it; the menus are in
  `windows/SpaceMenus.cpp`, the marks, the tint and the swipe in
  `windows/SpaceFoot.cpp`; `Window::follow` keeps
  a group and a split view in one space and shows the selected tab's.
  `Application::refreshSpaces` follows a change of the list. A pinned tab that
  belongs to a pin of the profile shows where that pin is (`PlacePins`), any
  other by its container.
- The sideways swipe is counted by `src/core/SpaceSwipe.h`: 40 pixels, one
  space until the fingers lift or pause for 300 ms; a wheel's sideways notch
  counts by itself.

### Links of a space (#1363)

`src/core/PlaceLinks.h`: **Copy Links** gives the links of a space, a folder of
pins or a tab group as a nested Markdown list, and **Export Spaces** writes the
favorites and all spaces as an HTML file of bookmarks that browsers import.
**Open All** on a folder asks before it opens more than ten pages. User names and
passwords in addresses are left out, and so are locked spaces; the front end says
that one was left out. On air/OS they are in the menus of a space, a folder and a
group, and Export Spaces is in the File menu.

### Locked spaces (#1377)

`src/core/SpaceLock.{h,cpp}` has the rules; each front end asks for the
password and hides things. A lock hides, it encrypts nothing: the pages are in
the profile's files and its history like all others.

- `Profile::spaceLocks` says which spaces have a lock and when it falls shut:
  after 15 minutes without input (or 1, 5, 30, 60, never) and with the screen.
  It is this device's and not synced. Another device shows the synced pins.
- What is unlocked is only in memory. So every start, also after a crash, is
  locked.
- `MayShow` is the one question, for a tab, a pin and a closed tab. Without a
  clear answer it says no: for a closed tab of an unknown space while any space
  is locked, and for what belongs to a locked space that was deleted on another
  device (`GoneSpaces`), which would otherwise show in the first space.
- A name and a mark of a locked space stay, also in the address field. Its pin
  folders and open tabs don't show there. Pages in the history do. Favorites are not
  a space's own and stay, with their pages.
- On air/OS (`BrowserWindowSpaceLock.cpp`) "Lock this space…" is in the space's
  menu, and Lock This Space and Lock All Spaces are commands. A lock needs the
  primary password (Settings › Passwords), which can't be removed while there is
  one; the fingerprint reader unlocks too. A window that shows a locked space has
  no tab selected, so that no command finds a page, and a button to unlock it
  stands in the page's place. Media pauses, and developer tools, a preview and
  picture in picture close. A sized pop-up of such a page hides with it. A new tab
  waits for the password; a link from another application opens in a space that is
  not locked. A notification of such a page doesn't name it. For MCP clients the
  space has no tabs, and the engine's report and the log come without addresses
  while any space is locked. The settings (Privacy, "Locked spaces") have the time
  without input and the screen saver.
- A version of Summit without locks shows such a space like any other. It
  carries the setting along, and the lock is back in the next version that
  knows it.

On Linux (`linux/common/SpaceLocks.cpp`) a space's menu has **Lock This Space…**,
and then **Lock** and **Remove the Lock…**; the address field has Lock This Space
and Lock All Spaces. The time and the screen are in Preferences › Privacy.

- A window never shows a locked space: when it locks, the window goes to another
  one. Its pages are muted, their media paused and the camera and microphone
  off, and the desktop's player has the title "Summit" for them until the space
  is open. Next and Previous Space pass it over, and resting a drag on its mark doesn't open it. A
  drop on the mark does go there. One space has to stay without a lock.
- The password is asked with the desktop's own dialog, by polkit
  (`linux/common/SystemPassword.cpp`, action `works.airos.Summit.unlock-space`);
  Summit never sees it. The packages install that question. The AppImage can't,
  and asks for a finger that the fingerprint reader knows. Where there is neither,
  the lock can't be turned on; a try at the start of the lock shows that it works.
- The undo of earlier tab changes is gone once a space locked, as an Undo could
  bring its tabs back.
- The MCP server says that a space is locked, answers for none of its tabs, and
  doesn't ask the web processes that have one. The Task Manager calls them "A
  page of a locked space".
- Limits: a notification that a site sends itself still names the site. A player
  in another site's frame is silent, but its title can stay in the desktop's
  player. Your other devices list its open tabs when Sync has open tabs on.

## Tests

- `tests/SpacesTests.cpp` (`summit_spaces`): the default space, adding (Home
  made real first), names, colours, icons, order, the pinned-tab rule with
  and without containers, wrap-around, reordering, deleting (never the last,
  containers forgotten), the limit, and the profile and session form
  (bad ids dropped). `tests/SyncRecordsTests.cpp` `Spaces()`: two devices add
  spaces, a rename and a deletion reach the other, containers stay local.
- `tests/PinsTests.cpp` (`summit_pins`): editing, nesting, damaged folders,
  making pins, a profile that an older version saved in between, fitting
  windows, 300 pins; `Pins()` in `tests/SyncRecordsTests.cpp`: two and three
  devices, an older version that syncs, a lost profile, deletions.
- air/OS, in a QEMU VM (6 cores, 10 GB, llvmpipe) on 2026-12-18:
  - made, renamed (with an icon), recoloured, reordered and deleted spaces
    from the name sheet and the space menu's messages; the last space was
    kept when asked to delete it; a deleted space's tabs went to the first;
  - switched by clicking the foot, Command-Option-Right/Left (wraps) and
    the View menu; Move Tab to Space; selection followed;
  - quit and restarted: the three spaces, their colours, every tab's space,
    the window's space, the pinned tabs and a space's container came back;
  - a space with a container: Command-T in it opened a tab in that
    container; a cookie set there (`who=office`) was not seen by the same
    address in the Home space, which had its own (`who=home`);
  - 3 spaces × 10 tabs of a page that animates a canvas every frame and
    runs a 100 ms timer (plus 6 other tabs): the shown tab ran at 60
    frames a second; the tabs of the hidden spaces reported
    `visibilityState` "hidden", ran no animation frames and their timers
    were throttled (under one tick a second). All 36 tabs' web processes
    used 0.46-0.56 cores together, all of it the shown tab's (the others
    0.00-0.01); switching space made the other space's tab visible and the
    previous one hidden. Web processes held 184 MiB resident each (median,
    counting shared libraries in each); memory is the same as the same
    tabs in one strip, as nothing is kept per space.

- GNOME and KDE, in a nested Wayland compositor (cage) at 1280 × 720 on
  2026-12-22, by looking at screenshots and the written profile:
  - made a space from the **+**, renamed it with an icon, recoloured,
    reordered and deleted it from the menu, by keyboard inside the menus; the
    deleted space's tabs went to the first space;
  - switched by a click on a mark, by keys (wraps), from View › Spaces, by a
    synthetic two-finger swipe (one space per swipe; a vertical one does
    nothing) and by Switch to Tab in the address field; Move Tab to Space
    and Move Tab to New Window; Undo Tab Change after a move and after a
    close made in another space; the marks are reachable with Tab;
  - tabs across the top, in the sidebar, collapsed and in Compact Mode; a
    private window has no foot; GNOME also in the dark style;
  - quit and restarted: spaces, each tab's space, the pinned tabs and the
    space on show came back;
  - a space with a container: a cookie set there was not seen by the same
    address in the Home space, and a new tab in the space still had it.

## Not done

- Per-space bookmarks are not part of #629.
