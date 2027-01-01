#pragma once
// Since Last Visit (docs/since-last-visit.md): the person tracks a page
// (Track Changes in its menu); when they come back to it, Summit marks what
// is new or changed on it since then, and they keep tracking it (the
// changes count as seen) or stop.
//
// The browser's Track Changes runs TrackScript() in the page, which splits
// its text into blocks (paragraphs, list items, table rows, headings...) and
// returns a 53-bit hash of each block's normalised text: that is what later
// visits compare with. The page script (PageScript()) asks on every load
// whether the page is tracked, and only then reads the page and marks what
// the browser says is new. The browser keeps the hashes per tracked page, on
// this device only: no text, no titles. Every front end answers the page
// script's messages with Handle(), so the rules are the same on each.
#include "Profile.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit::sincelastvisit {

// The script's message handler and the isolated script world it runs in.
inline constexpr const char* kHandlerName = "summitSinceLastVisit";
inline constexpr const char* kWorldName = "summit-since-last-visit";
// Runs in the top frame of a page, in a script world of its own, at document
// end (or start: it waits for the document itself). Posts to kHandlerName:
//   {type: "hello", url}  first, before the page is read: {on, tracked,
//       style}; {on: false} where it is off (private tabs, the feature off).
//       An untracked page is not read: the script only waits for the page's
//       own navigations (pushState) to ask again.
//   {type: "visit", first, url, hashes}  on a tracked page, when it is shown
//       and settled (first: true), and again when its content changes
//       (first: false). The reply: {on, tracked, style, since, known, fresh}
//       (fresh: indexes into hashes of the blocks new since the visit at
//       since, ms since 1970), or {on, tracked: false} when it is not
//       tracked (any more).
//   {type: "seen", url, hashes}  "Keep Tracking": what is there now is what
//       the next visit compares with.
//   {type: "untrack", url}  "Stop Tracking".
const char* PageScript();
// Run by the browser's Track Changes in the top frame, in an isolated world
// where it can (the page's main world where an engine has none): no lasting
// effect on the page. Its value is the JSON text {url, hashes} that
// TrackPage() takes.
const char* TrackScript();

// The page an address stands for: http(s) only, without the fragment, the
// user name and password, a default port and the usual campaign parameters
// (utm_* and click identifiers). Empty for anything not remembered.
std::string PageKey(std::string_view url);
// The host of a PageKey() (or of a store key: one with a partition).
std::string KeyHost(std::string_view key);
// The store's key for a page: its PageKey(), after the partition when there
// is one. A page's scripts can see what is marked on it, so the pages are
// remembered apart for each cookie jar (a container's, say: "container-3"),
// as the page could have kept them in its own storage, never across them.
std::string StoreKey(std::string_view partition, const std::string& pageKey);
// The PageKey() part of a store key.
std::string_view KeyPage(std::string_view key);

// A tracked page's file in the store's folder, and that of its watch (PageWatch.h).
std::filesystem::path PageFile(const std::filesystem::path& directory, const std::string& key);
std::filesystem::path WatchFile(const std::filesystem::path& directory, const std::string& key);

// The engine's list of containers (containers.json).
struct ContainerList {
    std::set<uint64_t> containers;
    uint64_t next = 0; // the number the next one gets: no older one is this or above
    bool Gone(uint64_t id) const { return id && id < next && !containers.contains(id); }
};
// Nothing unless the whole list was read: not for one that is missing, damaged
// or a newer version's. Nor while one that was damaged or could not be read
// lies beside it (.bad, .unreadable): what is in the new one may not be all.
std::optional<ContainerList> ReadContainerList(const std::filesystem::path& file);

// The tracked pages' hashes, one small file per page under a folder of the
// profile's (the file's name is a hash of the page's address, so the folder
// does not list addresses). Safe to use from several threads.
class Store {
public:
    explicit Store(std::filesystem::path directory);

    // Starts tracking key (or starts again): hashes are what later visits
    // compare with. With none, the next visit's become that.
    bool Track(const std::string& key, const std::vector<uint64_t>& hashes, int64_t now);
    bool Untrack(const std::string& key);
    // From memory once the folder has been read (by the first call, or by
    // Load()).
    bool Tracked(const std::string& key) const;
    // Reads the folder (removing damaged files and those of older versions,
    // which remembered pages that were not tracked), off the UI's thread.
    void Load() const;

    struct Visit {
        bool tracked = false;
        int64_t since = 0;            // when the page was tracked or kept tracked; 0: just now (nothing to compare)
        size_t known = 0;             // how many blocks it had then
        std::vector<uint32_t> fresh;  // indexes of the hashes it lacked
    };
    // A load of a tracked page with hashes, at now (ms since 1970): what is
    // new since the page was tracked or last kept tracked. Every load
    // compares with that one until the person keeps tracking (MarkSeen())
    // or stops. first: the load's first report (it counts as a visit).
    Visit Record(const std::string& key, const std::vector<uint64_t>& hashes, bool first, int64_t now);
    // "Keep Tracking": what the page shows now is what later visits compare
    // with. Only for a tracked page.
    bool MarkSeen(const std::string& key, const std::vector<uint64_t>& hashes, int64_t now);
    // The tracked pages, the last visited first: store keys, when they were
    // tracked or kept tracked, and last visited (ms).
    struct Page {
        std::string key;
        int64_t since = 0, lastVisit = 0;
    };
    std::vector<Page> Pages() const;
    // Forgetting: all pages; the pages of a site (a CrossSiteCookieSite()
    // name: its subdomains too); pages visited from start to end (ms);
    // pages not visited for keepDays (0: kept), and the oldest beyond maxPages.
    void ForgetAll();
    size_t ForgetSite(const std::string& site);
    // Those of a container that is deleted; also of a new one, as its number
    // can have been another's before the engine's list was lost.
    size_t ForgetContainer(uint64_t container);
    // At start: those of containers that the engine's list no longer has, as an
    // older version leaves them. The list must be read before the engine opens
    // it, which makes a new one in place of a damaged one.
    size_t ForgetGoneContainers(const ContainerList& containers);
    size_t ForgetVisitedBetween(int64_t start, int64_t end);
    // Pages whose address (PageKey(), whatever their partition) and last
    // visit (ms) match.
    size_t ForgetMatching(const std::function<bool(const std::string& key, int64_t lastVisit)>& match);
    // A watched page stays as long as it is watched.
    size_t Prune(int64_t now, int keepDays, size_t maxPages = kMaxPages);
    // The pages' memory is the sites' data as much as their cookies are (a
    // page's scripts see what is marked): what clearing site data clears.
    // The pages of the sites given (CrossSiteCookieSite() or registrable
    // domain names, their subdomains too), else those visited from since (ms;
    // 0 for all), except the pages of the sites kept.
    size_t ForgetSiteData(const std::vector<std::string>& sites, int64_t since, const std::vector<std::string>& kept = {});
    // How many pages are tracked.
    size_t Count() const;
    const std::filesystem::path& Directory() const { return fDirectory; }

    static constexpr size_t kMaxPages = 20000;
    static constexpr size_t kMaxHashes = 8000;

private:
    struct Entry {
        std::string key;
        int64_t baseTime = 0, lastTime = 0;
        std::vector<uint64_t> base;
    };
    std::filesystem::path PathOf(const std::string& key) const;
    bool Read(const std::filesystem::path&, Entry&, bool headerOnly = false) const;
    bool Write(const std::filesystem::path&, const Entry&) const;
    // Every page's header, damaged files removed; with fLock held.
    void ScanLocked(const std::function<bool(const Entry&)>& remove, size_t* removed = nullptr) const;
    void LoadLocked() const;
    template<class Match> size_t ForgetIf(Match match);

    std::filesystem::path fDirectory;
    mutable std::mutex fLock;
    // The tracked pages' keys, once read.
    mutable bool fLoaded = false;
    mutable std::set<std::string> fTracked;
};

// What the browser does with a message of the page script. pageURL is the
// tab's address as the browser has it (the message's own address is taken
// only when it is of the same origin: a page's own navigation within it);
// unrecorded is true for private, Tor and off-the-record tabs, which get
// nothing and leave nothing; partition names the tab's cookie jar when it is
// not the profile's own (StoreKey()).
struct Outcome {
    std::string reply;  // the JSON text to answer with
};
Outcome Handle(Store&, const SinceLastVisitPreferences&, const std::string& pageURL, std::string_view message, int64_t now,
    bool unrecorded, std::string_view partition = {});
// The page menus' Track Changes and Stop Tracking Changes, for the tab at
// pageURL. Whether the page can be tracked (http and https pages of
// recorded tabs, while the feature is on); whether it is.
bool CanTrack(const SinceLastVisitPreferences&, const std::string& pageURL, bool unrecorded);
bool IsTracked(const Store&, const std::string& pageURL, std::string_view partition = {});
// result: TrackScript()'s value (its JSON text, or that text as a JSON
// string), taken only for a page of the tab's origin. True when tracked.
bool TrackPage(Store&, const SinceLastVisitPreferences&, const std::string& pageURL, std::string_view result, int64_t now,
    bool unrecorded, std::string_view partition = {});
bool UntrackPage(Store&, const std::string& pageURL, std::string_view partition = {});
// The partition of a tab in a container (StoreKey()); empty for none.
std::string ContainerPartition(uint64_t container);

// The current time, ms since 1970.
int64_t Now();

// For the front ends' preferences: the choices' labels ("3 months",
// "Never") and the styles, in the order they are offered.
std::string KeepLabel(int days);
struct Style {
    const char* id;
    const char* label;
};
inline constexpr Style kStyles[] = {
    { "tint", "Tint new text and mark it beside the scroll bar" },
    { "marks", "Only mark it beside the scroll bar" },
    { "count", "Only show the counter" },
};

} // namespace summit::sincelastvisit
