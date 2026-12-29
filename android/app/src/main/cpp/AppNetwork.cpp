// The network settings of Summit's own requests: the proxy and the secure DNS
// of the tabs' sessions (core/RequestRoute), for core/OwnRequest and for the
// sync helper. Kotlin:
// works.airos.summit.core.SummitCore.
#include "AppNetwork.h"

#include "core/OwnRequest.h"
#include "core/Profile.h"
#include "core/RequestRoute.h"

#include <curl/curl.h>
#include <jni.h>
#include <nlohmann/json.hpp>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>

// Of SummitCoreJni.cpp.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace summit::android {
namespace {
namespace net = summit::network;

struct Way {
    std::optional<net::ProxySettings> proxy; // null until it is known
    net::ResolvedDNS dns;
    // What the person answered to a proxy, by its "host:port". Only here.
    std::map<std::string, std::pair<std::string, std::string>> signIns;
};
// Not under gLock: requests leave on threads of their own.
std::mutex gWayLock;
std::condition_variable gWayKnown;
Way gOrdinary, gPrivate;
thread_local bool tPrivate = false;

// Services start before the way is known: an extension's proxy is there once
// the extension has loaded. A request waits for it on its own thread, longer
// than Extensions.kt takes at most, so that no list is missing until its next
// try. The app's main thread, which finds the way, never waits.
Way CurrentWay()
{
    std::unique_lock lock(gWayLock);
    const auto& way = tPrivate ? gPrivate : gOrdinary;
    if (gettid() != getpid()) gWayKnown.wait_for(lock, std::chrono::seconds(30), [&] { return way.proxy.has_value(); });
    return way;
}

std::string Lower(std::string text)
{
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool Give(CURL* curl, const Way& way, const std::string& url, bool& proxied)
{
    if (!way.proxy) return false;
    auto route = net::RouteFor(*way.proxy, way.dns, url);
    if (const auto known = way.signIns.find(net::ProxyServer(route.proxy)); known != way.signIns.end())
        std::tie(route.proxyUser, route.proxyPassword) = known->second;
    if (curl_easy_setopt(curl, CURLOPT_PROXY, route.proxy.c_str()) != CURLE_OK
        || curl_easy_setopt(curl, CURLOPT_NOPROXY, route.noProxy.c_str()) != CURLE_OK
        || curl_easy_setopt(curl, CURLOPT_DOH_URL, route.dnsURL.empty() ? nullptr : route.dnsURL.c_str()) != CURLE_OK)
        return false;
    // libcurl reads the list when the request starts, and the handle keeps no
    // copy: the thread keeps it until its next request.
    thread_local std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> addresses(nullptr, curl_slist_free_all);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> next(
        route.dnsAddresses.empty() ? nullptr : curl_slist_append(nullptr, route.dnsAddresses.c_str()), curl_slist_free_all);
    if (curl_easy_setopt(curl, CURLOPT_RESOLVE, next.get()) != CURLE_OK) return false;
    addresses = std::move(next);
    proxied = !route.proxy.empty();
    if (!proxied) return true;
    // Android's trusted roots, for a proxy that is reached over TLS.
    curl_easy_setopt(curl, CURLOPT_PROXY_CAPATH, access("/apex/com.android.conscrypt/cacerts", R_OK) == 0
        ? "/apex/com.android.conscrypt/cacerts" : "/system/etc/security/cacerts");
    if (!route.proxyUser.empty() || !route.proxyPassword.empty()) {
        curl_easy_setopt(curl, CURLOPT_PROXYAUTH, CURLAUTH_ANY);
        curl_easy_setopt(curl, CURLOPT_PROXYUSERNAME, route.proxyUser.c_str());
        curl_easy_setopt(curl, CURLOPT_PROXYPASSWORD, route.proxyPassword.c_str());
    }
    return true;
}

// False when the settings cannot be followed: then nothing leaves.
bool Follow(CURL* curl, const std::string& url, bool& proxied)
{
    return Give(curl, CurrentWay(), url, proxied);
}

// A proxy that refused a name and password gets them no more: many requests
// would each send them, and a proxy can lock an account.
void Refused()
{
    std::lock_guard lock(gWayLock);
    (tPrivate ? gPrivate : gOrdinary).signIns.clear();
}

std::optional<summit::sync::HelperNetwork> ForSync(const std::vector<std::string>& hosts)
{
    const auto way = CurrentWay();
    if (!way.proxy) return summit::sync::HelperNetwork { .refuse = "Summit is still starting. Try again in a moment." };
    auto network = net::HelperNetworkFor(*way.proxy, way.dns, hosts);
    if (const auto known = way.signIns.find(net::ProxyServer(network.proxy)); known != way.signIns.end())
        std::tie(network.proxyUser, network.proxyPassword) = known->second;
    return network;
}

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value) return { };
    const char* characters = env->GetStringUTFChars(value, nullptr);
    std::string result = characters ? characters : "";
    if (characters) env->ReleaseStringUTFChars(value, characters);
    return result;
}

std::string UTF8(JNIEnv* env, jbyteArray value)
{
    std::string text(value ? env->GetArrayLength(value) : 0, '\0');
    if (!text.empty()) env->GetByteArrayRegion(value, 0, static_cast<jsize>(text.size()), reinterpret_cast<jbyte*>(text.data()));
    return text;
}

} // namespace

std::optional<net::ProxySettings> SessionProxy(const std::string& value, bool privateTab)
{
    if (privateTab) {
        std::lock_guard lock(gLock);
        if (gProfile.OwnPrivateProxy()) return gProfile.privateProxy;
    }
    if (!value.empty()) {
        auto proxy = net::ProxyFromExtension(nlohmann::json::parse(value, nullptr, false));
        // The engine runs no proxy script here: such a session would have no proxy at all.
        if (proxy && proxy->mode == "pac") proxy.reset();
        return proxy;
    }
    std::lock_guard lock(gLock);
    return gProfile.network.proxy;
}

void OpenAppNetwork()
{
    net::SetOwnRequestWay(Follow);
    net::SetProxyRefused(Refused);
    summit::sync::SetHelperNetworkSource(ForSync);
}

net::RequestWay OrdinaryWay() { return Follow; }

PrivateRequests::PrivateRequests(bool on)
    : fBefore(tPrivate)
{
    tPrivate = on;
}

PrivateRequests::~PrivateRequests()
{
    tPrivate = fBefore;
}

} // namespace summit::android

using namespace summit::android;

// What the ordinary and the private tabs' sessions have now: their proxies as
// SessionProxy takes them (null: not known yet), the one they have without an
// extension, and the network's name servers.
extern "C" JNIEXPORT void JNICALL Java_works_airos_summit_core_SummitCore_setRequestNetwork(JNIEnv* env, jclass, jstring ordinary,
    jstring privateTabs, jstring withoutExtension, jstring nameServersJson)
{
    std::vector<std::string> servers;
    if (auto list = nlohmann::json::parse(ToString(env, nameServersJson), nullptr, false); list.is_array())
        for (const auto& server : list)
            if (server.is_string()) servers.push_back(server.get<std::string>());
    summit::network::ResolvedDNS dns;
    {
        std::lock_guard lock(gLock);
        dns = summit::network::ResolveSecureDNS(gProfile.network.dns, servers);
    }
    const auto usual = SessionProxy(ToString(env, withoutExtension));
    std::lock_guard lock(gWayLock);
    for (auto [way, value] : { std::pair { &gOrdinary, ordinary }, std::pair { &gPrivate, privateTabs } }) {
        if (!value) continue;
        // One of an extension that cannot be followed: the usual one, as for the session.
        way->proxy = SessionProxy(ToString(env, value), way == &gPrivate);
        if (!way->proxy) way->proxy = usual;
    }
    gOrdinary.dns = gPrivate.dns = std::move(dns);
    gWayKnown.notify_all();
}

// The session's proxy for this particular address, including extensions and bypasses.
// Only the endpoint is needed to distinguish a dead proxy from a site error.
extern "C" JNIEXPORT jstring JNICALL Java_works_airos_summit_core_SummitCore_proxyForLoad(JNIEnv* env, jclass, jboolean isPrivate, jstring url)
{
    std::lock_guard lock(gWayLock);
    const auto& proxy = (isPrivate ? gPrivate : gOrdinary).proxy;
    const auto address = proxy ? summit::network::ProxyFor(*proxy, ToString(env, url)).value_or("") : std::string();
    return env->NewStringUTF(address.c_str());
}

// The person's answer to a proxy, until Summit ends; private: a private tab's.
extern "C" JNIEXPORT void JNICALL Java_works_airos_summit_core_SummitCore_proxySignedIn(JNIEnv* env, jclass, jboolean isPrivate,
    jstring host, jint port, jbyteArray user, jbyteArray password)
{
    auto server = Lower(ToString(env, host)) + ":" + std::to_string(port);
    std::lock_guard lock(gWayLock);
    (isPrivate ? gPrivate : gOrdinary).signIns[std::move(server)] = { UTF8(env, user), UTF8(env, password) };
}

// Private browsing ended.
extern "C" JNIEXPORT void JNICALL Java_works_airos_summit_core_SummitCore_forgetPrivateProxySignIns(JNIEnv*, jclass)
{
    std::lock_guard lock(gWayLock);
    gPrivate.signIns.clear();
}
