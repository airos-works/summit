# Extensions in the browser's own parts (#359, #373, #374, #377, #389, #391, #392)

How extension APIs reach Summit's toolbar, menus, address field, sidebar and
notifications. Engine side: `WebExtensionContextUIHaiku.cpp` (the
`summit.*` calls from the web process, per-extension UI state) and
`ExtensionPackageRegistryHaiku.cpp`; app side: `BrowserWindowExtensionUI.cpp`.

- **Options pages** open from the extension's toolbar menu, the Extensions
  window on air/OS, or from `runtime.openOptionsPage()` on any port.
  By default, `options_ui` opens inside the Extensions window or Android
  Extensions screen. Another request for the same
  page keeps the document and its edits. Back to Extensions closes it.
  `open_in_tab: true` and the legacy `options_page` focus or open a browser
  tab on all ports.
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
  remove message. A service worker at the extension’s own origin uses its
  approved `notifications` permission for `registration.showNotification()`.
  On air/OS, visible push subscriptions use that same grant. The network
  process checks it again before delivering an incoming push.
  To test on air/OS, run `service.py` from the `worker-push` fixture with
  Python and `websockets`. Start Summit with
  `SUMMIT_PUSH_SERVICE=ws://127.0.0.1:18996/` and install the fixture’s
  manifest and worker. In the worker, call `subscribeForTest()`, then press
  Enter in the service terminal to deliver one notification.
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
- **Themes** colour the toolbar, address field and tabs on air/OS, Android,
  GNOME and KDE. A static Firefox theme or `theme.update()` can also display
  a packaged `images.theme_frame` at the top right of the tab strip.
  `theme.update(windowId, theme)` overrides the global theme for that window.
  `theme.reset(windowId)` restores its inherited colours and image.
  `theme.getCurrent()` reads the last focused window.

For extension UI support by platform, see [Extensions](extensions.md).
