#pragma once
// Summit for Linux: forgetting sites when their last tab closes (#328, #952;
// decided by core/SiteForgetting.h), and the list of sites that keep data on
// this computer. docs/linux.md, "Forgetting sites".
#include "core/SiteForgetting.h"

#include <glib.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;

// A site (registrable domain) with something stored on this computer, in the
// profile's store or a container's.
struct SiteData {
    std::string site;
    uint64_t bytes = 0; // The cache's; the engine does not measure the rest.
    bool cookies = false, storage = false;
};
// "12.3 MB cached, cookies, stored data".
std::string Describe(const SiteData&);
// "12 sites, 40.1 MB cached".
std::string Describe(const std::vector<SiteData>&);
// Of the rows in Preferences.
inline constexpr const char* kForgetText = "A site's cookies, stored data and cache go 30 seconds after its last tab closed. Pinned tabs and "
    "those of the next start count as open.";
inline constexpr const char* kKeptText = "They keep their cookies and data when tabs close and when Summit quits.";

class SiteForgetting {
public:
    // path: which sites are to be forgotten once they are not open, also when
    // Summit was quit, crashed or killed before. No file while there is none.
    // Empty for a profile that is not written.
    SiteForgetting(Browser&, std::filesystem::path path);
    ~SiteForgetting();

    // Tabs opened, closed or went to another site, or the choices changed.
    // Asks for all of them, so once for several changes is enough.
    void look();
    // Summit quits: the sites whose last tab closes with it, all but those of
    // the session the next start opens again. forgotten() once they are gone;
    // what is not gone by then waits for the next start.
    std::vector<std::string> closing();
    void forgotten(const std::vector<std::string>&);

    // The sites that are kept (the shield's "Keep it"), and one more or less.
    std::vector<std::string> kept() const;
    void keep(const std::string& site, bool keep);

    // The sites with data, by size, then name; and removing some's. Both
    // answer on the main loop.
    void fetch(std::function<void(std::vector<SiteData>)>);
    void remove(std::vector<std::string> sites, std::function<void()> done);

    // The sites of the saved session, which may open again.
    std::set<std::string> sessionSites() const;

private:
    // Which sites to forget, by registrable domain as their data is.
    struct Choices {
        bool all = false;
        std::set<std::string> kept, marked;
        bool forgets(const std::string& site) const { return all ? !kept.contains(site) : marked.contains(site) && !kept.contains(site); }
    };
    Choices choices() const;
    std::set<std::string> openSites() const;
    void note(const std::set<std::string>& open, const Choices&);
    void write(std::set<std::string>);
    void due();

    Browser& fBrowser;
    const std::filesystem::path fPath;
    summit::forgetting::ClosedSites fClosed;
    std::set<std::string> fNoted, fWaiting; // In the file; waiting or open.
    std::set<std::string> fUnfinished; // Their data is being removed, or could not be.
    guint fTimer = 0;
};

} // namespace summit::desktop
