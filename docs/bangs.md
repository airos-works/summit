# !bangs in the address field (#624)

Added 17 December 2026 for [issue #624](https://github.com/airos-works/summit/issues/624),
after Helium's native bangs.

## What the user sees

- Type `!w summit` (or `summit !w`, or `foo !gh bar`) and press Enter: the
  page opens on Wikipedia's search for "summit" directly. A `!trigger` counts
  at the start, at the end or after a space; the rest of the text is the
  query. No search engine sees the query and no results page loads first.
- A bang alone (`!gh`) opens the site itself (GitHub's home page), as the
  list's format flags say.
- An unknown bang (`!xyz`) or a "!" that is not a bang is searched for as
  before.
- While a bang is typed (`!g`), the list under the address field shows up to
  eight of the shortest bangs that start with it, with the site's name and
  address; choosing one completes it in the field. The first row says where
  Enter goes ("Wikipedia — Bang · wikipedia.org/…").
- Kagi's site searches (`!4chan anime` is "anime site:4chan.org") are run with
  your own search engine.
- Bookmark keywords and search engines' keywords come first: a bookmark
  whose keyword is `!w` keeps it, wherever in the text it is typed.
- Tor windows resolve bangs the same way; the page loads over Tor (and a
  site search uses the Tor window's onion search).
- Preferences › General (air/OS), Preferences › Browsing (GNOME, KDE):
  - **Go straight to sites with !bangs** (on by default);
  - **Include AI answer services, such as !chatgpt** (on by default; off
    leaves out the 14 bangs Kagi lists as "AI Chatbots");
  - **Private windows** / **Search engine in private windows**: an engine of
    their own for private windows (Orion's option), "Same as above" by
    default. Summit's built-in engines and the user's own are offered, as
    extensions' engines are not used in private windows.
- Tab after a site's address searches that site with its bang: see "Site
  search and engines of your own" in `docs/browser-ui.md` (#721).

- Android has the same in **Settings › Search engine and home page** (#694);
  choosing a suggested bang puts it in the field with a space after it, ready
  for the query.

Front ends: the logic is in `src/core`; air/OS, Linux (GNOME, KDE) and Android
have the settings and the suggestions.

## How it works

- `resources/bangs/bangs.tsv` (see its README for the licence and how
  `tools/bangs.py` makes it) is built into Summit: a `RAWT` resource on
  air/OS (`Summit.rdef`), `.incbin` on Linux (`BuiltInResources.cpp`), an
  asset on Android (`assets/bangs`, `SummitCore.useAssets`). Each front end
  gives `bangs::SetListLoader` a way to read it; the list is read and indexed
  (one sorted vector of triggers) the first time a "!" word is typed: 5 ms on
  the build host.
- `bangs::Resolve` (`src/core/Bangs.cpp`) is called by `ResolveAddress`
  (`Address.cpp`) after search engines' keywords and before addresses. The
  query is percent-encoded with "+" for spaces (Kagi's default flags
  `url_encode_placeholder`, `url_encode_space_to_plus`); with no query the
  site's root (`open_base_path`) or its snap domain (`open_snap_domain`)
  opens. A bang without `url_encode_placeholder` gets the query as typed,
  only with spaces and characters an address cannot hold escaped.
- The front ends pass `ResolveAddress` a check for bookmark keywords
  (`BrowserWindow::BookmarkKeywordOwns`, `Window::resolve` on Linux,
  `ResolveTyped` in Android's `SummitCoreJni.cpp`).
- `bangs::Suggest` gives the suggestions; `Address::bang` names the site for
  the first row.
- `Profile::bangs`, `bangsAI` and `privateSearchEngine` are saved in
  `profile.json`; `Profile::ApplySearchSettings` gives them to the address
  field (`SetPrivateSearchEngine`, `bangs::Configure`). `SearchURL(text, true)`
  and `SuggestionSearchEngine(tor, private)` use the private windows' engine.

## Tests

- `tests/BangsTests.cpp` (`summit_bangs`): `!w`, `!gh foo`, `foo !yt`, `!gh`
  alone, unknown bangs, encoding, every format flag, AI bangs, bangs off,
  keyword precedence, suggestions, site searches, the private windows' engine,
  and that the list is read once and only when needed.
- On air/OS (VM): Summit's network log shows the page's request going to the
  bang's site and none to the search engine.

## Not done

- No custom bangs of one's own (bookmark keywords do that).
- The list is not updated between releases (no connection is made for it).
- Kagi's 4 bangs that split the query with a regular expression are left out.
