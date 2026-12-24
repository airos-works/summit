#include "HttpsOnly.h"
#include "LinkPrivacy.h"
#include "PrivacyStats.h"
#include <algorithm>
#include <cctype>

namespace summit {
namespace {
bool IsHttp(const std::string& url)
{
    static constexpr std::string_view scheme = "http://";
    return url.size() > scheme.size() && std::equal(scheme.begin(), scheme.end(), url.begin(),
        [](char a, char b) { return a == std::tolower(static_cast<unsigned char>(b)); });
}

// "Example.onion." is example.onion.
std::string Host(const std::string& url)
{
    std::string host = linkprivacy::HostOf(url);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (host.ends_with('.')) host.pop_back();
    return host;
}

// The site of an address or a host; the host itself where it has no
// registrable domain.
std::string Site(const std::string& input)
{
    std::string site = RegistrableDomain(input);
    if (site.empty()) site = Host(input);
    return site;
}
}

bool LocalNetworkHost(const std::string& host)
{
    if (host.empty() || host.find('.') == std::string::npos || host.find(':') != std::string::npos || host.front() == '[')
        return true;
    if (host.find_first_not_of("0123456789.") == std::string::npos)
        return true;
    for (const char* suffix : { ".localhost", ".local", ".lan", ".home", ".home.arpa", ".internal", ".intranet", ".onion" })
        if (host.ends_with(suffix)) return true;
    return false;
}

std::optional<std::string> HttpsOnly::AddressInstead(const std::string& url, Window window, bool chosen) const
{
    if (!IsHttp(url)) return std::nullopt;
    const std::string host = Host(url);
    // In a Tor window an address this cannot read is no exception.
    if (window == Window::Tor ? host.ends_with(".onion") : !chosen || LocalNetworkHost(host)) return std::nullopt;
    if (Allowed(url, window)) return std::nullopt;
    // As the engine writes it (an empty path is "/"), so that the load's own
    // decision and its failure are known as this one's.
    std::string secure = "https://" + url.substr(7);
    const size_t end = secure.find_first_of("/?#", 8);
    if (end == std::string::npos || secure[end] != '/') secure.insert(end == std::string::npos ? secure.size() : end, "/");
    return secure;
}

void HttpsOnly::Allow(const std::string& url, Window window)
{
    if (const std::string host = Host(url); !host.empty()) fHosts[window].insert(host);
}

bool HttpsOnly::Allowed(const std::string& url, Window window) const
{
    const std::string host = Host(url);
    return !host.empty() && fHosts[window].contains(host);
}

void HttpsOnly::Forget(const std::string& site)
{
    std::erase_if(fHosts[Window::Ordinary], [site = Site(site)](const std::string& host) { return Site(host) == site; });
}

bool HttpsOnlyRounds::Another(const std::string& https)
{
    static constexpr size_t kAddresses = 20; // as the engine's redirects
    if (https == fLast) return false;
    fLast = https;
    return ++fLoads[https] <= 2 && fLoads.size() <= kAddresses;
}

void HttpsOnlyRounds::Reset()
{
    fLoads.clear();
    fLast.clear();
}

std::string KnownSecureText(const std::string& host)
{
    return host + " has opened over a secure connection before, so Summit doesn't switch to http by itself. "
        "Continue over http only if you know that the site has given up secure connections.";
}

std::string DemandsSecureText(const std::string& host)
{
    return host + " itself demands a secure connection, so it can't be opened over http.";
}

std::string SecureFile::Start(const HttpsOnly& rule)
{
    fUpgraded = false;
    fAsked.clear();
    if (fHttpHosts.contains(Host(fURL))) return fURL;
    const auto secure = rule.AddressInstead(fURL, fWindow, true);
    if (!secure) return fURL;
    // A port of its own speaks http there, most likely (HTTPS-Only asks).
    if (!fStrict) {
        const size_t end = secure->find('/', 8), at = secure->substr(0, end).rfind('@');
        if (secure->substr(0, end).find(':', at == std::string::npos ? 8 : at) != std::string::npos) return fURL;
    }
    fUpgraded = true;
    return *secure;
}

SecureFile::Next SecureFile::Failed(bool answered)
{
    if (!fUpgraded || answered) return Next::Nothing;
    fAsked = Host(fURL);
    if (fStrict) return Next::Ask;
    Allow();
    return Next::LoadHttp;
}

bool SecureFile::Redirect(const HttpsOnly& rule, const std::string& url)
{
    if (fStrict && !fHttpHosts.contains(Host(url)) && rule.AddressInstead(url, fWindow, true)) {
        fAsked = Host(url);
        return false;
    }
    // The first host has answered over https: what comes now is no reason to
    // ask it over http.
    fUpgraded = false;
    return true;
}

std::string SecureFile::Title() const
{
    return "Download from " + fAsked + " without a secure connection?";
}

std::string SecureFile::Text() const
{
    return "The file would come from " + fAsked + " over http, which is not a secure connection. Others on the way can read it and "
        "change it.";
}

void SecureFile::Allow()
{
    if (!fAsked.empty()) fHttpHosts.insert(fAsked);
}
}
