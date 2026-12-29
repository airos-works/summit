#include "SiteDefaults.h"

#include "Address.h"
#include "Protocol.h"
#include <algorithm>

namespace summit {

std::string MuteSiteName(std::string_view url)
{
    if (!url.starts_with("https://") && !url.starts_with("http://")) return {};
    auto host = AddressHost(url);
    if (host.starts_with("www.") && host.find('.', 4) != std::string::npos) host.erase(0, 4);
    return host;
}

bool SiteMuted(const std::set<std::string>& muted, std::string_view url)
{
    if (muted.empty()) return false;
    const auto site = MuteSiteName(url);
    return !site.empty() && muted.contains(site);
}

bool SetSiteMuted(std::set<std::string>& muted, std::string_view url, bool mute)
{
    auto site = MuteSiteName(url);
    if (site.empty()) return false;
    if (mute) muted.insert(std::move(site));
    else muted.erase(site);
    return true;
}

NotificationAnswer AnswerNotificationRequest(const std::map<std::string, std::map<std::string, bool>>& sitePermissions,
    const std::string& origin, bool blockRequests)
{
    if (const auto kind = sitePermissions.find("notifications"); kind != sitePermissions.end())
        if (const auto answer = kind->second.find(origin); answer != kind->second.end())
            return answer->second ? NotificationAnswer::Allow : NotificationAnswer::Deny;
    return blockRequests ? NotificationAnswer::Deny : NotificationAnswer::Ask;
}

std::string AnswerAddress(std::string_view url)
{
    auto starts = [&](std::string_view scheme) {
        return url.size() >= scheme.size() && std::equal(scheme.begin(), scheme.end(), url.begin(),
            [](char a, char b) { return a == (b >= 'A' && b <= 'Z' ? b + 32 : b); });
    };
    if (starts("blob:")) {
        url.remove_prefix(5);
        return starts("https://") || starts("http://") ? std::string(url) : std::string();
    }
    return starts("about:") || starts("data:") || starts("javascript:") ? std::string() : std::string(url);
}

std::string AutoplayFor(const std::map<std::string, std::map<std::string, bool>>& sitePermissions,
    std::string_view url, const std::string& byDefault, SavedAnswers answers)
{
    const auto kind = answers == SavedAnswers::None ? sitePermissions.end() : sitePermissions.find("autoplay");
    if (kind == sitePermissions.end()) return byDefault;
    // Answers are kept by origin, which has no user name and password.
    std::string address(url.substr(0, url.find_first_of("?#")));
    if (const auto start = address.find("://"); start != std::string::npos) {
        const auto end = address.find('/', start + 3);
        if (const auto at = address.rfind('@', end); at != std::string::npos && at > start) address.erase(start + 3, at - start - 2);
    }
    const auto answer = kind->second.find(ProtocolOrigin(address));
    if (answer == kind->second.end() || (answer->second && answers == SavedAnswers::Refusals)) return byDefault;
    return answer->second ? "allow" : "block";
}

} // namespace summit
