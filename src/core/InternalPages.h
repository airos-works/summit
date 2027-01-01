#pragma once
#include <initializer_list>
#include "Profile.h"
#include "ReadingList.h"
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace summit {
// Built-in pages use summit: addresses. Links open in the same tab.
constexpr const char* kHistoryPage = "summit:history";
constexpr const char* kBookmarksPage = "summit:bookmarks";

// A visit of a page: its latest one, or the last of an earlier day.
struct HistoryVisit {
    const PageRecord* page;
    int64_t time;
};
struct HistoryDay {
    std::string label;
    std::vector<HistoryVisit> visits;
};
// Groups history's visits (most recent first) by local calendar day:
// "Today", "Yesterday", then the date, e.g. "Thursday, 24 September 2026". A
// page visited on several days is under each. Visits recorded before visits
// had times are grouped under "Earlier".
std::vector<HistoryDay> GroupHistoryByDay(const std::vector<PageRecord>& history, int64_t now);

// Returns an image URL (normally data:) for a page's favicon, or empty.
using IconSource = std::function<std::string(const std::string& pageURL)>;
// A built-in page's Content-Security-Policy (#438): put after its first
// <meta charset>. Only the page's own scripts (each of scripts, a "<script>…"
// constant of the page's) run, by a nonce made for this page; nothing is
// loaded from anywhere (images: data: only), forms go to http(s) only.
// Escaping stays the first defence; this is the second.
std::string WithPagePolicy(std::string page, std::initializer_list<const char*> scripts = {});

// History's native handler takes an offset and the filter text. Only the
// selected visits leave the profile lock. Icon lookups happen afterwards.
constexpr size_t kHistoryPageSize = 100;
struct HistoryPageQuery {
    size_t start = 0;
    std::string filter;
    // Only the pages of this one (0: the profile's); none: of all.
    std::optional<uint32_t> container {};
};
// The profile's history (container 0) or a container's own (#1318).
struct HistorySource {
    uint32_t container = 0;
    std::string name, color; // color: "#37adff"
    const std::vector<PageRecord>* history = nullptr;
};
struct HistoryPage {
    size_t start = 0, total = 0;
    std::vector<PageRecord> rows;
    // With containers that have their own: all there are (without their pages),
    // each row's, and the one asked for. Then the page has a choice of them.
    std::vector<HistorySource> sources {};
    std::vector<uint32_t> containers {};
    std::optional<uint32_t> container {};
};
using HistoryLowercase = std::string (*)(const std::string&);
std::optional<HistoryPageQuery> ParseHistoryPageQuery(std::string_view message);
HistoryPage SelectHistoryOf(const std::vector<HistorySource>& sources, const HistoryPageQuery& = {}, HistoryLowercase = nullptr);
HistoryPage SelectHistoryPage(const std::vector<PageRecord>& history, const HistoryPageQuery& = {}, HistoryLowercase = nullptr);
std::string RenderHistoryResults(const HistoryPage&, int64_t now, const IconSource&);
std::string RenderHistoryDocument(const HistoryPage&, int64_t now, const IconSource&);
std::string RenderHistoryPage(const std::vector<PageRecord>& history, int64_t now, const IconSource& icons);
// Installed at document end in the browser's isolated world, main frame only.
extern const char kHistoryPageScript[];
// Both folders of bookmarks with their folders, to open, edit, delete and
// drag around. The page asks the browser for changes by navigating to
// summit-bookmarks: links carrying token (ParseBookmarkPageLink), which no
// other page knows.
std::string RenderBookmarksPage(const Bookmarks& bookmarks, const IconSource& icons, const std::string& token);
std::string RenderBookmarkQueryPage(const Bookmarks&, const std::vector<PageRecord>& history, int64_t id,
    const IconSource&, const std::string& token, unsigned section = 0);
struct BookmarkQueryPageLocation {
    int64_t id = 0;
    unsigned section = 0;
};
// The generated page name carries the selected library link through reload and
// back/forward navigation. It contains no source paths or imported identities.
std::string BookmarkQueryPageName(int64_t id, unsigned section = 0);
std::optional<BookmarkQueryPageLocation> ParseBookmarkQueryPageName(std::string_view name);
constexpr const char* kBookmarksPageScheme = "summit-bookmarks";
struct BookmarkPageLink {
    // save, delete, move, new-folder, import or export
    std::string action;
    std::string token;
    int64_t id = 0;
    unsigned section = 0;
    int64_t folder = 0;
    size_t index = kBookmarkEnd;
    // save and new-folder: what was typed (percent-decoded).
    std::string title, url;
    bool hasTitle = false, hasURL = false;
    std::string description, tags, keywords;
    bool hasDescription = false, hasTags = false, hasKeywords = false;
};
std::optional<BookmarkPageLink> ParseBookmarkPageLink(std::string_view url);
// The token as the page carries it: lower-case hex digits, at most 64.
std::string BookmarkPageToken(const std::string& token);
// Reading List (#156): every item, unread ones marked, to open, mark as read
// or unread, open as saved offline or remove. Its changes are
// summit-reading-list: links carrying token (ParseReadingListPageLink); opening
// an item is one too, so that the browser marks it read and can show its
// offline copy.
constexpr const char* kReadingListPage = "summit:reading-list";
constexpr const char* kReadingListPageScheme = "summit-reading-list";
std::string RenderReadingListPage(const std::vector<ReadingListItem>& list, int64_t now, const IconSource& icons,
    const std::string& token);
struct ReadingListPageLink {
    // open, offline, read, unread, remove or clear-read
    std::string action;
    std::string token;
    std::string id;
};
std::optional<ReadingListPageLink> ParseReadingListPageLink(std::string_view url);
// The archive (#1355): the tabs of Profile::recentlyCleaned by day, with their
// space and a search field. Select it while the profile is locked, render it
// afterwards. Changes are summit-archive: links with the token, as above:
// open (Profile::TakeCleanedTab, then a tab in its space when HasSpace, else in
// the one on show), remove (TakeCleanedTab) and clear (ClearCleanedTabs).
constexpr const char* kArchivePage = "summit:archive";
constexpr const char* kArchivePageScheme = "summit-archive";
struct ArchivePage {
    std::vector<PageRecord> tabs; // the latest first, without those of locked spaces
    std::vector<SpaceEntry> spaces;
    bool locked = false;          // some were left out
};
ArchivePage SelectArchivePage(const Profile&);
std::string RenderArchivePage(const ArchivePage&, int64_t now, const IconSource&, const std::string& token);
using ArchivePageLink = ReadingListPageLink; // open, remove or clear; id: ArchiveID
std::optional<ArchivePageLink> ParseArchivePageLink(std::string_view url);
// What a private window's new tabs show: what private browsing keeps and
// forgets, and a search field for the chosen engine (SearchEngines()).
std::string RenderPrivateStartPage(const std::string& searchEngineName, const std::string& searchTemplate);

// View Page Source: the source of the page at url (UTF-8) with line numbers.
// Null: it is no longer kept, and the page says how to get it again.
std::string RenderSourcePage(const std::string& url, const std::string* source);
}
