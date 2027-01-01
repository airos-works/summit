# Reader mode

Issue [#34](https://github.com/jmgasper/summit/issues/34) adds a book button
inside the right edge of the address field. After an HTTP(S) HTML article
loads, a lightweight Readability probe determines whether to show the button.
Clicking it extracts the article into a narrow, responsive reading view with
headings, paragraphs, lists, tables, images, source link and author metadata.
The view follows the system's light/dark preference and supports normal browser
zoom. Clicking the book again returns to the original page.

The address field, bookmarks, saved sessions and history retain the original
web URL. The generated document has its own unguessable internal origin, and
the connection-certificate button is absent for that generated page. One
extracted article is kept in memory per tab; reloading or returning with Back
can display it again. If another article has replaced that cache, older Reader
history entries reopen their original web page. Closing the tab releases its
article. Private windows create no reader files or saved history entries.

## How an article looks (#1366)

`src/core/ReaderLook.h` has the choices: the theme (as the system, light, sepia,
gray, dark), the font (serif, sans serif, the system's), the text size from 70 %
to 250 % and the width (narrow, normal, wide). One look for all articles, kept
as `readerLook` in the profile and synced. A look that an older version of Summit
doesn't know is carried along by it and not used. Articles that are open change
at once. On air/OS the choices are in View › Reader Appearance, in the book
button's menu and in Settings › General. Which other platforms have them is in
the issue.

## Always use Reader on a site (#639)

The shield panel's **Always use Reader on this site** (advanced controls on
air/OS, a row on GNOME and KDE) opens the site's articles in Reader view by
themselves: once the Readability probe answers that a page is an article,
Summit extracts it as the book button would. Pages the probe turns down stay
as they are. Leaving Reader view (the book button or Back) shows the page
and keeps it: Summit remembers the page it opened Reader view for and does
not open it again for that page until the tab shows another one. The choice
is `siteShields.<site>.readerAlways` in `profile.json`, for the page's host
without `www.`; Forget This Site removes it. On air/OS the probe runs for the tab
shown, so a background tab switches when it is selected; on Linux every
tab's probe can. Private windows start without the choice (#463): on air/OS a
private window's own choice lasts for its session.

## On Android (#694)

`browser/Reader.kt` runs the same probe and extraction scripts, in a script
world of Summit's own. The button is in the address field, *Always use Reader
on this site* in the shield's *Advanced* section (normal tabs only). The
article is loaded in place of the page at the page's own address
(`loadAlternateHtml`), not under an internal one: the back/forward list and
the saved session hold only the page, and the article's document has the
site's origin, with scripts, forms and frames refused by the same Content
Security Policy. No article is kept in memory: leaving with the button or
Back, or reloading, loads the page again from its top. A tab restored after a
restart shows the page at the place it was scrolled to before Reader view. The article's pictures
are asked for with the default user agent, not the site's own (#639).

## On Windows (#745)

`windows/Reader.cpp` works as on Android: the article is shown in the page's
place at the page's own address. The book button stands at the end of the
address field (Ctrl+Alt+R); its right-click menu and the Summit menu's
**Page** have *Always use Reader on this site*. The scripts run in a script
world of Summit's own when the engine has `WKSummitEvaluateJavaScriptInWorld`,
and in the page's world before that: a page could then change what is shown as
its own article, which it can do without Reader view too. The document has the
page's origin and its content policy refuses scripts.

## Extraction and content boundaries

[Mozilla Readability](https://github.com/mozilla/readability) extracts the
article; [DOMPurify](https://github.com/cure53/DOMPurify) sanitizes it. Their
pinned source URLs and SHA-256 hashes are in
[`resources/reader/sources.json`](../resources/reader/sources.json). Both are
embedded as application resources and distributed with their Apache 2.0
license notices. Reader mode does not download executable code.

The new `BWebKitView::EvaluateJavaScriptIsolated` embedding method creates a
fresh content world for each inspection. Page globals, modified prototypes
and named-property overrides cannot replace the extractor or sanitizer.
Inspection neither grants nor consumes user activation. Both the engine and
browser reject results from a superseded navigation.

Extraction uses a cloned document, a 50,000-element limit and a bounded result.
The sanitizer allows only ordinary article elements and a small attribute
list. Links and images resolve against the original page and must use HTTP(S).
Scripts, handlers, forms, embedded documents, SVG/MathML markup, styles and
unsafe URLs are removed. The reading document also enforces a restrictive
Content Security Policy and suppresses referrers. Only the owning tab may
retrieve its exact internal URL as a top-level document; it is unavailable to
subframes or cross-origin fetches.

Readability is heuristic: short pages, web applications and some unusual
article layouts do not show the button. Extraction uses the currently loaded
article, including content available through the user's existing session.

## Native validation

`tests/ModernReaderTests.cpp` uses the real browser, native address button and
native inspector against `tools/bench/pages/reader-article.html`. The fixture
deliberately overrides page-world extraction functions and includes unsafe
markup. Checks cover actual rendered content, CSP enforcement, relative links
and images, reload, Back, tab switching, exit, interrupted extraction and
private browsing. Compile with `-std=c++23 -Isrc -Ivendor -lbe`, launch an owned
browser with `SUMMIT_ENABLE_INPUT_SYNTHESIS=1`, and run:

```sh
test-reader TEAM EXECUTABLE FIXTURE_URL SCREENSHOT_PPM PROFILE_DIRECTORY
```

X399 validation on 7 October 2026: bundle `bundle-45kot2e6`, engine patch
`d692fc25f7a1261867753d8909f41014dfd478f7b2d292b5690dc86cc8d123f8`.
All 79 native checks pass. Owned team 57985 and its helpers exited normally,
with no new crash reports or debugger events. The rendered screenshot was
inspected. Local evidence: `.vm/issue34-native-results.json` and
`.vm/issue34-reader.png`. All five portable CTests also pass.
