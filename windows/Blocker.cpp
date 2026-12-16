// Windows adapter for the same list service and WebKit rule compiler as
// Android. All list I/O and conversion run on the service's worker thread.
#include "Browser.h"
#include "WindowsTrust.h"
#include "core/ContentBlockerService.h"
#include "core/NetworkSettings.h"
#include <curl/curl.h>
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
        Download result;
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
        std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi(curl_multi_init(), curl_multi_cleanup);
        if (!multi || !handle) {
            error = "Could not create the list downloader.";
            return result;
        }
        auto* easy = handle.get();
        curl_slist* headers = nullptr;
        auto conditional = [&](std::string key, const std::string& value) {
            if (value.empty() || value.find_first_of("\r\n") != std::string::npos) return;
            if (auto* list = curl_slist_append(headers, (key + ": " + value).c_str())) headers = list;
        };
        conditional("If-None-Match", etag);
        conditional("If-Modified-Since", modified);
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> owner(headers, curl_slist_free_all);
        // Dedicated easy handle, no browser cookies, credentials or referrer.
        const char* protocols = plainHTTP ? "http,https" : "https";
        curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, protocols);
        curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, protocols);
        curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
        curl_easy_setopt(easy, CURLOPT_SSL_CTX_FUNCTION, +[](CURL*, void* context, void*) {
            Summit::enableWindowsRootUpdates(static_cast<ssl_ctx_st*>(context));
            return CURLE_OK;
        });
        curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
        curl_easy_setopt(easy, CURLOPT_USERAGENT, summit::network::kBackgroundUserAgent);
        curl_easy_setopt(easy, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
        curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 10L);
        curl_easy_setopt(easy, CURLOPT_TIMEOUT, 45L);
        curl_easy_setopt(easy, CURLOPT_WRITEDATA, &result.body);
        curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, +[](char* bytes, size_t width, size_t n, void* context) -> size_t {
            auto& body = *static_cast<std::string*>(context);
            size_t length = width * n;
            if (length > 32 * 1024 * 1024 - body.size()) return 0;
            body.append(bytes, length);
            return length;
        });
        if (curl_multi_add_handle(multi.get(), easy) != CURLM_OK) {
            error = "Could not start the list downloader.";
            return {};
        }
        int pending = 1;
        while (pending && !stopping) {
            if (curl_multi_perform(multi.get(), &pending) != CURLM_OK) break;
            if (pending && curl_multi_poll(multi.get(), nullptr, 0, 100, nullptr) != CURLM_OK) break;
        }
        int remaining = 0;
        auto* message = curl_multi_info_read(multi.get(), &remaining);
        if (message && message->msg == CURLMSG_DONE && message->data.result == CURLE_OK) {
            curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &result.status);
            curl_header* header = nullptr;
            if (curl_easy_header(easy, "ETag", 0, CURLH_HEADER, -1, &header) == CURLHE_OK)
                result.etag = header->value;
            if (curl_easy_header(easy, "Last-Modified", 0, CURLH_HEADER, -1, &header) == CURLHE_OK)
                result.lastModified = header->value;
        } else
            error = message ? curl_easy_strerror(message->data.result) : "List download interrupted.";
        curl_multi_remove_handle(multi.get(), easy);
        return result;
    }

private:
    fs::path resources;
};

void Application::setBlocker()
{
    auto level = contentblocker::ParseLevel(profile.contentBlocking).value_or(contentblocker::Level::Standard);
    webkit_summit_content_blocker_set_site_policy("content-blocker", "*", static_cast<int>(level));
    ContentBlockerService::Shared().SetLevel(level);
}

void Application::startBlocker()
{
    auto& service = ContentBlockerService::Shared();
    service.SetPlatform(std::make_unique<WindowsBlocker>());
    setBlocker();
    for (auto& site : profile.contentBlockingOff)
        webkit_summit_content_blocker_set_site_policy("content-blocker", site.c_str(), 0);
    service.Start(path.parent_path() / "ContentBlocker", service.CurrentLevel());
}

} // namespace summit::win
