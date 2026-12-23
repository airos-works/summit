// Summit for Linux: feeds (#335). See Feeds.h.
#include "Feeds.h"
#include "FileWork.h"

#include "Browser.h"
#include "Pages.h"
#include "core/OwnConnections.h"
#include "core/ReadingList.h"
#include "core/NetworkSettings.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace summit::desktop {

namespace {

using json = nlohmann::json;

constexpr size_t kMaxBody = 8 * 1024 * 1024;
constexpr size_t kParallel = 4;
// A preview's answer is used again for this long (the page reloads itself
// while it waits, and once more when the answer comes).
constexpr int64_t kPreviewReuse = 30 * G_USEC_PER_SEC;

// The feeds a page lists (<link rel=alternate>), and whether the page is an
// XML document: the engine shows those as a tree, which keeps nothing of the
// source to tell a feed by, so Summit fetches it to see. As air/OS's.
const char* kProbeScript = R"((() => {
  const kinds = ['application/rss+xml', 'application/atom+xml', 'application/feed+json', 'application/rdf+xml', 'application/json'];
  const feeds = [];
  for (const link of document.querySelectorAll('link[rel~="alternate" i][href]')) {
    const type = (link.getAttribute('type') || '').toLowerCase().trim();
    if (!kinds.includes(type) || type == 'application/json' && !/feed/i.test(link.getAttribute('href'))) continue;
    let url;
    try { url = new URL(link.getAttribute('href'), document.baseURI).href; } catch (error) { continue; }
    if (!/^https?:/.test(url) || feeds.some(feed => feed.url == url)) continue;
    feeds.push({url, title: (link.getAttribute('title') || '').trim().slice(0, 200)});
    if (feeds.length >= 12) break;
  }
  const type = document.contentType || '';
  return JSON.stringify({feeds, xml: /xml/.test(type) && !/xhtml/.test(type)});
})())";

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

std::string RandomHex(size_t bytes)
{
    std::vector<unsigned char> random(bytes);
    std::ifstream source("/dev/urandom", std::ios::binary);
    if (!source.read(reinterpret_cast<char*>(random.data()), random.size()))
        for (auto& byte : random)
            byte = static_cast<unsigned char>(g_random_int());
    static const char hex[] = "0123456789abcdef";
    std::string text;
    for (auto byte : random) {
        text += hex[byte >> 4];
        text += hex[byte & 15];
    }
    return text;
}

std::string Host(const std::string& url)
{
    auto start = url.find("://");
    if (start == std::string::npos)
        return url;
    start += 3;
    return url.substr(start, url.find_first_of("/?#", start) - start);
}

std::string CurrentURL(const Tab& tab)
{
    return tab.url();
}

bool HasScheme(const std::string& target, const char* scheme)
{
    const size_t length = strlen(scheme);
    return target.size() > length && !g_ascii_strncasecmp(target.c_str(), scheme, length) && target[length] == ':';
}

} // namespace

Feeds::Feeds(Browser& browser)
    : fBrowser(browser)
    , fStore(summit::FeedStore::Open(browser.dataDirectory() / "Feeds"))
    , fToken(RandomHex(16))
    , fAlive(std::make_shared<bool>(true))
{
    // Due feeds: looked for every minute, the first time soon after start.
    fTimer = g_timeout_add_seconds(60, [](gpointer data) -> gboolean {
        static_cast<Feeds*>(data)->tick(false);
        return G_SOURCE_CONTINUE;
    }, this);
    fFirstTick = g_timeout_add_seconds(15, [](gpointer data) -> gboolean {
        auto* feeds = static_cast<Feeds*>(data);
        feeds->fFirstTick = 0;
        feeds->tick(false);
        return G_SOURCE_REMOVE;
    }, this);
}

Feeds::~Feeds()
{
    *fAlive = false;
    if (fTimer)
        g_source_remove(fTimer);
    if (fFirstTick)
        g_source_remove(fFirstTick);
    if (fBus && fActionSignal)
        g_dbus_connection_signal_unsubscribe(fBus, fActionSignal);
    g_clear_object(&fBus);
}

// ---------------------------------------------------------------- fetching

namespace {

size_t Body(char* data, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<std::string*>(context);
    const size_t bytes = size * count;
    if (body.size() + bytes > kMaxBody)
        return 0;
    body.append(data, bytes);
    return bytes;
}

struct Headers {
    std::string etag, lastModified;
    int maxAge = 0;
};

size_t Header(char* data, size_t size, size_t count, void* context)
{
    auto& headers = *static_cast<Headers*>(context);
    std::string line(data, size * count);
    // A redirect's headers are not the feed's.
    if (line.rfind("HTTP/", 0) == 0)
        headers = {};
    const auto colon = line.find(':');
    if (colon == std::string::npos)
        return size * count;
    const auto name = Lower(line.substr(0, colon));
    auto value = line.substr(colon + 1);
    value.erase(0, value.find_first_not_of(" \t"));
    value.erase(value.find_last_not_of(" \t\r\n") + 1);
    if (name == "etag")
        headers.etag = value.substr(0, 500);
    else if (name == "last-modified")
        headers.lastModified = value.substr(0, 100);
    else if (name == "cache-control") {
        const auto lower = Lower(value);
        if (auto at = lower.find("max-age="); at != std::string::npos)
            headers.maxAge = std::clamp(std::atoi(lower.c_str() + at + 8), 0, 86400);
    }
    return size * count;
}

} // namespace

Feeds::Response Feeds::get(const std::string& url, const std::string& etag, const std::string& lastModified)
{
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    Response response;
    // Summit's own connections (#625): said beside the feed.
    if (!summit::OwnConnectionAllowed("feeds")) {
        response.error = summit::OwnConnectionOffText("feeds");
        return response;
    }
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) {
        response.error = "Could not start the request.";
        return response;
    }
    auto* handle = curl.get();
    Headers headers;
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    // Preferences' proxy, the generic user agent and TLS 1.2 or later of all
    // Summit's own requests (#417).
    summit::network::ApplyToCurl(handle, url);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, summit::network::kBackgroundUserAgent);
    curl_easy_setopt(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, summit::network::RedirectProtocols(url));
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    // Summit's libcurl has no bundle path: the distribution's roots.
    for (const char* bundle : { "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem",
             "/etc/ssl/cert.pem" }) {
        if (access(bundle, R_OK) == 0) {
            curl_easy_setopt(handle, CURLOPT_CAINFO, bundle);
            break;
        }
    }
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Body);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &response.body);
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, Header);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &headers);
    curl_slist* list = curl_slist_append(nullptr,
        "Accept: application/rss+xml, application/atom+xml, application/feed+json, application/xml;q=0.9, text/xml;q=0.9, */*;q=0.5");
    if (!etag.empty())
        list = curl_slist_append(list, ("If-None-Match: " + etag).c_str());
    if (!lastModified.empty())
        list = curl_slist_append(list, ("If-Modified-Since: " + lastModified).c_str());
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> requestHeaders(list, curl_slist_free_all);
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, list);
    const CURLcode result = curl_easy_perform(handle);
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &response.status);
    char* effective = nullptr;
    if (curl_easy_getinfo(handle, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective)
        response.finalURL = effective;
    response.etag = headers.etag;
    response.lastModified = headers.lastModified;
    response.maxAge = headers.maxAge;
    if (result == CURLE_WRITE_ERROR)
        response.error = "The feed is larger than 8 MB.";
    else if (result == CURLE_UNSUPPORTED_PROTOCOL)
        response.error = "The server sent this feed on to an address that is not https.";
    else if (result != CURLE_OK)
        response.error = curl_easy_strerror(result);
    else if (response.status >= 400)
        response.error = "The server answered " + std::to_string(response.status) + ".";
    return response;
}

void Feeds::fetch(const std::string& url, const std::string& etag, const std::string& lastModified,
    std::function<void(Response&)> done)
{
    std::weak_ptr<bool> alive = fAlive;
    std::thread([url, etag, lastModified, done = std::move(done), alive] {
        struct Answer {
            Response response;
            std::function<void(Response&)> done;
            std::weak_ptr<bool> alive;
        };
        auto* answer = new Answer { get(url, etag, lastModified), done, alive };
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
            auto* answer = static_cast<Answer*>(data);
            if (auto alive = answer->alive.lock(); alive && *alive)
                answer->done(answer->response);
            return G_SOURCE_REMOVE;
        }, answer, [](gpointer data) { delete static_cast<Answer*>(data); });
    }).detach();
}

void Feeds::tick(bool force, const std::string& only)
{
    // Only Tor windows (#831).
    if (!force && summit::ScheduledConnectionsWait())
        return;
    const int64_t now = std::time(nullptr);
    std::vector<summit::FeedSubscription> feeds = force ? fStore->Feeds() : fStore->Due(now);
    if (force && !only.empty())
        std::erase_if(feeds, [&](const summit::FeedSubscription& feed) { return feed.id != only; });
    std::sort(feeds.begin(), feeds.end(), [](const auto& a, const auto& b) { return a.nextCheck < b.nextCheck; });
    for (const auto& feed : feeds) {
        if (fFetching.size() >= kParallel && !force)
            break;
        if (fFetching.contains(feed.id))
            continue;
        fFetching.insert(feed.id);
        const std::string id = feed.id;
        fetch(feed.url, feed.etag, feed.lastModified, [this, id](Response& response) { fetched(id, response); });
    }
}

void Feeds::fetched(const std::string& id, Response& response)
{
    fFetching.erase(id);
    const auto feed = fStore->Find(id);
    if (!feed)
        return;
    const int64_t now = std::time(nullptr);
    std::vector<summit::FeedPost> added;
    std::string problem;
    bool parsed = false;
    if (response.error.empty() && response.status == 304)
        parsed = true;
    else if (response.error.empty()) {
        if (auto result = summit::ParseFeed(response.body, response.finalURL.empty() ? feed->url : response.finalURL)) {
            parsed = true;
            added = fStore->Merge(id, std::move(*result), now);
        } else
            problem = "The address does not give a feed.";
    } else
        problem = response.error;
    const bool firstFetch = feed->lastSuccess == 0;
    fStore->Update(id, [&](summit::FeedSubscription& subscription) {
        subscription.lastChecked = now;
        if (parsed) {
            subscription.lastSuccess = now;
            subscription.failures = 0;
            subscription.error.clear();
            if (response.status != 304) {
                subscription.etag = response.etag;
                subscription.lastModified = response.lastModified;
            }
            subscription.maxAge = response.maxAge;
        } else {
            ++subscription.failures;
            subscription.error = problem;
        }
        subscription.nextCheck = summit::NextFeedCheck(subscription, parsed, now);
    });
    std::fprintf(stderr, "Summit feeds: %s: %s, %zu new\n", feed->url.c_str(),
        parsed ? (response.status == 304 ? "not modified" : "fetched") : problem.c_str(), added.size());
    if (!added.empty() && !firstFetch && feed->notify)
        if (auto current = fStore->Find(id))
            notify(*current, added);
    changed(!added.empty());
}

// ---------------------------------------------------------------- notifications

void Feeds::notify(const summit::FeedSubscription& feed, const std::vector<summit::FeedPost>& added)
{
    // org.freedesktop.Notifications, which GNOME Shell and Plasma serve; a
    // click shows the Feeds page.
    if (!fBus) {
        fBus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
        if (!fBus)
            return;
        fActionSignal = g_dbus_connection_signal_subscribe(fBus, nullptr, "org.freedesktop.Notifications", "ActionInvoked",
            "/org/freedesktop/Notifications", nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer data) {
                auto* feeds = static_cast<Feeds*>(data);
                guint32 id = 0;
                const char* action = nullptr;
                g_variant_get(parameters, "(u&s)", &id, &action);
                if (!feeds->fNotifications.erase(id))
                    return;
                Window* window = feeds->fBrowser.focusedWindow();
                if (!window) {
                    for (auto& candidate : feeds->fBrowser.windows())
                        if (!candidate->isPrivate()) {
                            window = candidate.get();
                            break;
                        }
                }
                if (window) {
                    feeds->show(*window);
                    if (window->delegate())
                        window->delegate()->presentWindow();
                }
            }, this, nullptr);
    }
    std::string body = added.size() == 1 ? added.front().title
                                         : std::to_string(added.size()) + " new posts, the newest: " + added.front().title;
    if (body.size() > 300)
        body.resize(300);
    g_autofree char* escaped = g_markup_escape_text(body.c_str(), -1);
    GVariantBuilder actions;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&actions, "s", "default");
    g_variant_builder_add(&actions, "s", "Show Feeds");
    GVariantBuilder hints;
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("summit"));
    g_variant_builder_add(&hints, "{sv}", "category", g_variant_new_string("im.received"));
    std::weak_ptr<bool> alive = fAlive;
    auto* context = new std::pair<Feeds*, std::weak_ptr<bool>>(this, alive);
    g_dbus_connection_call(fBus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications",
        "Notify", g_variant_new("(susssasa{sv}i)", "Summit", 0u, "application-rss+xml", feed.title.c_str(), escaped, &actions, &hints, -1),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::pair<Feeds*, std::weak_ptr<bool>>> context(static_cast<std::pair<Feeds*, std::weak_ptr<bool>>*>(data));
            g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
            auto alive = context->second.lock();
            if (!reply || !alive || !*alive)
                return;
            guint32 id = 0;
            g_variant_get(reply, "(u)", &id);
            auto& shown = context->first->fNotifications;
            shown.insert(id);
            while (shown.size() > 50)
                shown.erase(shown.begin());
        }, context);
}

// ---------------------------------------------------------------- pages

std::vector<std::string> Feeds::folders() const
{
    std::set<std::string> folders;
    for (const auto& feed : fStore->Feeds())
        if (!feed.folder.empty())
            folders.insert(feed.folder);
    return { folders.begin(), folders.end() };
}

std::optional<std::string> Feeds::page(const std::string& url)
{
    if (url == summit::kFeedsPage) {
        fRendered[url] = fRevision;
        return summit::RenderFeedsPage(*fStore, fView, fToken);
    }
    if (url.rfind(summit::kFeedPreviewPrefix, 0) == 0) {
        const auto feedURL = summit::FeedPreviewTarget(url);
        if (feedURL.rfind("https://", 0) == 0 || feedURL.rfind("http://", 0) == 0) {
            if (fRendered.size() > 100)
                fRendered.clear();
            fRendered[url] = fRevision;
            return previewPage(feedURL);
        }
    }
    return std::nullopt;
}

std::string Feeds::previewPage(const std::string& feedURL)
{
    // Fetched when it is opened (an answer is used again for a while); until
    // the first answer the page says it is fetching and looks again every
    // second.
    auto& entry = fPreviews[feedURL];
    entry.preview.url = feedURL;
    const int64_t now = g_get_monotonic_time();
    if (!entry.fetching && (!entry.fetched || now - entry.fetched > kPreviewReuse)) {
        entry.fetching = true;
        fetch(feedURL, {}, {}, [this, feedURL](Response& response) { previewFetched(feedURL, response); });
    }
    summit::FeedPreview preview = entry.preview;
    if (auto followed = fStore->FindURL(feedURL))
        preview.followed = followed->id;
    preview.loading = !preview.feed && preview.error.empty();
    return summit::RenderFeedPreview(preview, folders(), fToken);
}

void Feeds::previewFetched(const std::string& url, Response& response)
{
    // An XML page: its preview when it is a feed.
    if (auto document = fDocuments.find(url); document != fDocuments.end()) {
        const uint64_t tabId = document->second;
        fDocuments.erase(document);
        std::optional<summit::ParsedFeed> feed;
        if (response.error.empty() && !response.body.empty())
            feed = summit::ParseFeed(response.body, response.finalURL.empty() ? url : response.finalURL);
        if (!feed)
            return;
        auto& entry = fPreviews[url];
        entry.preview.url = url;
        entry.preview.feed = std::move(feed);
        entry.preview.error.clear();
        entry.fetched = g_get_monotonic_time();
        for (auto& window : fBrowser.windows())
            if (Tab* tab = window->find(tabId); tab && !tab->loading() && CurrentURL(*tab) == url)
                openPreview(*tab, url);
        return;
    }
    auto found = fPreviews.find(url);
    if (found == fPreviews.end())
        return;
    auto& entry = found->second;
    entry.fetching = false;
    entry.fetched = g_get_monotonic_time();
    entry.preview.error = response.error;
    if (response.error.empty()) {
        entry.preview.feed = summit::ParseFeed(response.body, response.finalURL.empty() ? url : response.finalURL);
        if (!entry.preview.feed)
            entry.preview.error = "The address does not give a feed.";
    } else
        entry.preview.feed.reset();
    // The pages showing it load the answer.
    ++fRevision;
    const auto address = summit::FeedPreviewAddress(url);
    for (auto& window : fBrowser.windows())
        for (auto& tab : window->tabs())
            if (tab->view() && !tab->loading() && CurrentURL(*tab) == address)
                webkit_web_view_reload(tab->view());
}

void Feeds::changed(bool posts)
{
    ++fRevision;
    for (auto& window : fBrowser.windows()) {
        for (auto& tab : window->tabs()) {
            if (!tab->view())
                continue;
            const auto url = CurrentURL(*tab);
            if (url == summit::kFeedsPage) {
                // The page being read keeps its place: it offers the new
                // posts; any other change shows at once.
                if (posts)
                    webkit_web_view_evaluate_javascript(tab->view(), "window.summitFeedsNew && window.summitFeedsNew(0)", -1,
                        nullptr, nullptr, nullptr, nullptr, nullptr);
                else
                    webkit_web_view_reload(tab->view());
            } else if (url.rfind(summit::kFeedPreviewPrefix, 0) == 0 && !tab->loading())
                webkit_web_view_reload(tab->view());
            else if (fProbes.contains(tab->id()))
                fBrowser.changed(*tab, FeedsChanged);
        }
    }
}

void Feeds::show(Window& window)
{
    for (auto& tab : window.tabs()) {
        if (CurrentURL(*tab) != summit::kFeedsPage)
            continue;
        window.select(*tab);
        if (tab->view())
            webkit_web_view_reload(tab->view());
        return;
    }
    window.newTab(summit::kFeedsPage, true, window.selected());
}

void Feeds::openPreview(Tab& tab, const std::string& feedURL)
{
    if (tab.unrecorded())
        return;
    fBrowser.navigate(tab, summit::FeedPreviewAddress(feedURL));
}

// ---------------------------------------------------------------- the feed button

void Feeds::tabLoaded(Tab& tab)
{
    const auto url = CurrentURL(tab);
    fProbes.erase(tab.id());
    // A feed page made before the latest change (on its way while it came).
    if (auto rendered = fRendered.find(url); rendered != fRendered.end()) {
        if (rendered->second != fRevision && tab.view())
            webkit_web_view_reload(tab.view());
        return;
    }
    // Only web pages; none of a private window, whose feeds would be
    // fetched over the profile's network.
    if (!tab.view() || tab.unrecorded() || tab.readerActive() || tab.crashed()
        || !(url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0))
        return;
    struct Context {
        Feeds* feeds;
        std::weak_ptr<bool> alive;
        uint64_t windowId, tabId;
        std::string url;
    };
    auto* context = new Context { this, fAlive, tab.window().id(), tab.id(), url };
    webkit_web_view_evaluate_javascript(tab.view(), kProbeScript, -1, "summit-feeds", nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            auto alive = context->alive.lock();
            if (!value || !alive || !*alive || !jsc_value_is_string(value))
                return;
            auto* feeds = context->feeds;
            Tab* tab = nullptr;
            for (auto& window : feeds->fBrowser.windows())
                if (window->id() == context->windowId)
                    tab = window->find(context->tabId);
            if (!tab || CurrentURL(*tab) != context->url || tab->loading())
                return;
            g_autofree char* text = jsc_value_to_string(value);
            const auto parsed = json::parse(text ? text : "", nullptr, false);
            if (!parsed.is_object())
                return;
            Probe probe { context->url, {} };
            if (parsed.contains("feeds") && parsed["feeds"].is_array())
                for (const auto& feed : parsed["feeds"])
                    if (feed.is_object() && feed.value("url", "").rfind("http", 0) == 0)
                        probe.links.push_back({ feed.value("url", ""), feed.value("title", "") });
            const bool hadLinks = !feeds->links(*tab).empty();
            if (!probe.links.empty())
                feeds->fProbes[tab->id()] = std::move(probe);
            // A feed document opens as its preview, once: Show the feed file
            // and Back show it as it is.
            if (parsed.value("xml", false) && feeds->fRawShown[tab->id()].insert(context->url).second) {
                feeds->fDocuments[context->url] = tab->id();
                const std::string url = context->url;
                feeds->fetch(url, {}, {}, [feeds, url](Response& response) { feeds->previewFetched(url, response); });
            }
            if (hadLinks || !feeds->links(*tab).empty())
                feeds->fBrowser.changed(*tab, FeedsChanged);
        }, context);
}

void Feeds::tabRemoved(Tab& tab)
{
    fProbes.erase(tab.id());
    fRawShown.erase(tab.id());
}

std::vector<Feeds::Link> Feeds::links(const Tab& tab) const
{
    auto found = fProbes.find(tab.id());
    if (found == fProbes.end() || tab.loading() || tab.readerActive() || CurrentURL(tab) != found->second.url)
        return {};
    return found->second.links;
}

bool Feeds::follows(const std::string& feedURL) const
{
    return fStore->FindURL(feedURL).has_value();
}

std::string Feeds::buttonTitle(const Tab& tab) const
{
    const auto list = links(tab);
    if (list.empty())
        return {};
    bool followed = false;
    for (const auto& link : list)
        followed |= follows(link.url);
    return followed ? "You follow this site's feed"
        : list.size() == 1 ? "Follow this site's feed"
                           : "This site has " + std::to_string(list.size()) + " feeds";
}

// ---------------------------------------------------------------- the pages' links

void Feeds::tellWindow(Tab& tab, const std::string& message)
{
    if (auto* delegate = tab.window().delegate())
        delegate->notice(message);
}

bool Feeds::pageLink(Tab& tab, const std::string& target)
{
    if (!HasScheme(target, summit::kFeedsPageScheme))
        return false;
    // Only the pages' own links, which carry this run's token, from the page
    // they belong to.
    const auto source = CurrentURL(tab);
    const bool feedsPage = source == summit::kFeedsPage;
    const auto previewed = feedsPage ? std::string() : summit::FeedPreviewTarget(source);
    const auto link = summit::ParseFeedsPageLink(target);
    if (!link || link->token != fToken || (!feedsPage && previewed.empty()))
        return true;
    const auto& action = link->action;
    const auto id = link->Field("id");
    if (action == "view") {
        summit::FeedsPageView view { link->Field("view"), link->Field("q") };
        if (view.view != "search")
            view.query.clear();
        else if (view.query.empty())
            view.view = "unread";
        fView = view;
        if (feedsPage)
            webkit_web_view_reload(tab.view());
        else
            fBrowser.navigate(tab, summit::kFeedsPage);
    } else if (action == "read" || action == "unread") {
        fStore->SetRead(link->Field("feed"), link->Field("post"), action == "read");
    } else if (action == "star" || action == "unstar") {
        fStore->SetStarred(link->Field("feed"), link->Field("post"), action == "star");
    } else if (action == "read-all") {
        const summit::FeedsPageView view { link->Field("view"), link->Field("q") };
        if (view.view.rfind("feed:", 0) == 0)
            fStore->MarkAllRead(view.view.substr(5));
        else if (view.view == "all" || view.view == "unread")
            fStore->MarkAllRead("");
        else
            for (const auto& [feed, post] : summit::FeedsViewPosts(*fStore, view, SIZE_MAX))
                if (!post.read)
                    fStore->SetRead(feed, post.id, true);
        webkit_web_view_reload(tab.view());
    } else if (action == "refresh") {
        tick(true, id);
        tellWindow(tab, id.empty() ? "Fetching every feed…" : "Fetching the feed…");
    } else if (action == "follow") {
        const auto feedURL = link->Field("url");
        if (feedURL != previewed || tab.unrecorded())
            return true;
        int interval = 60;
        try {
            interval = std::stoi(link->Field("interval"));
        } catch (...) {
        }
        const auto followed = fStore->Follow(feedURL, link->Field("title"), link->Field("site"), link->Field("folder"), interval);
        if (followed.empty()) {
            tellWindow(tab, "Summit could not follow this feed.");
            return true;
        }
        const bool notifyNew = link->Field("notify") == "1";
        fStore->Update(followed, [&](summit::FeedSubscription& feed) { feed.notify = notifyNew; });
        // Its posts as the preview read them; fetched again soon all the
        // same, for the conditional request's validators.
        if (auto preview = fPreviews.find(feedURL); preview != fPreviews.end() && preview->second.preview.feed)
            fStore->Merge(followed, *preview->second.preview.feed, std::time(nullptr));
        tick(true, followed);
        tellWindow(tab, "Following " + (link->Field("title").empty() ? Host(feedURL) : link->Field("title")));
        fView = { "feed:" + followed, "" };
        // The other pages first: a reload of this one would cancel its navigation.
        changed(false);
        fBrowser.navigate(tab, summit::kFeedsPage);
    } else if (action == "unfollow") {
        const auto feed = fStore->Find(id);
        auto* delegate = tab.window().delegate();
        if (!feed || !delegate)
            return true;
        const auto posts = fStore->Posts(id).size();
        std::weak_ptr<bool> alive = fAlive;
        delegate->confirm("Stop following “" + feed->title + "”?",
            "Its " + std::to_string(posts) + (posts == 1 ? " post is" : " posts are") + " removed from Summit, starred ones too.",
            "Unfollow", [this, alive, id](bool accepted) {
                auto still = alive.lock();
                if (!accepted || !still || !*still || !fStore->Unfollow(id))
                    return;
                if (fView.view == "feed:" + id)
                    fView = {};
                changed(false);
            });
    } else if (action == "settings") {
        int interval = -1;
        try {
            interval = std::stoi(link->Field("interval"));
        } catch (...) {
        }
        const auto title = link->Field("title"), folder = link->Field("folder");
        const bool notifyNew = link->Field("notify") == "1";
        fStore->Update(id, [&](summit::FeedSubscription& feed) {
            if (!title.empty())
                feed.title = title.substr(0, 300);
            feed.folder = folder.substr(0, 200);
            feed.notify = notifyNew;
            if (interval >= 0 && interval != feed.interval) {
                feed.interval = std::min(interval, 7 * 24 * 60);
                feed.nextCheck = interval ? feed.lastChecked + int64_t(interval) * 60 : 0;
            }
        });
        changed(false);
        tellWindow(tab, "Saved the feed's settings.");
    } else if (action == "save") {
        for (const auto& post : fStore->Posts(link->Field("feed"))) {
            if (post.id != link->Field("post") || post.link.empty())
                continue;
            if (tab.unrecorded())
                break;
            if (summit::IsReadingListURL(post.link) && !fBrowser.pages().addReadingListItem(post.link, post.title).empty())
                tellWindow(tab, "Added to the Reading List");
            break;
        }
    } else if (action == "import") {
        importOPML(tab);
    } else if (action == "export") {
        exportOPML(tab);
    } else if (action == "raw") {
        const auto feedURL = link->Field("url");
        if (feedURL != previewed)
            return true;
        fRawShown[tab.id()].insert(feedURL);
        fBrowser.navigate(tab, feedURL);
    }
    return true;
}

void Feeds::importOPML(Tab& tab)
{
    auto* delegate = tab.window().delegate();
    if (!delegate)
        return;
    std::weak_ptr<bool> alive = fAlive;
    const uint64_t windowId = tab.window().id();
    delegate->chooseFile("Import Feeds (OPML)", false, {}, [this, alive, windowId](const std::string& path) {
        auto still = alive.lock();
        if (path.empty() || !still || !*still)
            return;
        auto read = std::make_shared<decltype(summit::ParseOPML({}))>();
        WorkOnFile(path, [path, read] {
            std::ifstream file(path, std::ios::binary);
            std::ostringstream text;
            text << file.rdbuf();
            *read = summit::ParseOPML(text.str());
            return std::string(read->empty() ? "The file lists no feeds Summit can follow." : "");
        }, [this, alive, windowId, read](std::string message) {
            auto still = alive.lock();
            if (!still || !*still)
                return;
            const auto& feeds = *read;
            if (feeds.empty()) {
                fBrowser.tell(windowId, message);
                return;
            }
            size_t added = 0;
            for (const auto& feed : feeds) {
                if (fStore->FindURL(feed.url))
                    continue;
                if (!fStore->Follow(feed.url, feed.title, feed.siteURL, feed.folder, 60).empty())
                    ++added;
            }
            message = "Imported " + std::to_string(added) + (added == 1 ? " feed" : " feeds")
                + (added < feeds.size() ? " (" + std::to_string(feeds.size() - added) + " followed already)" : std::string());
            tick(true);
            changed(false);
            fBrowser.tell(windowId, message);
        });
    });
}

void Feeds::exportOPML(Tab& tab)
{
    auto* delegate = tab.window().delegate();
    if (!delegate)
        return;
    std::weak_ptr<bool> alive = fAlive;
    const uint64_t windowId = tab.window().id();
    delegate->chooseFile("Export Feeds (OPML)", true, "feeds.opml", [this, alive, windowId](const std::string& path) {
        auto still = alive.lock();
        if (path.empty() || !still || !*still)
            return;
        const auto feeds = fStore->Feeds();
        WorkOnFile(path, [path, text = summit::ExportOPML(feeds), count = feeds.size()] {
            if (const auto error = WriteWholeFile(path, text); !error.empty())
                return "Could not export the feeds: " + error;
            return "Exported " + std::to_string(count) + (count == 1 ? " feed to " : " feeds to ") + std::filesystem::path(path).filename().string() + ".";
        }, [this, alive, windowId](std::string message) {
            if (auto still = alive.lock(); still && *still)
                fBrowser.tell(windowId, message);
        });
    });
}

} // namespace summit::desktop
