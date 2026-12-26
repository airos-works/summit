# chrome.history (#106)

Extensions with the `history` permission use Summit's own history (the
History tab and address-field suggestions). Private windows leave none.
An extension never sees the pages of a container with a history of its own
(#1318; it still sees its open tabs). `deleteAll` and `browsingData` clear
those as well.

| Call | Answer |
| --- | --- |
| `search({text, startTime?, endTime?, maxResults?})` | pages last visited in the range (default: the last 24 hours, 100 at most) whose address or title contains every word of `text` (empty: all), most recent first |
| `getVisits({url})` | one VisitItem per retained visit time, with its transition and `referringVisitId` (the tab's previous visit for a link followed in it, else `"0"`) |
| `addUrl({url, title?, visitTime?, transition?})` | records a visit of that transition |
| `deleteUrl({url})` | removes the page |
| `deleteRange({startTime, endTime})` | removes the visits in the range; a page goes when none of its visits is left |
| `deleteAll()` | clears history, as History › Clear History |
| `onVisited` | each visit Summit records outside private windows, and `addUrl` |
| `onVisitRemoved` | `deleteUrl`, `deleteRange` and `deleteAll`, Summit's own Clear History (History, Preferences, Forget a site) and `browsingData` (pages left without visits) |
| `onTitleChanged` (Firefox) | a page of the history visited again with another title |

Item `id`s are a hash of the address; `typedCount` counts the visits typed in
the address field. Times are milliseconds since the epoch, or (Firefox) a
`Date` or a date string.

## How

- Engine: `chrome.history` (`WebExtensionAPIHistory`) validates arguments and
  sends one `HistoryQueryHaiku(method, argumentsJSON)` message. The UI process
  turns it into a `B_WEBKIT_BROWSER_HISTORY` browser command (`method`,
  `arguments`); the browser answers with
  `BWebKitContext::RespondToBrowserCommandWithData` (JSON).
- Events: the browser calls `BWebKitContext::NotifyHistoryChanged("visited" |
  "removed", json)`; the controller dispatches `history.onVisited` /
  `onVisitRemoved` (new listener types at the end of the Haiku block) to
  extensions with the permission.
- Browser: `BrowserWindow::RecordVisit` (every visit) and
  `BrowserWindow::HistoryCommand` (`BrowserWindowFeatures.cpp`).

## Fixture

`tests/fixtures/extensions/history/`: install it, open
`https://example.com/?history`, and read the `[history]` lines.

Verified on the X399 (24 Oct, hist106 build): visiting the page fired
`onVisited`; `search` found it (title, visit count 1); `getVisits` returned
one visit; `addUrl` fired `onVisited` and was found; `deleteUrl` fired
`onVisitRemoved` and the search then found nothing; an invalid URL was
rejected. `deleteAll` and `deleteRange` were not exercised.
