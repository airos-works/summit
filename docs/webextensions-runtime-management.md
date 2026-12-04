# Enums, permissions, management and runtime (#360-#362, #388, #390)

## Enum objects and constants (#360)

Every enum object and constant of Chrome's types (chrome-types 0.1.468) and
Firefox 140's schemas, for the namespaces Summit has, plus the `events`,
`extensionTypes` and `types` namespaces (enums only), is an attribute on the
`tabGroups.Color` pattern: `WebExtensionAPIEnumsSummit.cpp`. Where the
browsers differ an enum has both browsers' values with Chrome's key spelling.
They differ by package only for `runtime.OnInstalledReason`
(`BROWSER_UPDATE` for Firefox packages, `CHROME_UPDATE` otherwise, and
`onInstalled`'s reason follows) and `runtime.PlatformArch` (Firefox's
`aarch64`, `x86-64`...). The package family comes from the identity:
32 letters a-p is Chrome, a Gecko ID is Firefox
(`WebExtensionPackageFamilyHaiku.h`).

`declarativeNetRequest.MAX_NUMBER_OF_SESSION_RULES` is 5000 for Chrome
packages (Chrome's value) and 30000 for the others: the engine's shared limit
for dynamic and session rules, so that the constant never makes an extension
drop rules the engine would take.

`Event.hasListeners()` exists; `addRules`, `getRules` and `removeRules` throw
"This event does not support rules." (no event here has rules). A
`webRequest` filter accepts every `ResourceType` value, Firefox's too.

## Permissions (#361, #362)

- Names Chrome or Firefox know and Summit has no API for (`topSites`,
  `tabCapture`, `readingList`, `tabHide`, `theme`...) are never granted:
  `permissions.request()` resolves false without asking, `remove()` skips them,
  `contains()` answers false; the manifest's are left out. Unknown names still
  reject. A name added to `WebExtension::supportedPermissions()` wins.
- Granted with nothing more to do: `geolocation`, `background`, `devtools`.
- `clipboardRead`: extension pages may paste (`execCommand('paste')`) and call
  `navigator.clipboard.read()`/`readText()` without a click. Content scripts
  do not get it (WebCore's settings are per page, not per world). Haiku's
  pasteboard has no change count, so each `read()` takes the clipboard anew.
- Firefox 140's `data_collection` (manifest
  `browser_specific_settings.gecko.data_collection_permissions` and
  `permissions.request({data_collection})`): kept as `data_collection:NAME`
  permissions, listed apart in `getAll()` and the events.
- `addHostAccessRequest()` / `removeHostAccessRequest()` check their request
  and resolve; Summit has no toolbar indicator for them yet.
- Firefox packages with `clipboardWrite` have `clipboard.setImageData()`
  (PNG or JPEG, written as PNG).

## management (#388)

The browser answers (`B_WEBKIT_BROWSER_MANAGEMENT`, app `main.cpp`
`ManagementCommand`) from its catalog and each package's manifest:
`getAll`, `get`, `setEnabled` (not for the caller itself), `uninstall`
(always asks), `getPermissionWarningsById` with the `management` permission;
`getSelf`, `uninstallSelf` (asks with `showConfirmDialog`) and
`getPermissionWarningsByManifest` without it. `installType` is
`development` for a package kept as a folder (an unpacked install), else
`normal`. `onInstalled` (also for an update), `onUninstalled`, `onEnabled`
and `onDisabled` reach the other extensions with the permission
(`BWebKitContext::NotifyExtensionsChanged`). Firefox's `install()` rejects
(no themes). Linux and Android answer it from their extension lists as
air/OS does (setEnabled, uninstall with a confirmation, setUninstallURL;
requestUpdateCheck is always `no_update` there).

## runtime (#390)

- `getPlatformInfo`: `os` is `android` on Android; `arch` `arm64` (Chrome) or
  `aarch64` (Firefox); Chrome-style packages also get `nacl_arch`.
- `getBrowserInfo` exists for Firefox and unknown packages only; its version
  is the one in the Firefox user agent extensions get (140.0).
- `setUninstallURL`: the page (http/https, at most 1023 characters) is kept in
  the catalog and opens when the extension is removed.
- `requestUpdateCheck` asks Summit's updater about this extension only:
  `update_available` (with `version`), `no_update` (no store, up to date), or
  `throttled` (asked within the last minute, or a check is running). Each new
  version found for any reason fires `onUpdateAvailable` and installs three
  seconds later in place (Chrome waits for idle; Summit's update keeps the
  extension's data either way).
- `getContexts` lists the extension's frames with their real `documentId` and
  `frameId`, and a side panel's `windowId`; a service worker's context has
  `frameId` -1 and no document fields, as in Chrome.
- `getBackgroundPage` rejects under a service worker ("You do not have a
  background page.").
- `onRestartRequired`, `onBrowserUpdateAvailable`, `onConnectNative`,
  `onEnabled`, `onExtensionLoaded` and `onPerformanceWarning` take listeners
  and never fire; `restart()` does nothing, `restartAfterDelay()` and
  `getPackageDirectoryEntry()` report errors.

## storage.sync

`storage.sync` is a second local database: nothing syncs between computers
(Summit has no account), and the write-rate limits
(`MAX_WRITE_OPERATIONS_PER_HOUR` / `_PER_MINUTE`) are not enforced.
