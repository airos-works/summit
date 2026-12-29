// Why Preferences do not take what was typed, in words (#839): shown beside
// the field and spoken by the interfaces. Empty: it is taken.
#pragma once

#include "Address.h"
#include "ContainerRules.h"
#include "EnergySaver.h"
#include "NetworkSettings.h"

#include <string>

namespace summit::desktop {

// An empty field is taken: no proxy, no location.
inline std::string ProxyProblem(std::string summit::network::ProxySettings::*field, const std::string& text)
{
    using Settings = summit::network::ProxySettings;
    if (text.empty() || field == &Settings::bypass)
        return {};
    if (field == &Settings::exitLocation)
        return summit::network::ProxyTimeZone(text).empty() ? "This is neither a country's two letters, such as NL, nor a time zone, such as America/Chicago." : "";
    if (field == &Settings::pacURL)
        return summit::network::ProxyFromExtension({ { "mode", "pac_script" }, { "pacScript", { { "url", text } } } })
            && !text.starts_with("data:") ? "" : "Write the script's whole address, such as http://proxy.example.com/proxy.pac.";
    return summit::network::ValidHostPort(text) ? "" : "Write the proxy's name and port, such as proxy.example.com:8080.";
}

// Beside the script's address, and the private windows' own proxy (#952).
inline constexpr const char* kProxyScriptNote = "If Summit can't load the script, pages don't load either. A new address takes effect when Summit is started again.";
inline constexpr const char* kPrivateProxyNote = "With a proxy of their own, private windows use only that one, also instead of an extension's proxy. "
    "If it doesn't answer, their pages don't load. Tor windows always use Tor.";

inline std::string NextDNSProblem(const std::string& text)
{
    return !text.empty() && text.find_first_not_of("abcdefABCDEF0123456789") == std::string::npos
        ? "" : "A NextDNS configuration ID has only digits and the letters a to f.";
}

inline std::string SecureDNSProblem(const std::string& text)
{
    return summit::network::ValidDoHURL(text) ? "" : "Write the server's whole address, starting with https://.";
}

inline constexpr const char* kNotASite = "This is not a site's name. Write it as in example.com.";

inline std::string ContainerSiteProblem(const std::string& text)
{
    return summit::ContainerRuleHost(text).empty() ? kNotASite : "";
}

// For energy::SiteList()'s word that is no site.
inline std::string SiteListProblem(const std::string& notASite)
{
    return notASite.empty() ? "" : "“" + notASite + "” is not a site's name. Write it as in example.com.";
}

// GNOME and KDE have them in one line.
inline constexpr const char* kStartPagesProblem = "These are not all addresses. Put a space between them (20 at most).";

} // namespace summit::desktop
