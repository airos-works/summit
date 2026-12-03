#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace summit {
struct Profile;
}

// Fingerprinting protection (#322, #323): what the browser needs besides the
// engine's own work, shared by air/OS and Android.
namespace summit::fingerprinting {

// The sites of a known-fingerprinting-scripts list
// (resources/fingerprinting/script-sites.txt): one registrable domain per
// line, '#' starts a comment. Lower-cased, without duplicates, in the
// list's order; a line that is not a host name ("a.b", letters, digits, '-'
// and '.') is skipped.
std::vector<std::string> ParseScriptSites(std::string_view text);

// What the engine's browsing contexts are told about protection for a
// profile (air/OS: BWebKitContext::SetSitePermission("fingerprinting", ...);
// Android: webkit_summit_fingerprinting_set_site_policy): "*" first, 1 when
// Preferences/Settings › Privacy turns it on, else 0; then 0 for each site
// where it is off: the user's exceptions (Profile::fingerprintingOff) and
// the sites whose shields are down (#319). A site covers its subdomains.
std::vector<std::pair<std::string, int32_t>> SitePolicies(const Profile&);

// The person turns protection off (off true) or on again for the site of
// url (CrossSiteCookieSite()), from the site menu or the shield: the choice
// is saved in the profile. Returns the site and the engine's value for it
// now (0 off, -1 none of its own: the default applies; still 0 while the
// site's shields are down), or an empty site when url is not an http(s)
// address with a site.
std::pair<std::string, int32_t> SetSiteOff(Profile&, const std::string& url, bool off);


} // namespace summit::fingerprinting
