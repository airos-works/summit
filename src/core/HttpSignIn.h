#pragma once

// Servers and proxies that ask for a name and password by HTTP (Basic, Digest
// and NTLM authentication; #87, #800): whether to ask the person, and the words
// of the question, as air/OS has them (src/ui/AuthenticationPrompt.cpp).

#include "Address.h"
#include "LinkPrivacy.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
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

// The page after Cancel, for a proxy: without the sign-in no page comes.
inline std::string CancelledTitle() { return "The proxy wants a sign-in"; }
inline std::string CancelledText(const Request& request)
{
    return "The proxy " + Server(request) + " lets pages through only after you sign in. This page was not loaded.";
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

// A saved account signs in at a proxy by itself. A wrong one must not go out
// with every picture of a page: a proxy that counts refusals locks the account
// (#882). So one request tries it while the others wait, a refused one is not
// used again until the person has typed an account, and Cancel holds for the
// page until its tab loads anew. `proxy` and `page` are the front end's own
// names for them; private windows have a `proxy` name of their own. In memory
// only.
class ProxySignIns {
public:
    enum class Step {
        Try,  // sign in with the saved account
        Wait, // another request tries it: ask again after kLook
        Ask,  // ask the person
        Leave // go on without an account: the person said Cancel
    };
    static constexpr std::int64_t kLook = 250, kTry = 2000; // milliseconds

    // What a request that the proxy refused does. `refusals`: of the names and
    // passwords sent for this request. `now`: milliseconds of a steady clock.
    Step Next(const std::string& proxy, const std::string& page, int refusals, bool hasSaved, std::int64_t now)
    {
        const std::lock_guard lock(mutex_);
        auto& saved = saved_[proxy];
        if (refusals > 0) {
            saved = { Saved::Refused, 0 };
            typed_.erase(proxy);
        }
        if (cancelled_.contains({ page, proxy })) return Step::Leave;
        if (!hasSaved || saved.state == Saved::Refused) return Step::Ask;
        if (saved.state == Saved::Unknown) {
            saved = { Saved::Trying, now };
            return Step::Try;
        }
        // Nothing was refused in this time: it is right, or the proxy is slow.
        if (saved.state == Saved::Trying && now - saved.since >= kTry) saved.state = Saved::Works;
        return saved.state == Saved::Works ? Step::Try : Step::Wait;
    }
    bool Refused(const std::string& proxy) const
    {
        const std::lock_guard lock(mutex_);
        const auto found = saved_.find(proxy);
        return found != saved_.end() && found->second.state == Saved::Refused;
    }
    bool Cancelled(const std::string& proxy, const std::string& page) const
    {
        const std::lock_guard lock(mutex_);
        return cancelled_.contains({ page, proxy });
    }
    // The person's answers. The account typed last is kept in memory until the
    // proxy refuses it: the key store can be slow, or not have it. None for
    // private windows.
    struct Account {
        std::string user, password;
        bool operator==(const Account&) const = default;
    };
    void Typed(const std::string& proxy, const std::string& page, std::optional<Account> account)
    {
        const std::lock_guard lock(mutex_);
        saved_.erase(proxy);
        cancelled_.erase({ page, proxy });
        if (account) typed_[proxy] = std::move(*account);
        else typed_.erase(proxy);
    }
    std::optional<Account> TypedAccount(const std::string& proxy) const
    {
        const std::lock_guard lock(mutex_);
        const auto found = typed_.find(proxy);
        return found == typed_.end() ? std::nullopt : std::optional(found->second);
    }
    void Cancel(const std::string& proxy, const std::string& page)
    {
        const std::lock_guard lock(mutex_);
        cancelled_.insert({ page, proxy });
    }
    // The page's tab loads anew, or closes.
    void PageGone(const std::string& page)
    {
        const std::lock_guard lock(mutex_);
        cancelled_.erase(cancelled_.lower_bound({ page, {} }), cancelled_.lower_bound({ page + '\0', {} }));
    }

private:
    struct Saved {
        enum State { Unknown, Trying, Works, Refused } state = Unknown;
        std::int64_t since = 0;
    };
    mutable std::mutex mutex_;
    std::map<std::string, Saved> saved_;
    std::map<std::string, Account> typed_;
    std::set<std::pair<std::string, std::string>> cancelled_;
};

} // namespace summit::httpsignin
