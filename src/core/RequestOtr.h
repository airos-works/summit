#pragma once
// Off-the-record visits (#345, Request-OTR): the parts that need no Haiku, so
// that they are tested on the host. A site that people may need to hide from
// someone with access to their device sends "Request-OTR: 1", or is on Brave's
// list (resources/request-otr); the browser then asks whether to visit it off
// the record: in that tab only, with a session of its own that is forgotten
// when the tab leaves the site or closes, and recorded nowhere.
#include <string>
#include <string_view>
#include <vector>

namespace summit::requestotr {

// The hosts of a list in Brave's format (request-otr.json: an array of
// {"include": ["https://www.example.org/*", "*://*.example.net/*"],
// "exclude": []}), lower case, without duplicates. Patterns whose host has a
// wildcard other than a leading "*." are skipped, as are rules with
// exclusions (Summit cannot honour them per host). Nothing for text that is
// not such a list.
std::vector<std::string> ParseList(std::string_view json);
// The site an off-the-record visit of url keeps to: its registrable domain
// ("example.org" for https://help.example.org/), or its host when it has
// none ("localhost"; an IP address stays whole). Empty for anything but
// http(s).
std::string VisitSite(std::string_view url);
// Whether url is on site (VisitSite's): its host is site or below it.
bool OnSite(std::string_view url, std::string_view site);

}
