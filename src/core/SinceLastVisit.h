#pragma once
// Since Last Visit (docs/since-last-visit.md): when the person comes back to
// a page, Summit marks what is new or changed on it since their last visit.
//
// The page script (kSinceLastVisitScript) splits the page's text into blocks
// (paragraphs, list items, table rows, headings...), and sends a 53-bit hash
// of each block's normalised text. The browser keeps those hashes per page,
// on this device only: no text, no titles. A block whose hash the last visit
// did not have is new or changed. Every front end answers the script's
// messages with Handle(), so the rules are the same on each.
#include "Profile.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace summit::sincelastvisit {

// The script's message handler and the isolated script world it runs in.
inline constexpr const char* kHandlerName = "summitSinceLastVisit";
inline constexpr const char* kWorldName = "summit-since-last-visit";
// Runs in the top frame of a page, in a script world of its own, at document
// end (or start: it waits for the document itself). Posts to kHandlerName:
//   {type: "hello", url}  first, before the page is read: {on, style}, or
//       {on: false} where it is off (the script then does nothing more).
//   {type: "visit", first, url, hashes}  when the page is shown and settled
//       (first: true), and again when its content changes (first: false).
//       The reply: {on, style, since, known, fresh} (fresh: indexes into
//       hashes of the blocks new since the visit at since, ms since 1970;
//       since 0 = no earlier visit), or {on: false}.
//   {type: "seen", url, hashes}  "Mark as Seen": what is there now becomes
//       the earlier visit.
//   {type: "off", url}  "Turn Off for This Site".
extern const char* const kSinceLastVisitScript;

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

// The pages' hashes, one small file per page under a folder of the
// profile's (the file's name is a hash of the page's address, so the folder
// does not list addresses). Safe to use from several threads.
class Store {
public:
    explicit Store(std::filesystem::path directory);

    struct Visit {
        int64_t since = 0;            // the earlier visit compared with; 0 = none
        size_t known = 0;             // how many blocks that visit had
        std::vector<uint32_t> fresh;  // indexes of the hashes that visit lacked
    };
    // A load of the page key with hashes, at now (ms since 1970). The first
    // report of a load makes the last visit the one to compare with when it
    // was at least gap ago (a reload sooner keeps the same one); later
    // reports of a load add what the page showed since.
    Visit Record(const std::string& key, const std::vector<uint64_t>& hashes, bool first, int64_t now, int64_t gap);
    // What the page shows now becomes the earlier visit.
    bool MarkSeen(const std::string& key, const std::vector<uint64_t>& hashes, int64_t now);
    // Forgetting: all pages; the pages of a site (a CrossSiteCookieSite()
    // name: its subdomains too); pages visited from start to end (ms);
    // pages not visited for keepDays, and the oldest beyond maxPages.
    void ForgetAll();
    size_t ForgetSite(const std::string& site);
    size_t ForgetVisitedBetween(int64_t start, int64_t end);
    // Pages whose address (PageKey(), whatever their partition) and last
    // visit (ms) match.
    size_t ForgetMatching(const std::function<bool(const std::string& key, int64_t lastVisit)>& match);
    size_t Prune(int64_t now, int keepDays, size_t maxPages = kMaxPages);
    // The pages' memory is the sites' data as much as their cookies are (a
    // page's scripts see what is marked): what clearing site data clears.
    // The pages of the sites given (CrossSiteCookieSite() or registrable
    // domain names, their subdomains too), else those visited from since (ms;
    // 0 for all), except the pages of the sites kept.
    size_t ForgetSiteData(const std::vector<std::string>& sites, int64_t since, const std::vector<std::string>& kept = {});
    // How many pages are remembered.
    size_t Count() const;
    const std::filesystem::path& Directory() const { return fDirectory; }

    static constexpr size_t kMaxPages = 20000;
    static constexpr size_t kMaxHashes = 8000;

private:
    struct Entry {
        std::string key;
        int64_t baseTime = 0, lastTime = 0;
        std::vector<uint64_t> base, last;
    };
    std::filesystem::path PathOf(const std::string& key) const;
    bool Read(const std::filesystem::path&, Entry&, bool headerOnly = false) const;
    bool Write(const std::filesystem::path&, const Entry&) const;
    template<class Match> size_t ForgetIf(Match match);

    std::filesystem::path fDirectory;
    mutable std::mutex fLock;
};

// What the browser does with a message of the page script. pageURL is the
// tab's address as the browser has it (the message's own address is taken
// only when it is of the same origin: a page's own navigation within it);
// unrecorded is true for private, Tor and off-the-record tabs, which get
// nothing and leave nothing; partition names the tab's cookie jar when it is
// not the profile's own (StoreKey()).
struct Outcome {
    std::string reply;    // the JSON text to answer with
    std::string turnOff;  // a site to add to SinceLastVisitPreferences::offSites (then save the profile)
};
Outcome Handle(Store&, const SinceLastVisitPreferences&, const std::string& pageURL, std::string_view message, int64_t now,
    bool unrecorded, std::string_view partition = {});
// The partition of a tab in a container (StoreKey()); empty for none.
std::string ContainerPartition(uint64_t container);

// The current time, ms since 1970.
int64_t Now();

// For the front ends' preferences: the choices' labels ("30 minutes",
// "3 months") and the styles, in the order they are offered.
std::string GapLabel(int minutes);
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
