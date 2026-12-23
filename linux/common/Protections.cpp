#include "Protections.h"
#include "core/TestingSwitches.h"
#include "core/ListsManifest.h"

#include "Browser.h"

#include "core/ContentBlockerService.h"
#include "core/ExtensionStoreDownload.h"
#include "core/Fingerprinting.h"
#include "core/LinkPrivacy.h"
#include "core/NetworkSettings.h"
#include "core/OwnConnections.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"
#include "core/UserAgent.h"
#include "ui/PageScripts.h"

#include <nlohmann/json.hpp>

#include <curl/curl.h>
#include <glib.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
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
void webkit_summit_content_blocker_set_session_site_policy(WebKitNetworkSession*, const char* policy, const char* site, gint32 value);
typedef void (*WebKitSummitProtectionEventFunc)(guint64 page, const char* kind, const char* url, const char* list, const char* type,
    const char* cname, const char* pageURL, gpointer userData);
void webkit_summit_content_blocker_set_event_handler(WebKitSummitProtectionEventFunc, gpointer userData);
void webkit_summit_content_blocker_set_cloaked_tracker_hosts(const char* const* hosts, gsize count);
void webkit_summit_fingerprinting_set_site_policy(WebKitNetworkSession*, const char* site, gint32 value);
void webkit_summit_fingerprinting_set_script_hosts(const char* const* sites);
void webkit_summit_fingerprinting_set_blend_in_user_agent(WebKitNetworkSession*, const char* userAgent);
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
    // CNAME uncloaking (#484): the network process checks requests' aliases
    // against the hosts of the tracker rules.
    bool UncloaksTrackers() const override { return true; }
    bool TrackerHostsAfterFirstLoad() const override { return true; }
    void SetCloakedTrackerHosts(const std::vector<std::string>& hosts) override
    {
        std::vector<const char*> names;
        names.reserve(hosts.size());
        for (const auto& host : hosts)
            names.push_back(host.c_str());
        webkit_summit_content_blocker_set_cloaked_tracker_hosts(names.data(), names.size());
    }
    std::string StoreName() const override { return "Compiled"; }
    // The package's (#747, tools/linux/prepare-lists.sh).
    std::filesystem::path PreparedLists() const override
    {
        std::error_code code;
        const auto program = std::filesystem::read_symlink("/proc/self/exe", code);
        const auto folder = program.parent_path().parent_path() / "share/summit/content-blocker";
        return !code && std::filesystem::exists(folder / "settings.json", code) ? folder : std::filesystem::path();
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
        return FetchList(url, etag, lastModified, plainHTTP, stopping, error);
    }

    static Download FetchList(const std::string& url, const std::string& etag, const std::string& lastModified, bool plainHTTP,
        const std::atomic<bool>& stopping, std::string& error)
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
        // The generic user agent and TLS 1.2 or later of all Summit's own requests (#417).
        curl_easy_setopt(handle, CURLOPT_USERAGENT, summit::network::kBackgroundUserAgent);
        curl_easy_setopt(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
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

// How long a change of the privacy statistics waits before it is written: a
// busy page reports many events a second (air/OS's PrivacyStatsService).
constexpr unsigned kStatisticsSaveDelay = 30;

int32_t LevelValue(const std::string& level)
{
    return level == "off" ? 0 : level == "aggressive" ? 2 : 1;
}

// The shield choices the content blocker reads (#319).
bool BlockerPolicy(const std::string& policy)
{
    return policy == "content-blocker" || policy == "cookie-notices" || policy == "annoyances";
}

// What a private or Tor session takes of a site's choice (#463, #558): only
// what raises protection (Aggressive); the rest is forgotten there.
int32_t RaisedValue(const std::string& policy, int32_t value)
{
    return policy == "content-blocker" && value == 2 ? 2 : -1;
}

// Link tracking protection's lists (#324, #326): Brave's (MPL-2.0), as
// air/OS's LinkPrivacyService fetches them, once a week.
constexpr const char* kLinkListBase = "https://raw.githubusercontent.com/brave/adblock-lists/master/brave-lists/";
constexpr const char* kLinkLists[] = { "query-filter.json", "clean-urls.json", "debounce.json" };
constexpr int64_t kLinkListInterval = 7 * 24 * 3600;

bool AddLinkList(summit::linkprivacy::Rules& rules, const std::string& name, const std::string& json, std::string* error)
{
    if (name == "query-filter.json")
        return rules.AddQueryFilter(json, error);
    if (name == "clean-urls.json")
        return rules.AddCleanURLs(json, error);
    return rules.AddDebounce(json, error);
}

std::string ReadText(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    if (file)
        text << file.rdbuf();
    return text.str();
}

// When the saved lists were fetched (seconds since the epoch; 0: never).
int64_t LinkListsUpdated(const std::filesystem::path& directory)
{
    std::error_code error;
    const auto time = std::filesystem::last_write_time(directory / kLinkLists[0], error);
    if (error)
        return 0;
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::file_clock::to_sys(time).time_since_epoch()).count();
}

Protections* gProtections = nullptr;

int64_t Now()
{
    return static_cast<int64_t>(time(nullptr));
}

bool BlockerSwitchedOff()
{
    // SUMMIT_CONTENT_BLOCKER=0: none at all, for comparisons.
    const char* setting = g_getenv("SUMMIT_CONTENT_BLOCKER");
    return setting && !strcmp(setting, "0");
}

} // namespace

summit::ContentBlockerPlatform::Download DownloadBlockList(const std::string& url, const std::string& etag, const std::string& lastModified,
    bool plainHTTP, const std::atomic<bool>& stopping, std::string& error)
{
    return PlatformLinux::FetchList(url, etag, lastModified, plainHTTP, stopping, error);
}

Protections::Protections(Browser& browser)
    : fBrowser(browser)
{
    gProtections = this;
    loadLinkRules();
}

Protections::~Protections()
{
    gProtections = nullptr;
    if (fLinkListSource)
        g_source_remove(fLinkListSource);
    if (fBounceSweep)
        g_source_remove(fBounceSweep);
    saveStatistics();
    saveBounces();
    if (fStarted) {
        webkit_summit_content_blocker_set_event_handler(nullptr, nullptr);
        summit::ContentBlockerService::Shared().Stop();
    }
}

void Protections::loadLinkRules()
{
    // Link tracking protection's rules: the updated copy of each list when
    // it parses, else the built-in one (as air/OS's LinkPrivacyService).
    auto rules = std::make_shared<summit::linkprivacy::Rules>();
    for (const char* name : kLinkLists) {
        std::string error;
        if (!fLinkListDirectory.empty()) {
            std::string text = ReadText(fLinkListDirectory / name);
            summit::linkprivacy::Rules probe;
            if (!text.empty() && AddLinkList(probe, name, text, &error)) {
                AddLinkList(*rules, name, text, nullptr);
                continue;
            }
            if (!text.empty())
                g_warning("Summit: updated link privacy list %s is not usable (%s); using the built-in one", name, error.c_str());
        }
        if (!AddLinkList(*rules, name, std::string(BuiltInResource(std::string("link-privacy/") + name)), &error))
            g_warning("Summit: built-in link privacy list %s: %s", name, error.c_str());
    }
    rules->AddQueryFilter(BuiltInResource("link-privacy/summit-query-filter.json"));
    fRules = std::move(rules);
}

void Protections::scheduleLinkListUpdate(unsigned seconds)
{
    if (fLinkListSource)
        g_source_remove(fLinkListSource);
    fLinkListSource = g_timeout_add_seconds_once(seconds, [](gpointer data) {
        auto* self = static_cast<Protections*>(data);
        self->fLinkListSource = 0;
        self->updateLinkLists();
    }, this);
}

void Protections::updateLinkLists()
{
    // Summit's own connections (#625): the rules Summit has stay in use;
    // asked again in six hours.
    if (!summit::OwnConnectionAllowed("link-privacy")) {
        scheduleLinkListUpdate(6 * 3600);
        return;
    }
    // Only Tor windows (#831).
    if (summit::ScheduledConnectionsWait()) {
        scheduleLinkListUpdate(summit::kScheduledConnectionWait);
        return;
    }
    const int64_t now = static_cast<int64_t>(time(nullptr));
    const int64_t updated = LinkListsUpdated(fLinkListDirectory);
    if (updated && now - updated < kLinkListInterval && now >= updated) {
        scheduleLinkListUpdate(static_cast<unsigned>(std::min<int64_t>(kLinkListInterval - (now - updated) + 60, 24 * 3600)));
        return;
    }
    // Downloaded off the main loop; the rules change on it.
    std::thread([directory = fLinkListDirectory] {
        static const std::atomic<bool> never { false };
        std::string error;
        std::vector<std::pair<std::string, std::string>> lists;
        summit::ListMirror mirror(directory);
        for (const char* name : kLinkLists) {
            summit::ContentBlockerPlatform::Download download;
            if (!mirror.Try(name, download, [](const auto& url, auto& reason) {
                    return PlatformLinux::FetchList(url, { }, { }, false, never, reason);
                }, error))
                download = PlatformLinux::FetchList(std::string(kLinkListBase) + name, { }, { }, false, never, error);
            if (error.empty() && download.status != 200)
                error = "HTTP " + std::to_string(download.status);
            summit::linkprivacy::Rules probe;
            if (error.empty() && !AddLinkList(probe, name, download.body, &error))
                error = std::string(name) + ": " + error;
            if (!error.empty())
                break;
            lists.emplace_back(name, std::move(download.body));
        }
        // All three or none.
        bool saved = error.empty();
        std::error_code ignored;
        std::filesystem::create_directories(directory, ignored);
        for (const auto& [name, text] : saved ? lists : decltype(lists) { }) {
            const auto path = directory / name;
            {
                std::ofstream file(path.string() + ".new", std::ios::binary | std::ios::trunc);
                file << text;
                saved = saved && file.good();
            }
            std::error_code renamed;
            std::filesystem::rename(path.string() + ".new", path, renamed);
            saved = saved && !renamed;
        }
        auto* message = new std::string(saved ? std::string() : error.empty() ? std::string("could not save the lists") : error);
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::string> error(static_cast<std::string*>(data));
            if (!gProtections)
                return;
            if (error->empty()) {
                g_message("Summit: link privacy lists updated");
                gProtections->loadLinkRules();
                gProtections->scheduleLinkListUpdate(24 * 3600);
            } else {
                g_message("Summit: link privacy lists not updated: %s", error->c_str());
                gProtections->scheduleLinkListUpdate(6 * 3600);
            }
        }, message);
    }).detach();
}

std::vector<WebKitNetworkSession*> Protections::sessions() const
{
    // The profile's (the normal session and each container's, #528), then
    // the private and Tor ones.
    std::vector<WebKitNetworkSession*> sessions = fBrowser.profileSessions();
    for (auto* session : { fBrowser.existingSession(true), fBrowser.existingTorSession() }) {
        if (session)
            sessions.push_back(session);
    }
    // Off-the-record visits (#345).
    for (auto* visit : fBrowser.offTheRecordSessions())
        sessions.push_back(visit);
    return sessions;
}

void Protections::siteChanged(const std::string& site)
{
    const auto choices = fBrowser.profile().ShieldChoices(site);
    // Web fonts (#639): a change converts the font rules again.
    if (fStarted)
        summit::ContentBlockerService::Shared().SetWebFonts(fBrowser.profile().webFonts, fBrowser.profile().WebFontSites());
    for (const auto& [policy, value] : summit::ShieldSitePolicies(choices)) {
        // The profile's sessions only (containers' too, #528): private and
        // Tor windows are protected on every site (#463, as air/OS and Android).
        if (policy == "fingerprinting") {
            for (auto* session : fBrowser.profileSessions())
                webkit_summit_fingerprinting_set_site_policy(session, site.c_str(), value);
        } else if (policy == "extensions") {
            // Compatibility mode (#628): the extension host's, not the
            // blocker's; private windows' sites keep their extensions' own
            // private-browsing choice (a site's choices are made in normal
            // windows only).
            fBrowser.extensions().setExtensionsOffForSite(site, value == 0);
        } else if (fStarted && BlockerPolicy(policy)) {
            // Each session's own (#558): private and Tor ones take only what
            // raises protection.
            for (auto* session : sessions()) {
                webkit_summit_content_blocker_set_session_site_policy(session, policy.c_str(), site.c_str(),
                    webkit_network_session_is_ephemeral(session) ? RaisedValue(policy, value) : value);
            }
        }
    }
}

void Protections::giveBlockerChoices(WebKitNetworkSession* session)
{
    // The default level and every site's own choices, each session its own
    // (#558): private and Tor sessions only those that raise protection (the
    // engine also blocks there at least at Standard, #463).
    if (!fStarted)
        return;
    const auto& profile = fBrowser.profile();
    const bool raiseOnly = webkit_network_session_is_ephemeral(session);
    webkit_summit_content_blocker_set_session_site_policy(session, "content-blocker", "*", LevelValue(profile.contentBlocking));
    for (const auto& site : profile.ShieldSites()) {
        for (const auto& [policy, value] : summit::ShieldSitePolicies(profile.ShieldChoices(site))) {
            const int32_t given = raiseOnly ? RaisedValue(policy, value) : value;
            if (given >= 0 && BlockerPolicy(policy))
                webkit_summit_content_blocker_set_session_site_policy(session, policy.c_str(), site.c_str(), given);
        }
    }
}

// Click to load (#469): air/OS's placeholder script (src/ui/PageScripts.cpp)
// in Summit's own script world, which the page cannot reach; its messages
// ask whether the page's embeds are stopped, and a placeholder's Load or
// "Always for this site" lets them through. As air/OS's BrowserWindow
// answers "summitEmbeds".
constexpr const char* kEmbedsWorld = "summit-embeds";

void Protections::pageCreated(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    // A page opened by another shares its manager.
    if (!manager || g_object_get_data(G_OBJECT(manager), "summit-embeds"))
        return;
    g_object_set_data(G_OBJECT(manager), "summit-embeds", GINT_TO_POINTER(1));
    if (!webkit_user_content_manager_register_script_message_handler_with_reply(manager, "summitEmbeds", kEmbedsWorld))
        return;
    g_signal_connect(manager, "script-message-with-reply-received::summitEmbeds", G_CALLBACK(embedsMessage), this);
    auto* script = webkit_user_script_new_for_world(summit::kEmbedsScript, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, kEmbedsWorld, nullptr, nullptr);
    if (summit::testing::PageScriptEnabled("embeds"))
        webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
}

void Protections::embedsMessage(WebKitUserContentManager* manager, JSCValue* value, WebKitScriptMessageReply* reply, gpointer data)
{
    auto* self = static_cast<Protections*>(data);
    auto answer = [reply, value](const char* text) {
        JSCValue* result = jsc_value_new_string(jsc_value_get_context(value), text);
        webkit_script_message_reply_return_value(reply, result);
        g_object_unref(result);
    };
    Tab* tab = nullptr;
    for (auto& window : self->fBrowser.windows()) {
        for (auto& candidate : window->tabs()) {
            if (candidate->fView && webkit_web_view_get_user_content_manager(candidate->fView) == manager)
                tab = candidate.get();
        }
    }
    gchar* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
    auto body = nlohmann::json::parse(text ? text : "", nullptr, false);
    g_free(text);
    const std::string site = tab && gProtections == self ? Browser::shieldSite(*tab) : std::string();
    if (!body.is_object() || site.empty()) {
        answer("off");
        return;
    }
    auto& blocker = summit::ContentBlockerService::Shared();
    const std::string type = body.value("type", "");
    if (type == "load" || type == "always") {
        bool changed = false;
        // "Always" in a private window loads this page's embeds only.
        if (type == "always" && !tab->unrecorded()) {
            blocker.SetEmbedsAllowed(site, true);
            g_message("Summit: embeds always load on %s", site.c_str());
            changed = true;
        }
        if (auto frames = body.find("frames"); frames != body.end() && frames->is_array()) {
            size_t count = 0;
            for (const auto& frame : *frames) {
                if (frame.is_string() && count++ < 50)
                    changed = blocker.AllowEmbedFrame(site, frame.get<std::string>()) || changed;
            }
        }
        // The page goes ahead once the engine has the exceptions.
        webkit_script_message_reply_ref(reply);
        g_object_ref(value);
        std::thread([reply, value, changed] {
            const bool applied = changed && summit::ContentBlockerService::Shared().WaitForEmbedRules(std::chrono::seconds(15));
            struct Answer {
                WebKitScriptMessageReply* reply;
                JSCValue* value;
                bool applied;
            };
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<Answer> answer(static_cast<Answer*>(data));
                JSCValue* result = jsc_value_new_string(jsc_value_get_context(answer->value), answer->applied ? "ok" : "no");
                webkit_script_message_reply_return_value(answer->reply, result);
                g_object_unref(result);
                g_object_unref(answer->value);
                webkit_script_message_reply_unref(answer->reply);
            }, new Answer { reply, value, applied });
        }).detach();
        return;
    }
    // Private and Tor tabs block also at Off (#559).
    const bool on = self->fStarted && (blocker.CurrentLevel() != blocker::Level::Off || tab->isPrivate()) && blocker.SwitchOn("embeds")
        && !blocker.EmbedsAllowed(site) && !self->fBrowser.profile().ShieldChoices(site).shields.off
        && !self->fBrowser.profile().ShieldChoices(site).shields.compatibility;
    answer(on ? "on" : "off");
}

void Protections::protectionEvent(guint64 page, const char* kind, const char* url, const char* list, const char* type, const char* cname,
    const char* pageURL, gpointer data)
{
    // What the blocker did on a page (#319): the tab's shield counts it.
    auto* self = static_cast<Protections*>(data);
    if (!page || !kind || self != gProtections)
        return;
    for (auto& window : self->fBrowser.windows()) {
        for (auto& tab : window->tabs()) {
            if (!tab->fView || self->fBrowser.extensions().pageIdentifier(tab->fView) != page)
                continue;
            if (std::string_view(kind) == "read") {
                bool newAttempt;
                if (!tab->fProtections.AddRead(url ? url : "", type ? type : "", &newAttempt))
                    return;
                if (newAttempt && !tab->unrecorded()) {
                    self->fStats.RecordFingerprinting(Now());
                    self->statisticsChanged();
                }
                if (window->delegate())
                    window->delegate()->tabChanged(*tab, ProtectionsChanged);
                return;
            }
            g_debug("Summit: %s %s (%s) on tab %" G_GUINT64_FORMAT, kind, url ? url : "", list ? list : "", tab->fId);
            // The Privacy Report counts normal windows' pages only, as
            // air/OS's RecordForStatistics (ProtectionEvents.cpp).
            if (!tab->unrecorded()) {
                const std::string event = kind;
                const std::string address = url ? url : "", listName = list ? list : "", alias = cname ? cname : "";
                if (event == "blocked" || event == "redirected" || event == "cloaked") {
                    // An alias of a tracker's host (#341) counts as that
                    // tracker, under its own name.
                    const bool cloaked = event == "cloaked";
                    const auto why = summit::ContentBlockerService::Shared().WhyBlocked(address, listName);
                    // Cookie notices and annoyances are neither trackers nor ads.
                    if (cloaked || (why.category != blocker::Category::CookieNotices && why.category != blocker::Category::Annoyances)) {
                        self->fStats.RecordBlocked(Now(), cloaked && !alias.empty() ? alias : address, pageURL ? pageURL : "",
                            cloaked || why.tracker, type ? type : "");
                        self->statisticsChanged();
                    }
                } else if (event == "cookies") {
                    self->fStats.RecordCookiesRefused(Now());
                    self->statisticsChanged();
                } else if (event == "https") {
                    self->fStats.RecordHttpsUpgrade(Now());
                    self->statisticsChanged();
                }
            }
            if (tab->fProtections.Add(kind, url ? url : "", list ? list : "", cname ? cname : "") && window->delegate())
                window->delegate()->tabChanged(*tab, ProtectionsChanged);
            return;
        }
    }
}

bool Protections::blockerAvailable() const
{
    return fStarted;
}

void Protections::start(const std::filesystem::path& directory)
{
    // The privacy statistics (#342): a damaged file is not worth keeping.
    fStatsPath = directory.parent_path() / "privacy-stats.json";
    if (std::string error; !fStats.Load(fStatsPath, error))
        g_message("Summit: privacy statistics not read (%s): starting afresh", error.c_str());
    if (fStats.Prune(Now()))
        statisticsChanged();

    // Bounce trackers (#326): what earlier runs saw. The first run counts the
    // sites of the last 45 days' history as acted on, as tracking
    // prevention's own record of the user's interactions does on air/OS
    // (the WPE engine does not answer whether there was one): signed-in
    // sites that a page redirects through are not forgotten at once.
    fBouncesPath = directory.parent_path() / "bounce-sites.json";
    {
        std::ifstream file(fBouncesPath);
        if (file) {
            std::stringstream text;
            text << file.rdbuf();
            fBounces = summit::forgetting::Bounces::FromJSON(nlohmann::json::parse(text.str(), nullptr, false));
        } else {
            const int64_t now = Now();
            for (const auto& page : fBrowser.profile().history) {
                if (page.visited > 0 && now - page.visited < summit::forgetting::Bounces::kInteractionSeconds
                    && !page.url.rfind("http", 0))
                    fBounces.Interacted(summit::CrossSiteCookieSite(page.url), page.visited);
            }
            fBouncesDirty = true;
        }
        fBounces.Expire(Now());
    }
    // Every ten minutes (SUMMIT_TEST_BOUNCE_SWEEP: seconds, for tests).
    const char* sweep = getenv("SUMMIT_TEST_BOUNCE_SWEEP");
    fBounceSweep = g_timeout_add_seconds(sweep && atoi(sweep) > 0 ? atoi(sweep) : 600, [](gpointer data) -> gboolean {
        static_cast<Protections*>(data)->sweepBounces();
        return G_SOURCE_CONTINUE;
    }, this);

    // Link tracking protection's lists: the copies fetched earlier now, an
    // update a few minutes after the start when they are a week old.
    fLinkListDirectory = directory.parent_path() / "link-privacy";
    loadLinkRules();
    scheduleLinkListUpdate(180);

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
    // Not under WebDriver, as air/OS (and Safari's automation windows):
    // test pages load as they are written (Interop runs).
    if (BlockerSwitchedOff() || fBrowser.automation())
        return;
    auto& profile = fBrowser.profile();
    std::error_code ignored;
    std::filesystem::create_directories(directory, ignored);
    // Web fonts the user blocks (#639), before the first conversion.
    service.SetWebFonts(profile.webFonts, profile.WebFontSites());
    service.Start(directory, blocker::ParseLevel(profile.contentBlocking).value_or(blocker::Level::Standard));
    fStarted = true;
    webkit_summit_content_blocker_set_event_handler(protectionEvent, this);
    // The default level and the sites' choices go to each session as it is
    // made (sessionCreated).
    for (auto* session : sessions())
        giveBlockerChoices(session);
}

bool Protections::pagesWaitForLists() const
{
    return fStarted && summit::ContentBlockerService::Shared().CurrentLevel() != blocker::Level::Off;
}

void Protections::navigationDecided(const std::string& source, const std::string& target, bool redirect, bool userGesture,
    bool formSubmission, bool browserInitiated)
{
    // As air/OS's navigation filter reports them (LinkPrivacyService.cpp).
    if (!fBrowser.profile().forgetBounceTrackers)
        return;
    const std::string sourceSite = Browser::webSite(source), targetSite = Browser::webSite(target);
    const int64_t now = Now();
    if (!sourceSite.empty() && (formSubmission || (userGesture && !redirect))) {
        fBounces.Interacted(sourceSite, now);
        fBouncesDirty = true;
    }
    if (browserInitiated && !targetSite.empty()) {
        fBounces.Interacted(targetSite, now);
        fBouncesDirty = true;
    }
    const bool crossSite = !sourceSite.empty() && !targetSite.empty() && sourceSite != targetSite;
    // A server redirect, or a page that moved on by itself.
    if (crossSite && (redirect || (!userGesture && !browserInitiated && !formSubmission)) && fBounces.Record(sourceSite, now))
        fBouncesDirty = true;
}

void Protections::interacted(const std::string& url)
{
    const std::string site = Browser::webSite(url);
    if (site.empty() || !fBrowser.profile().forgetBounceTrackers)
        return;
    // Saved with the next sweep (every ten minutes) or at quit.
    fBounces.Interacted(site, Now());
    fBouncesDirty = true;
}

void Protections::forgetBouncesSite(const std::string& site)
{
    fBounces.Forgotten(site);
    fBouncesDirty = true;
}

void Protections::sweepBounces()
{
    const int64_t now = Now();
    fBounces.Expire(now);
    fBouncesDirty = true;
    auto& profile = fBrowser.profile();
    if (profile.forgetBounceTrackers) {
        std::set<std::string> exempt(profile.crossSiteCookieSites.begin(), profile.crossSiteCookieSites.end());
        for (const auto& [site, entry] : profile.siteShields) {
            if (entry.keepSignedIn)
                exempt.insert(site);
        }
        for (const auto& window : fBrowser.windows()) {
            for (const auto& tab : window->tabs())
                exempt.insert(Browser::webSite(tab->url()));
        }
        for (const auto& site : fBounces.Due(now)) {
            if (exempt.contains(site)) {
                fBounces.Interacted(site, now);
                continue;
            }
            fBounces.Forgotten(site);
            g_message("Summit: forgetting %s (a site only bounced through)", site.c_str());
            fBrowser.forgetSiteData(site);
        }
    }
    saveBounces();
}

void Protections::saveBounces()
{
    if (!fBouncesDirty || fBouncesPath.empty())
        return;
    fBouncesDirty = false;
    const auto temporary = fBouncesPath.string() + ".new";
    {
        std::ofstream file(temporary, std::ios::trunc);
        file << fBounces.ToJSON().dump();
        if (!file.good())
            return;
    }
    std::error_code ignored;
    std::filesystem::rename(temporary, fBouncesPath, ignored);
}

void Protections::sessionCreated(WebKitNetworkSession* session)
{
    // Private and Tor sessions are protected from fingerprinting on every
    // site, whatever Preferences or the sites' shields say (#463, as air/OS's
    // FingerprintingProtectionInForce and Android).
    if (webkit_network_session_is_ephemeral(session))
        webkit_summit_fingerprinting_set_site_policy(session, "*", 1);
    else {
        for (const auto& [site, value] : summit::fingerprinting::SitePolicies(fBrowser.profile()))
            webkit_summit_fingerprinting_set_site_policy(session, site.c_str(), value);
    }
    giveBlockerChoices(session);
    giveBlendIn(session);
    if (webkit_network_session_is_ephemeral(session))
        privateSessionsChanged();
}

void Protections::giveBlendIn(WebKitNetworkSession* session)
{
    // Blend in (#472, air/OS's #465): protected pages get Safari's user
    // agent on macOS, unless the user chose an agent (a preset, #123). Tor
    // windows have it on every page already (Browser::torPageSettings). The
    // session's language is its network settings' (Browser::applyNetworkSettings).
    const auto& profile = fBrowser.profile();
    const bool blendIn = profile.fingerprintingBlendIn && session != fBrowser.existingTorSession()
        && !*summit::FindUserAgentPreset(profile.userAgent).agent;
    webkit_summit_fingerprinting_set_blend_in_user_agent(session, blendIn ? summit::FindUserAgentPreset("safari-macos").agent : nullptr);
}

void Protections::privateSessionsChanged()
{
    // Private and Tor sessions block at least at Standard (#463), also at
    // Off (#559): the normal session's "*" 0 leaves the lists off for its
    // pages.
    summit::ContentBlockerService::Shared().SetPrivateSessions(fBrowser.existingSession(true) || fBrowser.existingTorSession());
}

void Protections::apply()
{
    auto& profile = fBrowser.profile();
    if (fStarted) {
        auto level = blocker::ParseLevel(profile.contentBlocking).value_or(blocker::Level::Standard);
        if (level != summit::ContentBlockerService::Shared().CurrentLevel())
            summit::ContentBlockerService::Shared().SetLevel(level);
        summit::ContentBlockerService::Shared().SetWebFonts(profile.webFonts, profile.WebFontSites());
        for (auto* session : sessions())
            webkit_summit_content_blocker_set_session_site_policy(session, "content-blocker", "*", LevelValue(profile.contentBlocking));
    }
    for (auto* session : fBrowser.profileSessions())
        webkit_summit_fingerprinting_set_site_policy(session, "*", profile.fingerprintingProtection ? 1 : 0);
    for (auto* session : sessions())
        giveBlendIn(session);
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
        // Shields down keep them too.
        return found != profile.siteShields.end() && (found->second.linkTrackingKept || found->second.off || found->second.compatibility);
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

void Protections::statisticsChanged()
{
    fStatsDirty = true;
    if (fStatsSave || fStatsPath.empty())
        return;
    fStatsSave = g_timeout_add_seconds_once(kStatisticsSaveDelay, [](gpointer data) {
        auto* self = static_cast<Protections*>(data);
        self->fStatsSave = 0;
        self->saveStatistics();
    }, this);
}

void Protections::saveStatistics()
{
    if (fStatsSave) {
        g_source_remove(fStatsSave);
        fStatsSave = 0;
    }
    if (!fStatsDirty || fStatsPath.empty())
        return;
    fStats.Prune(Now());
    std::string error;
    if (fStats.Save(fStatsPath, error))
        fStatsDirty = false;
    else
        g_warning("Summit: could not save the privacy statistics: %s", error.c_str());
}

void Protections::recordParametersStripped()
{
    fStats.RecordParametersStripped(Now());
    statisticsChanged();
}

void Protections::recordDangerousBlocked()
{
    fStats.RecordDangerousBlocked(Now());
    statisticsChanged();
}

void Protections::forgetStatisticsSince(int64_t since)
{
    // At once: the counts say which sites were visited.
    if (since > 0 ? fStats.ForgetSince(since) : fStats.ForgetAll()) {
        fStatsDirty = true;
        saveStatistics();
    }
}

void Protections::forgetStatisticsSite(const std::string& site)
{
    if (fStats.ForgetSite(site)) {
        fStatsDirty = true;
        saveStatistics();
    }
}

std::string Protections::privacyReportPage()
{
    fStats.Prune(Now());
    // No favicons, and no start page card to hide or show (no token).
    return summit::RenderPrivacyReportPage(fStats.MakeReport(Now(), 20), Now(), nullptr, { }, false);
}

std::string Protections::cleanForSharing(const std::string& url) const
{
    return summit::linkprivacy::ForSharing(fRules.get(), url);
}

std::string Protections::copiedAddress(const std::string& url, bool removeTrackingParameters, bool isPrivate) const
{
    return linkprivacy::CopiedAddress(fRules.get(), url, removeTrackingParameters, isPrivate);
}

} // namespace summit::desktop
