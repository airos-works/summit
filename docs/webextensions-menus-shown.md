# menus.onShown, onHidden and refresh (#106)

Firefox's `menus.onShown(info, tab)` fires when Summit opens a page's
context menu, for every extension allowed on the page (with or without items
in it), and `menus.onHidden()` when the menu goes. While it is open an
extension can change its items (`menus.update`, `create`, `remove`) and call
`menus.refresh()`: the menu rebuilds its extension items in place.

`info` carries Firefox's fields for what was clicked: `menuIds` (the
extension's items shown), `contexts`, `editable`, `frameId`, `pageUrl`,
`frameUrl`, `linkUrl`/`linkText`, `srcUrl`/`mediaType`, `selectionText` and
`viewType` ("tab"). Only extensions with host permission for the clicked
frame (or activeTab, for the main frame) are told, as they are the ones that
get items in the menu; Firefox also tells the others, without the URLs.

Menus Summit draws itself fire them too since #374: the toolbar button's
menu (contexts `action`, `browser_action`, `page_action`) and the tab
strip's (`tab`) ask the engine for their items with
`BWebKitContext::GetExtensionMenu` and report the closing with
`ExtensionMenuClosed`. `menus.overrideContext` replaces Summit's items in an
extension page's menu (with the `menus.overrideContext` permission), and
`getTargetElement` finds the clicked element in the frame that asks.

## How

`addExtensionMenusHaiku` (WebView.cpp) remembers the shown menu's context and
which items each extension had in it, and fires
`WebExtensionContext::fireMenusShownEventHaiku`. `menus.refresh` sends
`MenusRefreshHaiku` to the UI process, which posts the extension items again
to the view's owner as `B_WEBKIT_CONTEXT_MENU_EXTENSIONS`.
`BrowserWindow::RefreshPageMenuExtensions` forwards them to the open menu
(a `CancellableMenu`, which tells the window its messenger when it opens and
when it closes), and the menu replaces its extension items in its own
thread. When it closes, `BWebKitView::ContextMenuClosed` fires onHidden.

`menus.refresh()` called before the menu has opened (the usual case: onShown
fires while Summit builds the menu) is kept and applied when it opens.
Summit's MCP `press_key escape` closes an open page menu, so a test can see
onHidden.

## Fixture

`tests/fixtures/extensions/menus-shown/`: right-click a page. The fixture's
item reads "Shown N times, on …" while the menu is open (set in onShown,
then `menus.refresh()`), and `[menus]` console lines (also
`globalThis.events` in the background page) log onShown, the refresh and
onHidden.

Verified on the X399 (25 Oct, fx106 build): a right-click on example.org fired
onShown with `menuIds: ["count"]`, `contexts: ["all", "page"]`, `frameId: 0`
and the page and tab; the open menu then showed the item's new title, "Shown
1 times, on all,page", and MCP `press_key escape` closed it, firing onHidden.
