#include "OwnRequest.h"
#include "NetworkSettings.h"

#include <curl/curl.h>
#include <memory>
#include <mutex>
#if defined(SUMMIT_LINUX_DESKTOP)
#include <unistd.h>
#endif

namespace summit::network {

namespace {

size_t Collect(char* bytes, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<std::string*>(context);
    if (!size || count > (8192 - body.size()) / size) return 0;
    try {
        body.append(bytes, count * size);
    } catch (...) {
        return 0;
    }
    return count * size;
}

} // namespace

std::string CheckProxyTimeZone(const ProxySettings& proxy)
{
    constexpr auto url = "https://vpn-api.proton.me/vpn/v1/location";
    if (!proxy.Manual()) return {};
    for (const auto& host : { proxy.http, proxy.https, proxy.socks })
        if (!host.empty() && !ValidHostPort(host)) return {};
    auto via = ProxyFor(proxy, url);
    if (!via || via->empty()) return {};
    // Resolve the service at the proxy, even if local DNS was selected
    // for ordinary browsing. Ignore any no_proxy environment variable.
    if (via->rfind("socks5://", 0) == 0) via->insert(6, "h");
    std::string body;
    OwnRequest request(url, [&via](CURL* curl, const std::string&, bool& proxied) {
        proxied = true;
        return curl_easy_setopt(curl, CURLOPT_PROXY, via->c_str()) == CURLE_OK && curl_easy_setopt(curl, CURLOPT_NOPROXY, "") == CURLE_OK;
    });
    request.Body(Collect, &body);
    request.TimeLimit(std::chrono::seconds(10));
    if (request.Perform() != CURLE_OK || request.Status() != 200) return {};
    const auto data = nlohmann::json::parse(body, nullptr, false);
    if (!data.is_object() || data.value("Code", nlohmann::json()) != 1000
        || !data.contains("Country") || !data["Country"].is_string()) return {};
    std::optional<ExitCoordinates> point;
    if (data.contains("Lat") && data.contains("Long") && data["Lat"].is_number() && data["Long"].is_number())
        point = ExitCoordinates { data["Lat"].get<double>(), data["Long"].get<double>() };
    return ExitTimeZone(data["Country"].get<std::string>(), point);
}

} // namespace summit::network
