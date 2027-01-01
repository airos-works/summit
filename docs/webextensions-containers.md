# Containers and contextualIdentities (#106, #634, #635)

Tabs can belong to a container, as in Firefox: each container keeps cookies
and site storage (local storage, IndexedDB, service workers, caches) of its
own, apart from the profile's and from the other containers'. A new profile
has Firefox's four (Personal, Work, Banking, Shopping). Preferences ›
Containers makes, renames, recolours and removes them; extensions such as
Firefox Multi-Account Containers can too.

## In the browser

- File › New Container Tab › *container* opens a tab in it; a page's link menu
  has Open Link in New Container Tab.
- A container's tab has a line of its colour along the bottom of the tab
  (dashed for a temporary container).
- The New Tab button's menu (secondary click on air/OS) offers a tab without
  a container, a new temporary container, each container, and Manage
  Containers….
- The tab menu's **Reopen in ▸** opens the tab's address in a new tab of
  another container (or none, or a new temporary one) in its place; the old
  tab's history and data stay in its container.
- Links, `target=_blank` and `window.open()` from a container's page open in
  the same container (also pop-up windows); Duplicate Tab keeps the
  container, and so does a tab dragged out of its window or moved with Move
  Tab to New Window (both move the live page, its history with it).
- Clearing data clears every container's too, as Firefox does: Preferences ›
  Privacy (cookies and site data, cache, a time range or chosen sites) and
  extensions' `browsingData` without a `cookieStoreId`. The Site data list
  shows each site once, with its data in all containers added up.
- The session keeps each tab's container: restored tabs open in it again
  (a tab of a container that is gone opens without one).
- When a container is removed (by an extension), its tabs close and its data
  is erased; its directory goes at the next start.
- Private windows have no containers.
- `SUMMIT_CONTAINERS=0` starts the profile without containers (the engine
  then answers `contextualIdentities` with Firefox's "Contextual identities
  are currently disabled").

### Preferences › Containers (#635)

Without any extension: create a container (name, Firefox's colours and
icons), rename it, change its colour or icon, or delete it (after asking:
its tabs close and its data is erased). Each container lists the sites that
always open in it (add and remove them there), and the website data it
keeps, with **Clear Website Data…** for that container alone. **New tabs open
in** chooses the container of New Tab, Command+T and the New Tab button: no
container (the default), a new temporary container, or one of the
containers. Links, Open Link in New Tab and tabs that already have a
container are not affected; private and Tor windows never use one.

The closed tabs and windows and the archived tabs of a deleted container leave
their lists, and Undo does not bring its tabs back: none of them opens again
outside the container it was in. The same is done at start for containers that an
older version deleted, when the whole list of containers could be read and none
that was lost lies beside it (`containers.json.bad`).

An open tab whose container is not in the list any more, because the list was
lost or an older version deleted the container, is restored with its address and
title, but is not loaded: that would use the profile's cookies. Showing it asks
whether to open the page without a container or close the tab. Typing another
address in it opens that without a container. Until the answer the session keeps
the container's number, so a tab is right again when a lost list comes back, and
the tab is neither synced nor cleaned up. Older versions open the same session,
such a tab without its container. (A container that is deleted closes its tabs.)

A pin has its container's name, and another device, or this one after the
container was lost or deleted, can have none of that name. Opening such
a pin asks the same question before anything is loaded; **Open all** of a folder
of pins asks once for all of them (air/OS and Windows). The answer is kept for the pin on
this device alone, so it asks once; the pin itself and the other devices stay as
they are. Without an answer the pin opens in its container as soon as there is
one of that name. **Reopen in Container** chooses one for the pin everywhere.

A container that is renamed keeps its earlier names on this device
(`earlierContainerNames` in the profile, not synced), so its pins go on opening
in it. Another container that has such a name now comes first and takes it over,
and a deleted container's names go with it. A pin whose tab is still
in the window, loaded or not, stays in the container that tab has. Containers renamed before Summit
kept these names have none: their pins ask once.

With a deleted container also go: the history of its own if it has one, its
website rules, its choice for new tabs and for a space's new tabs (none then),
the pages it tracked for Since Last Visit, its proxy with its sign-in (air/OS),
its HSTS hosts, its cache with site icons and compiled scripts (Linux), and its
unfinished downloads.

These belong to the profile and stay:

- pages in the shared history, typed addresses and what was typed into forms;
- the downloads list and the files;
- pins (one names its container, and opens without one while there is none of
  that name) and bookmarks;
- what is set for a site: page tweaks, zoom, shields, permissions, feeds,
  certificate exceptions;
- the reading list with its copies;
- the profile's backups of the last days;
- site icons on air/OS;
- what extensions keep in their own storage.

These changes go through the engine as an extension's
`contextualIdentities.create`, `update` and `remove` do, so extensions hear
`onCreated`, `onUpdated` and `onRemoved` for them.

### A history of its own (#1318)

Preferences › Containers has the switch **Own history** for each container that
is not temporary, off at first. The pages visited in the container's tabs,
their suggestions in the address field, where typed addresses led, what is
typed into forms and the frequent sites that look-alike addresses are compared
with are then the container's alone, and the shared ones don't show there. It
begins empty. Turning it off asks whether its pages go to the shared history
or are deleted; Return and Escape change nothing.

- The **History page** then has a choice (all, the shared one, or one
  container's), and a container's pages have its name and a dot of its color.
  The History menu lists the pages of the selected tab's history. On air/OS
  Mobile, the list names the container beside the site.
- **Clear History** clears all of them. In Preferences › History and data,
  **History to clear** chooses one. Clearing on quit, Clear Form History and
  Forget This Site always cover all, and deleting the container deletes its
  history.
- Its tabs are never written to the profile's archive (Recently Cleaned), which
  other containers share: they stay open however long they are not used, and when
  Close Unpinned Tabs of This Space closes them, Undo brings them back, for as
  long as it is offered.
- Closed tabs, bookmarks, smart folders, zoom, permissions, statistics, icons
  and the downloads list stay shared, as the switch says of closed tabs and
  downloads. A closed tab opens again in its container only, and leaves the list
  when the container is deleted. An own history is not synced, and neither are
  the open tabs of such a container.
- Extensions with the `history` permission see the shared history only; one that
  clears the history clears all. Hardened mode for unfamiliar sites counts
  visits in the shared history only.

The files are `own.json` and `form-history.json` in the container's folder
(`<profile>/WebKit/Containers/<id>/`), and `Containers/own-history.json` notes
which containers have one (`src/core/ContainerHistory.h`,
`src/ui/ContainerHistory.cpp`). An older version of Summit leaves them alone
and writes the pages it visits there to the shared history. GNOME and KDE have
the same ([linux.md](linux.md)).

### Temporary containers (#634)

**New Temporary Container** (the New Tab button's menu, File › New Container
Tab, the link menu's **Open Link in New Temporary Container**, the tab menu's
Reopen in ▸, or New tabs open in) makes a container with a random two-word
name ("Amber Otter") and colour, the circle icon, and a dashed line under its
tabs. Two temporary containers share nothing.

It is removed, with its cookies and site data, once no tab holds it: no open
tab in any window, and no Reopen Closed Tab entry. A closed tab of a
temporary container stays in Reopen Closed Tab for 2 minutes (reopening it
in time brings it back in its container); then the entry goes, and the
container a few seconds later. A container made in the last 10 seconds is
kept until its first tab is there. Removal is the engine's
(`contextualIdentities.onRemoved` fires; the data store's contents go at
once and its folder at the next start).

The profile lists the temporary containers (`temporaryContainers` in
profile.json). At every start, last run's are removed with their data, so a
crash leaves nothing behind for long. When the session is restored, a tab
that was in one opens in a fresh, empty temporary container of the same name
and colour (one per old container, so tabs that shared one share the new
one). Renaming a temporary container in Preferences keeps it (it is no
longer temporary). A website rule cannot name a temporary container.

### Website rules: always open a site in a container (#635)

A rule sends a site and its subdomains to a container
(`containerRules`: `{host, container, name}` in profile.json). The tab menu's
**Always Open This Site in ▸** (on air/OS This Site ▸ Always Open in ▸) sets one for the tab's site (its registrable
domain, `www.facebook.com` → `facebook.com`) and moves the tab now; Any
Container removes it. Preferences › Containers lists and edits them. The
longest matching host wins (`mail.example.com` over `example.com`).

A top-level http(s) navigation whose rule names another container than the
tab's is not loaded there: it opens in a new tab of that container next to
it (selected if the tab was), and the tab it came from closes when it showed
nothing yet (a new tab, a link from another application). Links from other
applications follow the rules the same way. Private, Tor and off-the-record
tabs have no containers and are never moved.

A navigation moves at most once:

- The tab a rule opened keeps its first page's loads: that navigation's
  server redirects, and navigations the page starts by itself, stay in it,
  so two rules that send sites back and forth cannot bounce a page between
  containers. The user's own next navigation in it (typed, a bookmark, a
  click) follows the rules again.
- A redirect is checked like the navigation it continues (a sign-in that
  redirects to a site with a rule moves there, once).
- A form submission (POST or GET) is never moved or sent again: it goes on
  in its tab, and the window says that the site opens in its container,
  with a button that opens the address there as a new page.

On air/OS the rules are applied in Summit's navigation filter
(`LinkPrivacyService::NavigationFilter`, which also removes tracking
parameters), before the request is sent; the engine drops a navigation the
filter answers `B_WEBKIT_NAVIGATION_DROP`. On Linux (GNOME and KDE) they are
applied in the main frame's navigation policy decision
(`Browser::routeToContainer`, linux/common/Containers.cpp), with the same
core rules; reloads and back/forward are not moved there either.

Temporary containers, New tabs open in, the rules and Preferences ›
Containers are in the air/OS, GNOME, KDE and Windows front ends (docs/linux.md
describes the Linux menus and markers). Android has the four containers
(#548, docs/android.md) but none of these yet. Matching and the move-once rules
are in `src/core/ContainerRules.cpp` and tested on the host
(tests/CoreTests.cpp).

Rules sync with "Preferences and site settings" (#683, [sync.md](sync.md)).
A container's identifier is a device's own, so the record names the
container: `s/containerRules/<host's hash>` is `[host, container name]`, and
the receiving device uses its (first) container of that name. The containers
themselves do not sync. A rule for a name the device has no container of
waits: it does nothing, Preferences › Containers shows it, and it applies
once a container of that name exists. Renaming a container renames it in its
rules on the other devices too, where they wait if the new name is unknown.
Deleting a container deletes its rules everywhere. A rule set for a
temporary container cannot exist, so none is sent.

An off-the-record visit (#345, [off-the-record.md](off-the-record.md)) from a
container tab gets a fresh private session of its own, not the container's;
when the visit ends the tab goes back to its container. A "Visit Normally"
answer given in a container tab applies to all containers (it is kept on the
default context, which containers ask).

## For extensions

Store identifiers are Firefox's where Firefox has them: the profile's own
store is `firefox-default`, a container's is `firefox-container-<id>`
(private stores keep `ephemeral-<n>`; the older `persistent-<n>` of the
profile's store is still accepted).

| API | Summit |
| --- | --- |
| `contextualIdentities.query({name?})`, `get(id)` | the containers, in order: `{name, icon, iconUrl, color, colorCode, cookieStoreId}` |
| `create({name, color, icon})`, `update(id, {name?, color?, icon?})`, `remove(id)` | as Firefox (Firefox's colours and icons; unknown ones are refused); `remove` closes the container's tabs and erases its data |
| `move(ids, position)` | reorders; fires `onUpdated` for each moved container |
| `getSupportedColors()`, `getSupportedIcons()` | the palette (`{color, colorCode}`) and icons (`iconUrl` empty: extensions draw their own) |
| `onCreated`, `onUpdated`, `onRemoved` | `{contextualIdentity}`, for changes by any extension |
| `Tab.cookieStoreId` | `firefox-default`, `firefox-container-<id>` or `ephemeral-<n>` |
| `tabs.create({cookieStoreId})` | opens the tab in that container (needs `cookies`, as in Firefox); a private window refuses a non-private store |
| `tabs.query({cookieStoreId})` | one store or a list |
| `cookies.*({storeId})` | a container's cookies, also while none of its tabs is open |
| `cookies.getAllCookieStores()` | the profile's store, every container's, and private stores with open tabs, each with its tabs |
| `browsingData.remove*({cookieStoreId})` | a container's data (cookies, local storage, IndexedDB, caches, service workers; `since` and `hostnames`/`origins` honoured); `firefox-default` is the browser's usual removal |

Two fixes Multi-Account Containers needed besides: `permissions.contains()`
answers `false` for a permission Summit does not have (it asked for
`proxy` when its panel opened and stopped at the error), and
`tabs.query({windowId: -1})` (`WINDOW_ID_NONE`, from
`windows.onFocusChanged`) answers no tabs instead of an error.

Firefox's `firstPartyDomain` behaves as in Firefox with first-party
isolation off (since 30 October 2026): cookies report `firstPartyDomain: ""`,
`""` and `null` match every cookie in `get`, `getAll` and `remove`, another
domain matches none, and `set` refuses one (Firefox would keep such a cookie
in a jar of its own that no page reads; Summit has no such jar, and the
shared one would hand it to the site). A container is
the profile's in everything else: history, bookmarks, permissions,
certificate exceptions and downloads are shared, as in Firefox. A container can
have a history of its own (#1318, above).

Multi-Account Containers logs "menus.create(): identifier is already used"
now and then: it recomputes its page menu on `tabs.onActivated` and on the
page's `webRequest.onCompleted`, removing its items and creating them again
after an `await`; a page that loads within that time (a new tab of a fast
site: the two events came 36 ms apart) runs the two out of order. Summit
fires each event once and starts an extension with no menu items (checked by
restarting one); Firefox reports the same failure for the same race.

## How

- Engine: `ContextualIdentitiesHaiku` (UIProcess/haiku) keeps the list in
  `<profile>/WebKit/Containers/containers.json` and a persistent
  `WebsiteDataStore` per container under `Containers/<id>/` (Cache, Data),
  made on first use. A container's store has a session identifier of its own
  range (2^48 + id), so both processes turn it into `firefox-container-<id>`
  and back without a table (`WebExtensionCookieStoreIdentifier`).
  `firefox-default` is `PAL::SessionID::defaultSessionID()`, which the Haiku
  port never gives a store; the UI process reports the profile's store so.
- `WebViewContextHaiku::createContainer` gives a container's pages that store
  and everything else of the profile's context (one process pool, the
  extension controller, downloads, site permissions, certificate
  exceptions). `BWebKitContext(profile, container)` is its public face;
  views of the profile and of its containers are tabs of one window
  (`SetBrowserWindowTabs` accepts them together).
- Host API: `BWebKitContext::GetContainers`, `SetContainerListener`
  (`B_WEBKIT_CONTAINERS_CHANGED`), `CreateContainer`, `UpdateContainer`
  and `RemoveContainer` (the browser's own changes, fired to extensions as
  theirs), OPEN_TAB's `container`, and `B_WEBKIT_NEW_PAGE_REQUESTED`'s
  `container`. On WPE the extension host's requests `createContainer`,
  `updateContainer` and `removeContainer` do the same for Linux.
- Summit: `summit::Containers` (src/ui/Containers.cpp) keeps a context per
  container, made on the application thread, for windows to open tabs in;
  `BrowserWindow::Tab::container`, the session's `containers` list.
- The extension API: `WebExtensionAPIContextualIdentities` →
  `ContextualIdentitiesQueryHaiku` (UIProcess/Extensions/haiku/
  WebExtensionContextAPIContextualIdentitiesHaiku.cpp); events through
  `DispatchContextualIdentitiesEventHaiku`.

## Verified (laptop, 30 Oct 2026, engine + app containers4)

- Isolation: tabs of the profile, Personal and Work logged in to one page as
  three users (a cookie and `localStorage` each); other tabs of each store
  saw only their own user, Banking saw neither.
- Persistence: after quitting and starting again the tabs came back in their
  containers and each still saw its own cookie and local storage.
- Multi-Account Containers 8.3.8 (AMO): starts without errors from the API;
  its panel lists the four containers; clicking one opens a tab in it;
  "Always open this site in Banking" shows its confirmation page for a new
  tab of the site and *Open in Banking container* reopens it in Banking;
  deleting a container closes its tabs and removes it.
- API: create/update/move/remove/query/get with events; bad colours and
  unknown containers refused; `tabs.create`/`query` with `cookieStoreId`;
  `cookies.getAll`/`set` on container stores (none leaking into
  `firefox-default`); `getAllCookieStores()` with all containers;
  `browsingData.removeCookies`/`removeLocalStorage({cookieStoreId})` clears
  that container only.

Not checked by eye: the File menu's New Container Tab submenu and the link
menu's Open Link in New Container Tab (the same code path as the MCP
`open_tab` tool's `container`, which was used). The tab colour line was.

Test kit: `tests` are by hand: an echo page that sets a cookie and
`localStorage` from `?login=NAME`, a profile with the extension unpacked
(catalog entry, `SUMMIT_EXTENSION_DEVELOPER_MODE=1`), and the MCP
`open_tab` tool's `container` argument.
