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
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl || curl_easy_setopt(curl.get(), CURLOPT_PROXY, via->c_str()) != CURLE_OK
        || curl_easy_setopt(curl.get(), CURLOPT_NOPROXY, "") != CURLE_OK) return {};
    curl_easy_setopt(curl.get(), CURLOPT_URL, url);
    curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, kBackgroundUserAgent);
    curl_easy_setopt(curl.get(), CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
#if defined(SUMMIT_LINUX_DESKTOP)
    // As in ExtensionStoreDownload, the Linux build links libcurl
    // without a default bundle path. Use the distribution's roots.
    for (auto* bundle : { "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
             "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem" }) {
        if (access(bundle, R_OK) == 0) {
            curl_easy_setopt(curl.get(), CURLOPT_CAINFO, bundle);
            break;
        }
    }
#endif
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, Collect);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body);
    long status = 0;
    if (curl_easy_perform(curl.get()) != CURLE_OK || curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status) != CURLE_OK
        || status != 200) return {};
    const auto data = nlohmann::json::parse(body, nullptr, false);
    if (!data.is_object() || data.value("Code", nlohmann::json()) != 1000
        || !data.contains("Country") || !data["Country"].is_string()) return {};
    std::optional<ExitCoordinates> point;
    if (data.contains("Lat") && data.contains("Long") && data["Lat"].is_number() && data["Long"].is_number())
        point = ExitCoordinates { data["Lat"].get<double>(), data["Long"].get<double>() };
    return ExitTimeZone(data["Country"].get<std::string>(), point);
}

} // namespace summit::network
