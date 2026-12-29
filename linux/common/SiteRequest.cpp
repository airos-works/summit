#include "common/SiteRequest.h"

#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"

#include <algorithm>
#include <curl/curl.h>
#include <libsoup/soup.h>
#include <unistd.h>

#include <memory>
#include <mutex>
#include <thread>

namespace summit::desktop {
namespace {

struct Request {
    SiteQuestion question;
    std::string cookies;
    std::function<void(SiteAnswer)> done;
    SiteAnswer answer;
};

struct Body {
    std::string* text;
    size_t most;
};

size_t Append(char* data, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<Body*>(context);
    const size_t bytes = size * count;
    if (body.text->size() + bytes > body.most)
        return 0;
    body.text->append(data, bytes);
    return bytes;
}

SiteAnswer Get(const Request& request)
{
    SiteAnswer answer;
    const auto& question = request.question;
    summit::network::OwnRequest get(question.url);
    auto* handle = get.Handle();
    if (!handle)
        return answer;
    get.Protocols("http,https", "", 0);
    get.TimeLimit(std::chrono::seconds(question.seconds));
    if (!question.userAgent.empty())
        curl_easy_setopt(handle, CURLOPT_USERAGENT, question.userAgent.c_str());
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    if (!request.cookies.empty())
        curl_easy_setopt(handle, CURLOPT_COOKIE, request.cookies.c_str());
    curl_slist* list = curl_slist_append(nullptr, ("Accept: " + (question.accept.empty() ? "*/*" : question.accept)).c_str());
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, list);
    Body body { &answer.body, question.most };
    get.Body(Append, &body);
    if (get.Perform() != CURLE_OK)
        return {};
    answer.status = static_cast<int>(get.Status());
    curl_off_t retry = 0;
    if (curl_easy_getinfo(handle, CURLINFO_RETRY_AFTER, &retry) == CURLE_OK)
        answer.retryAfter = static_cast<long>(std::clamp<curl_off_t>(retry, 0, 24 * 3600));
    return answer;
}

void Start(Request* request)
{
    std::thread([request] {
        request->answer = Get(*request);
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
            auto* request = static_cast<Request*>(data);
            request->done(std::move(request->answer));
            return G_SOURCE_REMOVE;
        }, request, [](gpointer data) { delete static_cast<Request*>(data); });
    }).detach();
}

} // namespace

void AskSite(const SiteQuestion& question, std::function<void(SiteAnswer)> done)
{
    auto* request = new Request { question, {}, std::move(done), {} };
    if (!question.cookies) {
        Start(request);
        return;
    }
    webkit_cookie_manager_get_cookies(webkit_network_session_get_cookie_manager(question.cookies), question.url.c_str(), nullptr,
        [](GObject* manager, GAsyncResult* result, gpointer data) {
            auto* request = static_cast<Request*>(data);
            GList* cookies = webkit_cookie_manager_get_cookies_finish(WEBKIT_COOKIE_MANAGER(manager), result, nullptr);
            for (auto* each = cookies; each; each = each->next) {
                auto* cookie = static_cast<SoupCookie*>(each->data);
                const std::string name = soup_cookie_get_name(cookie) ?: "", value = soup_cookie_get_value(cookie) ?: "";
                if ((name + value).find_first_of("\r\n;") == std::string::npos)
                    request->cookies += (request->cookies.empty() ? "" : "; ") + name + "=" + value;
            }
            g_list_free_full(cookies, reinterpret_cast<GDestroyNotify>(soup_cookie_free));
            Start(request);
        }, request);
}

} // namespace summit::desktop
