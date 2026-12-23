#pragma once
#include "NetworkSettings.h"
#include "WebAppIcon.h"
#include <curl/curl.h>
#include <string>
#include <utility>

namespace summit {
// The rules for fetching a web app's icon, whose address the page names
// (MayFetchForPage): asked for each address on the way, once it is looked up
// and before it is requested. Keep it until the request is done.
class WebAppIconRequest {
public:
    WebAppIconRequest(CURL* curl, std::string page, const std::string& url)
        : fCurl(curl), fPage(std::move(page))
    {
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, network::RedirectProtocols(url));
        curl_easy_setopt(curl, CURLOPT_PREREQFUNCTION, Check);
        curl_easy_setopt(curl, CURLOPT_PREREQDATA, this);
    }
    WebAppIconRequest(const WebAppIconRequest&) = delete;
    WebAppIconRequest& operator=(const WebAppIconRequest&) = delete;

private:
    static int Check(void* data, char* connected, char*, int, int)
    {
        auto* request = static_cast<WebAppIconRequest*>(data);
        const char* url = nullptr;
        if (curl_easy_getinfo(request->fCurl, CURLINFO_EFFECTIVE_URL, &url) != CURLE_OK || !url) return CURL_PREREQFUNC_ABORT;
        // Through a proxy this is the proxy's address, which says nothing.
        long proxied = 0;
#if LIBCURL_VERSION_NUM >= 0x080700
        curl_easy_getinfo(request->fCurl, CURLINFO_USED_PROXY, &proxied);
#endif
        return MayFetchForPage(request->fPage, url, proxied || !connected ? "" : connected) ? CURL_PREREQFUNC_OK : CURL_PREREQFUNC_ABORT;
    }

    CURL* fCurl;
    std::string fPage;
};
}
