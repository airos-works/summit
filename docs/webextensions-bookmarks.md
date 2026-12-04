# chrome.bookmarks (#106)

Extensions with the `bookmarks` permission use Summit's own bookmarks (the
bookmarks bar, Other Bookmarks and the Bookmarks tab). The tree is Chrome's:
the root `"0"` holds the bookmarks bar (`"1"`, `folderType: "bookmarks-bar"`)
and Other Bookmarks (`"2"`, `folderType: "other"`). Ids are decimal strings
saved with the bookmarks (`"id"` and the tree's `"nextId"` in the profile), so
they stay the same across restarts. Nodes also carry Firefox's `type`
(`bookmark`, `folder`, `separator`), so separators keep the indexes Summit's
folders have, Chrome's `syncing` (false) and, for bookmarks, `dateLastUsed`
(the date added: Summit records no use). `unmodifiable` is absent, as in
Chrome for anything but managed bookmarks. Firefox packages may use
Firefox's root ids (`root________`, `toolbar_____`, `unfiled_____`,
`menu________` and `mobile______` name Other Bookmarks) and get the roots
back in that form.

| Call | Answer |
| --- | --- |
| `get(id \| [ids])`, `getChildren(id)`, `getSubTree(id)`, `getTree()` | nodes (children for `getSubTree`/`getTree`) |
| `getRecent(n)` | the newest `n` bookmarks by date added |
| `search(query \| {query?, url?, title?})` | bookmarks and folders with every word of `query` in title or address; `url`, `title` match exactly |
| `create({parentId?, index?, title?, url?, type?})` | a bookmark (with `url`), folder or (Firefox's `type: "separator"`) separator; default parent Other Bookmarks |
| `move(id, {parentId?, index?})`, `update(id, {title?, url?})` | the changed node |
| `remove(id)`, `removeTree(id)` | `remove` refuses a non-empty folder |
| `onCreated`, `onRemoved`, `onChanged`, `onMoved` | every change, the user's own and imports included |
| `onImportBegan`, `onImportEnded` | around Summit's own import (File › Import Bookmarks and History), its `onCreated` events between them |
| `onChildrenReordered` | exists; Summit has no command that sorts a folder, so it does not fire |

The bar and Other Bookmarks cannot be renamed, moved or removed; addresses
Summit does not keep as bookmarks (`data:` and the like) are refused.

## How

- Engine: `chrome.bookmarks` (`WebExtensionAPIBookmarksHaiku`; upstream's
  `WebExtensionAPIBookmarks` stays disabled) validates arguments and sends one
  `BookmarksQueryHaiku(method, argumentsJSON)` message, which becomes a
  `B_WEBKIT_BROWSER_BOOKMARKS` browser command answered with
  `RespondToBrowserCommandWithData`.
- Events: `BWebKitContext::NotifyBookmarksChanged(event, id, json)`; the
  controller dispatches `DispatchBookmarksEventHaiku` with Chrome's
  `(id, info)` arguments.
- Browser: `BrowserWindow::BookmarksCommand` and
  `BrowserWindow::ReportBookmarkChanges` (`BrowserWindowFeatures.cpp`). Every
  normal window compares the bookmarks with the last state reported whenever
  they change (one shared snapshot under a lock, so each change is reported
  once): removed nodes (the top of a removed folder only), moves to another
  folder or out of order with the siblings that stayed, new nodes, and title
  or address changes.

## Fixture

`tests/fixtures/extensions/bookmarks/`: install it and read the
`[bookmarks]` lines; then edit bookmarks in Summit to see the events.

Verified on the X399 (24 Oct, bm106 build 7a9f7fe): every call above,
including `search('text')` and `get(id)`, the four events, the refusals (a
non-empty folder, renaming the bar, moving a folder into itself, a `data:`
address, a missing id) and `onCreated` for a page bookmarked with
Bookmarks › Bookmark This Page.
