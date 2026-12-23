#pragma once

// Servers and proxies that ask for a name and password by HTTP (Basic, Digest
// and NTLM authentication; #87, #800): whether to ask the person, and the words
// of the question, as air/OS has them (src/ui/AuthenticationPrompt.cpp).

#include "Address.h"
#include "LinkPrivacy.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::httpsignin {

struct Request {
    std::string host;
    int port = 0;
    // The server's own words for the account (untrusted).
    std::string realm {};
    bool proxy = false;
    // Over https.
    bool secure = false;
    // Basic sends the password itself, readable without https.
    bool basic = true;
    // A name and password were refused already.
    bool failed = false;
};

// The server as the question names it: with the port when it is not the
// scheme's own.
inline std::string Server(const Request& request)
{
    const auto host = request.host.find(':') != std::string::npos && !request.host.starts_with('[') ? "[" + request.host + "]" : request.host;
    const int standard = request.secure ? 443 : 80;
    return DisplayText(request.port > 0 && request.port != standard ? host + ":" + std::to_string(request.port) : host, 120);
}

// One server and realm: an answer to one request is one to the others that wait.
inline bool SameSpace(const Request& a, const Request& b)
{
    return a.host == b.host && a.port == b.port && a.realm == b.realm && a.proxy == b.proxy && a.secure == b.secure && a.basic == b.basic;
}

// Whether to ask at all. `page` is the address the tab goes to, or that of its
// page when it goes nowhere. A picture or frame of another site gets no
// question: the person would take it for the page's own. The server's own
// answer shows in its place. A proxy asks for every site.
inline bool Asks(const Request& request, std::string_view page)
{
    if (request.host.empty()) return false;
    if (request.proxy) return true;
    return linkprivacy::SameSite((request.secure ? "https://" : "http://") + Server(request) + "/", page);
}

inline std::string Heading(const Request& request)
{
    return (request.proxy ? "The proxy " : "") + Server(request) + " asks you to sign in";
}

// The lines below the heading.
inline std::vector<std::string> Lines(const Request& request)
{
    std::vector<std::string> lines;
    if (const auto realm = DisplayText(request.realm, 100); !realm.empty()) lines.push_back("It says: “" + realm + "”");
    if (!request.secure)
        lines.push_back(request.basic
            ? "This connection is not encrypted: your password is sent as you type it, and others on the network can read it."
            : "This connection is not encrypted: others on the network can see the page and your name.");
    if (request.failed) lines.push_back("That name or password was not accepted. Try again.");
    return lines;
}

// A name and password in an address (https://name:password@site/): taken out
// of it. They only fill in the question of that very server.
struct AddressSignIn {
    std::string server, user, password;
};

inline std::optional<AddressSignIn> TakeFromAddress(std::string& url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string::npos || !(url.starts_with("http://") || url.starts_with("https://"))) return std::nullopt;
    const auto start = scheme + 3, end = std::min(url.find_first_of("/?#\\", start), url.size());
    const auto at = url.rfind('@', end == 0 ? 0 : end - 1);
    if (at == std::string::npos || at < start) return std::nullopt;
    const auto account = url.substr(start, at - start);
    const auto colon = account.find(':');
    AddressSignIn taken;
    taken.user = linkprivacy::PercentDecode(account.substr(0, colon));
    if (colon != std::string::npos) taken.password = linkprivacy::PercentDecode(account.substr(colon + 1));
    taken.server = url.substr(at + 1, end - at - 1);
    for (auto& character : taken.server) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    const std::string standard = url.starts_with("https:") ? ":443" : ":80";
    if (taken.server.ends_with(standard)) taken.server.resize(taken.server.size() - standard.size());
    url.erase(start, at + 1 - start);
    return taken;
}

inline bool Fills(const AddressSignIn& taken, const Request& request)
{
    return !request.proxy && !request.failed && taken.server == Server(request);
}

} // namespace summit::httpsignin
