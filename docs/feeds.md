# Feed reader (#335)

Summit finds the RSS, Atom and JSON Feed feeds that sites list, shows a feed
before you follow it, and keeps the feeds you follow up to date while it
runs. Their posts are read on the `summit:feeds` page.

## What the user sees

### The feed button

When a page lists feeds (`<link rel="alternate">` of type
`application/rss+xml`, `application/atom+xml`, `application/feed+json`,
`application/rdf+xml`, or `application/json` with "feed" in its address),
an RSS button appears in the address field, left of the Reader and Translate
buttons. With one feed it opens the feed's preview; with several, a menu
lists them by their titles, with a mark beside those already followed. Its
tool tip says whether you follow the site's feed already.

YouTube channel pages list their channel's feed, so a channel can be followed
like any site.

### The preview (`summit:feed?url=…`)

The preview shows the feed's name, its site, its format and number of posts,
and its 30 newest posts: the first ten in full, the rest as headlines.
Podcast episodes have an audio player and video enclosures a video player,
neither of which loads anything until it is played. YouTube posts show their
picture.

Above the posts, the Follow form has the feed's name (editable), a folder
(with the existing folders to choose from), how often to fetch it (every 15
or 30 minutes, every 1, 3, 6 or 12 hours, once a day, or only when asked;
hourly by default) and "Notify me of new posts". Following opens the feed on
the Feeds page. A feed you follow already shows "You follow this feed" with
Show in Feeds and Unfollow instead.

The address field shows the feed's own address. "Show the feed file" opens
the feed itself.

A feed's address opened directly (typed, or a link to it) shows as its
preview. The engine shows XML documents as a tree, which keeps nothing of the
source to tell a feed by, so Summit fetches the address again in the
background. When that parses as a feed, the tab moves to the preview, once
per address and tab: Back, and "Show the feed file", show the XML as it is.
XML that is not a feed is left alone.

### The Feeds page (`summit:feeds`)

Bookmarks › Show Feeds opens it. The page has three columns:

- **Feeds** (left): Unread, All Posts and Starred, then the feeds, grouped
  by folder (a folder lists all its feeds' posts), each with its site's icon
  and unread count. A feed whose last fetch failed is shown in orange.
- **Posts** (middle): the chosen list, newest first, at most 300. A dot marks
  unread posts and a star starred ones. When one feed is chosen, its address,
  when it was last fetched and any error are shown above its posts, with a
  form to rename it, move it to another folder, change how often it is
  fetched or its notifications, fetch it now, or unfollow it. Unfollowing
  asks first, in an alert that says how many posts go with it.
- **Reader** (right) shows the title, feed, author and date. Use its buttons
  to open the original, mark the post read or unread, star it or save it to
  the Reading List. The YouTube player and any enclosures appear above the
  post text.

Opening a post marks it read. The newest post is shown when the page opens,
without being marked read. Keys: `j` and `k` move to the next and previous
posts, `o` opens the original, `s` stars and `m` toggles read.

Along the top are a search field (titles, authors and text of every post),
Refresh All, Mark All as Read (marks what the list shows: one feed, a folder,
every feed, or the search's matches), Import OPML… and Export OPML…

When posts arrive while the page is open, it is not reloaded under you: a
"New posts" notice with Show appears instead.

### Notifications

A feed with notifications on posts a notification when new posts arrive
(never on its first fetch). It gives the feed's name and the newest post's
title, or the number of new posts. Clicking it opens the Feeds page.

### MCP

The `feeds` tool lists the feeds (with unread counts, folders, when each was
last fetched and any error) and their posts (one feed's, or unread ones),
and can follow, unfollow, refresh, mark read, import OPML and export OPML.

## How it works

### Fetching (`src/ui/FeedService.cpp`)

One `FeedService` looper per profile starts with the first window. It looks
for due feeds 15 s after it starts and then every minute, and fetches at most
four at a time, each on its own thread with libcurl. Nothing is fetched while
Summit is not running.

- **No cookies and no Referer.** Requests carry Summit's feed reader user
  agent and an `Accept` for feed types, and go through the profile's proxy
  and secure DNS settings (`network::ApplyToCurl`, as the update checker's
  and the translation models' do). Redirects are followed for http(s) only,
  at most five.
- **Conditional requests.** The feed's `ETag` and `Last-Modified` are kept and
  sent as `If-None-Match` and `If-Modified-Since`; a 304 counts as a success
  with no new posts.
- **When to fetch again** (`NextFeedCheck`): after the feed's interval, but no
  sooner than its RSS `<ttl>` or its `Cache-Control: max-age` asks (each
  honoured up to a day). After a failure the wait doubles each time (at least
  5 minutes, at most a day). The error is shown on the Feeds page.
- **Limits.** 8 MB per response, 45 s per request, 500 posts read per
  document, 8 enclosures per post.

### Reading feeds (`src/core/Feeds.cpp`)

A small XML parser that handles entities, CDATA, comments, processing
instructions and DOCTYPE internal subsets. It is limited to 16 MB, depth 64
and 300,000 elements, and rejects malformed documents. Prefixes are kept and
matched by local name.

- **RSS 2.0**: `guid` (as the link when it is a permalink), `pubDate`,
  `dc:creator`, `content:encoded` before `description`, `enclosure`, `ttl`.
- **RSS 1.0 (RDF)**: items beside the channel, `rdf:about`, `dc:date`.
- **Atom**: the `alternate` link (not `self`), text, `html` and `xhtml`
  content, `summary`, `published` or `updated`, enclosure links, YouTube's
  `yt:videoId` and `media:group/media:description`.
- **JSON Feed** 1.0 and 1.1: `content_html`, `content_text`, `summary`,
  `authors`/`author`, `attachments`.
- **Dates**: RFC 822 (with or without weekday and seconds, numeric or US
  zones) and RFC 3339 (fractional seconds, offsets).

Relative links resolve against the post's link, or the feed's address. A post
without a title is titled from its text. A post's identifier is a hash of its
`guid`/`id`, else its link, else its title and date.

### Making posts safe (`SanitizeFeedHTML`)

Post HTML is cleaned once, when the feed is read:

- Only allowed elements are kept: text formatting, lists, tables, quotes,
  code, figures, `details`, images, audio and video. Scripts, styles,
  frames, objects, forms, SVG, MathML and the like are removed with
  everything inside them.
- Only a few attributes are kept: `href` (http(s) only, opening in a new tab
  with `noopener noreferrer`), `src`, `alt`, `title`, `width`/`height`,
  `colspan`/`rowspan`, `start`, `datetime`.
- Images load lazily with no referrer. One- and two-pixel images (tracking
  pixels) are dropped.
- Audio and video get controls, `preload="none"` and never autoplay.
- Bogus end tags (`</ a>`) are dropped as HTML parsers drop them, and
  unclosed elements are closed.

The pages add a Content-Security-Policy that runs only their own script (by
nonce), so nothing in a post can run even if the sanitiser missed it. Images
in posts are ordinary loads of the page, so the content blocker's rules
apply to them like any page's.

### Storage (`FeedStore`)

`Feeds/` beside the profile holds `feeds.json` (the feeds and their fetch
state) and one `posts-ID.json` per feed, written atomically. Opening the
store reads only `feeds.json`; a feed's posts are read the first time they
are needed. Each feed keeps at most 200 posts: the oldest go first, starred
posts never. Read, starred and the time a post arrived survive later fetches
of the same post. Unfollowing deletes the feed's posts. A `feeds.json` that cannot be
read is copied to `feeds.damaged.json` for a week before a new one is written, and
one odd entry costs only itself (`src/core/DamagedFile.h`, #896; the content
blocker's `settings.json` is read the same way).

Windows and the fetcher share one store per profile. Every change is
announced to the windows (`kFeedsChanged`), which update their Feeds pages,
previews and feed buttons.

### The pages (`src/core/FeedPages.cpp`, `src/ui/BrowserWindowFeeds.cpp`)

The Feeds reader is served from memory at `summit-page:///feeds.html` on
air/OS and `summit:feeds` on Linux. Older Haiku engines use a local file.
Feed previews on air/OS use `Pages/feed-ID.html`. The pages' actions
are `summit-feeds:` links and forms carrying a secret made for each run,
honoured only from those pages in the tab showing them. The Feeds page
embeds its list's posts as JSON (at most 6 MB of post text; past that, posts
open as the original). Its script marks posts read or starred one action at
a time, so quick actions are not lost. The preview's "Fetching the feed…"
page reloads itself each second until the answer is written.

### YouTube

The reader loads the thumbnail from `i.ytimg.com` without a referrer. Choose
**Play video in Feeds** to load the privacy-enhanced YouTube player. Your
autoplay settings can require another click inside the player. Marking a
post read or starred keeps playback going. Choosing another post stops it.
**Watch on YouTube** opens the video directly if embedding is unavailable.
Older file-based readers use that link for Play too.

The reader accepts only 11-character video IDs. Its page policy permits
frames only under `https://www.youtube-nocookie.com/embed/`. The built-in
click-to-load rule defers to the reader's Play button on those two internal
pages. Other filters still apply. The preview cannot create frames.

To meet [YouTube's embedded player identification requirement](https://developers.google.com/youtube/terms/required-minimum-functionality#api-client-identity-and-credentials)
and avoid error 153, WebKit sends the application ID as the initial frame's
`Referer` (#355). This is `https://x-vnd.kunanyi-summit/` on air/OS and
`https://works.airos.summit/` on Linux. It includes no feed address, local
path or page token.

## Tests

- `tests/FeedsTests.cpp` (host, 98 checks):
  - every format, real-world shapes (YouTube's channel feed, a podcast,
    XHTML content), dates, malformed and deep documents;
  - the sanitiser (scripts, handlers, `javascript:` and `data:` links,
    frames, forms, tracking pixels, quoted attributes with `>`, bogus end
    tags, images off);
  - OPML import and export (round trip, folders, escaping);
  - refresh timing (interval, ttl, max-age, back-off, never);
  - the store (follow once, merge, read state kept, the 200-post cap with
    starred kept, mark all read, saved and loaded again, unfollow);
  - the pages (post text cannot close the data element, the nonce,
    counts, links, views, search, settings, preview, `summit:feeds` and
    preview addresses).

### Checking a channel post

1. With standard blocking enabled, open a YouTube channel post in Feeds.
   Check that the thumbnail appears and no player frame has loaded.
2. Focus the thumbnail and press Enter. The player should appear in the
   reader. Use its Play button if needed. Confirm playback advances while
   you star the post and toggle its read state.
3. Choose a different post and confirm the player and audio stop. Return
   to the video and follow **Watch on YouTube** to check the fallback.
4. Open the same embed on an ordinary third-party page. Summit should
   still offer its usual click-to-load prompt.

### On the X399 (2026-12-03, CI-tree engine)

| Check | Result |
|---|---|
| Feed button | xkcd.com (Atom and RSS): button shown, menu listing both; youtube.com/@NASA: its channel feed. |
| Preview | xkcd's Atom feed: title, site, 5 posts with comics; NASA's channel: 15 videos with pictures; Follow with notifications on. |
| Feed address | `https://xkcd.com/rss.xml` (served as `text/xml`) opened as its preview; Back showed the XML. |
| Feeds page | Folders, unread counts, the reader, search ("water" found Dark Water), Mark All as Read on the search marked only its match, star, Save to Reading List (in `profile.json`), feed settings saved, Unfollow alert. |
| Quick actions | Three actions from the page's script in one go (unstar, two unread) all reached the store. |
| Background fetch | A local test feed with `ttl` 1 and a 15-minute interval: fetched once on follow, then a 304 for the unchanged file (`If-Modified-Since`). |
| New posts | An item added to the test feed: notification "Summit test feed — Fresh post for notifications"; the open Feeds page offered "New posts · Show" without reloading. |
| Podcast | An `audio/mpeg` enclosure played in the reader's audio player. |
| Sanitising | The test post's `<script>` and 1×1 pixel were gone. |
| OPML | Export wrote both feeds with the folder; after unfollowing, Import restored the feed in its folder and fetched it. |

Measured on the build host (`-O2`):

| Operation | Time |
|---|---|
| Parse a 297 KB RSS feed of 200 posts | 9 ms |
| Render the Feeds page for 50 feeds × 200 posts (unread view, 751 KB) | 46 ms |
| Open the store (list only) | 0.6 ms |
| Open the store reading every post file (before posts were read on demand) | 227 ms |
