#include "NetworkSettings.h"
#include "LinkPrivacy.h"
#include "OwnConnections.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cmath>
#include <sstream>

namespace summit::network {

namespace {

std::string Trim(std::string_view text)
{
    size_t start = 0, end = text.size();
    while (start < end && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return std::string(text.substr(start, end - start));
}

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string HostOf(std::string_view url)
{
    const size_t colon = url.find("://");
    if (colon == std::string_view::npos) return {};
    std::string_view rest = url.substr(colon + 3);
    rest = rest.substr(0, rest.find_first_of("/?#"));
    if (const size_t at = rest.rfind('@'); at != std::string_view::npos) rest = rest.substr(at + 1);
    if (!rest.empty() && rest.front() == '[') return Lower(std::string(rest.substr(0, rest.find(']') + 1)));
    return Lower(std::string(rest.substr(0, rest.find(':'))));
}

bool Bypasses(const ProxySettings& proxy, std::string_view url)
{
    const std::string host = HostOf(url);
    if (host.empty() || host == "localhost" || host == "127.0.0.1" || host == "[::1]") return true;
    std::stringstream list(proxy.bypass);
    std::string entry;
    while (std::getline(list, entry, ',')) {
        entry = Lower(Trim(entry));
        if (entry.empty()) continue;
        if (entry == "*") return true;
        if (entry.rfind("*.", 0) == 0) entry.erase(0, 1);
        if (entry.front() == '.') {
            if (host == entry.substr(1) || (host.size() > entry.size() && host.compare(host.size() - entry.size(), entry.size(), entry) == 0))
                return true;
        } else if (host == entry || (host.size() > entry.size() + 1 && host.compare(host.size() - entry.size(), entry.size(), entry) == 0
                       && host[host.size() - entry.size() - 1] == '.'))
            return true;
    }
    return false;
}

} // namespace

const std::vector<SecureDNSProvider>& SecureDNSProviders()
{
    static const std::vector<SecureDNSProvider> providers {
        { "cloudflare", "Cloudflare (1.1.1.1)", "https://cloudflare-dns.com/dns-query",
            { "1.1.1.1", "1.0.0.1", "2606:4700:4700::1111", "2606:4700:4700::1001" } },
        { "cloudflare-security", "Cloudflare, malware blocking (1.1.1.2)", "https://security.cloudflare-dns.com/dns-query",
            { "1.1.1.2", "1.0.0.2", "2606:4700:4700::1112", "2606:4700:4700::1002" } },
        { "quad9", "Quad9 (9.9.9.9)", "https://dns.quad9.net/dns-query",
            { "9.9.9.9", "149.112.112.112", "2620:fe::fe", "2620:fe::9" } },
        { "mullvad", "Mullvad (194.242.2.2)", "https://dns.mullvad.net/dns-query",
            { "194.242.2.2", "2a07:e340::2" } },
        { "google", "Google Public DNS (8.8.8.8)", "https://dns.google/dns-query",
            { "8.8.8.8", "8.8.4.4", "2001:4860:4860::8888", "2001:4860:4860::8844" } },
        { "nextdns", "NextDNS", "https://dns.nextdns.io/{id}", { "45.90.28.0", "45.90.30.0" } },
    };
    return providers;
}

const SecureDNSProvider* FindSecureDNSProvider(std::string_view id)
{
    for (const auto& provider : SecureDNSProviders())
        if (provider.id == id) return &provider;
    return nullptr;
}

std::vector<std::string> NameServers(std::string_view resolvConf)
{
    std::vector<std::string> servers;
    std::stringstream lines { std::string(resolvConf) };
    std::string line;
    while (std::getline(lines, line)) {
        line = Trim(line);
        if (line.rfind("nameserver", 0) != 0) continue;
        std::string address = Trim(std::string_view(line).substr(10));
        if (const size_t space = address.find_first_of(" \t#"); space != std::string::npos) address.erase(space);
        if (!address.empty()) servers.push_back(Lower(address));
    }
    return servers;
}

bool ValidDoHURL(std::string_view text)
{
    if (text.rfind("https://", 0) != 0 || text.find_first_of(" \t\r\n") != std::string_view::npos) return false;
    const std::string host = HostOf(text);
    return !host.empty() && host.find('.') != std::string::npos;
}

std::optional<ProxySettings> PrivateProxy(std::string_view server)
{
    ProxySettings result;
    auto address = Trim(server);
    if (address.empty()) return result;
    bool socks = false;
    for (std::string_view scheme : { "socks5h://", "socks5://", "http://" }) {
        if (!address.starts_with(scheme)) continue;
        socks = scheme.starts_with("socks");
        address.erase(0, scheme.size());
        break;
    }
    if (address.ends_with('/')) address.pop_back();
    if (!ValidHostPort(address) || address.ends_with(':') || address.size() >= 4096
        || address.find_first_of("@?#\\") != std::string::npos
        || std::any_of(address.begin(), address.end(), [](unsigned char c) { return c <= ' ' || c == 127; }))
        return std::nullopt;
    result.mode = "manual";
    result.bypass.clear();
    if (socks) result.socks = address;
    else result.http = result.https = address;
    return result;
}

std::string PrivateProxyAddress(const ProxySettings& proxy)
{
    if (!proxy.Manual()) return {};
    if (!proxy.socks.empty()) return "socks5://" + proxy.socks;
    return proxy.https.empty() ? proxy.http : proxy.https;
}

bool ValidHostPort(std::string_view text)
{
    const std::string value = Trim(text);
    if (value.empty() || value.find_first_of(" /\t") != std::string::npos) return false;
    std::string host = value, port;
    if (value.front() == '[') {
        const size_t close = value.find(']');
        if (close == std::string::npos) return false;
        host = value.substr(1, close - 1);
        if (close + 1 < value.size()) {
            if (value[close + 1] != ':') return false;
            port = value.substr(close + 2);
        }
    } else if (const size_t colon = value.rfind(':'); colon != std::string::npos) {
        if (value.find(':') != colon) return false; // a bare IPv6 address needs brackets
        host = value.substr(0, colon);
        port = value.substr(colon + 1);
    }
    if (host.empty()) return false;
    if (!port.empty()) {
        if (port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos) return false;
        const int number = std::stoi(port);
        if (number < 1 || number > 65535) return false;
    }
    return true;
}

ResolvedDNS ResolveSecureDNS(const SecureDNSSettings& settings, const std::vector<std::string>& systemNameServers)
{
    ResolvedDNS resolved;
    if (settings.mode == "automatic") {
        // As Chromium's automatic mode: the provider the system already uses,
        // over HTTPS instead of in clear text.
        for (const auto& server : systemNameServers)
            for (const auto& provider : SecureDNSProviders()) {
                if (provider.id == "nextdns") continue;
                if (std::find(provider.addresses.begin(), provider.addresses.end(), server) == provider.addresses.end()) continue;
                resolved.mode = "automatic";
                resolved.url = provider.url;
                resolved.bootstrap = provider.addresses;
                resolved.description = provider.name + ", the system's name server, over HTTPS";
                return resolved;
            }
        resolved.description = systemNameServers.empty() ? "The system's resolver" : "The system's resolver ("
            + systemNameServers.front() + " offers no DNS over HTTPS Summit knows)";
        return resolved;
    }
    if (settings.mode == "provider") {
        const auto* provider = FindSecureDNSProvider(settings.provider);
        if (!provider) return resolved;
        std::string url = provider->url;
        if (const size_t slot = url.find("{id}"); slot != std::string::npos) {
            std::string id = Trim(settings.nextDNSId);
            if (id.empty() || id.find_first_not_of("abcdefABCDEF0123456789") != std::string::npos) {
                resolved.description = "NextDNS needs its configuration ID";
                return resolved;
            }
            url.replace(slot, 4, id);
        }
        resolved.mode = "secure";
        resolved.url = url;
        resolved.bootstrap = provider->addresses;
        resolved.description = provider->name;
        return resolved;
    }
    if (settings.mode == "custom" && ValidDoHURL(settings.customURL)) {
        resolved.mode = "secure";
        resolved.url = Trim(settings.customURL);
        resolved.description = HostOf(resolved.url);
        return resolved;
    }
    resolved.description = "The system's resolver";
    return resolved;
}

std::optional<std::string> ProxyFor(const ProxySettings& proxy, std::string_view url)
{
    if (proxy.mode == "system" || proxy.mode == "pac") return std::nullopt;
    if (proxy.mode != "manual" || !proxy.Manual() || Bypasses(proxy, url)) return std::string();
    const bool secure = url.rfind("https:", 0) == 0 || url.rfind("wss:", 0) == 0;
    const std::string socks = (proxy.socksResolves ? "socks5h://" : "socks5://") + Trim(proxy.socks);
    if (!proxy.socks.empty() && (proxy.http.empty() || (secure && proxy.https.empty()))) return socks;
    const std::string scheme = proxy.tls ? "https://" : "http://";
    if (secure && !proxy.https.empty()) return scheme + Trim(proxy.https);
    if (!proxy.http.empty()) return scheme + Trim(proxy.http);
    if (!proxy.socks.empty()) return socks;
    return std::string();
}

std::string ProxyToOfferForHttps(const ProxySettings& proxy)
{
    return proxy.mode == "manual" && Trim(proxy.https).empty() && Trim(proxy.socks).empty() ? Trim(proxy.http) : std::string();
}

std::optional<std::string> CurlProxy(std::string_view address)
{
    const size_t slashes = address.find("://");
    if (slashes == std::string_view::npos) return std::nullopt;
    const std::string scheme = Lower(std::string(address.substr(0, slashes)));
    if (scheme == "direct") return std::string();
    std::string server(address.substr(slashes + 3));
    if (const size_t end = server.find_first_of("/?#"); end != std::string::npos) server.erase(end);
    if (server.empty() || server.find_first_of(" \t\r\n") != std::string::npos) return std::nullopt;
    if (scheme == "http" || scheme == "https") return scheme + "://" + server;
    if (scheme == "socks" || scheme == "socks5" || scheme == "socks5h") return "socks5h://" + server;
    if (scheme == "socks4" || scheme == "socks4a") return "socks4a://" + server;
    return std::nullopt;
}

std::string CurlResolveEntry(const ResolvedDNS& dns)
{
    if (dns.bootstrap.empty() || dns.url.rfind("https://", 0) != 0) return std::string();
    std::string host = dns.url.substr(8), port = "443";
    host.erase(std::min(host.find_first_of("/?#"), host.size()));
    if (const size_t colon = host.rfind(':'); colon != std::string::npos && host.find(']', colon) == std::string::npos) {
        port = host.substr(colon + 1);
        host.erase(colon);
    }
    std::string entry = host + ":" + port + ":";
    for (size_t i = 0; i < dns.bootstrap.size(); ++i) {
        const std::string& address = dns.bootstrap[i];
        if (i) entry += ',';
        entry += address.find(':') != std::string::npos ? "[" + address + "]" : address;
    }
    return entry;
}

std::string EngineSettingsJSON(const NetworkChoices& choices, const std::vector<std::string>& systemNameServers, bool privateSession,
    bool profileSession)
{
    nlohmann::json settings;
    nlohmann::json proxy { { "mode", choices.proxy.mode } };
    if (choices.proxy.mode == "manual") {
        proxy["http"] = Trim(choices.proxy.http);
        proxy["https"] = Trim(choices.proxy.https);
        proxy["socks"] = Trim(choices.proxy.socks);
        proxy["socksResolves"] = choices.proxy.socksResolves;
        proxy["bypass"] = choices.proxy.bypass;
        if (choices.proxy.tls) proxy["tls"] = true;
    } else if (choices.proxy.mode == "pac") {
        if (!choices.proxy.pacScript.empty()) proxy["script"] = choices.proxy.pacScript;
        else proxy["url"] = Trim(choices.proxy.pacURL);
    }
    settings["proxy"] = proxy;
    // A proxy that resolves names gets them all; the engine also checks per
    // request (bypassed hosts still use secure DNS).
    const auto dns = ResolveSecureDNS(choices.dns, systemNameServers);
    nlohmann::json dnsJSON { { "mode", dns.mode } };
    if (dns.mode != "system") {
        dnsJSON["url"] = dns.url;
        dnsJSON["bootstrap"] = dns.bootstrap;
    }
    settings["dns"] = dnsJSON;
    settings["partition"] = choices.partition;
    settings["gpc"] = choices.gpc || privateSession;
    if (profileSession && !privateSession) settings["processDefault"] = true;
    return settings.dump();
}

namespace {
std::atomic<CurlHook> gCurlHook { nullptr };
std::atomic<UpdateCurlHook> gUpdateCurlHook { nullptr };
}

ProxySettings ProxyFromWindows(const std::string& server, const std::string& exceptions)
{
    ProxySettings proxy;
    proxy.mode = "none";
    auto parts = [](const std::string& text, const char* separators, auto&& each) {
        for (size_t at = 0; at < text.size();) {
            const auto end = std::min(text.find_first_of(separators, at), text.size());
            if (auto part = Trim(std::string_view(text).substr(at, end - at)); !part.empty()) each(std::move(part));
            at = end + 1;
        }
    };
    parts(server, "; ", [&](std::string entry) {
        std::string scheme;
        if (const auto equals = entry.find('='); equals != entry.npos) {
            scheme = Lower(Trim(std::string_view(entry).substr(0, equals)));
            entry = Trim(std::string_view(entry).substr(equals + 1));
        }
        if (const auto slashes = entry.find("://"); slashes != entry.npos) {
            if (Lower(entry.substr(0, slashes)).starts_with("socks") && scheme.empty()) scheme = "socks";
            entry.erase(0, slashes + 3);
        }
        while (entry.ends_with('/')) entry.pop_back();
        // Without a port it is 80, as in Windows.
        const auto address = entry.rfind(']');
        if (entry.find(':', address == entry.npos ? 0 : address) == entry.npos) entry += scheme == "socks" ? ":1080" : ":80";
        if (!ValidHostPort(entry)) return;
        if (scheme.empty()) proxy.http = proxy.https = entry;
        else if (scheme == "http") proxy.http = entry;
        else if (scheme == "https") proxy.https = entry;
        else if (scheme == "socks") proxy.socks = entry;
    });
    if (!proxy.http.empty() || !proxy.https.empty() || !proxy.socks.empty()) proxy.mode = "manual";
    parts(exceptions, "; ", [&](std::string entry) {
        if (const auto slashes = entry.find("://"); slashes != entry.npos) entry.erase(0, slashes + 3);
        // Names without a dot, which no rule of ours can say.
        if (entry.empty() || entry.starts_with('<')) return;
        if (entry.ends_with(".*") && entry.find_first_not_of("0123456789.") == entry.size() - 1) {
            // "192.168.*" is a network.
            entry.resize(entry.size() - 2);
            int given = 1 + int(std::count(entry.begin(), entry.end(), '.'));
            if (given > 3) return;
            for (int i = given; i < 4; ++i) entry += ".0";
            entry += "/" + std::to_string(given * 8);
        } else if (entry.starts_with("*.")) entry.erase(0, 1);
        if (entry.find('*') != entry.npos) return;
        proxy.bypass += ", " + entry;
    });
    return proxy;
}

void SetCurlHook(CurlHook hook)
{
    gCurlHook.store(hook);
}

void ApplyToCurl(void* curl, const std::string& url)
{
    if (auto hook = gCurlHook.load(); hook && curl) hook(curl, url.c_str());
}

void SetUpdateCurlHook(UpdateCurlHook hook)
{
    gUpdateCurlHook.store(hook);
}

bool HasUpdateCurlHook()
{
    return gUpdateCurlHook.load();
}

bool ScheduledUpdatesWait()
{
    return ScheduledConnectionsWait() && !HasUpdateCurlHook();
}

bool ApplyToUpdateCurl(void* curl, const std::string& url)
{
    if (!curl) return false;
    if (auto hook = gUpdateCurlHook.load()) return hook(curl);
    ApplyToCurl(curl, url);
    return true;
}

const char* RedirectProtocols(std::string_view url)
{
    std::string start(url.substr(0, 8));
    std::transform(start.begin(), start.end(), start.begin(), [](unsigned char c) { return std::tolower(c); });
    return start == "https://" ? "https" : "http,https";
}

bool IsLocalAddress(std::string_view address)
{
    if (const auto zone = address.find('%'); zone != address.npos) address = address.substr(0, zone);
    if (address.find(':') != address.npos) {
        // ::1, ::, and IPv4 addresses written as IPv6 (::ffff:192.168.1.1).
        if (address.starts_with("::")) {
            const auto last = address.rfind(':');
            if (address.find('.') != address.npos) return IsLocalAddress(address.substr(last + 1));
            return true;
        }
        unsigned first = 0;
        const auto part = address.substr(0, address.find(':'));
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), first, 16);
        if (error != std::errc() || end != part.data() + part.size()) return true;
        // fc00::/7, fe80::/10 and fec0::/10, ff00::/8.
        return (first & 0xfe00) == 0xfc00 || first >= 0xfe80;
    }
    unsigned parts[4] = {};
    for (size_t i = 0; i < 4; ++i) {
        const auto dot = address.find('.');
        const auto part = address.substr(0, dot);
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), parts[i]);
        if (error != std::errc() || end != part.data() + part.size() || parts[i] > 255 || (dot == address.npos) != (i == 3)) return true;
        address = dot == address.npos ? std::string_view() : address.substr(dot + 1);
    }
    const auto [a, b, c, d] = parts;
    return a == 0 || a == 10 || a == 127 || a >= 224 || (a == 100 && b >= 64 && b < 128) || (a == 169 && b == 254)
        || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) || (a == 192 && b == 0 && c == 0) || (a == 198 && (b == 18 || b == 19));
}

namespace {
// Chrome's ProxyServer: {"scheme": "http" | "https" | "socks4" | "socks5", "host", "port"}.
std::string ChromeServer(const nlohmann::json& server, std::string& scheme)
{
    if (!server.is_object()) return {};
    scheme = server.value("scheme", std::string("http"));
    std::string host = server.value("host", std::string());
    if (host.empty()) return {};
    if (host.find(':') != std::string::npos && host.front() != '[') host = "[" + host + "]";
    int port = server.value("port", 0);
    if (port <= 0) port = scheme == "socks4" || scheme == "socks5" ? 1080 : scheme == "https" ? 443 : 80;
    return host + ":" + std::to_string(port);
}

std::string BypassText(const nlohmann::json& list)
{
    std::string text;
    if (list.is_array()) {
        for (const auto& entry : list) {
            if (!entry.is_string()) continue;
            std::string item = entry.get<std::string>();
            // "<local>": names without dots, as Chrome means it.
            if (item == "<local>") item = "localhost";
            if (!text.empty()) text += ", ";
            text += item;
        }
    } else if (list.is_string())
        text = list.get<std::string>();
    return text;
}
}

namespace {
// A PAC script's address; a data: address is the script itself.
std::optional<ProxySettings> PacFromURL(std::string url)
{
    url = Trim(url);
    ProxySettings proxy;
    proxy.mode = "pac";
    if (url.rfind("data:", 0) == 0) {
        const size_t comma = url.find(',');
        if (comma == std::string::npos) return std::nullopt;
        const std::string_view header = std::string_view(url).substr(5, comma - 5);
        const std::string_view body = std::string_view(url).substr(comma + 1);
        if (header.size() >= 7 && header.substr(header.size() - 7) == ";base64") {
            auto decoded = linkprivacy::Base64Decode(linkprivacy::PercentDecode(body));
            if (!decoded) return std::nullopt;
            proxy.pacScript = *decoded;
        } else
            proxy.pacScript = linkprivacy::PercentDecode(body);
        if (proxy.pacScript.empty()) return std::nullopt;
        return proxy;
    }
    if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0 && url.rfind("file://", 0) != 0) return std::nullopt;
    proxy.pacURL = url;
    return proxy;
}
}

std::optional<ProxySettings> ProxyFromExtension(const nlohmann::json& value)
{
    if (!value.is_object()) return std::nullopt;
    ProxySettings proxy;
    if (const auto mode = value.find("mode"); mode != value.end() && mode->is_string()) {
        if (*mode == "direct") { proxy.mode = "none"; return proxy; }
        // What get() answers without an extension's: it wishes nothing itself.
        if (*mode == "system") return std::nullopt;
        if (*mode == "auto_detect") { proxy.mode = "pac"; proxy.pacURL = "http://wpad/wpad.dat"; return proxy; }
        if (*mode == "pac_script") {
            const auto script = value.find("pacScript");
            if (script == value.end() || !script->is_object()) return std::nullopt;
            proxy.mode = "pac";
            proxy.pacScript = script->value("data", std::string());
            if (proxy.pacScript.empty()) return PacFromURL(script->value("url", std::string()));
            return proxy;
        }
        if (*mode != "fixed_servers") return std::nullopt;
        const auto rules = value.find("rules");
        if (rules == value.end() || !rules->is_object()) return std::nullopt;
        proxy.mode = "manual";
        proxy.bypass = BypassText(rules->value("bypassList", nlohmann::json::array()));
        auto take = [&](const char* key, std::string ProxySettings::*field) {
            const auto server = rules->find(key);
            if (server == rules->end()) return;
            std::string scheme;
            const std::string address = ChromeServer(*server, scheme);
            if (address.empty()) return;
            if (scheme == "socks5" || scheme == "socks4") proxy.socks = address;
            else {
                proxy.*field = address;
                if (scheme == "https") proxy.tls = true;
            }
        };
        if (const auto single = rules->find("singleProxy"); single != rules->end()) {
            std::string scheme;
            const std::string address = ChromeServer(*single, scheme);
            if (address.empty()) return std::nullopt;
            if (scheme == "socks5" || scheme == "socks4") proxy.socks = address;
            else {
                proxy.http = proxy.https = address;
                proxy.tls = scheme == "https";
            }
        } else {
            take("proxyForHttp", &ProxySettings::http);
            take("proxyForHttps", &ProxySettings::https);
            if (proxy.http.empty() || proxy.https.empty()) {
                std::string scheme;
                const auto fallback = rules->find("fallbackProxy");
                const std::string address = fallback == rules->end() ? std::string() : ChromeServer(*fallback, scheme);
                if (!address.empty()) {
                    if (scheme == "socks5" || scheme == "socks4") proxy.socks = address;
                    else {
                        if (scheme == "https") proxy.tls = true;
                        if (proxy.http.empty()) proxy.http = address;
                        if (proxy.https.empty()) proxy.https = address;
                    }
                }
            }
        }
        // Chrome resolves names at a SOCKS5 proxy.
        proxy.socksResolves = true;
        if (!proxy.Manual()) return std::nullopt;
        return proxy;
    }
    if (const auto type = value.find("proxyType"); type != value.end() && type->is_string()) {
        if (*type == "none") { proxy.mode = "none"; return proxy; }
        if (*type == "system") return std::nullopt;
        if (*type == "autoDetect") { proxy.mode = "pac"; proxy.pacURL = "http://wpad/wpad.dat"; return proxy; }
        if (*type == "autoConfig") return PacFromURL(value.value("autoConfigUrl", std::string()));
        if (*type != "manual") return std::nullopt;
        proxy.mode = "manual";
        auto strip = [](std::string text) {
            // Firefox accepts "http://host:port" as well as "host:port".
            if (const size_t scheme = text.find("://"); scheme != std::string::npos) text.erase(0, scheme + 3);
            while (!text.empty() && text.back() == '/') text.pop_back();
            return Trim(text);
        };
        proxy.http = strip(value.value("http", std::string()));
        proxy.https = value.value("httpProxyAll", false) ? proxy.http : strip(value.value("ssl", std::string()));
        proxy.socks = strip(value.value("socks", std::string()));
        // SOCKS4 cannot resolve names remotely; Firefox's proxyDNS otherwise.
        proxy.socksResolves = value.value("socksVersion", 5) != 4 && value.value("proxyDNS", true);
        if (const auto passthrough = value.find("passthrough"); passthrough != value.end()) proxy.bypass = BypassText(*passthrough);
        if (!proxy.Manual()) return std::nullopt;
        return proxy;
    }
    return std::nullopt;
}

nlohmann::json ToJSON(const NetworkChoices& choices)
{
    return {
        { "proxy", { { "mode", choices.proxy.mode }, { "http", choices.proxy.http }, { "https", choices.proxy.https },
            { "socks", choices.proxy.socks }, { "socksResolves", choices.proxy.socksResolves }, { "bypass", choices.proxy.bypass },
            { "tls", choices.proxy.tls }, { "pacURL", choices.proxy.pacURL }, { "pacScript", choices.proxy.pacScript },
            { "withoutScript", choices.proxy.withoutScript },
            { "exitLocation", choices.proxy.exitLocation } } },
        { "secureDNS", { { "mode", choices.dns.mode }, { "provider", choices.dns.provider }, { "nextDNSId", choices.dns.nextDNSId },
            { "customURL", choices.dns.customURL } } },
        { "partition", choices.partition },
        { "gpc", choices.gpc },
    };
}

NetworkChoices FromJSON(const nlohmann::json& value)
{
    NetworkChoices choices;
    if (!value.is_object()) return choices;
    auto text = [](const nlohmann::json& object, const char* key, std::string fallback) {
        const auto found = object.find(key);
        return found != object.end() && found->is_string() ? found->get<std::string>() : fallback;
    };
    auto flag = [](const nlohmann::json& object, const char* key, bool fallback) {
        const auto found = object.find(key);
        return found != object.end() && found->is_boolean() ? found->get<bool>() : fallback;
    };
    if (const auto proxy = value.find("proxy"); proxy != value.end() && proxy->is_object()) {
        choices.proxy.mode = text(*proxy, "mode", "system");
        if (choices.proxy.mode != "system" && choices.proxy.mode != "none" && choices.proxy.mode != "manual" && choices.proxy.mode != "pac")
            choices.proxy.mode = "system";
        choices.proxy.pacURL = text(*proxy, "pacURL", "");
        choices.proxy.pacScript = text(*proxy, "pacScript", "");
        choices.proxy.withoutScript = text(*proxy, "withoutScript", "");
        if (choices.proxy.mode == "pac" && choices.proxy.pacURL.empty() && choices.proxy.pacScript.empty()) choices.proxy.mode = "system";
        choices.proxy.http = text(*proxy, "http", "");
        choices.proxy.https = text(*proxy, "https", "");
        choices.proxy.socks = text(*proxy, "socks", "");
        choices.proxy.socksResolves = flag(*proxy, "socksResolves", true);
        choices.proxy.tls = flag(*proxy, "tls", false);
        choices.proxy.bypass = text(*proxy, "bypass", choices.proxy.bypass);
        const auto location = Trim(text(*proxy, "exitLocation", ""));
        if (!ProxyTimeZone(location).empty()) choices.proxy.exitLocation = location;
    }
    if (const auto dns = value.find("secureDNS"); dns != value.end() && dns->is_object()) {
        choices.dns.mode = text(*dns, "mode", "automatic");
        if (choices.dns.mode != "off" && choices.dns.mode != "automatic" && choices.dns.mode != "provider" && choices.dns.mode != "custom")
            choices.dns.mode = "automatic";
        choices.dns.provider = text(*dns, "provider", "cloudflare");
        choices.dns.nextDNSId = text(*dns, "nextDNSId", "");
        choices.dns.customURL = text(*dns, "customURL", "");
    }
    choices.partition = flag(value, "partition", true);
    choices.gpc = flag(value, "gpc", true);
    return choices;
}

static constexpr struct {
    std::string_view country, zone;
    double latitude, longitude;
    std::string_view cities = {};
} zones[] = {
#include "ExitTimeZones.inc"
};

std::string ExitTimeZone(std::string_view country, std::optional<ExitCoordinates> location)
{
    const auto code = Lower(Trim(country));
    if (code.size() != 2) return {};
    if (location && !(std::abs(location->latitude) <= 90 && std::abs(location->longitude) <= 180))
        location.reset();

    // Compare points on the sphere (including across the date line).
    // tzdb lists representative locations, not political boundaries.
    constexpr double radians = 3.141592653589793 / 180;
    std::string_view nearest;
    double best = -2;
    for (const auto& entry : zones) {
        if (entry.country != code) continue;
        if (!location) return std::string(entry.zone);
        double latitude = location->latitude * radians;
        double similarity = std::sin(latitude) * std::sin(entry.latitude * radians)
            + std::cos(latitude) * std::cos(entry.latitude * radians)
                * std::cos((location->longitude - entry.longitude) * radians);
        if (similarity > best) {
            nearest = entry.zone;
            best = similarity;
        }
    }
    return std::string(nearest);
}

std::string VpnTimeZone(std::string_view country, std::string_view city)
{
    const auto code = Lower(Trim(country));
    std::string name = Lower(Trim(city));
    if (!name.empty() && name.find('|') == std::string::npos) {
        name.erase(std::remove_if(name.begin(), name.end(), [](char c) { return std::string_view(" ._'-").find(c) != std::string_view::npos; }), name.end());
        const auto key = "|" + name + "|";
        for (const auto& entry : zones)
            if (entry.country == code && entry.cities.find(key) != std::string_view::npos) return std::string(entry.zone);
    }
    return ExitTimeZone(code);
}

std::string ProtonServerTimeZone(std::string_view server)
{
    // NetworkManager has the server label (NL#42, US-CA#12, CH-US#1
    // for Secure Core), without a city. Use a state's main zone if known.
    const auto hash = server.find('#');
    if (hash == std::string_view::npos || hash + 1 == server.size()) return {};
    auto label = Lower(std::string(server.substr(0, hash)));
    if (label.rfind("ch-", 0) == 0 || label.rfind("is-", 0) == 0 || label.rfind("se-", 0) == 0)
        label.erase(0, 3);
    if (label.size() > 2 && label[2] != '-') return {};
    if (label.rfind("us-", 0) == 0) {
        auto state = label.substr(3);
        if (state.size() == 2) {
            if (std::string_view(" ca nv or wa ").find(" " + state + " ") != std::string_view::npos) return "America/Los_Angeles";
            if (std::string_view(" co id mt nm ut wy ").find(" " + state + " ") != std::string_view::npos) return "America/Denver";
            if (std::string_view(" al ar ia il ks la mn mo ms nd ne ok sd tn tx wi ").find(" " + state + " ") != std::string_view::npos)
                return "America/Chicago";
            if (state == "az") return "America/Phoenix";
            if (state == "ak") return "America/Anchorage";
            if (state == "hi") return "Pacific/Honolulu";
        }
    }
    return ExitTimeZone(label.substr(0, 2));
}

std::string ProxyTimeZone(std::string_view location)
{
    const auto name = Trim(location);
    if (name.size() == 2) return ExitTimeZone(name);
    if (name.size() < 3 || name.size() > 64) return {};
    for (const auto& entry : zones)
        if (entry.zone == name) return name;
    return {};
}

} // namespace summit::network
