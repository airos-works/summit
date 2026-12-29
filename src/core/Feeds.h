#pragma once
// The feed reader (#335): reading RSS, Atom and JSON Feed, making their posts
// safe to show, OPML, when to fetch each feed again, and the feeds and posts
// kept beside the profile (Feeds/).
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// A small XML tree: enough for feeds and OPML, bounded in size and depth.
// Names keep their prefixes ("atom:link"); entities and CDATA are decoded.
struct XmlNode {
    std::string name;
    std::map<std::string, std::string> attributes;
    std::vector<XmlNode> children;
    // The text directly inside the element.
    std::string text;
    // Without its prefix.
    std::string LocalName() const;
    const XmlNode* Child(std::string_view localName) const;
    std::vector<const XmlNode*> Children(std::string_view localName) const;
    std::string Attribute(const std::string& name) const;
    // Every text inside, in order.
    std::string AllText() const;
    // The children as markup (Atom's type="xhtml" content).
    std::string InnerXML() const;
};
std::optional<XmlNode> ParseXML(std::string_view text);

struct FeedEnclosure {
    std::string url, type;
    uint64_t length = 0;
    bool operator==(const FeedEnclosure&) const = default;
};
struct FeedPost {
    std::string id, title, link, author;
    // HTML as the feed gave it, made safe by SanitizeFeedHTML before it is
    // kept.
    std::string content;
    int64_t published = 0; // seconds since 1970, 0 when not given
    std::vector<FeedEnclosure> enclosures;
    // A YouTube video (yt:videoId or a watch link).
    std::string youtube;
    // Kept by the store.
    bool read = false, starred = false;
    int64_t received = 0;
};
struct ParsedFeed {
    // rss, rdf, atom or json
    std::string format;
    std::string title, link, description;
    // RSS <ttl>, minutes.
    int ttl = 0;
    std::vector<FeedPost> posts;
};
// A feed document: RSS 2.0, RSS 1.0 (RDF), Atom or JSON Feed. baseURL is
// where it was fetched from (relative links resolve against it). Nothing
// when it is none of them.
std::optional<ParsedFeed> ParseFeed(std::string_view body, const std::string& baseURL);
// Dates of RSS (RFC 822) and Atom/JSON Feed (RFC 3339); 0 when unreadable.
int64_t ParseFeedDate(std::string_view text);
// Post HTML that is safe to show: an allow-list of elements and attributes,
// no scripts, styles, frames or forms, links and images only http(s) and
// resolved against baseURL, tracking pixels (1 or 2 pixels) dropped. With
// images false, images become links to them.
std::string SanitizeFeedHTML(std::string_view html, const std::string& baseURL, bool images = true);
// Tags removed, entities decoded, white space collapsed (titles).
std::string FeedPlainText(std::string_view html);
// A YouTube video identifier in a watch, short or embed link.
std::string YouTubeVideoID(const std::string& url);

// OPML: an outline with a feed (xmlUrl), in the folder of its parent outline.
struct OpmlFeed {
    std::string title, url, siteURL, folder;
};
std::vector<OpmlFeed> ParseOPML(std::string_view body);

struct FeedSubscription {
    std::string id, url, title, siteURL, folder;
    // Minutes between fetches; 0: never (only when asked).
    int interval = 60;
    bool notify = false;
    // Conditional requests.
    std::string etag, lastModified;
    std::string error;
    int64_t lastChecked = 0, lastSuccess = 0, nextCheck = 0;
    int failures = 0;
    // What the feed asked for: RSS <ttl> (minutes), Cache-Control max-age
    // (seconds).
    int ttl = 0, maxAge = 0;
    bool operator==(const FeedSubscription&) const = default;
};
std::string ExportOPML(const std::vector<FeedSubscription>& feeds);
// When to fetch a feed again after a fetch at now: its interval, but not
// before its ttl or max-age; after failures, twice as long each time (up to
// a day); 0 when it is never fetched on its own.
int64_t NextFeedCheck(const FeedSubscription& feed, bool succeeded, int64_t now);
// A stable identifier for a feed address.
std::string FeedID(const std::string& url);

// The feeds followed and their posts, in Feeds/ beside the profile:
// feeds.json and one POSTS-ID.json per feed, read the first time the feed's
// posts are needed (opening the store reads only the list). Every method
// locks; windows and the refresher share one store per profile (Open()).
class FeedStore {
public:
    static constexpr size_t kPostLimit = 200;
    static std::shared_ptr<FeedStore> Open(const std::filesystem::path& directory);
    explicit FeedStore(std::filesystem::path directory);
    std::vector<FeedSubscription> Feeds() const;
    std::optional<FeedSubscription> Find(const std::string& id) const;
    std::optional<FeedSubscription> FindURL(const std::string& url) const;
    // Follows url (the feed it already is when followed); its identifier.
    std::string Follow(const std::string& url, const std::string& title, const std::string& siteURL,
        const std::string& folder, int interval);
    bool Unfollow(const std::string& id);
    bool Update(const std::string& id, const std::function<void(FeedSubscription&)>& change);
    // Adds the feed's new posts and updates the ones it still has; at most
    // kPostLimit are kept, oldest first to go, starred ones never. The new
    // posts, newest first.
    std::vector<FeedPost> Merge(const std::string& id, ParsedFeed feed, int64_t now);
    std::vector<FeedPost> Posts(const std::string& id) const;
    size_t Unread(const std::string& id) const;
    bool SetRead(const std::string& feed, const std::string& post, bool read);
    bool SetStarred(const std::string& feed, const std::string& post, bool starred);
    // Every post of feed, or of every feed when feed is empty.
    bool MarkAllRead(const std::string& feed);
    // Feeds whose time has come.
    std::vector<FeedSubscription> Due(int64_t now) const;
    const std::filesystem::path& Directory() const { return fDirectory; }

private:
    void Load();
    bool SaveFeeds() const;
    bool SavePosts(const std::string& id) const;
    // The feed's posts, read from its file the first time.
    std::vector<FeedPost>& PostsOf(const std::string& id) const;
    std::filesystem::path fDirectory;
    mutable std::mutex fMutex;
    std::vector<FeedSubscription> fFeeds;
    bool fUnreadable = false; // feeds.json is there and could not be read: not written
    mutable std::map<std::string, std::vector<FeedPost>> fPosts;
};
}
