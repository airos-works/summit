#include "RequestRoute.h"

#include "Address.h"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace summit::network {

namespace {

// The exceptions as libcurl and Go read them: a name stands for what is under
// it too, without "*." or ".". What they cannot read is left out, so that it
// goes through the proxy.
std::vector<std::string> Exceptions(const std::string& bypass)
{
    std::vector<std::string> result;
    for (size_t at = 0; at < bypass.size();) {
        const auto end = std::min(bypass.find_first_of(",;", at), bypass.size());
        auto entry = Trim(std::string_view(bypass).substr(at, end - at));
        at = end + 1;
        if (entry.starts_with("*.")) entry.erase(0, 2);
        else if (entry.starts_with(".")) entry.erase(0, 1);
        const auto colons = std::count(entry.begin(), entry.end(), ':');
        if (entry.empty() || entry.find_first_of("* \t<>[]@") != entry.npos || colons == 1) continue;
        result.push_back(std::move(entry));
    }
    return result;
}

// Always with a port: libcurl has another default than a scheme's own.
std::string WithPort(const char* scheme, std::string server, const char* port)
{
    const auto end = server.rfind(']');
    if (server.find(':', end == server.npos ? 0 : end) == server.npos) server += port;
    return scheme + server;
}

std::string ProxyOf(const ProxySettings& proxy, bool secure)
{
    if (!proxy.Manual()) return {};
    if (auto server = Trim(secure ? proxy.https : proxy.http); !server.empty())
        return proxy.tls ? WithPort("https://", std::move(server), ":443") : WithPort("http://", std::move(server), ":80");
    auto socks = Trim(proxy.socks);
    if (socks.empty()) return {};
    return WithPort(proxy.socksResolves ? "socks5h://" : "socks4a://", std::move(socks), ":1080");
}

std::optional<uint32_t> IPv4(std::string_view text)
{
    uint32_t address = 0;
    for (int i = 0; i < 4; ++i) {
        const auto dot = text.find('.');
        const auto part = text.substr(0, dot);
        unsigned value = 0;
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value);
        if (error != std::errc() || end != part.data() + part.size() || value > 255 || (dot == text.npos) != (i == 3)) return std::nullopt;
        address = address << 8 | value;
        text = dot == text.npos ? std::string_view() : text.substr(dot + 1);
    }
    return address;
}

// "192.168.0.0/16". Networks of IPv6 are not understood.
bool InNetwork(const std::string& network, const std::string& host)
{
    const auto slash = network.find('/');
    const auto start = IPv4(std::string_view(network).substr(0, slash)), address = IPv4(host);
    unsigned bits = 0;
    const auto* last = network.data() + network.size();
    const auto [end, error] = std::from_chars(network.data() + slash + 1, last, bits);
    if (!start || !address || error != std::errc() || end != last || bits > 32) return false;
    return !bits || !((*start ^ *address) >> (32 - bits));
}

} // namespace

RequestRoute RouteFor(const ProxySettings& proxy, const ResolvedDNS& dns, std::string_view url)
{
    RequestRoute route;
    // A script is the engine's to run.
    if (proxy.mode == "pac") {
        route.proxy = kNoRoute;
        return route;
    }
    std::string scheme(url.substr(0, 6));
    std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    route.proxy = ProxyOf(proxy, scheme == "https:");
    if (!route.proxy.empty())
        for (const auto& entry : Exceptions(proxy.bypass)) route.noProxy += (route.noProxy.empty() ? "" : ",") + entry;
    if (dns.mode == "system" || dns.url.rfind("https://", 0) != 0) return route;
    route.dnsURL = dns.url;
    if (dns.bootstrap.empty()) return route;
    std::string host = dns.url.substr(8), port = "443";
    host.erase(std::min(host.find_first_of("/?#"), host.size()));
    if (const auto colon = host.rfind(':'); colon != host.npos && host.find(']', colon) == host.npos) {
        port = host.substr(colon + 1);
        host.erase(colon);
    }
    route.dnsAddresses = host + ":" + port + ":";
    for (size_t i = 0; i < dns.bootstrap.size(); ++i) {
        const auto& address = dns.bootstrap[i];
        if (i) route.dnsAddresses += ',';
        route.dnsAddresses += address.find(':') != address.npos ? "[" + address + "]" : address;
    }
    return route;
}

std::string ProxyServer(std::string_view proxy)
{
    const auto start = proxy.find("://");
    std::string server(start == proxy.npos ? std::string_view() : proxy.substr(start + 3));
    std::transform(server.begin(), server.end(), server.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return server;
}

sync::HelperNetwork HelperNetworkFor(const ProxySettings& proxy, const ResolvedDNS& dns, const std::vector<std::string>& hosts)
{
    sync::HelperNetwork network;
    // The storages are all https.
    network.proxy = ProxyOf(proxy, true);
    if (proxy.mode == "pac") {
        network.refuse = "Sync can’t follow a proxy script. Choose another proxy to sync.";
        return network;
    }
    if (network.proxy.starts_with("socks4a:")) {
        network.refuse = "Sync can’t use a SOCKS 4 proxy. Choose another proxy to sync.";
        return network;
    }
    if (network.proxy.starts_with("socks5h:")) network.proxy.erase(6, 1);
    if (!network.proxy.empty())
        for (auto& entry : Exceptions(proxy.bypass)) {
            if (entry.find('/') == entry.npos) network.direct.push_back(std::move(entry));
            else
                for (const auto& host : hosts)
                    if (InNetwork(entry, host)) network.direct.push_back(host);
        }
    if (dns.mode != "system" && !dns.url.empty()) {
        network.dns = dns.url;
        network.dnsAddresses = dns.bootstrap;
    }
    return network;
}

} // namespace summit::network
