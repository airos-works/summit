#include "core/OwnConnections.h"
#include "core/ListsManifest.h"
#include "LinkPrivacyService.h"
#include "SafeBrowsingService.h"
#include "core/PrivacyStats.h"
#include <WebKit/WebKitContext.h>
#include <AppKit.h>
#include <Resources.h>
#include <Roster.h>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace summit {
namespace {
// Brave's lists (MPL-2.0), as they are published.
constexpr const char* kListBase = "https://raw.githubusercontent.com/brave/adblock-lists/master/brave-lists/";
struct List {
    const char* file;
    const char* resource;
};
constexpr List kLists[] = {
    { "query-filter.json", "link-privacy-query-filter" },
    { "clean-urls.json", "link-privacy-clean-urls" },
    { "debounce.json", "link-privacy-debounce" },
};
constexpr auto kUpdateInterval = std::chrono::hours(24 * 7);

std::string BuiltIn(const char* name)
{
    app_info info;
    if (be_app->GetAppInfo(&info) != B_OK) return {};
    BFile executable(&info.ref, B_READ_ONLY);
    BResources resources(&executable);
    size_t size = 0;
    const auto* data = static_cast<const char*>(resources.LoadResource('RAWT', name, &size));
    return data ? std::string(data, size) : std::string();
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

size_t Parameters(const std::string& url)
{
    const size_t question = url.find('?');
    if (question == std::string::npos) return 0;
    const std::string query = url.substr(question + 1, url.find('#') == std::string::npos ? std::string::npos : url.find('#') - question - 1);
    size_t count = 0;
    std::stringstream parts(query);
    for (std::string part; std::getline(parts, part, '&');)
        if (!part.empty()) ++count;
    return count;
}

// The window of a tab's view: the filter is called on the application thread
// and the window is another looper.
void SendToWindow(const BMessenger& view, BMessage& message)
{
    BLooper* looper = nullptr;
    view.Target(&looper);
    if (!looper) return;
    message.AddMessenger("view", view);
    BMessenger(looper).SendMessage(&message);
}
}

class LinkPrivacyService::NavigationFilter final : public BWebKitNavigationFilter {
public:
    NavigationFilter(LinkPrivacyService& service, bool privateSession)
        : fService(service)
        , fPrivate(privateSession)
    {
    }
    bool FilterNavigation(const BWebKitNavigationFilterRequest& request, std::string& replacement) override
    {
        const std::string target = request.url ? request.url : "";
        const std::string source = request.sourceURL ? request.sourceURL : "";
        Choices choices;
        {
            std::lock_guard lock(fService.fMutex);
            choices = fService.fChoices;
        }
        const std::string targetSite = RegistrableDomain(target), sourceSite = source.empty() ? std::string() : RegistrableDomain(source);
        // Bounce tracking (#326): what the user acted on, and the sites a
        // navigation went through on its way elsewhere.
        if (!fPrivate && choices.bounces) {
            if (!sourceSite.empty() && (request.formSubmission || (request.userGesture && !request.redirect)))
                Report("interacted", sourceSite);
            if (request.browserInitiated && !targetSite.empty()) Report("interacted", targetSite);
            const bool crossSite = !sourceSite.empty() && !targetSite.empty() && sourceSite != targetSite;
            // A server redirect, or a page that moved on by itself.
            if (crossSite && (request.redirect || (!request.userGesture && !request.browserInitiated && !request.formSubmission)))
                Report("site", sourceSite);
        }
        if (request.formSubmission) return false;
        const bool kept = choices.sitesKept.count(targetSite) || (!sourceSite.empty() && choices.sitesKept.count(sourceSite));
        if (kept) return false;
        auto rules = fService.Rules();
        if (!rules) return false;
        std::string current = target;
        bool changed = false;
        if (choices.skipRedirects || fPrivate) {
            std::string redirector;
            if (auto next = rules->Debounce(current, choices.skipAMP, &redirector)) {
                // The destination's own site may keep its parameters too.
                if (!choices.sitesKept.count(RegistrableDomain(*next))) {
                    BMessage event(kLinkPrivacyEvent);
                    event.AddString("kind", "redirect");
                    event.AddString("site", RegistrableDomain(redirector).c_str());
                    event.AddString("url", next->c_str());
                    SendToWindow(request.view, event);
                    current = std::move(*next);
                    changed = true;
                }
            }
        }
        if (choices.removeParameters || fPrivate) {
            // A skipped redirector is no source: the navigation now goes from
            // the page that linked to it.
            if (auto cleaned = rules->CleanNavigation(current, source)) {
                BMessage event(kLinkPrivacyEvent);
                event.AddString("kind", "parameters");
                event.AddInt32("count", int32(Parameters(current) - Parameters(*cleaned)));
                event.AddString("url", cleaned->c_str());
                SendToWindow(request.view, event);
                current = std::move(*cleaned);
                changed = true;
            }
        }
        if (!changed) return false;
        replacement = std::move(current);
        return true;
    }

private:
    void Report(const char* field, const std::string& site)
    {
        if (!fService.fApplication.IsValid()) return;
        BMessage message(kBounceSeen);
        message.AddString(field, site.c_str());
        fService.fApplication.SendMessage(&message);
    }
    LinkPrivacyService& fService;
    bool fPrivate;
};

LinkPrivacyService& LinkPrivacyService::Shared()
{
    // Never destroyed: the engine may call the filter until the process ends.
    static auto* service = new LinkPrivacyService;
    return *service;
}

void LinkPrivacyService::Start(const std::filesystem::path& directory, const BMessenger& application)
{
    {
        std::lock_guard lock(fMutex);
        if (fStarted) return;
        fStarted = true;
        fDirectory = directory;
        fApplication = application;
    }
    std::error_code ignored;
    std::filesystem::create_directories(directory, ignored);
    Load();
    fThread = std::thread([this] { Run(); });
}

void LinkPrivacyService::Stop()
{
    fStopping = true;
    fWake.notify_all();
    if (fThread.joinable()) fThread.join();
}

void LinkPrivacyService::SetChoices(Choices choices)
{
    std::lock_guard lock(fMutex);
    fChoices = std::move(choices);
}

std::shared_ptr<BWebKitNavigationFilter> LinkPrivacyService::Filter(bool privateSession)
{
    return std::make_shared<NavigationFilter>(*this, privateSession);
}

std::shared_ptr<const linkprivacy::Rules> LinkPrivacyService::Rules() const
{
    std::lock_guard lock(fMutex);
    return fRules;
}

std::string LinkPrivacyService::CleanForSharing(const std::string& url) const
{
    auto rules = Rules();
    return rules ? rules->CleanForSharing(url) : url;
}

LinkPrivacyService::Status LinkPrivacyService::CurrentStatus() const
{
    std::lock_guard lock(fMutex);
    Status status;
    if (fRules) {
        status.query = fRules->QueryRuleCount();
        status.clean = fRules->CleanRuleCount();
        status.debounce = fRules->DebounceRuleCount();
    }
    status.updated = fUpdated;
    return status;
}

void LinkPrivacyService::UpdateNow()
{
    fUpdateNow = true;
    fWake.notify_all();
}

void LinkPrivacyService::Load()
{
    // The updated copy of a list when it parses, else the built-in one.
    auto rules = std::make_shared<linkprivacy::Rules>();
    int64 updated = 0;
    for (const auto& list : kLists) {
        const auto path = fDirectory / list.file;
        std::string text = ReadFile(path);
        std::string error;
        auto add = [&](const std::string& json) {
            linkprivacy::Rules probe;
            const std::string name = list.file;
            bool parsed = name == "query-filter.json" ? probe.AddQueryFilter(json, &error)
                : name == "clean-urls.json" ? probe.AddCleanURLs(json, &error) : probe.AddDebounce(json, &error);
            if (!parsed) return false;
            if (name == "query-filter.json") rules->AddQueryFilter(json);
            else if (name == "clean-urls.json") rules->AddCleanURLs(json);
            else rules->AddDebounce(json);
            return true;
        };
        if (!text.empty() && add(text)) {
            std::error_code ignored;
            const auto time = std::filesystem::last_write_time(path, ignored);
            if (!ignored)
                updated = std::max<int64>(updated, std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::file_clock::to_sys(time).time_since_epoch()).count());
            continue;
        }
        if (!text.empty()) std::fprintf(stderr, "Summit: updated %s is not usable (%s); using the built-in one\n", list.file, error.c_str());
        if (!add(BuiltIn(list.resource))) std::fprintf(stderr, "Summit: built-in %s is not usable\n", list.file);
    }
    rules->AddQueryFilter(BuiltIn("link-privacy-summit-query-filter"));
    std::lock_guard lock(fMutex);
    fRules = std::move(rules);
    fUpdated = updated;
}

bool LinkPrivacyService::Update(std::string& error)
{
    // Summit's own connections (#625): the rules Summit has stay in use.
    if (!OwnConnectionAllowed("link-privacy")) {
        error = OwnConnectionOffText("link-privacy");
        return false;
    }
    bool any = false;
    summit::ListMirror mirror(fDirectory);
    for (const auto& list : kLists) {
        const auto path = fDirectory / list.file;
        BlockListDownload download;
        if (!mirror.Try(list.file, download, [&](const auto& address, auto& reason) {
                return DownloadBlockList(address, "", "", false, fStopping, reason);
            }, error))
            download = DownloadBlockList(std::string(kListBase) + list.file, "", "", false, fStopping, error);
        if (!error.empty() || download.status != 200) {
            if (error.empty()) error = "HTTP " + std::to_string(download.status);
            return false;
        }
        // Only a list that parses replaces the one in use.
        linkprivacy::Rules probe;
        const std::string name = list.file;
        const bool parsed = name == "query-filter.json" ? probe.AddQueryFilter(download.body, &error)
            : name == "clean-urls.json" ? probe.AddCleanURLs(download.body, &error) : probe.AddDebounce(download.body, &error);
        if (!parsed) {
            error = name + ": " + error;
            return false;
        }
        const auto temporary = path.string() + ".new";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file << download.body;
            if (!file) {
                error = "could not write " + temporary;
                return false;
            }
        }
        std::error_code code;
        std::filesystem::rename(temporary, path, code);
        if (code) {
            error = code.message();
            return false;
        }
        any = true;
    }
    if (any) Load();
    return true;
}

void LinkPrivacyService::Run()
{
    // The first check waits a few minutes after startup, as the filter
    // lists' do.
    auto next = std::chrono::system_clock::now() + std::chrono::minutes(3);
    {
        std::lock_guard lock(fMutex);
        if (fUpdated) next = std::max(next, std::chrono::system_clock::time_point(std::chrono::seconds(fUpdated)) + kUpdateInterval);
    }
    while (!fStopping) {
        {
            std::unique_lock lock(fWakeMutex);
            fWake.wait_until(lock, next, [this] { return fStopping.load() || fUpdateNow.load(); });
        }
        if (fStopping) break;
        if (!fUpdateNow && std::chrono::system_clock::now() < next) continue;
        fUpdateNow = false;
        std::string error;
        if (Update(error)) next = std::chrono::system_clock::now() + kUpdateInterval;
        else {
            if (!fStopping) std::fprintf(stderr, "Summit: link privacy lists not updated: %s\n", error.c_str());
            next = std::chrono::system_clock::now() + std::chrono::hours(6);
        }
    }
}
}
