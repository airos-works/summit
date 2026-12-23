#include "WebAppIcon.h"
#include "NetworkSettings.h"
#include "SafeBrowsing.h"

namespace summit {
bool MayFetchForPage(std::string_view page, std::string_view url, std::string_view connected)
{
    const auto from = safebrowsing::Canonicalize(page), to = safebrowsing::Canonicalize(url);
    if (!from || !to) return false;
    auto local = [](const safebrowsing::CanonicalURL& address) {
        std::string_view host = address.host;
        if (host.starts_with('[') && host.ends_with(']')) host = host.substr(1, host.size() - 2);
        if (address.ip) return network::IsLocalAddress(host);
        // Names that no public registry gives out.
        if (host.find('.') == host.npos) return true;
        for (std::string_view suffix : {".local", ".lan", ".internal", ".home.arpa", ".localdomain", ".home", ".corp",
                 ".intranet", ".private", ".test", ".localhost"})
            if (host.ends_with(suffix)) return true;
        return false;
    };
    if (from->host == to->host || local(*from)) return true;
    return !local(*to) && (connected.empty() || !network::IsLocalAddress(connected));
}
}
