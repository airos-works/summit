#include "core/ExtensionProxyStart.h"
#include "core/NetworkSettings.h"
#include "core/WebAppIcon.h"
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
    int used = 0;
    SetCurlHook([](void* value, const char*) { ++*static_cast<int*>(value); });
    Expect(ApplyToUpdateCurl(&used, "https://example.org/") && used == 1, "default route for updates");
    SetUpdateCurlHook([](void*) { return false; });
    Expect(!ApplyToUpdateCurl(&used, "https://example.org/") && used == 1, "no fallback when Tor is unavailable");
    ApplyToCurl(&used, "https://example.org/");
    Expect(used == 2, "other requests keep the profile route");
    SetUpdateCurlHook([](void*) { return true; });
    Expect(ApplyToUpdateCurl(&used, "https://example.org/") && used == 2, "separate update route");
    SetUpdateCurlHook(nullptr);
    SetCurlHook(nullptr);

    Expect(ExitTimeZone(" NL ") == "Europe/Amsterdam", "VPN country");
    Expect(ExitTimeZone("au") == "Australia/Sydney", "country default without coordinates");
    Expect(ExitTimeZone("au", ExitCoordinates { -31.95, 115.86 }) == "Australia/Perth", "Western Australia");
    Expect(ExitTimeZone("US", ExitCoordinates { 33.45, -112.08 }) == "America/Phoenix", "Arizona");
    Expect(ExitTimeZone("US", ExitCoordinates { 47.61, -122.33 }) == "America/Los_Angeles", "Pacific US");
    Expect(ExitTimeZone("CA", ExitCoordinates { 49.28, -123.12 }) == "America/Vancouver", "same country only");
    Expect(ExitTimeZone("US", ExitCoordinates { 1000, 0 }) == "America/New_York", "ignore invalid coordinates");
    Expect(ExitTimeZone("").empty() && ExitTimeZone("XX").empty(), "unknown exit leaves no override");
    Expect(VpnTimeZone("US", "Seattle") == "America/Los_Angeles" && VpnTimeZone("us", "dallas") == "America/Chicago", "city names");
    Expect(VpnTimeZone("CA", "CALGARY") == "America/Edmonton" && VpnTimeZone("au", "Perth") == "Australia/Perth", "city zones");
    Expect(VpnTimeZone("US", "Unknown") == "America/New_York" && VpnTimeZone("XX", "Seattle").empty(), "city fallback");
    Expect(ProtonServerTimeZone("US-CA#42") == "America/Los_Angeles" && ProtonServerTimeZone("US-AZ#1") == "America/Phoenix", "US regions");
    Expect(ProtonServerTimeZone("CH-NL#2") == "Europe/Amsterdam" && ProtonServerTimeZone("unrecognized").empty(), "Secure Core and unknown");
    Expect(ProxyTimeZone(" ID ") == "Asia/Jakarta" && ProxyTimeZone("America/Denver") == "America/Denver"
        && ProxyTimeZone("Etc/Missing").empty(), "proxy country or zone");

    const auto servers = NameServers("# comment\nnameserver 1.1.1.1\nnameserver   9.9.9.9 # quad9\nsearch lan\nnameserver 2606:4700:4700::1111\n");
    Expect(servers == std::vector<std::string>({ "1.1.1.1", "9.9.9.9", "2606:4700:4700::1111" }), "name servers");

    SecureDNSSettings automatic;
    auto resolved = ResolveSecureDNS(automatic, { "1.1.1.1" });
    Expect(resolved.mode == "automatic" && resolved.url == "https://cloudflare-dns.com/dns-query" && !resolved.bootstrap.empty(),
        "automatic: Cloudflare from the system's name server");
    resolved = ResolveSecureDNS(automatic, { "192.168.1.1" });
    Expect(resolved.mode == "system" && resolved.url.empty(), "automatic: unknown name server stays on the system");
    resolved = ResolveSecureDNS(automatic, { "192.168.1.1", "9.9.9.9" });
    Expect(resolved.mode == "automatic" && resolved.url == "https://dns.quad9.net/dns-query", "automatic: any listed server");

    SecureDNSSettings chosen { "provider", "mullvad", "", "" };
    resolved = ResolveSecureDNS(chosen, {});
    Expect(resolved.mode == "secure" && resolved.url == "https://dns.mullvad.net/dns-query", "chosen provider: no fallback");
    SecureDNSSettings nextdns { "provider", "nextdns", "abc123", "" };
    Expect(ResolveSecureDNS(nextdns, {}).url == "https://dns.nextdns.io/abc123", "NextDNS with its ID");
    nextdns.nextDNSId = "bad id";
    Expect(ResolveSecureDNS(nextdns, {}).mode == "system", "NextDNS without a usable ID");
    SecureDNSSettings custom { "custom", "", "", "https://doh.example.net/dns-query" };
    Expect(ResolveSecureDNS(custom, {}).mode == "secure", "custom URL");
    custom.customURL = "http://doh.example.net/";
    Expect(ResolveSecureDNS(custom, {}).mode == "system", "custom URL must be https");
    Expect(ResolveSecureDNS({ "off", "cloudflare", "", "" }, { "1.1.1.1" }).mode == "system", "off");

    {
        auto inherit = PrivateProxy("  ");
        auto http = PrivateProxy(" http://proxy.example:3128/ ");
        auto socks = PrivateProxy("socks5://[::1]:1080");
        Expect(inherit && !inherit->Manual(), "blank private proxy follows the profile");
        Expect(http && http->http == http->https && http->http == "proxy.example:3128" && http->bypass.empty(), "private HTTP server carries both schemes");
        Expect(socks && socks->socksResolves && socks->bypass.empty() && PrivateProxyAddress(*socks) == "socks5://[::1]:1080", "private SOCKS server also looks up names");
        for (auto bad : { "socks5://", "file:///tmp/pac", "http://user@host", "server:", "bad:70000", "bad/name" })
            Expect(!PrivateProxy(bad), "a malformed private proxy is refused");
    }
    Expect(ValidHostPort("proxy.example:3128") && ValidHostPort("10.0.0.1") && ValidHostPort("[::1]:1080"), "host:port");
    Expect(!ValidHostPort("") && !ValidHostPort("a b:1") && !ValidHostPort("x:99999") && !ValidHostPort("::1:80"), "bad host:port");

    ProxySettings proxy;
    Expect(!ProxyFor(proxy, "https://a.example/"), "system proxy: libcurl's default");
    proxy.mode = "none";
    Expect(ProxyFor(proxy, "https://a.example/") == std::optional<std::string>(""), "no proxy");
    proxy = { .mode = "manual", .socks = "127.0.0.1:9050", .bypass = "localhost, .lan" };
    Expect(ProxyFor(proxy, "https://a.example/") == std::optional<std::string>("socks5h://127.0.0.1:9050"), "SOCKS carries https");
    Expect(ProxyFor(proxy, "http://a.example/") == std::optional<std::string>("socks5h://127.0.0.1:9050"), "SOCKS carries http");
    Expect(ProxyFor(proxy, "http://nas.lan/") == std::optional<std::string>(""), "bypassed domain");
    Expect(ProxyFor(proxy, "http://localhost:8080/") == std::optional<std::string>(""), "localhost direct");
    proxy.socksResolves = false;
    Expect(ProxyFor(proxy, "https://a.example/") == std::optional<std::string>("socks5://127.0.0.1:9050"), "local DNS");
    proxy = { .mode = "manual", .http = "proxy.example:3128", .bypass = "" };
    Expect(ProxyFor(proxy, "https://a.example/") == std::optional<std::string>("http://proxy.example:3128"), "HTTP proxy for https");
    Expect(ProxyToOfferForHttps(proxy) == "proxy.example:3128", "the HTTP proxy is offered for https");
    Expect(proxy.https.empty(), "and not taken by itself");
    proxy.mode = "none";
    Expect(ProxyToOfferForHttps(proxy).empty(), "nothing to say while the fields are not used");
    proxy.mode = "system";
    Expect(ProxyToOfferForHttps(proxy).empty(), "nor with the system's settings");
    proxy.mode = "manual";
    proxy.socks = "127.0.0.1:9050";
    Expect(ProxyToOfferForHttps(proxy).empty(), "SOCKS carries https already");
    proxy.socks = " ";
    Expect(!ProxyToOfferForHttps(proxy).empty(), "a blank is no proxy");
    proxy.socks.clear();
    Expect(ProxyToOfferForHttps({ .mode = "manual", .https = "secure.example:8443" }).empty(), "only HTTPS filled");
    Expect(ProxyToOfferForHttps({ .mode = "manual" }).empty(), "nothing filled");
    proxy.https = "secure.example:8443";
    Expect(ProxyToOfferForHttps(proxy).empty(), "https has its own");
    Expect(ProxyFor(proxy, "https://a.example/") == std::optional<std::string>("http://secure.example:8443"), "HTTPS proxy");

    NetworkChoices choices;
    choices.proxy = { .mode = "manual", .socks = "127.0.0.1:1080", .bypass = "localhost" };
    choices.proxy.exitLocation = "Australia/Perth";
    const auto json = nlohmann::json::parse(EngineSettingsJSON(choices, { "1.1.1.1" }, false));
    Expect(json["proxy"]["mode"] == "manual" && json["proxy"]["socks"] == "127.0.0.1:1080" && json["gpc"] == true
        && json["partition"] == true && json["dns"]["mode"] == "automatic", "engine JSON");
    choices.gpc = false;
    Expect(nlohmann::json::parse(EngineSettingsJSON(choices, {}, true))["gpc"] == true, "private sessions always send GPC");
    Expect(nlohmann::json::parse(EngineSettingsJSON(choices, {}, false))["gpc"] == false, "GPC off");
    Expect(nlohmann::json::parse(EngineSettingsJSON(choices, {}, false, true)).value("processDefault", false), "the profile's session is the process default");
    Expect(!nlohmann::json::parse(EngineSettingsJSON(choices, {}, true, true)).contains("processDefault"), "a private session never is");
    Expect(!nlohmann::json::parse(EngineSettingsJSON(choices, {}, false)).contains("processDefault"), "a container's is not");

    choices.proxy.withoutScript = "http://intranet.example/proxy.pac";
    const auto round = FromJSON(ToJSON(choices));
    Expect(round == choices, "profile round trip");
    Expect(FromJSON(nlohmann::json::parse(R"({"proxy":{"mode":"weird"},"secureDNS":{"mode":"x"}})")) == NetworkChoices(),
        "unknown modes fall back to defaults");

    // Extensions' proxy.settings values.
    auto chrome = ProxyFromExtension(nlohmann::json::parse(R"({"mode":"fixed_servers","rules":{"singleProxy":{"scheme":"socks5","host":"127.0.0.1","port":9050},"bypassList":["<local>","*.lan"]}})"));
    Expect(chrome && chrome->mode == "manual" && chrome->socks == "127.0.0.1:9050" && chrome->http.empty() && chrome->socksResolves
        && chrome->bypass == "localhost, *.lan", "Chrome single SOCKS proxy");
    chrome = ProxyFromExtension(nlohmann::json::parse(R"({"mode":"fixed_servers","rules":{"proxyForHttps":{"host":"s.example","port":8443},"fallbackProxy":{"host":"f.example"}}})"));
    Expect(chrome && chrome->https == "s.example:8443" && chrome->http == "f.example:80", "Chrome per-scheme with fallback");
    Expect(chrome && !chrome->tls, "plain HTTP proxies");
    // Proton VPN's extension (#333): an HTTPS proxy, reached over TLS.
    chrome = ProxyFromExtension(nlohmann::json::parse(R"({"mode":"fixed_servers","rules":{"singleProxy":{"scheme":"https","host":"node-nl-42.protonvpn.net","port":4443},"bypassList":["127.0.0.1","localhost","*.proton.me"]}})"));
    Expect(chrome && chrome->tls && chrome->http == "node-nl-42.protonvpn.net:4443" && chrome->https == chrome->http,
        "Chrome HTTPS proxy");
    Expect(chrome && ProxyFor(*chrome, "https://example.com/") == std::optional<std::string>("https://node-nl-42.protonvpn.net:4443"),
        "an HTTPS proxy is reached over TLS");
    Expect(chrome && ProxyFor(*chrome, "https://account.proton.me/") == std::optional<std::string>(""), "Proton's bypass list");
    if (chrome) {
        NetworkChoices tlsChoices;
        tlsChoices.proxy = *chrome;
        const auto engine = nlohmann::json::parse(EngineSettingsJSON(tlsChoices, { }, false));
        Expect(engine["proxy"].value("tls", false), "the engine is told the proxy takes TLS");
        Expect(FromJSON(ToJSON(tlsChoices)).proxy.tls, "TLS proxy round trip");
    }
    Expect(ProxyFromExtension(nlohmann::json::parse(R"({"mode":"direct"})"))->mode == "none", "Chrome direct");
    Expect(!ProxyFromExtension(nlohmann::json::parse(R"({"mode":"system"})")) && !ProxyFromExtension(nlohmann::json::parse(R"({"proxyType":"system"})"))
        && !ProxyFromExtension(nlohmann::json::parse(R"({"mode":"system","proxyType":"system"})")), "an extension's \"system\" leaves Preferences' proxy in force");
    chrome = ProxyFromExtension(nlohmann::json::parse(R"({"mode":"pac_script","pacScript":{"url":"http://x/p.pac"}})"));
    Expect(chrome && chrome->mode == "pac" && chrome->pacURL == "http://x/p.pac", "Chrome PAC URL");
    auto firefox = ProxyFromExtension(nlohmann::json::parse(R"({"proxyType":"manual","http":"http://proxy.example:3128","httpProxyAll":true,"passthrough":"localhost, .lan"})"));
    Expect(firefox && firefox->http == "proxy.example:3128" && firefox->https == "proxy.example:3128" && firefox->bypass == "localhost, .lan",
        "Firefox manual with httpProxyAll");
    firefox = ProxyFromExtension(nlohmann::json::parse(R"({"proxyType":"manual","socks":"10.0.0.1:1080","socksVersion":4})"));
    Expect(firefox && firefox->socks == "10.0.0.1:1080" && !firefox->socksResolves, "Firefox SOCKS4 resolves locally");
    firefox = ProxyFromExtension(nlohmann::json::parse(R"({"proxyType":"autoConfig","autoConfigUrl":"http://x/p.pac"})"));
    Expect(firefox && firefox->mode == "pac" && firefox->pacURL == "http://x/p.pac", "Firefox PAC URL");
    Expect(!ProxyFromExtension(nlohmann::json::parse(R"({"proxyType":"manual"})")), "manual without servers");

    auto windows = ProxyFromWindows("proxy.example:8080", "*.corp.example;intranet;10.*;192.168.*;<local>");
    Expect(windows.Manual() && windows.http == "proxy.example:8080" && windows.https == "proxy.example:8080" && windows.socks.empty(), "Windows' one proxy");
    Expect(windows.bypass == "localhost, 127.0.0.1, ::1, .corp.example, intranet, 10.0.0.0/8, 192.168.0.0/16", "Windows' exceptions");
    windows = ProxyFromWindows("http=a.example:3128;https=b.example:3129;ftp=c.example:21;socks=d.example", "");
    Expect(windows.http == "a.example:3128" && windows.https == "b.example:3129" && windows.socks == "d.example:1080", "Windows' proxies by scheme");
    Expect(ProxyFromWindows("http://proxy.example/", "").https == "proxy.example:80", "Windows' proxy with a scheme and no port");
    Expect(ProxyFromWindows("socks5://127.0.0.1:9050", "").socks == "127.0.0.1:9050", "Windows' SOCKS proxy");
    Expect(ProxyFromWindows("", "*.x").mode == "none" && ProxyFromWindows("bad/host:1", "").mode == "none", "Windows without a usable proxy");

    Expect(std::string(RedirectProtocols("HTTPS://a.example/")) == "https" && std::string(RedirectProtocols("http://a.example/")) == "http,https",
        "https stays https");
    for (const char* address : {"127.0.0.1", "10.1.2.3", "192.168.1.1", "172.16.0.1", "172.31.255.255", "169.254.1.1", "100.64.0.1", "0.0.0.0",
             "224.0.0.1", "::1", "::", "fe80::1%eth0", "fd12::1", "ff02::1", "::ffff:192.168.1.1", "1.2.3", "x"})
        Expect(IsLocalAddress(address), address);
    for (const char* address : {"93.184.215.14", "172.15.0.1", "172.32.0.1", "100.63.0.1", "100.128.0.1", "11.0.0.1", "2606:4700::1111", "::ffff:8.8.8.8"})
        Expect(!IsLocalAddress(address), address);
    using summit::MayFetchForPage;
    const std::string page = "https://site.example/app/";
    Expect(MayFetchForPage(page, "https://cdn.example/i.png", "93.184.215.14") && MayFetchForPage(page, "https://cdn.example/i.png", ""), "a public icon");
    Expect(!MayFetchForPage(page, "https://cdn.example/i.png", "192.168.1.1"), "a public name that leads to the local network");
    for (const char* url : {"http://192.168.1.1/i.png", "http://localhost:8080/i.png", "http://router/i.png", "http://nas.local/i.png", "http://[::1]/i.png",
             "http://0x7f.1/i.png", "http://2130706433/i.png"})
        Expect(!MayFetchForPage(page, url, "") && MayFetchForPage("http://192.168.1.5:3000/", url, "192.168.1.1"), url);
    Expect(MayFetchForPage(page, "https://site.example/i.png", "10.0.0.5"), "the page's own host");

    Expect(CurlProxy("direct://") == "" && !CurlProxy("") && !CurlProxy("host:1") && !CurlProxy("http://") && !CurlProxy("quic://p.example:1"),
        "no proxy, and proxies that cannot be used");
    Expect(CurlProxy("http://name:pass%20word@p.example:3128/") == "http://name:pass%20word@p.example:3128" && CurlProxy("HTTPS://p.example:443") == "https://p.example:443",
        "HTTP proxies");
    Expect(CurlProxy("socks://p.example:1080") == "socks5h://p.example:1080" && CurlProxy("socks5://[::1]:1080") == "socks5h://[::1]:1080"
            && CurlProxy("socks4://p.example:1080") == "socks4a://p.example:1080", "SOCKS proxies look the names up");
    ResolvedDNS dns;
    dns.url = "https://dns.quad9.net/dns-query";
    Expect(CurlResolveEntry(dns).empty(), "no known addresses");
    dns.bootstrap = { "9.9.9.9", "2620:fe::fe" };
    Expect(CurlResolveEntry(dns) == "dns.quad9.net:443:9.9.9.9,[2620:fe::fe]", "a provider's known addresses");
    dns.url = "https://dns.example:8443/q";
    Expect(CurlResolveEntry(dns) == "dns.example:8443:9.9.9.9,[2620:fe::fe]", "a provider's port");

    {
        using State = SavedExtensionProxy::State;
        const auto state = nlohmann::json::parse(R"({"PermissionGrants":{"version":1,"permissions":{"proxy":0}},"ProxySettings":{"value":{"mode":"direct"}}})");
        Expect(SavedProxyValue(state).value("mode", "") == "direct", "the saved value");
        auto without = state;
        without["PermissionGrants"]["permissions"] = nlohmann::json::object();
        Expect(SavedProxyValue(without).is_null() && SavedProxyValue(nlohmann::json(3)).is_null() && SavedProxyValue({}).is_null(), "no permission, no value");
        const auto value = SavedProxyValue(state);
        std::vector<SavedExtensionProxy> all { { "Old", 1, true, true, State::Waiting, value }, { "New", 2, true, false, State::Waiting, value } };
        auto name = [&](bool privateSession, const char* running) {
            const auto* saved = SavedProxyInForce(all, privateSession, running);
            return saved ? saved->name : std::string();
        };
        Expect(name(false, "") == "New" && name(true, "") == "Old", "the newest one, and in private windows the newest allowed there");
        all[0].state = State::Running;
        Expect(name(false, "Old") == "New" && name(true, "Old").empty(), "an older one that runs does not replace it");
        all[1].state = State::Failed;
        Expect(name(false, "Old") == "New", "nor when the newer one cannot be loaded");
        all[1].state = State::Running;
        Expect(name(false, "New").empty() && name(false, "").empty(), "one that runs speaks for itself, also when it cleared its proxy");
        all[0].state = State::Waiting;
        Expect(name(false, "New").empty() && name(false, "") == "Old", "an older one counts when the newer has none");
        all[0].enabled = false;
        Expect(name(false, "").empty() && name(true, "").empty(), "one that was turned off does not");
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "network settings: all passed\n";
    return 0;
}
