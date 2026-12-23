// Fetching feeds (#335, FeedService.h).
#if SUMMIT_MODERN_WEBKIT
#include "FeedService.h"
#include "core/OwnConnections.h"
#include "core/NetworkSettings.h"
#include <Application.h>
#include <Autolock.h>
#include <MessageRunner.h>
#include <Notification.h>
#include <Roster.h>
#include <curl/curl.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <map>
#include <mutex>
#include <thread>

namespace summit {
namespace {
constexpr uint32 kTick = 'fdtk', kFetched = 'fdft';
constexpr size_t kMaxBody = 8 * 1024 * 1024;
// At most this many feeds are fetched at once.
constexpr size_t kParallel = 4;

struct Response {
    long status = 0;
    std::string body, etag, lastModified, error, finalURL;
    int maxAge = 0;
};
std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}
size_t Body(char* data, size_t size, size_t count, void* context)
{
    auto& response = *static_cast<Response*>(context);
    const size_t bytes = size * count;
    if (response.body.size() + bytes > kMaxBody) return 0;
    response.body.append(data, bytes);
    return bytes;
}
size_t Header(char* data, size_t size, size_t count, void* context)
{
    auto& response = *static_cast<Response*>(context);
    std::string line(data, size * count);
    // A redirect starts the headers again.
    if (line.starts_with("HTTP/")) { response.etag.clear(); response.lastModified.clear(); response.maxAge = 0; }
    const auto colon = line.find(':');
    if (colon == std::string::npos) return size * count;
    const auto name = Lower(line.substr(0, colon));
    auto value = line.substr(colon + 1);
    value.erase(0, value.find_first_not_of(" \t"));
    value.erase(value.find_last_not_of(" \t\r\n") + 1);
    if (name == "etag") response.etag = value.substr(0, 500);
    else if (name == "last-modified") response.lastModified = value.substr(0, 100);
    else if (name == "cache-control") {
        const auto lower = Lower(value);
        if (auto at = lower.find("max-age="); at != std::string::npos) response.maxAge = std::clamp(std::atoi(lower.c_str() + at + 8), 0, 86400);
    }
    return size * count;
}
// One request, with no cookies and the session's proxy rules.
Response Get(const std::string& url, const std::string& etag, const std::string& lastModified)
{
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    Response response;
    // Summit's own connections (#625): said beside the feed.
    if (!OwnConnectionAllowed("feeds")) {
        response.error = OwnConnectionOffText("feeds");
        return response;
    }
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) { response.error = "Could not start the request."; return response; }
    auto* handle = curl.get();
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    // Also the generic user agent of Summit's own requests (#417): a feed's
    // server learns nothing of Summit from it.
    network::ApplyToCurl(handle, url);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, network::RedirectProtocols(url));
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 45L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Body);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, Header);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &response);
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/rss+xml, application/atom+xml, application/feed+json, "
        "application/xml;q=0.9, text/xml;q=0.9, */*;q=0.5");
    if (!etag.empty()) headers = curl_slist_append(headers, ("If-None-Match: " + etag).c_str());
    if (!lastModified.empty()) headers = curl_slist_append(headers, ("If-Modified-Since: " + lastModified).c_str());
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
    const auto result = curl_easy_perform(handle);
    curl_slist_free_all(headers);
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &response.status);
    char* effective = nullptr;
    if (curl_easy_getinfo(handle, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective) response.finalURL = effective;
    if (result == CURLE_WRITE_ERROR && response.body.size() + 1 > kMaxBody) response.error = "The feed is larger than 8 MB.";
    else if (result == CURLE_UNSUPPORTED_PROTOCOL) response.error = "The server sent this feed on to an address that is not https.";
    else if (result != CURLE_OK) response.error = curl_easy_strerror(result);
    else if (response.status >= 400) response.error = "The server answered " + std::to_string(response.status) + ".";
    return response;
}
void Fill(BMessage& message, const Response& response)
{
    message.AddInt32("status", int32(response.status));
    message.AddString("error", response.error.c_str());
    message.AddData("body", B_RAW_TYPE, response.body.data(), response.body.size());
    message.AddString("etag", response.etag.c_str());
    message.AddString("last_modified", response.lastModified.c_str());
    message.AddInt32("max_age", response.maxAge);
    message.AddString("final_url", response.finalURL.c_str());
}
std::string BodyOf(const BMessage& message)
{
    const void* data = nullptr;
    ssize_t size = 0;
    if (message.FindData("body", B_RAW_TYPE, &data, &size) != B_OK || size <= 0) return {};
    return std::string(static_cast<const char*>(data), size);
}
}

FeedService& FeedService::For(const std::filesystem::path& profileDirectory)
{
    static std::mutex lock;
    static std::map<std::string, FeedService*> services;
    std::lock_guard guard(lock);
    auto& service = services[profileDirectory.string()];
    if (!service) {
        service = new FeedService(profileDirectory);
        service->Run();
    }
    return *service;
}

FeedService::FeedService(const std::filesystem::path& profileDirectory)
    : BLooper("feeds", B_LOW_PRIORITY), fProfile(profileDirectory), fStore(FeedStore::Open(profileDirectory / "Feeds"))
{
    // Due feeds are looked for every minute (and soon after Summit starts);
    // nothing is fetched while Summit is not running.
    BMessage tick(kTick);
    fTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, 60000000);
    BMessageRunner::StartSending(BMessenger(this), &tick, 15000000, 1);
}

void FeedService::AddListener(const BMessenger& listener)
{
    BAutolock lock(this);
    fListeners.insert(listener);
}
void FeedService::RemoveListener(const BMessenger& listener)
{
    BAutolock lock(this);
    fListeners.erase(listener);
}
void FeedService::Refresh(const std::string& id)
{
    BMessage refresh(kTick);
    refresh.AddBool("now", true);
    refresh.AddString("id", id.c_str());
    PostMessage(&refresh);
}
void FeedService::Changed(bool posts)
{
    BMessage changed(kFeedsChanged);
    changed.AddBool("posts", posts);
    changed.AddBool("feeds", !posts);
    BAutolock lock(this);
    for (const auto& listener : fListeners) listener.SendMessage(&changed);
}
void FeedService::Preview(const std::string& url, const BMessenger& requester)
{
    std::thread([url, requester] {
        const auto response = Get(url, {}, {});
        BMessage fetched(kPreviewFetched);
        fetched.AddString("url", url.c_str());
        Fill(fetched, response);
        requester.SendMessage(&fetched);
    }).detach();
}

void FeedService::Tick()
{
    const int64_t now = std::time(nullptr);
    BMessage* current = CurrentMessage();
    const bool force = current && current->GetBool("now", false);
    const std::string only = current ? current->GetString("id", "") : "";
    std::vector<FeedSubscription> feeds = force ? fStore->Feeds() : fStore->Due(now);
    if (force && !only.empty())
        std::erase_if(feeds, [&](const FeedSubscription& feed) { return feed.id != only; });
    // The longest-waiting first.
    std::sort(feeds.begin(), feeds.end(), [](const auto& a, const auto& b) { return a.nextCheck < b.nextCheck; });
    for (const auto& feed : feeds) {
        if (fFetching.size() >= kParallel && !force) break;
        if (!fFetching.contains(feed.id)) Fetch(feed);
    }
}

void FeedService::Fetch(const FeedSubscription& feed)
{
    fFetching.insert(feed.id);
    const BMessenger self(this);
    std::thread([feed, self] {
        const auto response = Get(feed.url, feed.etag, feed.lastModified);
        BMessage fetched(kFetched);
        fetched.AddString("id", feed.id.c_str());
        Fill(fetched, response);
        self.SendMessage(&fetched);
    }).detach();
}

void FeedService::Fetched(BMessage* message)
{
    const std::string id = message->GetString("id", "");
    fFetching.erase(id);
    const auto feed = fStore->Find(id);
    if (!feed) return;
    const int64_t now = std::time(nullptr);
    const int status = message->GetInt32("status", 0);
    const std::string error = message->GetString("error", "");
    std::vector<FeedPost> added;
    std::string problem;
    bool parsed = false;
    if (error.empty() && status == 304) parsed = true;
    else if (error.empty()) {
        const std::string url = message->GetString("final_url", feed->url.c_str());
        if (auto result = ParseFeed(BodyOf(*message), url.empty() ? feed->url : url)) {
            parsed = true;
            added = fStore->Merge(id, std::move(*result), now);
        } else problem = "The address does not give a feed.";
    } else problem = error;
    const bool firstFetch = feed->lastSuccess == 0;
    fStore->Update(id, [&](FeedSubscription& subscription) {
        subscription.lastChecked = now;
        if (parsed) {
            subscription.lastSuccess = now;
            subscription.failures = 0;
            subscription.error.clear();
            if (status != 304) {
                subscription.etag = message->GetString("etag", "");
                subscription.lastModified = message->GetString("last_modified", "");
            }
            subscription.maxAge = message->GetInt32("max_age", 0);
        } else {
            ++subscription.failures;
            subscription.error = problem;
        }
        subscription.nextCheck = NextFeedCheck(subscription, parsed, now);
    });
    std::fprintf(stderr, "Summit feeds: %s: %s, %zu new\n", feed->url.c_str(),
        parsed ? (status == 304 ? "not modified" : "fetched") : problem.c_str(), added.size());
    if (!added.empty() && !firstFetch && feed->notify) Notify(*fStore->Find(id), added);
    Changed(!added.empty());
}

void FeedService::Notify(const FeedSubscription& feed, const std::vector<FeedPost>& added)
{
    BNotification notification(B_INFORMATION_NOTIFICATION);
    notification.SetGroup("Summit");
    notification.SetTitle(feed.title.c_str());
    std::string content = added.size() == 1 ? added.front().title
        : std::to_string(added.size()) + " new posts, the newest: " + added.front().title;
    if (content.size() > 300) content.resize(300);
    notification.SetContent(content.c_str());
    notification.SetMessageID(("summit:feed:" + feed.id).c_str());
    // A click opens the Feeds page.
    app_info info;
    if (be_app && be_app->GetAppInfo(&info) == B_OK) {
        notification.SetOnClickFile(&info.ref);
        // In the Summit of this service's profile, not the default one's.
        // Private windows have no feeds of their own.
        notification.AddOnClickArg("--profile");
        notification.AddOnClickArg(fProfile.c_str());
        notification.AddOnClickArg("summit:feeds");
    }
    notification.Send();
}

void FeedService::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kTick: Tick(); break;
    case kFetched: Fetched(message); break;
    default: BLooper::MessageReceived(message);
    }
}
}
#endif
