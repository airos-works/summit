#include "SiteDefaults.h"

#include "Address.h"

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

} // namespace summit
