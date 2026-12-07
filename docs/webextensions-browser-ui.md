# Extensions in the browser's own parts (#359, #373, #374, #377, #389, #391, #392)

How extension APIs reach Summit's toolbar, menus, address field, sidebar and
notifications. Engine side: `WebExtensionContextUIHaiku.cpp` (the
`summit.*` calls from the web process, per-extension UI state) and
`ExtensionPackageRegistryHaiku.cpp`; app side: `BrowserWindowExtensionUI.cpp`.

- **Options pages** open from the extension's toolbar menu, the Extensions
  window or `runtime.openOptionsPage()`. On air/OS, `options_ui` opens the
  page inside the Extensions window by default. Another request for the same
  page keeps the document and its edits. Back to Extensions closes it.
  `open_in_tab: true` and the legacy `options_page` focus or open a browser
  tab. Linux and Android currently use a tab for both choices.
- Firefox MV2 packages can request `browser_style` on their options, sidebar
  and action popup pages. It defaults to true for `options_ui` and
  `sidebar_action`, and false for `browser_action` and `page_action`.
  The stylesheet uses system fonts and colours. Pages can override its rules.
- **Page actions**: a second `WebExtensionAction` per tab, shown per tab
  (`show`/`hide`, else `show_matches` minus `hide_matches`), reset on
  navigation. Kept in MV3 for packages with gecko settings. The snapshot has
  `page_action` entries (`shown`, `pinned`); shown, pinned ones are buttons
  at the end of the address field, unpinned ones are in the overflow menu.
- **Menus**: `GetExtensionMenu(identifier, context, tab, ...)` answers
  `B_WEBKIT_EXTENSION_MENU` for the toolbar button's menu (`action`,
  `browser_action`, `page_action`), the tab strip (`tab`) and the bookmarks
  bar (`bookmark`); `PerformExtensionMenuItem` and `ExtensionMenuClosed`
  fire onClicked (with modifiers, button, viewType, bookmarkId) and onHidden.
  `tools_menu` items are accepted but Summit has no Tools menu to show them.
  `overrideContext` without `showDefaults` makes the page menu the
  extension's items alone (`extension_items_only` in the menu message).
- **Notifications** live in the UI process (one store per extension, shared
  by its pages and kept while a worker restarts); `onClosed` says `byUser`.
  `clear()` takes a notification off the screen by replacing it (same message
  identifier) with one that times out in 1 ms: the notification server has no
  remove message. Extension service workers get `pushManager` but no
  notification permission, so `subscribe()` and `showNotification()` fail.
- **Action extras**: `action.getUserSettings` is the pin state the app
  reports (`NotifyExtensionUIEvent("action.userSettings")`); onClicked gets
  OnClickData; `setIcon` paths resolve against the extension root.
- **Sidebar**: `sidePanel.getLayout` (left), `onOpened`/`onClosed`,
  `sidebarAction.setIcon` (View › Sidebar shows it), the open sidebar is in
  the window's session and opens again once its extension has loaded. On
  air/OS a newly installed Firefox sidebar opens in the front normal window
  unless its manifest sets `sidebar_action.open_at_install` to false. In
  that case the window keeps its current panel. A
  tab's panel (`sidePanel.setOptions` or `sidebarAction.setPanel` with a
  `tabId`) is kept apart from the window's and shown while that tab is.
- **Omnibox**: typing the manifest keyword and a space puts the address field
  in keyword mode: `inputStarted`, `inputChanged` (each with a request the
  `omnibox.suggest` command answers), Enter or a click `inputEntered`
  (Command+Enter a new tab, with Shift in the background), Escape or leaving
  the field `inputCancelled`, Shift+Delete on a deletable row
  `deleteSuggestion`. Chrome's `<match>`, `<dim>` and `<url>` are drawn.
- **Theme**: `theme.getCurrent` reports the window colours the app sends
  (`theme.changed`, also on `B_COLORS_UPDATED`); `update`/`reset` and a
  static theme (the manifest's `theme`) are stored and reported, and go when
  their extension unloads, but Summit draws with the system colours. There is
  one theme for all windows: a `windowId` is accepted and applies to all.

Linux and Android answer the `EXTENSION_UI` browser command (omnibox and
theme accepted, shortcut settings refused) and have none of the app parts.
