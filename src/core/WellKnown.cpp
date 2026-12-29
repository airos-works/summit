#include "WellKnown.h"

#include "WebAppIcon.h"

namespace summit::network {
namespace {

size_t Take(char* data, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<std::vector<uint8_t>*>(context);
    const size_t length = size * count;
    // WebKit takes no more than 64 KiB of a .well-known resource.
    if (body.size() + length > 64 * 1024)
        return 0;
    body.insert(body.end(), data, data + length);
    return length;
}

} // namespace

WellKnown FetchWellKnown(const std::string& page, const std::string& url, const std::string& userAgent, RequestWay way)
{
    WellKnown response;
    OwnRequest request(url, std::move(way));
    CURL* handle = request.Handle();
    if (!handle) {
        response.error = "could not start the request";
        return response;
    }
    // WebAuthn wants redirects followed.
    request.Protocols("https", "https", 5);
    request.OnlyIf([&page](const std::string& address, const std::string& connected) { return MayFetchForPage(page, address, connected); });
    request.Body(Take, &response.body);
    request.TimeLimit(std::chrono::seconds(10));
    if (!userAgent.empty())
        curl_easy_setopt(handle, CURLOPT_USERAGENT, userAgent.c_str());
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(nullptr, "Accept: application/json"), curl_slist_free_all);
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers.get());
    if (request.Perform() != CURLE_OK) {
        response.error = request.Error();
        response.body.clear();
        return response;
    }
    response.status = request.Status();
    char* text = nullptr;
    if (curl_easy_getinfo(handle, CURLINFO_CONTENT_TYPE, &text) == CURLE_OK && text) {
        std::string mimeType(text);
        mimeType = mimeType.substr(0, mimeType.find(';'));
        while (!mimeType.empty() && (mimeType.back() == ' ' || mimeType.back() == '\t'))
            mimeType.pop_back();
        response.mimeType = std::move(mimeType);
    }
    return response;
}

} // namespace summit::network
