#pragma once
// Forgetting sites (#326, #328): when their last tab closes, sites a page only
// bounced through, and what to clear when Summit quits. Decisions only: the
// application removes the data (BWebKitContext::RemoveWebsiteDataOfSites).
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit { struct PageRecord; }

namespace summit::forgetting {

// Forget when closed (#328). Told the sites open in tabs (pinned and restored
// tabs included) whenever that changes; a site whose last tab closed is due
// after the grace period, unless a tab of it opened again meanwhile (a page
// reloaded, a tab dragged to another window, Undo Close Tab).
class ClosedSites {
public:
    static constexpr int64_t kGraceSeconds = 30;
    // forget: whether a site is to be forgotten when it closes.
    template<typename Forget> void Update(const std::set<std::string>& open, int64_t now, Forget forget)
    {
        for (const auto& site : fOpen)
            if (!open.count(site) && forget(site)) fClosed.emplace(site, now);
        for (const auto& site : open) fClosed.erase(site);
        fOpen = open;
    }
    // The sites due now; they are no longer waited for.
    std::vector<std::string> Due(int64_t now);
    // When the next one is due (0 for none).
    int64_t NextDue() const;
    bool Waiting(const std::string& site) const { return fClosed.count(site) > 0; }

private:
    std::set<std::string> fOpen;
    std::map<std::string, int64_t> fClosed;
};

// Forget This Site loads the site's open tabs again. Nobody visits the site by
// that: the load, its redirects and where the page goes on by itself are not
// recorded (no visit, typed address or icon), until the person goes somewhere
// in the tab. One for each tab. Since Last Visit needs nothing of this: it
// writes only pages that are tracked, and the site's are not any more.
class LoadedByForgetting {
public:
    // The tab's page ended for it, or is loaded again now.
    void Begin() { fQuiet = true, fUsed = false; }
    // The person clicked or typed in the page: where it goes next is theirs.
    void Used() { fUsed = fQuiet; }
    // A navigation of the tab starts. person: by a click or key press in the
    // page, or from Summit's own interface.
    void Starts(bool person, bool redirect = false)
    {
        if (!redirect && (person || fUsed)) fQuiet = fUsed = false;
    }
    // Nothing of the page that shows or comes is recorded.
    bool Quiet() const { return fQuiet; }

private:
    bool fQuiet = false, fUsed = false;
};

// Bounce tracking (#326): sites the browser went through on the way to
// another site without the user acting on them (a server redirect, a page that
// navigated on by itself, a known redirector), kept for an hour (as
// Chromium's bounce tracking mitigations), then forgotten unless the user
// interacted with the site meanwhile or before (a sign-in provider: the
// engine's interaction records, or a site kept signed in). A site is one with
// all its hosts, as its cookies are: whoever used mail.example.com has used
// example.com, and a bounce through that takes nothing away.
class Bounces {
public:
    static constexpr int64_t kGraceSeconds = 3600;
    // A bounce through site (or a host of it); false when it was already
    // waiting, or is used.
    bool Record(const std::string& site, int64_t now);
    // The user acted on the site: not a bounce tracker.
    void Interacted(const std::string& site, int64_t now);
    bool InteractedWith(const std::string& site) const;
    // Waiting sites that are due, oldest first; they stay until Forgotten or
    // Interacted.
    std::vector<std::string> Due(int64_t now) const;
    // Those of them that nothing uses: to forget now. used: hosts or sites open
    // in tabs, kept signed in or allowed cross-site cookies, which count as
    // acted on from now.
    std::vector<std::string> DueUnused(int64_t now, const std::set<std::string>& used);
    void Forgotten(const std::string& site) { fWaiting.erase(site); }
    // Forget This Site…: nothing of it stays here either.
    void Remove(const std::string& site);
    // Clear website data: what was recorded from since on (0: all of it).
    void ClearSince(int64_t since);
    // The same, but the sites in withData (those that still have cookies or
    // stored data afterwards) stay known as used, at usedAt: a page that
    // redirects through them does not take their sign-in. usedAt is to say
    // nothing of the range: just before it, or now for all of it.
    void ClearSince(int64_t since, const std::set<std::string>& withData, int64_t usedAt);
    size_t WaitingCount() const { return fWaiting.size(); }
    // Interactions are remembered for 45 days (Chromium's default).
    static constexpr int64_t kInteractionSeconds = 45 * 24 * 3600;
    void Expire(int64_t now);

    nlohmann::json ToJSON() const;
    // Older records are by host, in "interacted" too: a waiting site of which
    // any host was used is left out.
    static Bounces FromJSON(const nlohmann::json&);
    // Waiting hosts become their sites, for a caller that removes a whole
    // site's data (Linux, whose records were by host before #952). Records of
    // a use end after 45 days, so a host whose site is in visited, those of the
    // history, says too little about all of it and is dropped.
    void HostsToSites(const std::set<std::string>& visited);

private:
    // fInteracted by registrable domain.
    std::map<std::string, int64_t> fWaiting, fInteracted;
};

// When Summit quits, clear (#328): the engine's B_WEBKIT_DATA_* types for the
// profile's clearOnQuit choices ("cache", "cookies"); history and downloads
// are the profile's own.
uint32_t QuitDataTypes(const std::set<std::string>& choices);

// The sites to remove from those that keep data: all but the kept ones
// (SiteShields::keepSignedIn), compared by registrable domain.
std::vector<std::string> SitesToClear(const std::vector<std::string>& sitesWithData, const std::set<std::string>& kept);

// Clearing the cookies and data of a time range (#1007) goes by site, so that
// nobody ends up signed in with half of a site's data: a site first used within
// the range loses all of it, one used before keeps its cookies and its storage.
// When a site was used is known from the history and from when its cookies were
// set. Where neither says anything, it counts as used before.
struct SiteUse {
    // Seconds since the epoch; 0: no known time.
    int64_t first = 0, last = 0;
    // Also used at an unknown time, which may be long ago.
    bool unknown = false;
    // A use at that time; 0 or less: at an unknown one.
    void At(int64_t time);
};
using SiteUses = std::map<std::string, SiteUse>; // by registrable domain
// The visits of the history. Take them before the history is cleared.
SiteUses UsesOf(const std::vector<PageRecord>& history);
// Include a separate history when clearing cookies and site data across stores.
void AddUsesOf(SiteUses&, const std::vector<PageRecord>& history);
// The sites to clear for the range from since (above 0) on. usedBeforeToo: also
// those used before it that were used within it, and those of which nothing is
// known. kept: the sites kept signed in (hosts or sites), which stay in any case.
std::vector<std::string> SitesToClearSince(const SiteUses&, int64_t since, bool usedBeforeToo, const std::set<std::string>& kept);

// The same sorted list as the data store. A storage-access grant names
// both the top-level and embedded origin, separated by a space.
bool ClearsPermission(const std::vector<std::string>& sites, std::string_view origin);

} // namespace summit::forgetting
