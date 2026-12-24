#pragma once
#include <curl/curl.h>
#include <chrono>
#include <functional>
#include <memory>
#include <string>

namespace summit::network {
// How a request leaves: gives the handle the proxy, its name and password,
// and the name lookup for this address. False: it must not be sent, as the
// setting cannot be followed. proxied says whether a proxy carries it.
using RequestWay = std::function<bool(CURL*, const std::string& url, bool& proxied)>;
// The way of the requests that belong to no page, from the user's settings.
// Set it before the first of them and again when the settings change; any
// thread. On Linux and Windows they wait for it, at most a minute; elsewhere
// SetCurlHook's settings are followed as long as this is not called.
void SetOwnRequestWay(RequestWay);
// Called when a proxy refused the name and password that the way gave, on the
// request's thread: each request sends them once, but there are many requests,
// and a proxy can lock an account. Give a way without them then.
void SetProxyRefused(std::function<void()>);
// For a way: gives the handle a name and password for its proxy, unless they
// were refused. One request tries them while the others wait (ProxyTries.h).
void UseProxySignIn(CURL*, const std::string& proxy, const std::string& user, const std::string& password);
// Whether the proxy took them from a request already.
bool ProxySignInWorks(const std::string& proxy, const std::string& user, const std::string& password);
// The person has typed a name and password: refused ones may be tried again.
void ForgetProxyTries();

// A request that Summit itself makes: the only place that makes a libcurl
// handle (tools/test_own_requests.py), so that none goes around the user's
// proxy and secure DNS. It carries the user agent, the TLS version and the
// trusted roots of all of them. Each redirect is a request of its own here,
// as another address can have another proxy.
class OwnRequest {
public:
    explicit OwnRequest(std::string url);
    // By the way of a page's session.
    OwnRequest(std::string url, RequestWay);
    // Store, list and browser updates, which can have a way of their own
    // (SetUpdateCurlHook).
    static OwnRequest Update(std::string url);
    OwnRequest(OwnRequest&&) = default;

    explicit operator bool() const { return fHandle != nullptr; }
    // For options of its own. Not for the address, the proxy, the name
    // lookup, the protocols, redirects, the body or the time in all: those
    // are the functions below.
    CURL* Handle() const { return fHandle.get(); }

    // "https" or "http,https", for the first address and for redirects, of
    // which at most this many are followed (none unless called).
    void Protocols(const char* first, const char* redirects, int most);
    // Asked for each address: without connected before anything is looked up,
    // then with the address it is connected to ("" through a proxy, whose own
    // address says nothing) before the request is sent.
    void OnlyIf(std::function<bool(const std::string& url, const std::string& connected)>);
    void Body(curl_write_callback, void* context); // not a redirect's
    void TimeLimit(std::chrono::milliseconds); // with the redirects

    CURLcode Perform();
    // Of the last answer, also when it failed; 0 for none.
    long Status() const { return fStatus; }
    const std::string& URL() const { return fURL; }
    // After Perform failed, in words.
    const std::string& Error() const { return fError; }

private:
    friend void UseProxySignIn(CURL*, const std::string&, const std::string&, const std::string&);
    static size_t Write(char*, size_t, size_t, void*);
    static int Connected(void*, char*, char*, int, int);
    bool Allowed(const char* protocols) const;
    CURLcode Fail(CURLcode, const char* why);

    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> fHandle;
    std::string fURL, fError;
    RequestWay fWay;
    std::function<bool(const std::string&, const std::string&)> fOnlyIf;
    std::string fFirst = "https", fRedirects = "https";
    int fMost = 0;
    curl_write_callback fBody = nullptr;
    void* fBodyContext = nullptr;
    std::chrono::milliseconds fLimit { 0 };
    long fStatus = 0;
    bool fProxied = false;
    std::string fSignIn; // the account it sends to the proxy; empty for none
};
}
