// A request with a page's cookies (SessionRequest.h).
#if SUMMIT_MODERN_WEBKIT
#include "SessionRequest.h"
#include "core/NetworkSettings.h"
#include <Looper.h>
#include <Message.h>
#include <MessageRunner.h>
#include <WebKit/WebKitEmbedding.h>
#include <WebKit/WebKitView.h>
#include <curl/curl.h>
#include <memory>
#include <mutex>

namespace summit {
namespace {
constexpr uint32 kNoCookies = 'srnc';

struct Body {
    std::string text;
    size_t limit = 0;
    bool tooLong = false;
};
size_t Receive(char* data, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<Body*>(context);
    if (body.text.size() + size * count > body.limit) {
        body.tooLong = true;
        return 0;
    }
    body.text.append(data, size * count);
    return size * count;
}

SessionResponse Get(const std::string& url, const std::string& accept, const std::string& cookies, size_t limit)
{
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    SessionResponse response;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) {
        response.error = "Could not start the request.";
        return response;
    }
    auto* handle = curl.get();
    Body body;
    body.limit = limit;
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    network::ApplyToCurl(handle, url);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Receive);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &body);
    if (!cookies.empty()) curl_easy_setopt(handle, CURLOPT_COOKIE, cookies.c_str());
    auto* headers = curl_slist_append(nullptr, ("Accept: " + accept).c_str());
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
    const auto result = curl_easy_perform(handle);
    curl_slist_free_all(headers);
    if (result != CURLE_OK) {
        response.error = body.tooLong ? "The answer is too long." : curl_easy_strerror(result);
        return response;
    }
    long status = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
    response.status = int(status);
    response.body = std::move(body.text);
    return response;
}

// Waits for the cookies, asks, answers and goes.
class Request final : public BLooper {
public:
    Request(std::string url, std::string accept, size_t limit, std::function<void(SessionResponse)> done)
        : BLooper("session request", B_LOW_PRIORITY), fURL(std::move(url)), fAccept(std::move(accept)), fLimit(limit), fDone(std::move(done))
    {
        BMessage late(kNoCookies);
        fLate = std::make_unique<BMessageRunner>(BMessenger(this), &late, 10000000, 1);
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what != B_WEBKIT_COOKIES && message->what != kNoCookies) {
            BLooper::MessageReceived(message);
            return;
        }
        SessionResponse response;
        if (message->what == kNoCookies || message->HasString("error")) response.error = "The page's session did not answer.";
        else {
            std::string cookies;
            BMessage cookie;
            for (int32 i = 0; message->FindMessage("cookie", i, &cookie) == B_OK; ++i)
                cookies += (cookies.empty() ? "" : "; ") + std::string(cookie.GetString("name", "")) + "=" + cookie.GetString("value", "");
            response = Get(fURL, fAccept, cookies, fLimit);
        }
        fDone(std::move(response));
        Quit();
    }

private:
    std::string fURL, fAccept;
    size_t fLimit;
    std::function<void(SessionResponse)> fDone;
    std::unique_ptr<BMessageRunner> fLate;
};
}

void GetWithSession(BWebKitView* view, const std::string& url, const std::string& accept, size_t limit,
    std::function<void(SessionResponse)> done)
{
    auto* request = new Request(url, accept, limit, std::move(done));
    BMessenger target(request);
    request->Run();
    if (view) view->GetCookies(url.c_str(), target, 1);
    else target.SendMessage(kNoCookies);
}
}
#endif
