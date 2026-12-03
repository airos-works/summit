#pragma once
// Forgetting sites (#326, #328): when their last tab closes, sites a page only
// bounced through, and what to clear when Summit quits. Decisions only: the
// application removes the data (BWebKitContext::RemoveWebsiteDataOfSites).
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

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

// Bounce tracking (#326): sites the browser went through on the way to
// another site without the user acting on them (a server redirect, a page that
// navigated on by itself, a known redirector), kept for an hour (as
// Chromium's bounce tracking mitigations), then forgotten unless the user
// interacted with the site meanwhile or before (a sign-in provider: the
// engine's interaction records, or a site kept signed in).
class Bounces {
public:
    static constexpr int64_t kGraceSeconds = 3600;
    // A bounce through site; false when it was already waiting.
    bool Record(const std::string& site, int64_t now);
    // The user acted on the site: not a bounce tracker.
    void Interacted(const std::string& site, int64_t now);
    bool InteractedWith(const std::string& site) const { return fInteracted.count(site) > 0; }
    // Waiting sites that are due, oldest first; they stay until Forgotten or
    // Interacted.
    std::vector<std::string> Due(int64_t now) const;
    void Forgotten(const std::string& site) { fWaiting.erase(site); }
    size_t WaitingCount() const { return fWaiting.size(); }
    // Interactions are remembered for 45 days (Chromium's default).
    static constexpr int64_t kInteractionSeconds = 45 * 24 * 3600;
    void Expire(int64_t now);

    nlohmann::json ToJSON() const;
    static Bounces FromJSON(const nlohmann::json&);

private:
    std::map<std::string, int64_t> fWaiting, fInteracted;
};

// When Summit quits, clear (#328): the engine's B_WEBKIT_DATA_* types for the
// profile's clearOnQuit choices ("cache", "cookies"); history and downloads
// are the profile's own.
uint32_t QuitDataTypes(const std::set<std::string>& choices);

// The sites to remove from those that keep data: all but the kept ones
// (SiteShields::keepSignedIn), compared by registrable domain.
std::vector<std::string> SitesToClear(const std::vector<std::string>& sitesWithData, const std::set<std::string>& kept);

} // namespace summit::forgetting
