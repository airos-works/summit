// Summit for Linux: a request Summit makes to a site as the browser would,
// with the cookies the given session has for the address: a page's OpenSearch
// description (#721) and live folders (#737). Not for private or Tor windows.
#pragma once

#include <wpe/webkit.h>

#include <functional>
#include <string>

namespace summit::desktop {

struct SiteAnswer {
    // 0: no answer.
    int status = 0;
    std::string body;
    // How long to wait before the next one, as the server says; 0: it did not.
    long retryAfter = 0;
};
struct SiteQuestion {
    std::string url, accept, userAgent;
    // The session whose cookies go along; nullptr: none.
    WebKitNetworkSession* cookies = nullptr;
    // A longer answer is no answer.
    size_t most = 0;
    long seconds = 30;
};
// http(s) only, through Preferences' proxy. Redirects are answers: they are
// not followed, so the cookies reach no other address. done is called on the
// main thread.
void AskSite(const SiteQuestion&, std::function<void(SiteAnswer)> done);

} // namespace summit::desktop
