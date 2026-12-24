// The feed reader's core (#335): formats, dates, sanitising, OPML, refresh
// timing and the store.
#include "core/Address.h"
#include "core/FeedPages.h"
#include "core/Feeds.h"
#include "TestPosix.h"
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace summit;

static unsigned checks = 0;
static void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}
static bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int main()
{
    Check(FeedPlainText("Caf&eacute; &#128; &NotEqualTilde; &Afr;") == "Café € ≂\u0338 𝔄", "HTML characters and pairs");
    Check(FeedPlainText("&notin; &notit; &copy &COPY; &unknown; &#x41!") == "∉ ¬it; © © &unknown; A!", "longest HTML match");
    Check(FeedPlainText("&#0; &#xD800; &#999999999999999999999999; &#x;") == "� � � &#x;", "invalid references");
    Check(FeedPlainText("&#00000000000000000065; &#x91;hi&#146;") == "A ‘hi’", "numeric references");
    Check(FeedPlainText(std::string(65536, '&')).size() == 65536, "literal ampersands");
    Check(Has(SanitizeFeedHTML("<a href='?a=1&copy=2&notit=3' title='caf&eacute; &copy!'>x</a>", "https://e/"),
        "href=\"https://e/?a=1&amp;copy=2&amp;notit=3\""), "attribute parameters stay literal");
    Check(Has(SanitizeFeedHTML("<a href='/' title='caf&eacute; &copy!'>x</a>", "https://e/"), "title=\"café ©!\""),
        "attribute characters");
    Check(!Has(SanitizeFeedHTML("<a href='javascript&colon;x'>x</a>", "https://e/"), "href="), "decode before scheme check");
    const auto xml = ParseXML("<title>&copy=2&amp;y=&#128;</title>");
    Check(xml && xml->text == "&copy=2&y=\xC2\x80", "XML requires semicolons and keeps C1 code points");

    // RSS 2.0: a podcast with content:encoded, CDATA, entities and a ttl.
    const auto rss = ParseFeed(R"FEED(<?xml version="1.0" encoding="UTF-8"?>
<rss version="2.0" xmlns:content="http://purl.org/rss/1.0/modules/content/" xmlns:dc="http://purl.org/dc/elements/1.1/">
<channel><title>Example &amp; Co</title><link>https://example.com/</link><description>News</description><ttl>120</ttl>
<item><title>First &lt;b&gt;post&lt;/b&gt;</title><link>/posts/1</link><guid isPermaLink="false">post-1</guid>
<pubDate>Thu, 03 Dec 2026 10:00:00 +0100</pubDate><dc:creator>Ann</dc:creator>
<description>Short</description>
<content:encoded><![CDATA[<p onclick="x()">Hello <script>alert(1)</script><a href="javascript:alert(1)">bad</a> <a href="/more">more</a></p><img src="https://t.example/p.gif" width="1" height="1"><img src="pic.jpg" alt="A picture">]]></content:encoded>
<enclosure url="https://cdn.example.com/ep1.mp3" type="audio/mpeg" length="12345"/></item>
<item><title>Second</title><link>https://example.com/posts/2</link><description>&lt;p&gt;Two&lt;/p&gt;</description></item>
</channel></rss>)FEED", "https://example.com/feed.xml");
    Check(rss && rss->format == "rss", "RSS 2.0");
    Check(rss->title == "Example & Co" && rss->link == "https://example.com/" && rss->ttl == 120, "channel");
    Check(rss->posts.size() == 2, "two items");
    const auto& first = rss->posts[0];
    Check(first.title == "First post", "title without markup");
    Check(first.link == "https://example.com/posts/1", "relative link resolved");
    Check(first.author == "Ann", "dc:creator");
    Check(first.published == 1796288400, "RFC 822 date with offset");
    Check(Has(first.content, "Hello") && !Has(first.content, "script") && !Has(first.content, "alert")
        && !Has(first.content, "onclick") && !Has(first.content, "javascript:"), "scripts, handlers and javascript: removed");
    Check(Has(first.content, "href=\"https://example.com/more\""), "relative link in content resolved against the post");
    Check(!Has(first.content, "t.example"), "tracking pixel dropped");
    Check(Has(first.content, "src=\"https://example.com/posts/pic.jpg\"") && Has(first.content, "referrerpolicy=\"no-referrer\""),
        "image kept, resolved, no referrer");
    Check(first.enclosures.size() == 1 && first.enclosures[0].type == "audio/mpeg" && first.enclosures[0].length == 12345, "enclosure");
    Check(rss->posts[1].content == "<p>Two</p>", "escaped description");
    Check(first.id.size() == 16 && first.id != rss->posts[1].id, "post identifiers");

    // Atom, as YouTube's channel feeds are.
    const auto atom = ParseFeed(R"FEED(<?xml version="1.0"?>
<feed xmlns="http://www.w3.org/2005/Atom" xmlns:yt="http://www.youtube.com/xml/schemas/2015" xmlns:media="http://search.yahoo.com/mrss/">
<title>A Channel</title><link rel="alternate" href="https://www.youtube.com/channel/UC1"/><link rel="self" href="https://www.youtube.com/feeds/videos.xml?channel_id=UC1"/>
<entry><id>yt:video:abcdefghijk</id><yt:videoId>abcdefghijk</yt:videoId><title>A video</title>
<link rel="alternate" href="https://www.youtube.com/watch?v=abcdefghijk"/><author><name>Chan</name></author>
<published>2026-12-01T08:30:00+00:00</published><media:group><media:description>Line one
Line two

Next</media:description></media:group></entry>
<entry><id>urn:2</id><title type="html">Ben &amp;amp; Jerry</title><updated>2026-12-02T08:30:00.5Z</updated>
<content type="xhtml"><div xmlns="http://www.w3.org/1999/xhtml"><p>XHTML <b>body</b></p></div></content></entry>
</feed>)FEED", "https://www.youtube.com/feeds/videos.xml?channel_id=UC1");
    Check(atom && atom->format == "atom" && atom->title == "A Channel", "Atom");
    Check(atom->link == "https://www.youtube.com/channel/UC1", "Atom alternate link, not self");
    Check(atom->posts.size() == 2 && atom->posts[0].youtube == "abcdefghijk", "YouTube video id");
    const auto videos = ParseFeed(R"FEED(<feed xmlns:yt="http://www.youtube.com/xml/schemas/2015">
        <entry><id>1</id><title>Valid</title><yt:videoId>AbcdEF_9-01</yt:videoId></entry>
        <entry><id>2</id><title>Path</title><yt:videoId>../watch?v=</yt:videoId></entry>
        <entry><id>3</id><title>Parameters</title><yt:videoId>abcdefghijk?start=30</yt:videoId></entry>
        </feed>)FEED", "https://example.com/feed.xml");
    Check(videos && videos->posts.size() == 3 && videos->posts[0].youtube == "AbcdEF_9-01"
        && videos->posts[1].youtube.empty() && videos->posts[2].youtube.empty(), "only a video ID can enter the player URL");
    Check(atom->posts[0].author == "Chan" && atom->posts[0].published == 1796113800, "Atom author and RFC 3339 date");
    Check(Has(atom->posts[0].content, "<p>Line one Line two</p><p>Next</p>"), "media description as paragraphs");
    Check(atom->posts[1].title == "Ben & Jerry", "HTML title");
    Check(Has(atom->posts[1].content, "<p>XHTML <b>body</b></p>"), "XHTML content");
    Check(atom->posts[1].published == 1796200200, "fractional seconds");

    // RSS 1.0.
    const auto rdf = ParseFeed(R"FEED(<rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#" xmlns="http://purl.org/rss/1.0/" xmlns:dc="http://purl.org/dc/elements/1.1/">
<channel rdf:about="https://r.example/"><title>RDF</title><link>https://r.example/</link></channel>
<item rdf:about="https://r.example/1"><title>One</title><link>https://r.example/1</link><dc:date>2026-12-03</dc:date></item></rdf:RDF>)FEED",
        "https://r.example/rss");
    Check(rdf && rdf->format == "rdf" && rdf->posts.size() == 1 && rdf->posts[0].published == 1796256000, "RSS 1.0");

    // JSON Feed.
    const auto jsonFeed = ParseFeed(R"FEED({"version": "https://jsonfeed.org/version/1.1", "title": "J", "home_page_url": "https://j.example/",
        "items": [{"id": 7, "url": "https://j.example/7", "content_text": "Para one\n\nPara <two>", "date_published": "2026-12-03T00:00:00Z",
        "authors": [{"name": "Jo"}], "attachments": [{"url": "https://j.example/a.mp4", "mime_type": "video/mp4", "size_in_bytes": 99}]}]})FEED",
        "https://j.example/feed.json");
    Check(jsonFeed && jsonFeed->format == "json" && jsonFeed->posts.size() == 1, "JSON Feed");
    Check(jsonFeed->posts[0].content == "<p>Para one</p><p>Para &lt;two&gt;</p>", "JSON Feed text content");
    Check(jsonFeed->posts[0].author == "Jo" && jsonFeed->posts[0].enclosures.size() == 1, "JSON Feed author and attachment");
    Check(jsonFeed->posts[0].title == "Para one Para <two>", "untitled post titled from its text");

    Check(!ParseFeed("<html><body>no</body></html>", "https://x/"), "HTML is not a feed");
    Check(!ParseFeed("{\"version\": \"1\"}", "https://x/"), "JSON that is not a feed");
    Check(!ParseFeed("<rss><channel><title>broken</channel></rss>", "https://x/"), "malformed XML");
    Check(!ParseFeed(std::string(200, '<') + "rss>", "https://x/"), "garbage");
    {
        std::string deep;
        for (int i = 0; i < 100; ++i) deep += "<a>";
        Check(!ParseXML(deep), "depth bounded");
    }

    // Dates.
    Check(ParseFeedDate("Thu, 03 Dec 2026 09:00:00 GMT") == 1796288400, "RFC 822 GMT");
    Check(ParseFeedDate("03 Dec 2026 04:00:00 EST") == 1796288400, "RFC 822 named zone, no weekday");
    Check(ParseFeedDate("Thu, 03 Dec 2026 09:00 GMT") == 1796288400, "RFC 822 without seconds");
    Check(ParseFeedDate("2026-12-03T10:00:00+01:00") == 1796288400, "RFC 3339 offset");
    Check(ParseFeedDate("03 Dec 2026 99999999:00:00 GMT") == 0 && ParseFeedDate("03 Dec 2000000000 09:00:00 GMT") == 0
        && ParseFeedDate("03 Dec 2026 09:00:00 +99999999999") > 0, "numbers out of range");
    Check(!ParseFeed(R"({"version":1,"items":[]})", "https://example.com/feed"), "JSON that is no feed");
    Check(ParseFeedDate("yesterday") == 0 && ParseFeedDate("") == 0, "unreadable dates");

    // Sanitising.
    Check(SanitizeFeedHTML("<iframe src='https://x/'>a</iframe><p>b</p>", "https://e/") == "<p>b</p>", "frames dropped");
    Check(SanitizeFeedHTML("<style>p{}</style><form><input></form>ok", "https://e/") == "ok", "styles and forms dropped");
    Check(SanitizeFeedHTML("<p><b>unclosed", "https://e/") == "<p><b>unclosed</b></p>", "unclosed tags closed");
    Check(SanitizeFeedHTML("</div>text", "https://e/") == "text", "stray end tag");
    Check(SanitizeFeedHTML("<a href=\"data:text/html,x\" onmouseover=\"y\">l</a>", "https://e/") == "<a>l</a>", "data: link");
    Check(Has(SanitizeFeedHTML("<a href='#comments'>Read</a>", "https://e/story?id=42#intro"),
        "href=\"https://e/story?id=42#comments\""), "fragment link stays on the post");
    Check(SanitizeFeedHTML("<img src=\"https://e/i.png\" alt=\"I\">", "https://e/", false)
        == "<a href=\"https://e/i.png\" target=\"_blank\" rel=\"noopener noreferrer\">[Image: I]</a>", "images off");
    Check(SanitizeFeedHTML("<p style=\"color:red\" class=\"x\" id=\"y\">t</p>", "https://e/") == "<p>t</p>", "attributes dropped");
    Check(SanitizeFeedHTML("a < b > c", "https://e/") == "a &lt; b &gt; c", "bare angle brackets");
    Check(SanitizeFeedHTML("<a href=\"https://e/\"><img src=\"https://e/c.png\" title=\"x &amp; y\" /></ a>", "https://e/")
        == "<a href=\"https://e/\" target=\"_blank\" rel=\"noopener noreferrer\"><img src=\"https://e/c.png\" loading=\"lazy\" "
           "referrerpolicy=\"no-referrer\" title=\"x &amp; y\"></a>", "bogus end tag dropped, image title kept");
    Check(SanitizeFeedHTML("<video src=\"https://e/v.mp4\" autoplay>", "https://e/") == "<video src=\"https://e/v.mp4\" controls preload=\"none\"></video>",
        "video gets controls, never autoplay");
    Check(SanitizeFeedHTML("<a title='x\">y' href=https://e/z>q</a>", "https://e/")
        == "<a href=\"https://e/z\" target=\"_blank\" rel=\"noopener noreferrer\" title=\"x&quot;&gt;y\">q</a>", "quoted attribute with >");
    Check(FeedPlainText("<p>A&nbsp;&amp;\n <i>B</i></p>") == "A\xC2\xA0& B", "plain text");
    Check(YouTubeVideoID("https://youtu.be/abcdefghijk?t=1") == "abcdefghijk" && YouTubeVideoID("https://example.com/").empty(), "YouTube links");

    // OPML.
    const auto opml = ParseOPML(R"FEED(<?xml version="1.0"?><opml version="2.0"><head/><body>
<outline text="News"><outline text="A" type="rss" xmlUrl="https://a.example/feed" htmlUrl="https://a.example/"/>
<outline text="Bad" xmlUrl="javascript:x"/></outline><outline title="B" xmlUrl="https://b.example/rss"/></body></opml>)FEED");
    Check(opml.size() == 2 && opml[0].folder == "News" && opml[0].title == "A" && opml[1].folder.empty(), "OPML import");
    std::vector<FeedSubscription> subscriptions {{.id = "1", .url = "https://a.example/feed?x=1&y=2", .title = "A \"quoted\"", .folder = "News"},
        {.id = "2", .url = "https://b.example/rss", .title = "B"}};
    const auto exported = ParseOPML(ExportOPML(subscriptions));
    Check(exported.size() == 2, "OPML export");
    bool found = false;
    for (const auto& feed : exported)
        if (feed.url == "https://a.example/feed?x=1&y=2" && feed.title == "A \"quoted\"" && feed.folder == "News") found = true;
    Check(found, "OPML round trip");

    // When to fetch again.
    FeedSubscription timing {.interval = 60};
    Check(NextFeedCheck(timing, true, 1000) == 1000 + 3600, "interval");
    timing.ttl = 180;
    Check(NextFeedCheck(timing, true, 1000) == 1000 + 3 * 3600, "ttl longer than the interval");
    timing.ttl = 0;
    timing.maxAge = 7200;
    Check(NextFeedCheck(timing, true, 1000) == 1000 + 7200, "Cache-Control max-age");
    timing.maxAge = 0;
    timing.failures = 1;
    Check(NextFeedCheck(timing, false, 1000) == 1000 + 7200, "back-off doubles");
    timing.failures = 30;
    Check(NextFeedCheck(timing, false, 1000) == 1000 + 86400, "back-off at most a day");
    timing.interval = 0;
    Check(NextFeedCheck(timing, true, 1000) == 0, "never");

    // The store.
    const auto directory = summit::MakeTestFolder("summit-feeds");
    Check(!directory.empty(), "temporary directory");
    {
        FeedStore store{std::filesystem::path(directory)};
        const auto id = store.Follow("https://example.com/feed.xml", "", "", "News", 30);
        Check(!id.empty() && store.Follow("https://example.com/feed.xml", "", "", "", 60) == id, "follow once");
        Check(store.Follow("javascript:x", "", "", "", 60).empty(), "only web addresses");
        auto added = store.Merge(id, *rss, 5000);
        Check(added.size() == 2 && store.Unread(id) == 2, "first merge");
        Check(store.Find(id)->title == "Example & Co" && store.Find(id)->siteURL == "https://example.com/", "title from the feed");
        Check(store.Due(5000).size() == 1, "due at first");
        Check(store.SetRead(id, rss->posts[0].id, true) && store.Unread(id) == 1, "mark read");
        Check(store.SetStarred(id, rss->posts[1].id, true), "star");
        Check(store.Merge(id, *rss, 6000).empty(), "nothing new");
        Check(store.Unread(id) == 1, "read state kept across merges");
        // Over the limit: the oldest go, starred ones stay.
        ParsedFeed many = *rss;
        many.posts.clear();
        for (int i = 0; i < 250; ++i) {
            FeedPost post;
            post.id = "p" + std::to_string(i);
            post.title = "P";
            post.published = 2000000000 + i;
            many.posts.push_back(post);
        }
        added = store.Merge(id, many, 7000);
        const auto posts = store.Posts(id);
        Check(posts.size() == FeedStore::kPostLimit + 1, "capped, starred kept");
        Check(added.size() == FeedStore::kPostLimit && added.front().id == "p249", "new posts, newest first");
        Check(std::any_of(posts.begin(), posts.end(), [](const FeedPost& post) { return post.starred; }), "starred post kept");
        Check(store.MarkAllRead("") && store.Unread(id) == 0, "mark all read");
        Check(store.Update(id, [](FeedSubscription& feed) { feed.interval = 0; feed.notify = true; }), "update");
        Check(store.Due(999999).empty(), "never fetched on its own");
    }
    {
        FeedStore again{std::filesystem::path(directory)};
        const auto feeds = again.Feeds();
        Check(feeds.size() == 1 && feeds[0].folder == "News" && feeds[0].notify && feeds[0].interval == 0, "feeds saved");
        Check(again.Posts(feeds[0].id).size() == FeedStore::kPostLimit + 1 && again.Unread(feeds[0].id) == 0, "posts saved");
        Check(again.Unfollow(feeds[0].id) && again.Feeds().empty(), "unfollow");
        Check(!std::filesystem::exists(std::filesystem::path(directory) / ("posts-" + feeds[0].id + ".json")), "posts removed");
    }
    // One odd entry costs only itself, a cut title is saved, and a damaged
    // list is not written over without a copy (#896).
    {
        const auto folder = std::filesystem::path(directory) / "odd";
        const auto write = [&](const char* text) { std::ofstream(folder / "feeds.json", std::ios::binary | std::ios::trunc) << text; };
        std::filesystem::create_directories(folder);
        write(R"({"version":1,"feeds":[{"id":"a","url":"https://a.example/f","title":5,"interval":"x","notify":1},{"id":7,"url":"https://b.example/f"},{"id":"c","url":"https://c.example/f","title":"C","failures":null}]})");
        std::ofstream(folder / "posts-a.json") << R"([{"id":"p","title":["x"],"read":"no"},5])";
        {
            FeedStore store{folder};
            Check(store.Feeds().size() == 2 && store.Feeds()[0].title.empty() && store.Feeds()[0].interval == 60 && store.Feeds()[1].title == "C", "odd feeds");
            Check(store.Posts("a").size() == 1, "odd post");
            std::string longTitle(299, 'x');
            for (int i = 0; i < 10; ++i) longTitle += "\u00e4";
            const auto id = store.Follow("https://d.example/f", longTitle, "", "", 60);
            Check(!id.empty() && store.Find(id)->title == std::string(299, 'x'), "a title is not cut within a letter");
            Check(!store.Follow("https://e.example/f", "\xc3", "", "", 60).empty(), "a title that is no text");
            Check(FeedStore{folder}.Feeds().size() == 4, "and is saved");
            Check(!std::filesystem::exists(folder / "feeds.damaged.json"), "nothing was damaged");
        }
        write(R"({"version":1,"feeds":[{"id":"a")");
        {
            FeedStore store{folder};
            Check(store.Feeds().empty() && std::filesystem::exists(folder / "feeds.damaged.json"), "a damaged list is kept");
            store.Follow("https://a.example/f", "A", "", "", 60);
            Check(FeedStore{folder}.Feeds().size() == 1 && std::filesystem::file_size(folder / "feeds.damaged.json") == 31, "and stays while the new one is saved");
            std::filesystem::last_write_time(folder / "feeds.damaged.json", std::filesystem::file_time_type::clock::now() - std::chrono::hours(8 * 24));
            FeedStore later{folder};
            Check(!std::filesystem::exists(folder / "feeds.damaged.json"), "for a week");
        }
    }
    // The pages.
    Check(ResolveAddress("summit:feeds").url == "summit:feeds", "summit:feeds is an address");
    Check(ResolveAddress("Summit:Feed?url=https%3A%2F%2Fe.example%2FFeed").url == "summit:feed?url=https%3A%2F%2Fe.example%2FFeed",
        "a preview is an address");
    Check(FeedPreviewTarget(FeedPreviewAddress("https://e.example/feed?a=1&b=2")) == "https://e.example/feed?a=1&b=2", "preview address");
    Check(FeedPreviewTarget("summit:feed?url=javascript%3Ax").empty() && FeedPreviewTarget("summit:feeds").empty(), "preview of web feeds only");
    const auto link = ParseFeedsPageLink("summit-feeds:follow?token=ab12&url=https%3A%2F%2Fe.example%2Ff&title=A+b&notify=1");
    Check(link && link->action == "follow" && link->token == "ab12" && link->Field("url") == "https://e.example/f"
        && link->Field("title") == "A b" && link->Field("notify") == "1", "page link");
    Check(!ParseFeedsPageLink("summit-feeds:explode?token=ab12") && !ParseFeedsPageLink("summit-feeds:read?token=<x>")
        && !ParseFeedsPageLink("summit-feeds:read") && !ParseFeedsPageLink("summit-reading-list:read?token=ab"), "bad page links");
    {
        FeedStore store{std::filesystem::path(directory)};
        const auto id = store.Follow("https://example.com/feed.xml", "", "", "News", 60);
        ParsedFeed hostile = *rss;
        hostile.posts[1].content = "<p>x</p></script><script>alert(1)</script>";
        hostile.posts[1].title = "</script><b>";
        store.Merge(id, hostile, 100);
        const auto page = RenderFeedsPage(store, {}, "ab12");
        const auto data = page.substr(page.find("id=\"data\""));
        Check(data.find("</script>") == data.find("</script><script nonce"), "post text cannot close the data element");
        Check(Has(page, "script-src 'nonce-nab12'") && Has(page, "<script nonce=\"nab12\">"), "only the page's own script runs");
        Check(Has(page, "frame-src https://www.youtube-nocookie.com/embed/;") && !Has(page, "<iframe")
            && Has(page, "Watch on YouTube"), "reader allows click-to-play with a direct fallback");
        Check(Has(page, "data-count=\"feed:" + id + "\" data-n=\"2\""), "unread count");
        Check(Has(page, "summit-feeds:view?token=ab12&amp;view=folder%3ANews"), "folder link");
        Check(FeedsViewPosts(store, {"unread", ""}).size() == 2 && FeedsViewPosts(store, {"starred", ""}).empty(), "views");
        Check(FeedsViewPosts(store, {"search", "HELLO"}).size() == 1, "search");
        const auto selected = RenderFeedsPage(store, {"feed:" + id, ""}, "ab12");
        Check(Has(selected, "action=\"summit-feeds:settings\"") && Has(selected, "value=\"News\""), "feed settings");
        const auto preview = RenderFeedPreview({.url = "https://example.com/feed.xml", .feed = *rss}, {"News"}, "ab12");
        Check(!Has(preview, "frame-src") && Has(preview, "default-src 'none'"), "feed previews still disallow frames");
        Check(Has(preview, "action=\"summit-feeds:follow\"") && Has(preview, "<option value=\"News\">")
            && Has(preview, "<audio controls preload=\"none\" src=\"https://cdn.example.com/ep1.mp3\">"), "preview");
        Check(Has(RenderFeedPreview({.url = "https://x/", .error = "Timeout"}, {}, "ab12"), "Timeout"), "preview error");
        Check(Has(RenderFeedPreview({.url = "https://example.com/feed.xml", .feed = *rss, .followed = id}, {}, "ab12"), "You follow this feed"),
            "preview of a followed feed");
    }
    std::filesystem::remove_all(directory);
    std::cout << checks << " feed checks passed\n";
}
