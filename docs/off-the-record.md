# Off-the-record visits (#345, Request-OTR, 11 December 2026)

Some sites are visited by people who need to hide the visit from someone with
access to their computer: domestic-violence and sexual-health help lines, for
instance. An off-the-record visit keeps one site, in one tab of a normal
window, out of everything Summit records, and forgets its cookies and site data
when the tab leaves the site or closes. It is Brave's Request-OTR, done the
Summit way.

## What the user sees

- **The prompt.** A site that asks for it, with the response header
  `Request-OTR: 1` on an https main-frame page, or a site on the bundled list
  (Brave's `request-otr.json`, `resources/request-otr`), is not shown at once.
  The tab shows **Visit Off the Record?** in the style of the Safe Browsing
  warning, with a short explanation, **Visit Normally** and **Visit Off the
  Record**, and a note that off the record is not invisible (the network can
  still see which sites are visited).
  - For a listed site the question comes before any connection to it. For the
    header, it comes when the response arrives, before the page is committed;
    the cookies that response sets are held back and dropped (see below).
  - **Visit Off the Record** loads the address again in a fresh session of its
    own (below).
  - **Visit Normally** loads it in the window's session and does not ask again
    for that host until Summit quits. The choice is not saved anywhere.
  - Until the answer the address is in no list either: not among the closed
    tabs, not in Recently Cleaned, and the session keeps the tab as a New Tab.
    A tab that showed a page before keeps that one, also the same address
    after **Visit Normally** and a restart, until **Visit Off the Record** is
    chosen (air/OS, `BrowserWindow::LeavesNoRecord`, `ListedPage`).
  - An https site can ask only when it answers. Until a page of it is there,
    the lists of closed tabs and the tabs that other devices see have the page
    that answered before in the tab (`BrowserWindow::ListedPage`). A tab
    without one, also one that failed, was stopped or has not loaded since a
    restart, is left out, and Summit doesn't close it for its age. The session
    file marks it by an empty title. Windows (`Tab::answeredPage`) has the same
    rule also for http, marks it by a last use of 0 as well, and takes the
    address of the page on its way out of the back list that a closed tab
    keeps. Undo still brings such a tab back while Summit runs. A pin's own
    address counts as answered.
- **Reload Off the Record** in the tab's menu and in the page's context menu
  starts a visit for any http(s) page, asked or not. In an off-the-record tab
  both menus offer **End Off-the-Record Visit** instead.
- **The indicator.** An off-the-record tab shows a small masquerade mask in the
  purple of private windows, at the left end of the address field, before the
  shield (and the camera and microphone icons). It is a drawn glyph, like the
  others there; its tooltip says what it means. A click opens a menu naming the
  site and how long its data lives, with **End Off-the-Record Visit**, which
  takes the tab to the home page in the window's session.
- **The visit's tabs.** Pages that an off-the-record tab opens (`window.open`,
  pop-ups, links to a new tab) are tabs of the same visit, next to it, sharing
  its session. So are links opened in a new tab from it and Duplicate Tab when
  the address is on the visit's site. The visit ends when its last tab leaves
  the site or closes.
- **Leaving the site.** A page of another site (link, typed address, redirect,
  history) ends the visit for that tab: the tab moves to the window's own
  session and loads the address there.
- **Searches.** The address field, its suggestions, the page's menu and the
  Search button for selected text use the search engine of private windows
  (#778). The results are another site's page, so they end the visit or open
  in an ordinary tab, as links to other sites do.
- Private and Tor windows never ask: their sessions are already unrecorded.
  Reload Off the Record is not offered there.

## What off the record means

Nothing in Summit records the visit:

- no History entry and so no address-field suggestion; no closed-tab or
  closed-window entry; the session file keeps the tab as a New Tab;
- no favicon file (the icon is kept in memory for the tab strip);
- no Reading List, site zoom, form history, AutoFill or password saving, no
  passkeys made without asking, no "always" answers to permission prompts, no
  saved protocol handlers;
- shield changes and the shield panel act as in private windows (the private
  session's choices); privacy statistics are not counted;
- a certificate the user accepts is trusted for the visit only;
- the MCP server lists the tab only as `offTheRecord` unless Preferences ›
  Developer allows private windows;
- its downloads are kept in the Downloads folder (a notice says so) but are
  private-session entries, not listed in a normal window's Downloads panel.

The visit's session is a private `BWebKitContext` made for it by the
application, as for private windows: cookies, local storage, IndexedDB, cache
and HSTS live in memory only and go with the context. It is a new one for each
visit, also for a tab of a container (not the container's). Extensions allowed
in private windows run there as they do in private windows, but the visit's
tabs are not in the extensions' tab lists. The rest of the window, other tabs
of the same site included, is unaffected: their cookies stay.

## How it works

- `src/core/RequestOtr.{h,cpp}`: the list parser (hosts of `include`
  patterns; rules with `exclude` entries and wildcard hosts are skipped), the
  visit's site (registrable domain, or the host) and the on-site test. Host test
  `tests/RequestOtrTests.cpp`.
- `src/main.cpp`: at start the list (resource `request-otr`, plus a
  `request-otr.json` of the same format in the profile folder) is given to the
  normal context as `"request-otr"` site policies (host 1). Private and Tor
  contexts get `"*"` 0. `kOffTheRecordRequest` makes a visit's context
  (`SetUpPrivateSession`, shared with the private windows' context), gives it
  `"*"` 2 and its site 1, and answers `kOffTheRecordReady` with a token;
  `kOffTheRecordEnded` drops it (downloads cancelled, as for a private
  session). Settings that private sessions share reach the visits' contexts too
  (`PrivateSessionContexts`).
- `src/ui/OffTheRecord.h`, `src/ui/BrowserWindowOffTheRecord.cpp`: the
  messages, the visit object (shared by its tabs; the last one's release posts
  `kOffTheRecordEnded`), the prompt, menus and the indicator's menu.
  `BrowserWindow::MoveTabToSession` swaps a tab's page view into another
  session. `BrowserWindow::Unrecorded(tab)` is the one predicate every recorder
  asks (the window is private, or the tab is off the record); checks about the
  window itself (its colours, title, menus) still ask `fPrivate`.
- Engine (`#if USE(SUMMIT)`):
  - `UIProcess/haiku/WebView.cpp`: the navigation action policy asks for a
    listed host; the response policy asks for `Request-OTR: 1` on https; in a
    visit's context (`"*"` 2) any main-frame navigation off the site is
    stopped with reason `leave`. Each sends `B_WEBKIT_REQUEST_OFF_THE_RECORD`
    (`url`, `reason`) to the window and ignores the navigation (WebKit error
    102, which Summit shows no error page for).
  - `NetworkProcess/curl/NetworkDataTaskCurl.cpp`: cookies used to be stored
    when the response arrived, before the policy answer. For a top-level https
    response with `Request-OTR: 1` they are now held until the answer and
    stored only if the response is used, so the prompt's page leaves no
    cookie in the normal session.
  - `NetworkProcess/soup/NetworkDataTaskSoup.cpp` does the same on WPE
    (#546). The top-level response handler takes the cookies before libsoup
    fills its jar. An accepted response passes them to that session's jar
    under its normal cookie policy. An ignored response releases them.
    Intermediate redirects and subresources keep their usual behaviour.
  - `BWebKitContext::SetSitePermission` accepts `"request-otr"`.

## Ports

**Linux (WPE)** uses the shared cookie handling above (`linux/common/OffTheRecord.cpp`,
`Browser.cpp`): the list (built in, plus `~/.config/summit/request-otr.json`)
and `decide-policy`'s navigation action ask before a listed host is
requested; its response policy asks for `Request-OTR: 1` on https. The
prompt is a page under `about:blank#off-the-record` whose links carry a
token (as Safe Browsing's warning). A visit is an ephemeral
`WebKitNetworkSession` set up as private sessions are (`setUpSession`), held
by its tabs (`Tab::fOtr`); moving a tab to it or back makes the tab's page
again (`Browser::moveTabToVisit`), without its back/forward list. A main-frame
navigation off the site is stopped and loaded in the window's session.
`window.open` pages and links opened in new tabs on the site join the visit.
`Tab::unrecorded()` is the recorder predicate (history, sessions, closed tabs,
zoom, the Privacy Report, bounce tracking, passwords, feeds, the Reading
List, web apps, remembered permissions). The mask is a header-bar button
(GNOME) or a toolbar button (KDE), with the site and End Off-the-Record Visit;
Reload Off the Record and End Off-the-Record Visit are in the tab and page
menus. See `kit/ui/steps/otr.txt` (GNOME),
`otr-kde.txt`, with `PRE_SH` writing a `request-otr.json` that lists
127.0.0.1. The lists of closed and cleaned-up tabs and the
tabs other devices see leave out a tab until a page has come from its site
(`Tab::answered`), also a background tab that was not shown yet and one whose
question is open, and the clean-up doesn't close it; Undo brings it back from
memory. A tab that loads its next page is listed with the page it shows. The
session file marks an unanswered address by a last use of 0.

**Android (WPE)** uses the list and a wpeview response-policy callback
before committing a marked HTTPS document. Either choice opens the URL
with a fresh GET, even after a form submission. The original request,
including any submitted data and existing cookies, has already reached
the server when the header arrives. Reload Off the Record also leaves
the original normal visit in history.

A visit owns an ephemeral `WebContext` and network session. Same-site
tabs, including popups, share it across page discards. Its tabs appear in
the private tab switcher and stay out of session restore and extension
tab lists. A new tab whose site has not answered yet is in the saved session
only while Summit is in the background (#918). Leaving the site by link,
typed address or redirect opens the destination normally. Summit stops cross-site form submissions in a visit
and asks the user to end the visit first. The page menu starts or ends
the visit for this tab. The address field identifies the visit.

**Windows** (#902, `windows/OffTheRecord.cpp`) has the list built in, plus
`request-otr.json` in the profile's folder. The question is one of
`SiteWarnings.cpp`: asked where a tab loads an address and for each
navigation, before the site is contacted, in the page's place with its
buttons in the notice bar. A visit is a `WKWebsiteDataStore` in memory that
its tabs hold (`Tab::offTheRecord`), with the preferences and page scripts of
private windows, and the proxy and tracking prevention set before anything
is sent. `Tab::apart()` says that a tab's page is not of the ordinary
session, `Tab::unrecorded()` that nothing about the tab may be written down;
the latter also holds while the question stands. What was answered in
private (Visit This Site Anyway and the like) ends with the last private
window and visit. Files go with the visit's session in every way they can be
fetched, and whether a site may download several is asked for each visit.
Extensions do not run in a visit, as in private windows.

### WPE checks (#546, December 2026)

Run `python3 tests/privacy/request-otr.py CERT KEY` with a certificate
trusted by the test browser and valid for the test host. Open
`https://127.0.0.1:8931/` in a fresh profile (Android emulator via
`adb reverse tcp:8931 tcp:8931`). The page reports a storage identifier
and fixture cookie names, including those set with HttpOnly.

1. Choose **Ask for a visit**, then **Visit Off the Record**. Expect
   empty previous storage and one pair of cookies, both from the retry.
2. Open the sibling tab. It should see that visit's identifier and pair.
   Close both and reopen the root normally. Expect the original identifier
   and no fixture cookies. Another visit should start empty.
3. Choose **Visit Normally** at the prompt. Expect the original storage
   and just the pair from the new response.

Tested both choices on GNOME, KDE and an API 36 x86_64 emulator. The
emulator also covered list interception, subframes, forms, session saves,
discard and restore, same-site siblings, redirects and ordinary private
tabs during a visit.

With a normal tab open, two ordinary private tabs used 501–502 MiB total
PSS versus 567–568 MiB for two separate visits on that emulator. Each
case ran twice, summing median PSS over three samples per process after
loading small local pages with blocking off. There was one network
process in both cases. The visit runs had two extra web processes,
including spares. Opening visits via Reload also loads each page normally
first. After closing the private tabs or visits, the respective totals
were 316 and 354 MiB with one extra spare in the latter case. These are
whole-app observations, including the different load paths.

## Verified (X399, 11 December 2026, engine otr-e1, app otr-a1)

- Header site (`https://127.0.0.1:8931/otr`, local test server): the prompt
  shows; the server got the request, and its `Set-Cookie` was not stored in
  the normal session. Visit Off the Record: the tab is off the record (mask
  shown), its session has only the visit's cookie, not the normal one.
- Listed site (profile `request-otr.json`): asked before any request reached
  the server. A `target=_blank` link opened a tab of the same visit (shared
  local storage). Leaving the site by a link, and by a typed address, moved
  the tab to the normal session and ended the visit; End Off-the-Record Visit
  did the same. Afterwards the site had none of the visit's cookies or local
  storage, while another site's cookie in the same window stayed.
- Visit Normally: loaded normally, not asked again.
- No History entry, session entry, disk-cache entry or favicon file for the
  visit's pages (the same window's normal pages had all of them).
- A private window loaded the header site without asking, and ignored Reload
  Off the Record.
- Not tested on hardware: Tor windows (same code path as private windows), a
  container tab's visit, downloads in a visit.

## Checking before contact on Windows

In a disposable profile put `[{"include":["http://127.0.0.2/*"]}]` in
`request-otr.json` before starting Summit. Run
`python tests/privacy/request-otr.py --listed`. Open
`http://127.0.0.2:8931/`. The server must report no connection until a
choice is made. From the address field, Tab should focus **Visit Off the
Record**. Inspect its name and button role with Windows UI Automation.
Press Enter. Check the mask and storage with the sibling link as above.
A private window should open the same URL without a question.

Close Summit, remove the test list, restart and close again. Search the
whole profile, including backups and the website data directory, for
`127.0.0.2`, `Visit fixture`, `otr-fixture` and the identifiers from the
two visits in UTF-8 and UTF-16. Do this before opening the HTTPS fixture
in a normal tab, which intentionally stores some of the same strings.
