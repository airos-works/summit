#pragma once
// How a request that Summit makes itself leaves: the proxy and the secure DNS
// of a session's pages, as values for libcurl and for the sync helper.
#include "NetworkSettings.h"
#include "SyncTransport.h"

namespace summit::network {

struct RequestRoute {
    // CURLOPT_PROXY: empty for none. A SOCKS proxy looks the names up.
    std::string proxy;
    // What it is told when it asks. RouteFor leaves them empty: the settings
    // have none, the caller may know the person's answer (ProxyServer).
    std::string proxyUser, proxyPassword;
    // CURLOPT_NOPROXY, which libcurl asks again for each redirect.
    std::string noProxy;
    // CURLOPT_DOH_URL for the names that no proxy looks up; empty for the system's DNS.
    std::string dnsURL;
    // CURLOPT_RESOLVE: the DNS server's own name.
    std::string dnsAddresses;
    bool operator==(const RequestRoute&) const = default;
};

// Nobody listens there: what is sent with it fails, and nothing leaves.
inline constexpr const char* kNoRoute = "http://127.0.0.1:9";

// For a request to url, as the engine sends a page's: http and https have a
// proxy each, and SOCKS carries what they do not. With mode "system" there is
// no proxy: the caller has looked for the system's.
RequestRoute RouteFor(const ProxySettings&, const ResolvedDNS&, std::string_view url);

// "host:port" of a route's or the sync helper's proxy, in lower case, as a
// proxy's question for a name and password has it; empty without a proxy.
std::string ProxyServer(std::string_view proxy);

// The same for the sync helper and a storage's hosts.
sync::HelperNetwork HelperNetworkFor(const ProxySettings&, const ResolvedDNS&, const std::vector<std::string>& hosts);

} // namespace summit::network
