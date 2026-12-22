// Mute Site (#730; core's SiteDefaults.h): the sites whose sound is off, in
// every tab that shows them. docs/linux.md.
#include "common/Browser.h"

#include "core/SiteDefaults.h"

namespace summit::desktop {

bool Browser::canMuteSite(const Tab& tab) const
{
    // A private page's site is never written down.
    return !tab.unrecorded() && !tab.isTor() && !summit::MuteSiteName(tab.url()).empty();
}

bool Browser::siteMuted(const Tab& tab) const
{
    return summit::SiteMuted(fProfile.mutedSites, tab.url());
}

void Browser::setSiteMuted(const std::string& url, bool mute)
{
    if (!summit::SetSiteMuted(fProfile.mutedSites, url, mute))
        return;
    const std::string site = summit::MuteSiteName(url);
    for (const auto& window : fWindows) {
        for (const auto& tab : window->tabs()) {
            if (summit::MuteSiteName(tab->url()) != site)
                continue;
            setMuted(*tab, mute);
            tab->fMutedBySite = mute;
        }
    }
    saveSoon();
}

void Browser::startSiteMute(Tab& tab)
{
    tab.fMuteSite = summit::MuteSiteName(tab.url());
    tab.fMuted = tab.fMutedBySite = siteMuted(tab);
}

void Browser::applySiteMute(Tab& tab)
{
    // Once for each site a tab goes to: a tab the person unmuted there stays
    // so until it leaves.
    std::string site = summit::MuteSiteName(tab.url());
    if (site == tab.fMuteSite)
        return;
    tab.fMuteSite = std::move(site);
    const bool mute = siteMuted(tab);
    if (mute && !tab.muted()) {
        setMuted(tab, true);
        tab.fMutedBySite = true;
    } else if (!mute && tab.fMutedBySite)
        setMuted(tab, false);
}

} // namespace summit::desktop
