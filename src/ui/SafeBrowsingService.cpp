#include "core/SafeBrowsingUpdate.h"
#include "SafeBrowsingService.h"
#include "core/ContentBlockerService.h"
#include "core/BuildTarget.h"
#include <WebKit/WebKitView.h>
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <StringView.h>
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

using nlohmann::json;

namespace summit {
namespace {
using safebrowsing::Threat;

// How often the lists are brought up to date: hourly (#435), so that a list
// republished between its stated expiries (Phishing Army's 4 hours,
// malware-filter's 12) is picked up within the hour. Unchanged lists cost a
// small request each (If-None-Match / If-Modified-Since: 304).
constexpr int64 kUpdateInterval = 60 * 60;
// After a failed update, the next try.
constexpr int64 kRetryInterval = 30 * 60;
// The lists are a few MB; a response far larger is not one.
constexpr size_t kMaximumDownload = 96 * 1024 * 1024;

int64 Now() { return int64(std::time(nullptr)); }

const char* EngineCheck(const char* url, void*)
{
    const std::string address = url ? url : "";
    const auto threat = SafeBrowsingService::Shared().Listed(address);
    if (threat != Threat::None) return safebrowsing::ThreatName(threat);
    // Pages the filter lists block whole (#636): the window asks the
    // blocker which list, for the tab's session.
    if (!ContentBlockerService::Shared().PageBlockedBy(address, std::nullopt).empty()) return "blocked-page";
    return nullptr;
}

struct Download {
    std::string body, etag, lastModified;
    long status = 0;
    bool tooLarge = false;
    const std::atomic<bool>* stopping = nullptr;
};

size_t WriteBody(char* data, size_t size, size_t count, void* context)
{
    auto& download = *static_cast<Download*>(context);
    const size_t bytes = size * count;
    if (download.body.size() + bytes > kMaximumDownload) {
        download.tooLarge = true;
        return 0;
    }
    try {
        download.body.append(data, bytes);
    } catch (...) {
        return 0;
    }
    return bytes;
}

size_t WriteHeader(char* data, size_t size, size_t count, void* context)
{
    auto& download = *static_cast<Download*>(context);
    std::string line(data, size * count);
    const auto colon = line.find(':');
    if (colon == std::string::npos) return size * count;
    std::string name = line.substr(0, colon);
    for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    std::string value = line.substr(colon + 1);
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.erase(0, 1);
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
    if (name == "etag") download.etag = value;
    else if (name == "last-modified") download.lastModified = value;
    return size * count;
}

int Progress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    const auto* stopping = static_cast<Download*>(context)->stopping;
    return stopping && stopping->load() ? 1 : 0;
}

// A GET of url, conditional on the copy Summit has; error says why there
// was no answer.
Download Fetch(const std::string& url, const std::string& etag, const std::string& lastModified, bool plainHTTP,
    const std::atomic<bool>& stopping, std::string& error)
{
    Download download;
    download.stopping = &stopping;
    auto request = network::OwnRequest::Update(url);
    const char* protocols = plainHTTP ? "http,https" : "https";
    request.Protocols(protocols, protocols, 5);
    request.Body(WriteBody, &download);
    request.TimeLimit(std::chrono::minutes(10));
    auto* handle = request.Handle();
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 256L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 60L);
    // The lists compress about tenfold.
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, WriteHeader);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &download);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, Progress);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &download);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(nullptr, curl_slist_free_all);
    curl_slist* list = nullptr;
    if (!etag.empty()) list = curl_slist_append(list, ("If-None-Match: " + etag).c_str());
    if (!lastModified.empty()) list = curl_slist_append(list, ("If-Modified-Since: " + lastModified).c_str());
    headers.reset(list);
    if (list) curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers.get());
    const CURLcode result = request.Perform();
    download.status = request.Status();
    if (stopping.load()) error = "stopped";
    else if (download.tooLarge) error = "the list was larger than expected";
    else if (result == CURLE_COULDNT_RESOLVE_PROXY && network::HasUpdateCurlHook()) error = "Waiting for Tor to connect.";
    else if (result != CURLE_OK) error = request.Error();
    return download;
}

// "152,158".
std::string Count(size_t value)
{
    std::string text = std::to_string(value);
    for (int i = int(text.size()) - 3; i > 0; i -= 3) text.insert(size_t(i), ",");
    return text;
}

std::string When(int64 when)
{
    static const char* const months[] = {"January", "February", "March", "April", "May", "June", "July", "August",
        "September", "October", "November", "December"};
    const time_t time = static_cast<time_t>(when);
    struct tm local {};
    if (!localtime_r(&time, &local)) return "";
    char text[80];
    std::snprintf(text, sizeof(text), "%d %s %d, %02d:%02d", local.tm_mday, months[local.tm_mon], local.tm_year + 1900,
        local.tm_hour, local.tm_min);
    return text;
}

constexpr uint32 kToggled = 'sbtg', kUpdate = 'sbup', kRefresh = 'sbrf';
}

BlockListDownload DownloadBlockList(const std::string& url, const std::string& etag, const std::string& lastModified,
    bool plainHTTP, const std::atomic<bool>& stopping, std::string& error)
{
    Download download = Fetch(url, etag, lastModified, plainHTTP, stopping, error);
    return { download.status, std::move(download.body), std::move(download.etag), std::move(download.lastModified) };
}

SafeBrowsingService& SafeBrowsingService::Shared()
{
    // Never destroyed: the engine and the updater thread may ask until the
    // process ends.
    static auto* service = new SafeBrowsingService;
    return *service;
}

bool SafeBrowsingService::EngineChecks()
{
#ifdef B_WEBKIT_HAS_NAVIGATION_CHECK
    return true;
#else
    return false;
#endif
}

void SafeBrowsingService::Start(const std::filesystem::path& directory, const std::filesystem::path& revocationsDirectory)
{
    std::unique_lock lock(fMutex);
    if (fStarted) return;
    fStarted = true;
    fDirectory = directory;
    fRevocations = revocationsDirectory.empty() ? directory : revocationsDirectory;
    std::error_code code;
    std::filesystem::create_directories(fDirectory, code);
    if (fRevocations != fDirectory) {
        // A CRLSet an earlier version kept with the lists moves along.
        std::filesystem::create_directories(fRevocations, code);
        for (const char* name : { revocations::kFile, "crlset.checked" }) {
            std::error_code ignored;
            if (std::filesystem::exists(fDirectory / name, ignored) && !std::filesystem::exists(fRevocations / name, ignored))
                std::filesystem::rename(fDirectory / name, fRevocations / name, ignored);
        }
    }
    fFeeds = safebrowsing::Feeds(true);
    LoadSettings();
    // SUMMIT_SAFE_BROWSING_TEST_URLS: addresses (or hosts) to treat as
    // listed, separated by spaces or commas, each "malware:" or "phishing:"
    // (the default) first: the warning can be seen without visiting a
    // malicious site.
    if (const char* tests = std::getenv("SUMMIT_SAFE_BROWSING_TEST_URLS")) {
        std::string text(tests);
        for (char& c : text) if (c == ',') c = ' ';
        std::istringstream words(text);
        for (std::string word; words >> word;) {
            Threat threat = Threat::Phishing;
            for (const char* prefix : {"phishing:", "malware:"})
                if (word.starts_with(prefix)) {
                    threat = *safebrowsing::ParseThreat(std::string_view(prefix, std::strlen(prefix) - 1));
                    word.erase(0, std::strlen(prefix));
                }
            if (fDatabase.AddTestEntry(threat, word))
                std::fprintf(stderr, "Summit: safe browsing test entry (%s): %s\n", safebrowsing::ThreatName(threat), word.c_str());
        }
    }
    lock.unlock();
    // The lists are a few MB: read on the updater's thread, not at startup's.
    fThread = std::thread([this] { Run(); });
#ifdef B_WEBKIT_HAS_NAVIGATION_CHECK
    BWebKitSetNavigationCheck(EngineCheck, nullptr);
#else
    (void)EngineCheck;
#endif
}

bool SafeBrowsingService::WaitForLists(std::chrono::milliseconds longest)
{
    if (fListsRead || !fEnabled) return true;
    std::unique_lock lock(fMutex);
    return fStarted && fRead.wait_for(lock, longest, [this] { return fListsRead.load(); });
}

void SafeBrowsingService::Stop()
{
#ifdef B_WEBKIT_HAS_NAVIGATION_CHECK
    BWebKitSetNavigationCheck(nullptr, nullptr);
#endif
    {
        std::lock_guard lock(fMutex);
        fStopping = true;
    }
    fWake.notify_all();
    if (fThread.joinable()) fThread.join();
}

safebrowsing::Threat SafeBrowsingService::Check(std::string_view url, BrowsingKind kind) const
{
    if (!fEnabled || fStopping) return Threat::None;
    return fDatabase.Check(url, kind);
}

safebrowsing::Threat SafeBrowsingService::Listed(std::string_view url) const
{
    if (!fEnabled || fStopping) return Threat::None;
    const auto threat = fDatabase.Listed(url);
    if (threat == Threat::None) return threat;
    std::lock_guard lock(fPassedMutex);
    const auto passed = fPassed.find(std::string(url.substr(0, url.find('#'))));
    return passed != fPassed.end() && passed->second > std::chrono::steady_clock::now() ? Threat::None : threat;
}

void SafeBrowsingService::PassBriefly(const std::string& url)
{
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(fPassedMutex);
    std::erase_if(fPassed, [&](const auto& entry) { return entry.second <= now; });
    fPassed[url.substr(0, url.find('#'))] = now + std::chrono::seconds(10);
}

void SafeBrowsingService::AllowURL(std::string_view url, BrowsingKind kind)
{
    fDatabase.AllowURL(url, kind);
}

void SafeBrowsingService::WindowsClosed(BrowsingKind kind)
{
    fDatabase.WindowsClosed(kind);
    if (kind == BrowsingKind::Ordinary) return;
    std::lock_guard lock(fPassedMutex);
    fPassed.clear();
}

void SafeBrowsingService::SetEnabled(bool enabled)
{
    if (fEnabled.exchange(enabled) == enabled) return;
    {
        std::lock_guard lock(fMutex);
        SaveSettings();
    }
    // Turned on: lists that are old get their update now.
    fWake.notify_all();
}

void SafeBrowsingService::UpdateNow()
{
    {
        std::lock_guard lock(fMutex);
        fUpdateRequested = true;
    }
    fWake.notify_all();
}

SafeBrowsingService::Status SafeBrowsingService::CurrentStatus() const
{
    Status status;
    status.enabled = fEnabled;
    status.updating = fUpdating;
    status.phishing = fDatabase.Count(safebrowsing::List::Phishing) + fDatabase.Count(safebrowsing::List::PhishingURLs);
    status.malware = fDatabase.Count(safebrowsing::List::Malware);
    std::lock_guard lock(fMutex);
    status.lastUpdate = fLastUpdate;
    status.error = fLastError;
    return status;
}

void SafeBrowsingService::LoadSettings()
{
    std::ifstream in(fDirectory / "settings.json");
    if (!in) return;
    const json settings = json::parse(in, nullptr, false);
    if (!settings.is_object()) return;
    fEnabled = settings.value("enabled", true);
    fLastUpdate = settings.value("lastUpdate", int64(0));
    fLastError = settings.value("lastError", std::string());
    safebrowsing::RestoreFeeds(fFeeds, settings);
}

void SafeBrowsingService::SaveSettings()
{
    const auto feeds = safebrowsing::SaveFeeds(fFeeds);
    const json settings = { {"enabled", fEnabled.load()}, {"lastUpdate", fLastUpdate}, {"lastError", fLastError}, {"feeds", feeds} };
    const auto path = fDirectory / "settings.json";
    {
        std::ofstream out(path.string() + ".new", std::ios::trunc);
        out << settings.dump(2) << "\n";
        if (!out) return;
    }
    std::error_code code;
    std::filesystem::rename(path.string() + ".new", path, code);
}

bool SafeBrowsingService::UpdateFeed(Feed& feed, ListMirror& mirror, std::string& error)
{
    auto next = feed;
    auto source = safebrowsing::UpdateFeed(next, fDirectory, fDatabase, mirror, Fetch, fStopping, error);
    if (!source) return false;
    if (source->empty()) {
        std::fprintf(stderr, "Summit: safe browsing %s list unchanged\n", feed.name);
        return true;
    }
    std::fprintf(stderr, "Summit: safe browsing %s list updated from %s: %zu entries\n",
        feed.name, source->c_str(), fDatabase.Count(feed.list));
    std::lock_guard lock(fMutex);
    feed = std::move(next);
    return true;
}

void SafeBrowsingService::Run()
{
    for (const auto& feed : fFeeds) {
        std::string error;
        if (auto list = safebrowsing::HashList::Load(safebrowsing::ListPath(fDirectory, feed), error))
            fDatabase.SetList(feed.list, std::move(*list));
    }
    {
        std::lock_guard lock(fMutex);
        fListsRead = true;
    }
    fRead.notify_all();
    const bool complete = std::all_of(fFeeds.begin(), fFeeds.end(), [this](const Feed& feed) {
        return fDatabase.Count(feed.list) != 0;
    });
    std::unique_lock lock(fMutex);
    // At start, lists that are missing or old are brought up to date soon,
    // but not while the first windows load.
    int64 next = !complete ? Now() + 10 : std::max(fLastUpdate + kUpdateInterval, Now() + 60);
    int64_t certificates = revocations::NextCheck(fRevocations, Now());
    while (!fStopping) {
        const auto wake = fEnabled ? std::min<int64_t>(next, certificates) : certificates;
        fWake.wait_for(lock, std::chrono::seconds(std::clamp<int64_t>(wake - Now(), 1, 3600)), [&] {
            return fStopping || fUpdateRequested || (fEnabled && Now() >= next) || Now() >= certificates;
        });
        if (fStopping) break;
        // Only Tor windows (#831).
        if (network::ScheduledUpdatesWait()) {
            const auto later = Now() + kScheduledConnectionWait;
            if (next <= Now()) next = later;
            if (certificates <= Now()) certificates = later;
        }
        const bool warnings = fUpdateRequested || (fEnabled && Now() >= next);
        if (!warnings && Now() < certificates) continue;
        fUpdateRequested = false;
        fUpdating = warnings;
        lock.unlock();
        ListMirror mirror(fDirectory);
        if (Now() >= certificates) {
            std::string failure;
            certificates = safebrowsing::UpdateRevocations(fRevocations, mirror, Fetch, fStopping, failure);
            if (!failure.empty() && !fStopping)
                std::fprintf(stderr, "Summit: certificate revocations: %s\n", failure.c_str());
        }
        if (!warnings || fStopping) {
            lock.lock();
            fUpdating = false;
            continue;
        }
        std::string error;
        bool succeeded = true;
        // Summit's own connections (#625): said in Security's status line.
        if (!OwnConnectionAllowed("site-warnings")) {
            succeeded = false;
            error = OwnConnectionOffText("site-warnings");
        } else
        for (auto& feed : fFeeds) {
            std::string failure;
            if (!UpdateFeed(feed, mirror, failure)) {
                succeeded = false;
                if (!failure.empty()) error += (error.empty() ? "" : " ") + failure;
            }
            if (fStopping) break;
        }
        lock.lock();
        fUpdating = false;
        if (fStopping) break;
        if (succeeded) fLastUpdate = Now();
        fLastError = error;
        if (!error.empty()) std::fprintf(stderr, "Summit: safe browsing: %s\n", error.c_str());
        next = Now() + (succeeded ? kUpdateInterval : kRetryInterval);
        SaveSettings();
    }
}

SecurityPreferences::SecurityPreferences()
    : BGroupView("Security", B_VERTICAL, 8)
{
    fEnabled = new BCheckBox("safe-browsing", "Warn about fraudulent and malicious websites", new BMessage(kToggled));
    fEnabled->SetValue(SafeBrowsingService::Shared().Enabled() ? B_CONTROL_ON : B_CONTROL_OFF);
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    fStatus = new BStringView("safe-browsing-status", "");
    fCounts = hint("safe-browsing-counts", "");
    fUpdate = new BButton("safe-browsing-update", "Update now", new BMessage(kUpdate));
    auto* title = new BStringView("security-title", "Fraudulent and malicious websites");
    title->SetFont(be_bold_font);
    BLayoutBuilder::Group<>(this)
        .SetInsets(18)
        .Add(title)
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fEnabled)
            .Add(hint("safe-browsing-hint", "Summit warns before opening a page on a list of phishing or malware sites."))
            .Add(hint("safe-browsing-privacy", "The lists are brought up to date every hour and checked on this computer."))
            .Add(hint("safe-browsing-privacy2", "The addresses you visit are not sent anywhere."))
            .AddStrut(4)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fStatus)
                .AddGlue()
                .Add(fUpdate)
            .End()
            .Add(fCounts)
            .Add(hint("safe-browsing-sources", "Lists from Phishing Army, malware-filter and abuse.ch URLhaus."))
        .End()
        .AddGlue();
}

SecurityPreferences::~SecurityPreferences() = default;

void SecurityPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fEnabled->SetTarget(this);
    fUpdate->SetTarget(this);
    ShowStatus();
    // The updater works by itself: show what it does while the tab is open.
    BMessage refresh(kRefresh);
    fRefresh = std::make_unique<BMessageRunner>(BMessenger(this), &refresh, 1000000);
}

void SecurityPreferences::DetachedFromWindow()
{
    fRefresh.reset();
    BGroupView::DetachedFromWindow();
}

void SecurityPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kToggled:
        SafeBrowsingService::Shared().SetEnabled(fEnabled->Value() == B_CONTROL_ON);
        ShowStatus();
        break;
    case kUpdate:
        SafeBrowsingService::Shared().UpdateNow();
        fUpdate->SetEnabled(false);
        fStatus->SetText("Updating the lists…");
        break;
    case kRefresh:
        ShowStatus();
        break;
    default:
        BGroupView::MessageReceived(message);
    }
}

void SecurityPreferences::ShowStatus()
{
    const auto status = SafeBrowsingService::Shared().CurrentStatus();
    std::string text;
    if (status.updating) text = "Updating the lists…";
    else if (!status.error.empty()) text = status.lastUpdate ? "Could not update the lists; last updated " + When(status.lastUpdate) + "."
        : "Could not download the lists.";
    else if (status.lastUpdate) text = "Lists updated " + When(status.lastUpdate) + ".";
    else text = "The lists have not been downloaded yet.";
    if (text != fStatus->Text()) fStatus->SetText(text.c_str());
    const std::string counts = status.error.empty() || status.updating
        ? Count(status.phishing) + " phishing entries and " + Count(status.malware) + " malware addresses."
        : status.error;
    if (counts != fCounts->Text()) fCounts->SetText(counts.c_str());
    fUpdate->SetEnabled(!status.updating);
}
}
