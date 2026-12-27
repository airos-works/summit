#include "SiteForgetting.h"

#include "Browser.h"
#include "core/LogText.h"
#include "core/PrivacyStats.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>

namespace summit::desktop {

SiteForgetting::SiteForgetting(Browser& browser, std::filesystem::path path)
    : fBrowser(browser)
    , fPath(std::move(path))
{
    if (fPath.empty())
        return;
    std::ifstream file(fPath, std::ios::binary);
    if (!file)
        return;
    const auto saved = nlohmann::json::parse(file, nullptr, false);
    if (saved.is_array()) {
        for (const auto& site : saved)
            if (site.is_string())
                fNoted.insert(site.get<std::string>());
    }
    // As if they had been open until now: those the session does not open
    // again are forgotten after the usual time.
    fClosed.Update(fNoted, std::time(nullptr), [](const std::string&) { return false; });
    fWaiting = fNoted;
    fTimer = g_timeout_add_seconds(5, [](gpointer data) -> gboolean {
        auto* self = static_cast<SiteForgetting*>(data);
        self->fTimer = 0;
        self->look();
        return G_SOURCE_REMOVE;
    }, this);
}

SiteForgetting::~SiteForgetting()
{
    if (fTimer)
        g_source_remove(fTimer);
}

std::set<std::string> SiteForgetting::openSites() const
{
    // Private windows and off-the-record tabs keep nothing that could be forgotten here.
    std::set<std::string> open;
    bool any = false;
    for (const auto& window : fBrowser.windows()) {
        any |= !window->isPrivate() && window->webApp().empty() && !window->small();
        for (const auto& tab : window->tabs()) {
            if (tab->unrecorded())
                continue;
            if (auto site = Browser::siteToForget(*tab); !site.empty())
                open.insert(std::move(site));
        }
    }
    // The last session's tabs come back with the next window of a session: a
    // web app's or a small window opened first, after a crash too, does not
    // end the wait. Safe Mode's saved ones come when it is left.
    if (!any || fBrowser.fKeepSavedSession || fBrowser.restoringWindows())
        open.merge(sessionSites());
    return open;
}

std::set<std::string> SiteForgetting::sessionSites() const
{
    std::set<std::string> sites;
    // Safe Mode offers the saved session whatever the start is to open.
    for (const auto& window : fBrowser.fKeepSavedSession ? fBrowser.profile().windows : fBrowser.savedSession()) {
        for (const auto& page : window.tabs)
            if (auto site = summit::RegistrableDomain(page.url); !site.empty())
                sites.insert(std::move(site));
    }
    return sites;
}

SiteForgetting::Choices SiteForgetting::choices() const
{
    const auto& profile = fBrowser.profile();
    Choices choices { profile.forgetSitesOnClose, { }, { } };
    for (const auto& [site, shields] : profile.siteShields) {
        if (shields.keepSignedIn)
            choices.kept.insert(summit::RegistrableDomain(site));
        else if (shields.forgetOnClose)
            choices.marked.insert(summit::RegistrableDomain(site));
    }
    return choices;
}

void SiteForgetting::look()
{
    // What closed while nothing was to be forgotten stays.
    const auto chosen = choices();
    if (!chosen.all && chosen.marked.empty() && fNoted.empty()) {
        fClosed = { };
        return;
    }
    const auto open = openSites();
    fClosed.Update(open, std::time(nullptr), [&](const std::string& site) { return chosen.forgets(site); });
    note(open, chosen);
    if (fTimer)
        g_source_remove(std::exchange(fTimer, 0));
    if (const auto next = fClosed.NextDue()) {
        fTimer = g_timeout_add_seconds(static_cast<guint>(std::clamp<int64_t>(next - std::time(nullptr), 1, 60)), [](gpointer data) -> gboolean {
            auto* self = static_cast<SiteForgetting*>(data);
            self->fTimer = 0;
            self->due();
            return G_SOURCE_REMOVE;
        }, this);
    }
}

// Written before a site closes, so that quitting with it open counts too.
void SiteForgetting::note(const std::set<std::string>& open, const Choices& chosen)
{
    std::set<std::string> sites;
    for (const auto& site : open)
        if (chosen.forgets(site))
            sites.insert(site);
    for (const auto* known : { &fWaiting, &fNoted })
        for (const auto& site : *known)
            if (fClosed.Waiting(site))
                sites.insert(site);
    for (const auto& site : fUnfinished)
        if (chosen.forgets(site))
            sites.insert(site);
    fWaiting = sites;
    write(std::move(sites));
}

void SiteForgetting::write(std::set<std::string> sites)
{
    if (fPath.empty() || sites == fNoted)
        return;
    std::error_code error;
    if (sites.empty()) {
        std::filesystem::remove(fPath, error);
        if (!error)
            fNoted.clear();
        return;
    }
    auto temporary = fPath;
    temporary += ".new";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << nlohmann::json(sites).dump();
        file.flush();
        if (!file)
            return;
    }
    std::filesystem::rename(temporary, fPath, error);
    if (!error)
        fNoted = std::move(sites);
}

void SiteForgetting::due()
{
    look(); // One that is open again is no longer waited for.
    auto sites = fClosed.Due(std::time(nullptr));
    // Kept meanwhile.
    std::erase_if(sites, [chosen = choices()](const auto& site) { return !chosen.forgets(site); });
    if (sites.empty())
        return look();
    for (const auto& site : sites)
        g_message("Summit: forgetting %s (its last tab closed)", log::Site(site));
    // Noted until its data is gone. What the engine could not remove is tried
    // again when Summit quits, and after the next start.
    auto gone = [sites, errors = fBrowser.clearingErrors()] {
        auto& self = Browser::shared().siteForgetting();
        if (errors == Browser::shared().clearingErrors())
            for (const auto& site : sites)
                self.fUnfinished.erase(site);
        self.look();
    };
    fUnfinished.insert(sites.begin(), sites.end());
    remove(std::move(sites), std::move(gone));
}

std::vector<std::string> SiteForgetting::closing()
{
    look();
    auto sites = fNoted;
    for (const auto& site : sessionSites())
        sites.erase(site);
    return { sites.begin(), sites.end() };
}

void SiteForgetting::forgotten(const std::vector<std::string>& gone)
{
    auto left = fNoted;
    for (const auto& site : gone)
        left.erase(site);
    write(std::move(left));
}

std::vector<std::string> SiteForgetting::kept() const
{
    std::vector<std::string> sites;
    for (const auto& [site, shields] : fBrowser.profile().siteShields)
        if (shields.keepSignedIn)
            sites.push_back(site);
    return sites;
}

void SiteForgetting::keep(const std::string& site, bool keep)
{
    auto& profile = fBrowser.profile();
    auto choices = profile.ShieldChoices(site);
    if (!summit::ApplyShieldChange(choices, "forget-on-close", keep ? 0 : -1) || !profile.SetShieldChoices(site, choices))
        return;
    fBrowser.saveSoon();
    look();
}

// ---------------------------------------------------------------- sites with data

void SiteForgetting::remove(std::vector<std::string> sites, std::function<void()> done)
{
    // None given would mean all of them.
    if (sites.empty())
        return done();
    // Without data there is nothing a bounce through them could take.
    for (const auto& site : sites)
        fBrowser.fProtections->forgetBouncesSite(summit::RegistrableDomain(site));
    fBrowser.fProtections->saveBounces();
    fBrowser.clearWebsiteData(WEBKIT_WEBSITE_DATA_ALL, { }, std::move(sites), std::move(done));
}

void SiteForgetting::fetch(std::function<void(std::vector<SiteData>)> done)
{
    struct Fetch {
        std::map<std::string, SiteData> found;
        size_t left = 1;
        std::function<void(std::vector<SiteData>)> done;
        void finished()
        {
            if (--left)
                return;
            std::vector<SiteData> sites;
            for (auto& [site, data] : found)
                sites.push_back(std::move(data));
            std::stable_sort(sites.begin(), sites.end(), [](const auto& a, const auto& b) { return a.bytes > b.bytes; });
            done(std::move(sites));
        }
    };
    auto fetch = std::make_shared<Fetch>();
    fetch->done = std::move(done);
    for (auto* session : fBrowser.sessionsForClearing()) {
        ++fetch->left;
        webkit_website_data_manager_fetch(webkit_network_session_get_website_data_manager(session), WEBKIT_WEBSITE_DATA_ALL, nullptr,
            [](GObject* object, GAsyncResult* result, gpointer data) {
                std::unique_ptr<std::shared_ptr<Fetch>> fetch(static_cast<std::shared_ptr<Fetch>*>(data));
                GList* all = webkit_website_data_manager_fetch_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, nullptr);
                for (GList* item = all; item; item = item->next) {
                    auto* record = static_cast<WebKitWebsiteData*>(item->data);
                    const char* name = webkit_website_data_get_name(record);
                    auto site = summit::RegistrableDomain(name ? name : "");
                    if (site.empty())
                        continue;
                    auto& entry = (*fetch)->found[site];
                    entry.site = std::move(site);
                    entry.bytes += webkit_website_data_get_size(record, WEBKIT_WEBSITE_DATA_ALL);
                    const unsigned types = webkit_website_data_get_types(record);
                    entry.cookies |= bool(types & WEBKIT_WEBSITE_DATA_COOKIES);
                    entry.storage |= bool(types & (WEBKIT_WEBSITE_DATA_LOCAL_STORAGE | WEBKIT_WEBSITE_DATA_SESSION_STORAGE
                        | WEBKIT_WEBSITE_DATA_INDEXEDDB_DATABASES | WEBKIT_WEBSITE_DATA_SERVICE_WORKER_REGISTRATIONS | WEBKIT_WEBSITE_DATA_DOM_CACHE));
                }
                g_list_free_full(all, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
                (*fetch)->finished();
            }, new std::shared_ptr<Fetch>(fetch));
    }
    fetch->finished();
}

std::string Describe(const SiteData& data)
{
    std::string text;
    auto add = [&](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
    if (data.bytes)
        add(summit::FormatBytes(data.bytes) + " cached");
    if (data.cookies)
        add("cookies");
    if (data.storage)
        add("stored data");
    if (text.empty())
        return "Settings the site gave the browser";
    text[0] = static_cast<char>(g_ascii_toupper(text[0]));
    return text;
}

std::string Describe(const std::vector<SiteData>& sites)
{
    if (sites.empty())
        return "No site keeps data";
    uint64_t bytes = 0;
    for (const auto& data : sites)
        bytes += data.bytes;
    return std::to_string(sites.size()) + (sites.size() == 1 ? " site" : " sites") + (bytes ? ", " + summit::FormatBytes(bytes) + " cached" : "");
}

} // namespace summit::desktop
