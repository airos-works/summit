#include "core/RequestRoute.h"
#include <iostream>

using namespace summit::network;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main()
{
    const std::string page = "https://example.org/a", plain = "HTTP://example.org/a";
    const ResolvedDNS system;
    const ResolvedDNS secure { "secure", "https://dns.example:8443/dns-query", { "192.0.2.1", "2001:db8::1" }, "" };
    ProxySettings proxy;
    Expect(RouteFor(proxy, system, page) == RequestRoute {}, "the system's: no proxy, its DNS");
    proxy.mode = "none";
    proxy.http = "one:1";
    Expect(RouteFor(proxy, system, page) == RequestRoute {}, "none");
    auto route = RouteFor(proxy, secure, page);
    Expect(route.proxy.empty() && route.dnsURL == secure.url && route.dnsAddresses == "dns.example:8443:192.0.2.1,[2001:db8::1]", "secure DNS and its addresses");
    Expect(RouteFor(proxy, { "secure", "https://dns.example/x", {}, "" }, page).dnsAddresses.empty(), "a DNS server without known addresses");
    Expect(RouteFor(proxy, { "secure", "https://dns.example/x", { "192.0.2.1" }, "" }, page).dnsAddresses == "dns.example:443:192.0.2.1", "https' own port");

    proxy.mode = "manual";
    proxy.https = " two:2 ";
    proxy.socks = "three:3";
    proxy.bypass = "localhost, 127.0.0.1, ::1, .a.example;*.b.example, 192.168.0.0/16, d.example:80, *, <local>";
    route = RouteFor(proxy, secure, page);
    Expect(route.proxy == "http://two:2" && route.dnsURL == secure.url, "https has its own proxy");
    Expect(route.noProxy == "localhost,127.0.0.1,::1,a.example,b.example,192.168.0.0/16", "exceptions: " + route.noProxy);
    Expect(RouteFor(proxy, system, plain).proxy == "http://one:1", "http has its own");
    proxy.tls = true;
    Expect(RouteFor(proxy, system, page).proxy == "https://two:2", "reached over TLS");
    proxy.tls = false;
    proxy.https.clear();
    Expect(RouteFor(proxy, system, page).proxy == "socks5h://three:3", "SOCKS for the rest");
    proxy.socksResolves = false;
    Expect(RouteFor(proxy, system, page).proxy == "socks4a://three:3", "SOCKS 4, and the names go to it too");
    proxy.socks.clear();
    Expect(RouteFor(proxy, system, page).proxy.empty() && !RouteFor(proxy, system, plain).proxy.empty(), "an http proxy alone, as the engine uses it");
    ProxySettings bare;
    bare.mode = "manual";
    bare.http = "one";
    bare.https = "[2001:db8::1]";
    Expect(RouteFor(bare, system, plain).proxy == "http://one:80" && RouteFor(bare, system, page).proxy == "http://[2001:db8::1]:80", "a proxy without a port");
    ProxySettings script;
    script.mode = "pac";
    Expect(RouteFor(script, secure, page).proxy == kNoRoute, "no way around a script");

    Expect(ProxyServer("socks5h://Proxy.Example:1080") == "proxy.example:1080" && ProxyServer("http://[2001:DB8::1]:80") == "[2001:db8::1]:80" && ProxyServer("").empty(), "the server of a proxy");

    auto helper = HelperNetworkFor({}, system, { "cloud.example" });
    Expect(helper.refuse.empty() && helper.proxy.empty() && helper.dns.empty() && helper.direct.empty(), "helper: nothing");
    proxy.socks = "three:3";
    proxy.socksResolves = true;
    helper = HelperNetworkFor(proxy, secure, { "192.168.3.4" });
    Expect(helper.proxy == "socks5://three:3" && helper.dns == secure.url && helper.dnsAddresses == secure.bootstrap, "helper: SOCKS and DNS");
    Expect(helper.direct == std::vector<std::string> { "localhost", "127.0.0.1", "::1", "a.example", "b.example", "192.168.3.4" }, "helper: a storage in an exception's network");
    helper = HelperNetworkFor(proxy, secure, { "192.169.3.4", "cloud.example", "2001:db8::5" });
    Expect(helper.direct.size() == 5, "helper: storages outside of it");
    proxy.bypass = "10.0.0.0/0, 10.0.0.0/33, 10.0.0.0/, 10.0.0/8, /8, fd00::/8";
    Expect(HelperNetworkFor(proxy, system, { "1.2.3.4" }).direct == std::vector<std::string> { "1.2.3.4" }, "helper: only a network of everything");
    proxy.https = "two:2";
    Expect(HelperNetworkFor(proxy, system, {}).proxy == "http://two:2", "helper: the https proxy");
    proxy.https.clear();
    proxy.socksResolves = false;
    Expect(!HelperNetworkFor(proxy, system, {}).refuse.empty() && !HelperNetworkFor(script, system, {}).refuse.empty(), "helper: refuses SOCKS 4 and scripts");

    if (failures) return 1;
    std::cout << "request route tests passed\n";
    return 0;
}
