// Recently Cleaned as a page (#1355): the tabs that were closed for not being
// used, by day, with their space and a search field. They open in their space.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "FaviconCache.h"
#include "FeatureMessages.h"
#include "LossAlert.h"
#include "SharedProfile.h"
#include "core/InternalPages.h"
#include "core/Spaces.h"
#include <WebKit/WebKitView.h>
#include <Invoker.h>
#include <ctime>
#include <strings.h>

namespace summit {
std::string BrowserWindow::ArchivePageHTML()
{
    // A private window has none of it, also when the address is typed there.
    const auto page = fPrivate ? ArchivePage {} : fShared->Read([](const Profile& profile) { return SelectArchivePage(profile); });
    return RenderArchivePage(page, std::time(nullptr), [this](const std::string& url) { return fFavicons->DataURL(url); }, ReadingListSecret());
}

void BrowserWindow::RefreshArchivePage()
{
    for (auto& tab : fTabs) if (tab.url == kArchivePage) tab.pageRevision = 0;
    if (auto* tab = ActiveTab(); tab && tab->url == kArchivePage && !tab->loading) RefreshInternalPage(*tab);
}

void BrowserWindow::ReopenCleanedTabs(const std::vector<std::string>& ids)
{
    std::vector<PageRecord> pages;
    fShared->Change([&](Profile& profile) -> uint32 {
        for (const auto& id : ids) if (auto page = profile.TakeCleanedTab(id)) pages.push_back(std::move(*page));
        return pages.empty() ? 0u : uint32(SharedProfile::kClosedSessionsChanged);
    });
    DropOfGoneContainers(pages);
    // One comes to the front; several wait unloaded.
    const bool front = pages.size() == 1;
    for (const auto& page : pages) {
        fOpenDiscarded = !front;
        fDiscardedTitle = page.title;
        const int64 before = fNextID;
        CreateTab(page.url, front, nullptr, -1, 0, 0, 0, ContainerOf(page));
        fOpenDiscarded = false;
        fDiscardedTitle.clear();
        if (!fTabs.empty()) RestoreCreatedTab(before, page, fTabs.size() - 1);
    }
}

bool BrowserWindow::ArchivePageRequest(Tab& tab, const std::string& source, const std::string& url)
{
    const std::string scheme = std::string(kArchivePageScheme) + ":";
    if (url.size() < scheme.size() || strncasecmp(url.c_str(), scheme.c_str(), scheme.size()) != 0) return false;
    // Only the page's own links, which carry this run's secret.
    const auto link = ParseArchivePageLink(url);
    if (!link || fPrivate || link->token != ReadingListSecret() || tab.url != kArchivePage || StoredURL(BString(source.c_str())) != kArchivePage)
        return true;
    if (link->action == "open") {
        ReopenCleanedTabs({ link->id });
        return true;
    }
    if (link->action == "clear") {
        auto* alert = LossAlert("Clear", "Clear the list of recently cleaned tabs?", "Clear");
        alert->Go(new BInvoker(new BMessage(kClearArchive), this));
        return true;
    }
    fShared->Change([&](Profile& profile) -> uint32 {
        const bool changed = link->action == "remove" && profile.TakeCleanedTab(link->id);
        return changed ? uint32(SharedProfile::kClosedSessionsChanged) : 0u;
    });
    return true;
}
}
#endif
