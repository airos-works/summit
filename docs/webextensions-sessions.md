# chrome.sessions (#106)

Extensions with the `sessions` permission see the tabs and windows closed
in their profile across restarts (the latest 25, excluding private windows), as Chrome's
`sessions` API does, and keep Firefox's per-tab and per-window values.

| Call | Answer |
| --- | --- |
| `getRecentlyClosed({maxResults?})` | Session objects, newest first: `{lastModified, tab}` or `{lastModified, window: {tabs}}` (a window closed with one tab counts as a tab) |
| `restore(sessionId?)` | reopens that session (default: the newest) in the front window, or a new window for a window; returns the reopened tab or window with its live IDs |
| `forgetClosedTab(windowId, sessionId)`, `forgetClosedWindow(sessionId)` | Firefox's: drops it |
| `getDevices()` | `[]` because [Summit Sync](sync.md) leaves tabs and sessions on each device |
| `setTabValue`/`getTabValue`/`removeTabValue`, `setWindowValue`/... | Firefox's; kept with the session across restarts (#384) |
| `onChanged` | a tab or window closed, restored or forgotten (Reopen Closed Tab too) |

Without the `tabs` permission or access to the site, closed tabs come
without `url`, `title` and `favIconUrl`, as in Chrome.

## How

`WebExtensionAPISessions` sends `SessionsQueryHaiku` (forwarded as a
`B_WEBKIT_BROWSER_SESSIONS` browser command; the UI process strips what the
extension may not see) and `SessionsValueHaiku` (answered in the UI process
from the tab registry's extras, and given to the browser as a TABS "sessionValue" command to keep with its session). Summit records closes in
the shared profile. Cleared visits and forgotten sites also clear matching
recently closed pages. Each tab in a closed window has its own session ID. Restoring one
reopens that tab in the current window and leaves the siblings under their
original IDs. Restoring the window reopens the remaining tabs. Session IDs
stay unique across restarts, including for windows saved by older builds. On air/OS, the browser reports changes with
`BWebKitContext::NotifySessionsChanged`.

## Fixture

`tests/fixtures/extensions/sessions/`: install it and read the `[sessions]`
lines.

Verified on the X399 (24 Oct, bm106 build): a closed tab was listed and
restored, tab and window values were set, read and removed, `onChanged`
fired for the close and the restore, and missing sessions and tabs were
refused.

On air/OS x86_64 and arm64, Android, GNOME and KDE, an extension closed a tab,
retained its session ID across an application restart, and restored the
original URL. The restored entry disappeared from `getRecentlyClosed()`.
On each shell, `tabs.get(restored.tab.id)` returned the reopened tab, with
the same index and window ID. On air/OS, GNOME and KDE, restoring a
two-tab window returned its new window ID and both new tab IDs in order.

The X399 restored the middle tab of a closed three-tab window. After Summit
restarted, the extension restored the original window ID and got the two
remaining URLs in order. Android restored individual tabs from a window saved
in the older profile format.
