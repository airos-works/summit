#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace summit {
// What Summit's protections did on one page (#319): the shield button's count
// and what its panel lists, kept per tab from the page's load on. Events come
// from the engine (B_WEBKIT_PROTECTION_EVENT, ProtectionEvents.h); this keeps
// no engine types so that it can be tested on its own.
struct PageProtections {
    // One reason a site's requests were stopped or changed: the event's kind
    // and, for the blocker, its compiled list and the alias a cloaked host
    // stood for. sampleURL is a request it happened to, for finding which
    // filter list it came from.
    struct Reason {
        std::string kind, list, cname, sampleURL;
        size_t count = 0;
    };
    // The requests of one site (registrable domain, RegistrableDomain() of
    // PrivacyStats.h), reasons in the order they first happened.
    struct Site {
        std::string site;
        size_t count = 0;
        std::vector<Reason> reasons;
    };
    size_t blocked = 0, redirected = 0, cloaked = 0, cookies = 0, https = 0, hidden = 0;
    // Pages (or frames) the lists block whole, stopped before they were
    // requested (#636): the warning shows instead.
    size_t pages = 0;
    // A cookie notice was hidden ("hidden" by a "summit-cookies" list, #337),
    // or its consent platform blocked by one (it never shows).
    bool cookieNoticeHidden = false;
    // The hiding lists that hid something, other than cookie notices'.
    std::vector<std::string> hidingLists;
    // Tracking parameters removed from the page's address (#324), and the
    // tracking redirectors skipped on the way to it (#326, by site).
    size_t parameters = 0;
    std::vector<std::string> redirectsSkipped;
    // By site, the one with the most requests first.
    std::vector<Site> sites;
    // The access ledger (#471): the fingerprinting surfaces ("canvas",
    // "webgl", "audio", "voices", "hardware") each script site read on the
    // page, in the order first read, whether or not the page was protected.
    struct Reader {
        std::string site;
        std::vector<std::string> surfaces;
        // Three or more different surfaces: what a fingerprinting script
        // reads. Only a label: anti-fraud and bot defence read the same.
        bool Fingerprinting() const { return surfaces.size() >= 3; }
        std::string Description() const;
    };
    std::vector<Reader> readers;
    // A script at url read surface; false for an unknown surface.
    // If supplied, newAttempt reports only the transition to three surfaces.
    bool AddRead(const std::string& url, const std::string& surface, bool* newAttempt = nullptr);
    size_t Fingerprinters() const;
    std::string ReadersText() const;

    // Requests stopped on the page: what the shield button's badge shows.
    size_t Stopped() const { return blocked + redirected + cloaked + pages; }
    bool Empty() const { return Stopped() + cookies + https + hidden + parameters + redirectsSkipped.size() + readers.size() == 0; }
    // Adds an event ("blocked", "redirected", "cloaked", "cookies", "https",
    // "hidden", "page" with list the filter list's name; "parameters" with list the count removed, "redirect" with url
    // the redirector's site); false for an unknown kind, which is not counted.
    bool Add(const std::string& kind, const std::string& url, const std::string& list, const std::string& cname);
    void Clear() { *this = PageProtections(); }
    // A site's (and its reasons') rows are kept to this many; counts go on.
    static constexpr size_t kMaxSites = 200, kMaxReasons = 8;
};
}
