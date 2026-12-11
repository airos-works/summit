#include "core/RequestOtr.h"
#include "core/LinkPrivacy.h"
#include "core/PrivacyStats.h"
#include <algorithm>
#include <nlohmann/json.hpp>

namespace summit::requestotr {
namespace {
std::string Lower(std::string text)
{
    for (auto& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

// "https://www.example.org/*" or "*://*.example.org/*": "www.example.org",
// "example.org"; empty when the pattern names no single host.
std::string PatternHost(std::string_view pattern)
{
    const auto scheme = pattern.find("://");
    if (scheme == std::string_view::npos) return {};
    const auto protocol = pattern.substr(0, scheme);
    if (protocol != "*" && protocol != "http" && protocol != "https") return {};
    auto host = pattern.substr(scheme + 3);
    host = host.substr(0, host.find_first_of("/?#"));
    if (host.starts_with("*.")) host.remove_prefix(2);
    if (const auto port = host.rfind(':'); port != std::string_view::npos && host.find(']') == std::string_view::npos)
        host = host.substr(0, port);
    while (host.ends_with('.')) host.remove_suffix(1);
    if (host.empty() || host.find_first_of("*@ ") != std::string_view::npos || host.find('.') == std::string_view::npos)
        return {};
    return Lower(std::string(host));
}
}

std::vector<std::string> ParseList(std::string_view json)
{
    const auto parsed = nlohmann::json::parse(json, nullptr, false);
    std::vector<std::string> hosts;
    if (!parsed.is_array()) return hosts;
    for (const auto& rule : parsed) {
        if (!rule.is_object() || !rule.contains("include") || !rule["include"].is_array()) continue;
        if (rule.contains("exclude") && rule["exclude"].is_array() && !rule["exclude"].empty()) continue;
        for (const auto& pattern : rule["include"])
            if (pattern.is_string())
                if (auto host = PatternHost(pattern.get<std::string>()); !host.empty()) hosts.push_back(std::move(host));
    }
    std::sort(hosts.begin(), hosts.end());
    hosts.erase(std::unique(hosts.begin(), hosts.end()), hosts.end());
    return hosts;
}

std::string VisitSite(std::string_view url)
{
    if (!url.starts_with("http://") && !url.starts_with("https://")) return {};
    const std::string host = Lower(linkprivacy::HostOf(url));
    if (host.empty()) return {};
    const std::string site = RegistrableDomain(host);
    return site.empty() ? host : site;
}

bool OnSite(std::string_view url, std::string_view site)
{
    if (site.empty()) return false;
    const std::string host = Lower(linkprivacy::HostOf(url));
    return host == site || (host.size() > site.size() && host.ends_with(site) && host[host.size() - site.size() - 1] == '.');
}

}
