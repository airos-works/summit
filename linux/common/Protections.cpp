#include "Protections.h"

#include "Browser.h"

#include "core/ContentBlockerService.h"
#include "core/ExtensionStoreDownload.h"
#include "core/Fingerprinting.h"
#include "core/LinkPrivacy.h"
#include "core/NetworkSettings.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"

#include <curl/curl.h>
#include <glib.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <vector>

// The engine's Summit functions (Platform/summit/SummitContentBlockerWPE.cpp,
// SummitFingerprintingWPE.cpp): exported, with no public header.
extern "C" {
typedef void (*WebKitSummitContentRuleListReadyFunc)(guint64 request, const char* error, gint64 size, double seconds, gpointer userData);
void webkit_summit_content_blocker_compile(const char* storePath, const char* identifier, const char* sourcePath, guint64 request,
    WebKitSummitContentRuleListReadyFunc, gpointer userData);
void webkit_summit_content_blocker_look_up(const char* storePath, const char* identifier, guint64 request,
    WebKitSummitContentRuleListReadyFunc, gpointer userData);
void webkit_summit_content_blocker_remove(const char* storePath, const char* identifier);
void webkit_summit_content_blocker_set_lists(const char* const* identifiers, gsize count);
void webkit_summit_content_blocker_set_site_policy(const char* policy, const char* site, gint32 value);
void webkit_summit_fingerprinting_set_site_policy(WebKitNetworkSession*, const char* site, gint32 value);
void webkit_summit_fingerprinting_set_script_hosts(const char* const* sites);
}

namespace summit::desktop {

namespace {

namespace blocker = summit::contentblocker;

// The texts air/OS keeps as "blocker-NAME" resources (Summit.rdef).
std::string ResourcePath(const std::string& name)
{
    if (name == "scriptlets" || name == "redirects")
        return "content-blocker/" + name + ".json";
    if (name == "procedural" || name == "picker" || name == "generic")
        return "content-blocker/" + name + ".js";
    return "content-blocker/" + name + ".txt";
}

struct Transfer {
    const std::atomic<bool>& stopping;
    summit::ContentBlockerPlatform::Download download;
    bool tooLarge = false;
};

size_t WriteBody(char* data, size_t size, size_t count, void* context)
{
    auto& transfer = *static_cast<Transfer*>(context);
    const size_t bytes = size * count;
    // The largest lists are a few megabytes.
    if (transfer.download.body.size() + bytes > 64u << 20) {
        transfer.tooLarge = true;
        return 0;
    }
    try {
        transfer.download.body.append(data, bytes);
    } catch (...) {
        return 0;
    }
    return bytes;
}

size_t WriteHeader(char* data, size_t size, size_t count, void* context)
{
    auto& download = static_cast<Transfer*>(context)->download;
    const size_t bytes = size * count;
    std::string line(data, bytes);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
        line.pop_back();
    const size_t colon = line.find(':');
    if (colon != std::string::npos) {
        std::string name = line.substr(0, colon);
        for (auto& c : name)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::string value = line.substr(colon + 1);
        while (!value.empty() && value.front() == ' ')
            value.erase(0, 1);
        if (name == "etag")
            download.etag = value;
        else if (name == "last-modified")
            download.lastModified = value;
    } else if (line.rfind("HTTP/", 0) == 0) {
        // A redirect's headers are not the list's.
        download.etag.clear();
        download.lastModified.clear();
    }
    return bytes;
}

int Progress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<Transfer*>(context)->stopping.load() ? 1 : 0;
}

std::mutex gLanguagesLock;
std::vector<std::string> gLanguages;

class PlatformLinux final : public summit::ContentBlockerPlatform {
public:
    bool Supported() const override { return true; }
    void Compile(const std::string& store, const std::string& identifier, const std::string& sourcePath, uint64_t request) override
    {
        webkit_summit_content_blocker_compile(store.c_str(), identifier.c_str(), sourcePath.c_str(), request, Ready, nullptr);
    }
    void LookUp(const std::string& store, const std::string& identifier, uint64_t request) override
    {
        webkit_summit_content_blocker_look_up(store.c_str(), identifier.c_str(), request, Ready, nullptr);
    }
    void Remove(const std::string& store, const std::string& identifier) override
    {
        webkit_summit_content_blocker_remove(store.c_str(), identifier.c_str());
    }
    void SetActive(const std::vector<std::string>& identifiers) override
    {
        std::vector<const char*> names;
        for (const auto& identifier : identifiers)
            names.push_back(identifier.c_str());
        webkit_summit_content_blocker_set_lists(names.data(), names.size());
    }
    std::string BuiltInText(const std::string& name) override { return std::string(BuiltInResource(ResourcePath(name))); }
    std::vector<std::string> Languages() override
    {
        std::lock_guard lock(gLanguagesLock);
        return gLanguages;
    }
    Download Fetch(const std::string& url, const std::string& etag, const std::string& lastModified, bool plainHTTP,
        const std::atomic<bool>& stopping, std::string& error) override
    {
        static std::once_flag initialized;
        std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
        Transfer transfer { stopping };
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
        if (!curl) {
            error = "libcurl did not start";
            return transfer.download;
        }
        auto* handle = curl.get();
        const char* protocols = plainHTTP ? "http,https" : "https";
        curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
        // Preferences' proxy, as for the extension store.
        summit::network::ApplyToCurl(handle, url);
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "Summit (Linux; block list update)");
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, protocols);
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, protocols);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 20L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 256L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 60L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 600L);
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        // Summit's libcurl has no bundle path: the distribution's roots.
        for (const char* bundle : { "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem",
                 "/etc/ssl/cert.pem" }) {
            if (access(bundle, R_OK) == 0) {
                curl_easy_setopt(handle, CURLOPT_CAINFO, bundle);
                break;
            }
        }
        // The lists compress about tenfold.
        curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, WriteBody);
        curl_easy_setopt(handle, CURLOPT_WRITEDATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, WriteHeader);
        curl_easy_setopt(handle, CURLOPT_HEADERDATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, Progress);
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        curl_slist* list = nullptr;
        if (!etag.empty())
            list = curl_slist_append(list, ("If-None-Match: " + etag).c_str());
        if (!lastModified.empty())
            list = curl_slist_append(list, ("If-Modified-Since: " + lastModified).c_str());
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);
        if (list)
            curl_easy_setopt(handle, CURLOPT_HTTPHEADER, list);
        const CURLcode result = curl_easy_perform(handle);
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &transfer.download.status);
        if (stopping.load())
            error = "stopped";
        else if (transfer.tooLarge)
            error = "the list was larger than expected";
        else if (result != CURLE_OK)
            error = curl_easy_strerror(result);
        return std::move(transfer.download);
    }

private:
    static void Ready(guint64 request, const char* error, gint64 size, double seconds, gpointer)
    {
        summit::ContentBlockerService::Shared().EngineAnswered(request, error ? error : "", size, seconds);
    }
};

int32_t LevelValue(const std::string& level)
{
    return level == "off" ? 0 : level == "aggressive" ? 2 : 1;
}

bool BlockerSwitchedOff()
{
    // SUMMIT_CONTENT_BLOCKER=0: none at all, for comparisons.
    const char* setting = g_getenv("SUMMIT_CONTENT_BLOCKER");
    return setting && !strcmp(setting, "0");
}

} // namespace

Protections::Protections(Browser& browser)
    : fBrowser(browser)
{
    // Link tracking protection's rules, as air/OS's LinkPrivacyService loads
    // its built-in copies (the updated copies are air/OS's for now).
    auto rules = std::make_shared<summit::linkprivacy::Rules>();
    std::string error;
    if (!rules->AddQueryFilter(BuiltInResource("link-privacy/query-filter.json"), &error))
        g_warning("Summit: link privacy query filter: %s", error.c_str());
    if (!rules->AddCleanURLs(BuiltInResource("link-privacy/clean-urls.json"), &error))
        g_warning("Summit: link privacy clean URLs: %s", error.c_str());
    if (!rules->AddDebounce(BuiltInResource("link-privacy/debounce.json"), &error))
        g_warning("Summit: link privacy debounce rules: %s", error.c_str());
    rules->AddQueryFilter(BuiltInResource("link-privacy/summit-query-filter.json"));
    fRules = std::move(rules);
}

Protections::~Protections()
{
    if (fStarted)
        summit::ContentBlockerService::Shared().Stop();
}

bool Protections::blockerAvailable() const
{
    return fStarted;
}

void Protections::start(const std::filesystem::path& directory)
{
    // Known fingerprinting scripts' sites, for every web process.
    {
        const auto sites = summit::fingerprinting::ParseScriptSites(BuiltInResource("fingerprinting/script-sites.txt"));
        std::vector<const char*> list;
        for (const auto& site : sites)
            list.push_back(site.c_str());
        list.push_back(nullptr);
        webkit_summit_fingerprinting_set_script_hosts(list.data());
    }

    {
        std::lock_guard lock(gLanguagesLock);
        gLanguages.clear();
        const char* const* languages = g_get_language_names();
        for (size_t i = 0; languages[i]; ++i) {
            std::string name = languages[i];
            if (name == "C" || name.find_first_of(".@") != std::string::npos)
                continue;
            gLanguages.push_back(name);
        }
    }
    auto& service = summit::ContentBlockerService::Shared();
    service.SetPlatform(std::make_unique<PlatformLinux>());
    if (BlockerSwitchedOff())
        return;
    auto& profile = fBrowser.profile();
    std::error_code ignored;
    std::filesystem::create_directories(directory, ignored);
    service.Start(directory, blocker::ParseLevel(profile.contentBlocking).value_or(blocker::Level::Standard));
    fStarted = true;
    // The default level and every site's own choices, as Android gives them
    // (fingerprinting's go to each session: sessionCreated).
    webkit_summit_content_blocker_set_site_policy("content-blocker", "*", LevelValue(profile.contentBlocking));
    for (const auto& site : profile.ShieldSites()) {
        for (const auto& [policy, value] : summit::ShieldSitePolicies(profile.ShieldChoices(site))) {
            if (value >= 0 && policy != "fingerprinting")
                webkit_summit_content_blocker_set_site_policy(policy.c_str(), site.c_str(), value);
        }
    }
}

void Protections::sessionCreated(WebKitNetworkSession* session)
{
    for (const auto& [site, value] : summit::fingerprinting::SitePolicies(fBrowser.profile()))
        webkit_summit_fingerprinting_set_site_policy(session, site.c_str(), value);
}

void Protections::apply()
{
    auto& profile = fBrowser.profile();
    if (fStarted) {
        auto level = blocker::ParseLevel(profile.contentBlocking).value_or(blocker::Level::Standard);
        if (level != summit::ContentBlockerService::Shared().CurrentLevel())
            summit::ContentBlockerService::Shared().SetLevel(level);
        webkit_summit_content_blocker_set_site_policy("content-blocker", "*", LevelValue(profile.contentBlocking));
    }
    for (bool isPrivate : { false, true }) {
        if (auto* session = fBrowser.existingSession(isPrivate))
            webkit_summit_fingerprinting_set_site_policy(session, "*", profile.fingerprintingProtection ? 1 : 0);
    }
}

std::optional<std::string> Protections::filterNavigation(const std::string& url, const std::string& source, bool isPrivate) const
{
    if (!fRules || url.rfind("http", 0))
        return std::nullopt;
    auto& profile = fBrowser.profile();
    const bool skipRedirects = isPrivate || profile.skipTrackingRedirects;
    const bool removeParameters = isPrivate || profile.removeTrackingParameters;
    if (!skipRedirects && !removeParameters)
        return std::nullopt;
    // Sites that keep their parameters (the shield's choice, #324).
    auto kept = [&](const std::string& address) {
        const std::string site = summit::RegistrableDomain(address);
        if (site.empty())
            return false;
        auto found = profile.siteShields.find(site);
        return found != profile.siteShields.end() && found->second.linkTrackingKept;
    };
    if (kept(url) || (!source.empty() && kept(source)))
        return std::nullopt;
    std::string current = url;
    bool changed = false;
    if (skipRedirects) {
        if (auto next = fRules->Debounce(current, profile.skipAMP); next && !kept(*next)) {
            current = std::move(*next);
            changed = true;
        }
    }
    if (removeParameters) {
        if (auto cleaned = fRules->CleanNavigation(current, source)) {
            current = std::move(*cleaned);
            changed = true;
        }
    }
    if (!changed)
        return std::nullopt;
    return current;
}

std::string Protections::cleanForSharing(const std::string& url) const
{
    return fRules ? fRules->CleanForSharing(url) : url;
}

} // namespace summit::desktop
