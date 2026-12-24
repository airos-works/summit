#include "OwnRequest.h"
#include "NetworkSettings.h"
#include "ProxyTries.h"
#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <mutex>
#include <utility>
#ifdef _WIN32
#include "WindowsTrust.h"
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace summit::network {
namespace {
std::mutex gLock;
std::condition_variable gGiven;
RequestWay gWay;
std::function<void()> gRefused;
ProxyTries gTries;

std::string Account(const std::string& proxy, const std::string& user, const std::string& password)
{
    return proxy + '\n' + user + '\n' + password;
}

#if defined(SUMMIT_LINUX_DESKTOP)
bool OnMainThread() { return gettid() == getpid(); }
#elif defined(_WIN32)
// The one that starts the program.
const DWORD gMainThread = GetCurrentThreadId();
bool OnMainThread() { return GetCurrentThreadId() == gMainThread; }
#endif

// Whether the proxy said no to a name and password that it was sent.
bool ProxyRefused(CURL* curl, long status, bool proxied, bool signedIn)
{
    if (signedIn) {
        long connect = 0;
        curl_easy_getinfo(curl, CURLINFO_HTTP_CONNECTCODE, &connect);
        return proxied && (connect == 407 || status == 407);
    }
#if LIBCURL_VERSION_NUM >= 0x080c00
    long connect = 0, sent = 0;
    curl_easy_getinfo(curl, CURLINFO_HTTP_CONNECTCODE, &connect);
    curl_easy_getinfo(curl, CURLINFO_PROXYAUTH_USED, &sent);
    return proxied && sent && (connect == 407 || status == 407);
#else
    static_cast<void>(curl), static_cast<void>(status), static_cast<void>(proxied);
    return false; // libcurl does not say whether it had any to send
#endif
}

// A platform whose settings still come by SetCurlHook has that one followed.
bool ByTheHook(CURL* curl, const std::string& url, bool& proxied)
{
    proxied = false;
    ApplyToCurl(curl, url);
    return true;
}

RequestWay OwnWay()
{
    std::unique_lock lock(gLock);
#if defined(SUMMIT_LINUX_DESKTOP) || defined(_WIN32)
    // A request at the start waits for the settings: failing, it would be
    // tried again only after half an hour or more.
    // Never the main thread, which gives them.
    if (!gWay && !OnMainThread()) gGiven.wait_for(lock, std::chrono::minutes(1), [] { return gWay != nullptr; });
    if (!gWay) return [](CURL*, const std::string&, bool&) { return false; };
#endif
    return gWay ? gWay : ByTheHook;
}
}

void SetOwnRequestWay(RequestWay way)
{
    {
        std::lock_guard lock(gLock);
        gWay = std::move(way);
    }
    gGiven.notify_all();
}

void SetProxyRefused(std::function<void()> refused)
{
    std::lock_guard lock(gLock);
    gRefused = std::move(refused);
}

void UseProxySignIn(CURL* curl, const std::string& proxy, const std::string& user, const std::string& password)
{
    auto account = Account(proxy, user, password);
    if (!gTries.Enter(account)) return;
    curl_easy_setopt(curl, CURLOPT_PROXYUSERNAME, user.c_str());
    curl_easy_setopt(curl, CURLOPT_PROXYPASSWORD, password.c_str());
    curl_easy_setopt(curl, CURLOPT_PROXYAUTH, static_cast<long>(CURLAUTH_ANY));
    char* request = nullptr;
    curl_easy_getinfo(curl, CURLINFO_PRIVATE, &request);
    if (request) reinterpret_cast<OwnRequest*>(request)->fSignIn = std::move(account);
    else gTries.Done(account, ProxyTries::Outcome::Unclear);
}

bool ProxySignInWorks(const std::string& proxy, const std::string& user, const std::string& password)
{
    return gTries.Works(Account(proxy, user, password));
}

void ForgetProxyTries()
{
    gTries.Forget();
}

OwnRequest::OwnRequest(std::string url)
    : OwnRequest(std::move(url), RequestWay())
{
}

OwnRequest OwnRequest::Update(std::string url)
{
    return OwnRequest(std::move(url), [](CURL* curl, const std::string& url, bool& proxied) {
        if (!HasUpdateCurlHook()) return OwnWay()(curl, url, proxied);
        proxied = true;
        return ApplyToUpdateCurl(curl, url);
    });
}

OwnRequest::OwnRequest(std::string url, RequestWay way)
    : fHandle(nullptr, curl_easy_cleanup)
    , fURL(std::move(url))
    , fWay(std::move(way))
{
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    fHandle.reset(curl_easy_init());
    if (!fHandle) return;
    auto* curl = fHandle.get();
    curl_easy_setopt(curl, CURLOPT_USERAGENT, kBackgroundUserAgent);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
#ifdef __ANDROID__
    // Android's trusted roots (libcurl has no default there): the updatable
    // Conscrypt copy (Android 14 and later), else the system's.
    curl_easy_setopt(curl, CURLOPT_CAPATH, access("/apex/com.android.conscrypt/cacerts", R_OK) == 0
        ? "/apex/com.android.conscrypt/cacerts" : "/system/etc/security/cacerts");
#elif defined(SUMMIT_LINUX_DESKTOP)
    // Summit for Linux links its own libcurl, built without a bundle path:
    // the distribution's trusted roots (Debian and Ubuntu, Fedora, openSUSE).
    for (const char* bundle : {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
             "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem"}) {
        if (access(bundle, R_OK) == 0) {
            curl_easy_setopt(curl, CURLOPT_CAINFO, bundle);
            break;
        }
    }
#elif defined(_WIN32)
    // Windows' trusted roots, and those it fetches when they are first needed.
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));
    curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, +[](CURL*, void* context, void*) {
        Summit::enableWindowsRootUpdates(static_cast<ssl_ctx_st*>(context));
        return CURLE_OK;
    });
#endif
}

void OwnRequest::Protocols(const char* first, const char* redirects, int most)
{
    fFirst = first;
    fRedirects = redirects;
    fMost = most;
}

void OwnRequest::OnlyIf(std::function<bool(const std::string&, const std::string&)> allowed)
{
    fOnlyIf = std::move(allowed);
}

void OwnRequest::Body(curl_write_callback write, void* context)
{
    fBody = write;
    fBodyContext = context;
}

void OwnRequest::TimeLimit(std::chrono::milliseconds limit)
{
    fLimit = limit;
}

bool OwnRequest::Allowed(const char* protocols) const
{
    auto scheme = fURL.substr(0, std::min(fURL.find("://"), fURL.size()));
    std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](unsigned char c) { return std::tolower(c); });
    return scheme == "https" || (scheme == "http" && std::string(protocols).starts_with("http,"));
}

CURLcode OwnRequest::Fail(CURLcode code, const char* why)
{
    fStatus = 0;
    fError = why;
    return code;
}

size_t OwnRequest::Write(char* data, size_t size, size_t count, void* context)
{
    auto& request = *static_cast<OwnRequest*>(context);
    long status = 0;
    curl_easy_getinfo(request.fHandle.get(), CURLINFO_RESPONSE_CODE, &status);
    if (request.fMost && status >= 300 && status < 400) return size * count;
    return request.fBody ? request.fBody(data, size, count, request.fBodyContext) : size * count;
}

int OwnRequest::Connected(void* context, char* address, char*, int, int)
{
    auto& request = *static_cast<OwnRequest*>(context);
    // The proxy has opened the way to an https address: the others need not
    // wait for the whole answer.
    if (!request.fSignIn.empty() && request.fURL.starts_with("https:")) gTries.Done(request.fSignIn, ProxyTries::Outcome::Works);
    if (!request.fOnlyIf || request.fOnlyIf(request.fURL, request.fProxied || !address ? "" : address)) return CURL_PREREQFUNC_OK;
    return CURL_PREREQFUNC_ABORT;
}

CURLcode OwnRequest::Perform()
{
    if (!fHandle) return Fail(CURLE_FAILED_INIT, "The request could not be started.");
    auto* curl = fHandle.get();
    char error[CURL_ERROR_SIZE] = {};
    struct ErrorBuffer {
        CURL* curl;
        ~ErrorBuffer() { curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, nullptr); }
    } buffer { curl };
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, Write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, this);
    curl_easy_setopt(curl, CURLOPT_PREREQFUNCTION, Connected);
    curl_easy_setopt(curl, CURLOPT_PREREQDATA, this);
    const auto end = std::chrono::steady_clock::now() + fLimit;
    for (int redirects = 0;; ++redirects) {
        const char* protocols = redirects ? fRedirects.c_str() : fFirst.c_str();
        if (!Allowed(protocols)) return Fail(CURLE_UNSUPPORTED_PROTOCOL, "The address is not one that may be asked.");
        if (fOnlyIf && !fOnlyIf(fURL, {})) return Fail(CURLE_ABORTED_BY_CALLBACK, "The address is not one that may be asked.");
        if (fLimit.count()) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
            if (left <= 0) return Fail(CURLE_OPERATION_TIMEDOUT, "No answer in time.");
            curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(left));
        }
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, protocols);
        // What the way gives, from nothing: the address before can have had
        // a proxy or a secure DNS that this one does not.
        for (auto option : {CURLOPT_PROXYUSERNAME, CURLOPT_PROXYPASSWORD, CURLOPT_DOH_URL}) curl_easy_setopt(curl, option, nullptr);
        curl_easy_setopt(curl, CURLOPT_RESOLVE, nullptr);
        fProxied = false;
        fSignIn.clear();
        curl_easy_setopt(curl, CURLOPT_PRIVATE, this);
        // The settings of this moment: they can change during the redirects.
        if (!(fWay ? fWay : OwnWay())(curl, fURL, fProxied)) {
            if (!fSignIn.empty()) gTries.Done(fSignIn, ProxyTries::Outcome::Unclear);
            return Fail(CURLE_COULDNT_RESOLVE_PROXY, "The proxy or DNS setting cannot be followed.");
        }
        curl_easy_setopt(curl, CURLOPT_URL, fURL.c_str());
        error[0] = 0;
        const CURLcode code = curl_easy_perform(curl);
        if (code != CURLE_OK) Fail(code, *error ? error : curl_easy_strerror(code));
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &fStatus);
        const bool refusedSignIn = ProxyRefused(curl, fStatus, fProxied, !fSignIn.empty());
        if (!fSignIn.empty()) {
            // Open, the proxy took it, whatever the server beyond did.
            long opened = 0;
            curl_easy_getinfo(curl, CURLINFO_HTTP_CONNECTCODE, &opened);
            gTries.Done(fSignIn, refusedSignIn ? ProxyTries::Outcome::Refused
                : code == CURLE_OK || opened / 100 == 2 ? ProxyTries::Outcome::Works : ProxyTries::Outcome::Unclear);
        }
        if (refusedSignIn) {
            std::unique_lock lock(gLock);
            const auto refused = gRefused;
            lock.unlock();
            if (refused) refused();
        }
        if (code != CURLE_OK) return code;
        char* next = nullptr;
        if (!fMost || fStatus < 300 || fStatus >= 400 || curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &next) != CURLE_OK || !next)
            return CURLE_OK;
        if (redirects == fMost) return Fail(CURLE_TOO_MANY_REDIRECTS, "Too many redirects.");
        fURL = next;
    }
}
}
