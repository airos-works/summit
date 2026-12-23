#pragma once
// Defaults for every site (#730): muted sites and requests to send
// notifications. Autoplay's default is Profile::autoplay; a site's own answer
// ("autoplay" in sitePermissions) goes before it.
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace summit {

// The site "Mute Site" means for a page: its host without "www.", so that
// music.example.com and mail.example.com are apart. Empty for pages without
// one (then the command is disabled).
std::string MuteSiteName(std::string_view url);
bool SiteMuted(const std::set<std::string>& muted, std::string_view url);
// False when url has no site. The front end sets every open tab of the site.
bool SetSiteMuted(std::set<std::string>& muted, std::string_view url, bool mute);

// The answer to a page asking to send notifications, before any question:
// its saved answer, else no when requests are blocked, else ask.
enum class NotificationAnswer { Allow, Deny, Ask };
NotificationAnswer AnswerNotificationRequest(const std::map<std::string, std::map<std::string, bool>>& sitePermissions,
    const std::string& origin, bool blockRequests);

// Whether media may start by themselves on the page at url, in Profile::
// autoplay's values: the site's saved answer ("allow" or "block"), else
// byDefault. A private page keeps only refusals (#463); a Tor page has no
// saved answers (#462).
enum class SavedAnswers { All, Refusals, None };
std::string AutoplayFor(const std::map<std::string, std::map<std::string, bool>>& sitePermissions,
    std::string_view url, const std::string& byDefault, SavedAnswers answers);

} // namespace summit
