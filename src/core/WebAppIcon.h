#pragma once
#include <string_view>

namespace summit {
// Whether Summit may fetch url because the page named it (a web app's icon).
// Not from the local network, unless the page is there itself or the address
// is on the page's own host. connected: the address that the name led to;
// empty when a proxy looks it up.
bool MayFetchForPage(std::string_view page, std::string_view url, std::string_view connected);
}
