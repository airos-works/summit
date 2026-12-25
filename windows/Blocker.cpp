// Windows adapter for the same list service and WebKit rule compiler as
// Android. All list I/O and conversion run on the service's worker thread.
#include "Browser.h"
#include "Extensions.h"
#include "core/BlockingRules.h"
#include "core/ContentBlockerService.h"
#include "core/ExtensionPrivacy.h"
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include <WebKit/WKContext.h>
#include <WebKit/WKContextConfigurationRef.h>
#include <WebKit/WKFramePolicyListener.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKURLRequest.h>
#include <chrono>
#include <cstdio>
#include <fstream>

extern "C" {
using ListReady = void (*)(uint64_t, const char*, int64_t, double, void*);
__declspec(dllimport) void webkit_summit_content_blocker_compile(const char*, const char*, const char*, uint64_t, ListReady, void*);
__declspec(dllimport) void webkit_summit_content_blocker_look_up(const char*, const char*, uint64_t, ListReady, void*);
__declspec(dllimport) void webkit_summit_content_blocker_remove(const char*, const char*);
__declspec(dllimport) void webkit_summit_content_blocker_set_lists(const char* const*, size_t);
__declspec(dllimport) void webkit_summit_content_blocker_set_site_policy(const char*, const char*, int32_t);
}

namespace summit::win {

static void answered(uint64_t request, const char* error, int64_t size, double seconds, void*)
{
    ContentBlockerService::Shared().EngineAnswered(request, error ? error : "", size, seconds);
}

// A list or patch, as Summit's own request.
ContentBlockerPlatform::Download fetchList(const std::string& url, const std::string& etag, const std::string& modified, bool plainHTTP,
    const std::atomic<bool>& stopping, std::string& error)
{
    using Download = ContentBlockerPlatform::Download;
    struct Transfer {
        const std::atomic<bool>& stopping;
        Download result {};
    } transfer { stopping };
    auto request = summit::network::OwnRequest::Update(url);
    auto* easy = request.Handle();
    if (!easy) {
        error = "Could not create the list downloader.";
        return {};
    }
    curl_slist* headers = nullptr;
    auto conditional = [&](std::string key, const std::string& value) {
        if (value.empty() || value.find_first_of("\r\n") != std::string::npos) return;
        if (auto* list = curl_slist_append(headers, (key + ": " + value).c_str())) headers = list;
    };
    conditional("If-None-Match", etag);
    conditional("If-Modified-Since", modified);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> owner(headers, curl_slist_free_all);
    const char* protocols = plainHTTP ? "http,https" : "https";
    request.Protocols(protocols, protocols, 5);
    request.TimeLimit(std::chrono::seconds(45));
    request.Body(+[](char* bytes, size_t width, size_t n, void* context) -> size_t {
        auto& body = static_cast<Transfer*>(context)->result.body;
        size_t length = width * n;
        if (length > 32 * 1024 * 1024 - body.size()) return 0;
        body.append(bytes, length);
        return length;
    }, &transfer);
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, +[](void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        return static_cast<Transfer*>(context)->stopping ? 1 : 0;
    });
    if (request.Perform() != CURLE_OK) {
        error = stopping ? "List download interrupted." : request.Error();
        return {};
    }
    auto& result = transfer.result;
    result.status = request.Status();
    curl_header* header = nullptr;
    if (curl_easy_header(easy, "ETag", 0, CURLH_HEADER, -1, &header) == CURLHE_OK)
        result.etag = header->value;
    if (curl_easy_header(easy, "Last-Modified", 0, CURLH_HEADER, -1, &header) == CURLHE_OK)
        result.lastModified = header->value;
    return std::move(result);
}

class WindowsBlocker final : public ContentBlockerPlatform {
public:
    WindowsBlocker()
    {
        wchar_t path[32768];
        auto size = GetModuleFileNameW(nullptr, path, std::size(path));
        resources = fs::path(std::wstring(path, size)).parent_path() / L"content-blocker";
    }

    bool Supported() const override { return true; }
    void Compile(const std::string& store, const std::string& id, const std::string& source, uint64_t request) override
    {
        webkit_summit_content_blocker_compile(store.c_str(), id.c_str(), source.c_str(), request, answered, nullptr);
    }
    void LookUp(const std::string& store, const std::string& id, uint64_t request) override
    {
        webkit_summit_content_blocker_look_up(store.c_str(), id.c_str(), request, answered, nullptr);
    }
    void Remove(const std::string& store, const std::string& id) override
    {
        webkit_summit_content_blocker_remove(store.c_str(), id.c_str());
    }
    void SetActive(const std::vector<std::string>& identifiers) override
    {
        std::vector<const char*> names;
        for (const auto& id : identifiers) names.push_back(id.c_str());
        webkit_summit_content_blocker_set_lists(names.data(), names.size());
    }
    std::string BuiltInText(const std::string& name) override
    {
        if (name.find_first_of("/\\:") != std::string::npos) return {};
        const char* ext = name == "scriptlets" || name == "redirects" ? ".json"
            : name == "procedural" || name == "picker" || name == "generic" ? ".js" : ".txt";
        std::ifstream input(resources / (name + ext), std::ios::binary | std::ios::ate);
        auto size = input.tellg();
        if (size <= 0 || size > 32 * 1024 * 1024) return {};
        std::string content(static_cast<size_t>(size), '\0');
        if (!input.seekg(0).read(content.data(), size)) return {};
        return content;
    }
    bool LinkPrepared() const override { return true; }
    // The default lists as the package brought them or Setup compiled them.
    fs::path PreparedLists() const override
    {
        std::error_code code;
        return fs::exists(resources / L"Prepared" / L"settings.json", code) ? resources / L"Prepared" : fs::path();
    }
    void RemoveLeftovers() override
    {
        // Until #599 the engine compiled each list into %TEMP% (eight
        // random letters and digits and ".tmp") and renamed the file when
        // done; a quit during a compile left it there, often tens of
        // megabytes. Its header is written last, so it is still the 64
        // placeholder bytes 0xFF.
        wchar_t temporary[MAX_PATH + 1];
        DWORD length = GetTempPathW(std::size(temporary), temporary);
        if (!length || length >= std::size(temporary)) return;
        const auto cutoff = fs::file_time_type::clock::now() - std::chrono::hours(1);
        // Reading a header can make Defender scan the file: some each start.
        size_t removed = 0, checked = 0;
        uintmax_t bytes = 0;
        std::error_code code;
        for (auto entry = fs::directory_iterator(fs::path(std::wstring(temporary, length)), code);
             !code && entry != fs::directory_iterator() && checked < 100; entry.increment(code)) {
            const auto name = entry->path().filename().wstring();
            if (name.size() != 12 || !name.ends_with(L".tmp")
                || !std::all_of(name.begin(), name.begin() + 8, [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z'); }))
                continue;
            std::error_code error;
            const auto size = entry->file_size(error);
            if (error || size < 4096 || !entry->is_regular_file(error) || entry->last_write_time(error) > cutoff || error)
                continue;
            ++checked;
            unsigned char header[64] {};
            {
                std::ifstream input(entry->path(), std::ios::binary);
                if (!input.read(reinterpret_cast<char*>(header), sizeof(header))) continue;
            }
            if (std::any_of(std::begin(header), std::end(header), [](unsigned char byte) { return byte != 0xFF; })) continue;
            if (fs::remove(entry->path(), error)) {
                ++removed;
                bytes += size;
            }
        }
        if (removed)
            std::fprintf(stderr, "Summit: content blocker: removed %zu unfinished compiles (%ju bytes) from %%TEMP%%\n", removed, bytes);
    }
    std::vector<std::string> Languages() override
    {
        wchar_t language[LOCALE_NAME_MAX_LENGTH] {};
        if (!GetUserDefaultLocaleName(language, std::size(language))) return {};
        auto locale = utf8(language);
        std::replace(locale.begin(), locale.end(), '-', '_');
        return { locale };
    }

    Download Fetch(const std::string& url, const std::string& etag, const std::string& modified, bool plainHTTP,
        const std::atomic<bool>& stopping, std::string& error) override
    {
        return fetchList(url, etag, modified, plainHTTP, stopping, error);
    }

private:
    fs::path resources;
};

void Application::setBlocker()
{
    setBlockerFor(false);
    ContentBlockerService::Shared().SetLevel(static_cast<contentblocker::Level>(blockerLevel));
}

// The engine has one level for all windows here and reads it when a page goes
// somewhere. An extension's value (#1228) is for ordinary windows alone: the
// others keep the person's level (and at least Standard, the engine's rule).
void Application::setBlockerFor(bool apart)
{
    const auto level = static_cast<int>(contentblocker::ParseLevel(apart ? profile.contentBlocking : ContentBlockingInForce(profile, false))
            .value_or(contentblocker::Level::Standard));
    if (std::exchange(blockerLevel, level) != level) webkit_summit_content_blocker_set_site_policy("content-blocker", "*", level);
}

void Application::startBlocker()
{
    auto& service = ContentBlockerService::Shared();
    service.SetPlatform(std::make_unique<WindowsBlocker>());
    setBlocker();
    startSiteChoices();
}

void Application::startBlockerService()
{
    // After the first window exists (#599): looking the lists up needs this
    // thread's message loop anyway, and a first compile (a new profile
    // without Setup's lists) stays out of the window's way. Pages wait for
    // the lists (holdNavigation).
    auto& service = ContentBlockerService::Shared();
    service.Start(path.parent_path() / "ContentBlocker", service.CurrentLevel());
    // Its settings are read now.
    for (const auto& site : std::exchange(forgottenAtStart, {})) service.ForgetSite(site);
    blockerStarted = true;
}

// Whether a page has to wait for the blocking rules of extensions (#1072,
// #1213): the first page of the web, in a tab that extensions run in.
bool Application::waitsForRules(WKPageRef page, WKNavigationActionRef action)
{
    if (!extensions || (rulesSince && !rulesPending())) return false;
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    if (!url.starts_with("https://") && !url.starts_with("http://")) return false;
    for (const auto& window : windows)
        for (const auto& tab : window->tabs)
            if (tab->page == page && !tab->apart()) {
                const bool pending = extensions->blockingRulesPending();
                // Only the first page waits, not one after an installation.
                if (!rulesSince) rulesSince = pending ? GetTickCount64() : 1;
                return pending;
            }
    return false;
}

bool Application::rulesPending() const
{
    return extensions && rulesSince && GetTickCount64() - rulesSince < ULONGLONG(kRulesWaitMs) && extensions->blockingRulesPending();
}

bool Application::holdNavigation(WKPageRef page, WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    noteNavigation();
    // Summit's own pages wait for no rules, unless their tab waits already.
    const bool waits = waitsForRules(page, action) || (rulesPending() && std::ranges::any_of(held, [&](const auto& one) { return one.page == page; }));
    if (!waits && !clearing && blockerStarted && ContentBlockerService::Shared().ListsReady()) {
        // The ones before it first, in order.
        if (!rulesPending()) releaseNavigations();
        return false;
    }
    // Retained until the lists are in use; then the navigation goes ahead
    // with them (#599), as it would have. A list that never compiles
    // (kEngineTimeout is minutes) does not keep the pages blank: after a
    // minute they load without it.
    held.push_back({ page, action, listener });
    WKRetain(page);
    WKRetain(action);
    WKRetain(listener);
    if (!heldTimer) {
        static Application* holding;
        static ULONGLONG since;
        holding = this;
        since = GetTickCount64();
        heldTimer = SetTimer(nullptr, 0, 15, [](HWND, UINT, UINT_PTR, DWORD) {
            const bool late = GetTickCount64() - since > 60000;
            if (late) std::fprintf(stderr, "Summit: content blocker: lists not ready after 60 s; pages load without them\n");
            if (late || (!holding->clearing && holding->blockerStarted && ContentBlockerService::Shared().ListsReady() && !holding->rulesPending())) holding->releaseNavigations();
        });
    }
    return true;
}

// A page's waiting navigations are given up; false when it has none.
bool Application::dropNavigations(WKPageRef page)
{
    std::vector<HeldNavigation> gone;
    std::erase_if(held, [&](const auto& navigation) {
        if (navigation.page != page) return false;
        gone.push_back(navigation);
        return true;
    });
    for (const auto& navigation : gone) {
        WKFramePolicyListenerIgnore(navigation.listener);
        WKRelease(navigation.listener);
        WKRelease(navigation.action);
        WKRelease(navigation.page);
    }
    return !gone.empty();
}

void Application::releaseNavigations()
{
    if (heldTimer) KillTimer(nullptr, heldTimer);
    heldTimer = 0;
    noteBlockerReady();
    if (!protectionChecked) checkProtection();
    auto navigations = std::exchange(held, { });
    for (auto& navigation : navigations) {
        if (!warned(navigation.page, navigation.action, navigation.listener))
            letNavigationGo(navigation.page, navigation.action, navigation.listener);
        WKRelease(navigation.listener);
        WKRelease(navigation.action);
        WKRelease(navigation.page);
    }
}

// Once when the first pages load, and then every two seconds until the lists
// are in use: a compile that takes longer than pages wait, or that failed, is
// not kept from the user.
void Application::checkProtection()
{
    protectionChecked = true;
    auto& service = ContentBlockerService::Shared();
    const auto status = service.CurrentStatus();
    std::wstring text;
    if (status.level == contentblocker::Level::Off) { }
    else if (!service.ListsReady()) text = L"The content blocker is still preparing its lists. Until it is done, pages load without protection.";
    else if (!status.active) text = L"The content blocker\u2019s lists could not be prepared, so pages load without protection. Summit tries again when it starts next.";
    if (text.empty() && protectionTimer) {
        KillTimer(nullptr, protectionTimer);
        protectionTimer = 0;
    } else if (!text.empty() && !protectionTimer)
        protectionTimer = SetTimer(nullptr, 0, 2000, [](HWND, UINT, UINT_PTR, DWORD) { if (shared) shared->checkProtection(); });
    if (text == unprotected) return;
    unprotected = std::move(text);
    unprotectedClosed = false;
    for (auto& window : windows)
        if (auto* tab = window->tab()) window->noticeChanged(*tab);
}

// The packages bring the default lists compiled (#802). Without them Setup
// compiles them (Summit.exe --prepare-blocker, #599), and without those the
// first start of a new profile does while its pages wait.
bool prepareBlocker()
{
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!length || length >= std::size(path)) return false;
    const auto directory = fs::path(std::wstring(path, length)).parent_path() / L"content-blocker" / L"Prepared";
    std::error_code code;
    fs::remove_all(directory, code);
    fs::create_directories(directory, code);
    if (code) return false;
    // Initializes the engine; starts no process.
    auto context = adopt(WKContextCreateWithConfiguration(adopt(WKContextConfigurationCreate()).get()));
    auto& service = ContentBlockerService::Shared();
    service.SetPlatform(std::make_unique<WindowsBlocker>());
    service.Start(directory, contentblocker::Level::Standard);
    // Setup waits: not for long on a slow machine (the first start can
    // compile them instead), and not ahead of what the computer is doing.
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    static ULONGLONG deadline;
    deadline = GetTickCount64() + 3 * 60 * 1000;
    auto timer = SetTimer(nullptr, 0, 100, [](HWND, UINT, UINT_PTR, DWORD) {
        if (ContentBlockerService::Shared().ListsReady() || GetTickCount64() > deadline) PostQuitMessage(0);
    });
    WKViewRunMessageLoop([](MSG*) { return false; });
    KillTimer(nullptr, timer);
    const auto status = service.CurrentStatus();
    const bool ready = service.ListsReady() && status.active && status.error.empty();
    service.Stop();
    context.reset();
    if (!ready || !ContentBlockerService::FinishPrepared(directory)) {
        fs::remove_all(directory, code);
        return false;
    }
    return true;
}

} // namespace summit::win
