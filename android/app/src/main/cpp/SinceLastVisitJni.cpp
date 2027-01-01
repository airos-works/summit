// Since Last Visit for Android (docs/since-last-visit.md), as air/OS's
// (src/ui/BrowserWindowSinceLastVisit.cpp): the page script, its messages
// (on the caller's thread: SinceLastVisit.kt runs them on a worker) and the
// remembered pages, for works.airos.summit.browser.SinceLastVisitNative.
#include "SinceLastVisitJni.h"

#include "core/Profile.h"
#include "core/SinceLastVisit.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>

// SummitCoreJni.cpp's.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {
std::mutex gStoreLock;
std::shared_ptr<summit::sincelastvisit::Store> gStore;

std::shared_ptr<summit::sincelastvisit::Store> Store()
{
    std::lock_guard lock(gStoreLock);
    return gStore;
}

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value)
        return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string text = chars ? chars : "";
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    return text;
}
} // namespace

namespace summit::android {
// For the watched pages (PageWatchJni.cpp), which are files beside the tracked ones.
std::shared_ptr<sincelastvisit::Store> SinceLastVisitStore()
{
    return Store();
}

void OpenSinceLastVisit(const std::filesystem::path& profileDirectory, bool enabled, int keepDays)
{
    auto store = std::make_shared<sincelastvisit::Store>(profileDirectory / "since-last-visit");
    {
        std::lock_guard lock(gStoreLock);
        gStore = store;
    }
    // The tracked pages are read at once (the menu asks whether a page is
    // tracked); those not visited for longer than the setting go a while
    // after start.
    std::thread([store, enabled, keepDays] {
        store->Load();
        std::this_thread::sleep_for(std::chrono::seconds(20));
        if (enabled)
            store->Prune(sincelastvisit::Now(), keepDays);
        else
            store->ForgetAll();
    }).detach();
}

// On a thread of their own: the callers hold the profile's lock, and
// removing many files takes a while.
void ForgetSinceLastVisit(int64_t since)
{
    auto store = Store();
    if (!store)
        return;
    std::thread([store, since] {
        if (since <= 0)
            store->ForgetAll();
        else
            store->ForgetVisitedBetween(since * 1000, std::numeric_limits<int64_t>::max());
    }).detach();
}

// Before it returns: Summit may quit next.
void ForgetSinceLastVisitBetween(int64_t since, int64_t until)
{
    auto store = Store();
    if (!store)
        return;
    constexpr auto kLast = std::numeric_limits<int64_t>::max();
    if (since <= 0 && until == kLast)
        store->ForgetAll();
    else
        store->ForgetVisitedBetween(since > 0 ? since * 1000 : 0, until > kLast / 1000 ? kLast : until * 1000);
}

void ForgetSinceLastVisitSite(const std::string& site)
{
    if (auto store = Store())
        std::thread([store, site] { store->ForgetSite(site); }).detach();
}
} // namespace summit::android

#define SUMMIT_SLV_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_SinceLastVisitNative_##name

SUMMIT_SLV_JNI(jstring, script)(JNIEnv* env, jclass)
{
    return env->NewStringUTF(summit::sincelastvisit::PageScript());
}

SUMMIT_SLV_JNI(jstring, trackScript)(JNIEnv* env, jclass)
{
    return env->NewStringUTF(summit::sincelastvisit::TrackScript());
}

namespace {
summit::SinceLastVisitPreferences Preferences()
{
    std::lock_guard lock(gLock);
    return gProfile.sinceLastVisit;
}
std::string Partition(jint container)
{
    return summit::sincelastvisit::ContainerPartition(container > 0 ? container : 0);
}
} // namespace

// A page script message: {"reply": what the page gets}.
SUMMIT_SLV_JNI(jstring, handle)(JNIEnv* env, jclass, jstring pageURL, jstring body, jboolean unrecorded, jint container)
{
    auto store = Store();
    nlohmann::json result = { { "reply", "{}" } };
    if (store)
        result["reply"] = summit::sincelastvisit::Handle(*store, Preferences(), ToString(env, pageURL), ToString(env, body),
            summit::sincelastvisit::Now(), unrecorded, Partition(container)).reply;
    return env->NewStringUTF(result.dump().c_str());
}

// The menu's Track Changes and Stop Tracking Changes.
SUMMIT_SLV_JNI(jboolean, canTrack)(JNIEnv* env, jclass, jstring pageURL, jboolean unrecorded)
{
    return summit::sincelastvisit::CanTrack(Preferences(), ToString(env, pageURL), unrecorded);
}

SUMMIT_SLV_JNI(jboolean, isTracked)(JNIEnv* env, jclass, jstring pageURL, jint container)
{
    auto store = Store();
    return store && summit::sincelastvisit::IsTracked(*store, ToString(env, pageURL), Partition(container));
}

// result: the track script's value, as evaluateJavascriptInWorld gives it.
SUMMIT_SLV_JNI(jboolean, track)(JNIEnv* env, jclass, jstring pageURL, jstring result, jboolean unrecorded, jint container)
{
    auto store = Store();
    return store && summit::sincelastvisit::TrackPage(*store, Preferences(), ToString(env, pageURL), ToString(env, result),
        summit::sincelastvisit::Now(), unrecorded, Partition(container));
}

SUMMIT_SLV_JNI(void, untrack)(JNIEnv* env, jclass, jstring pageURL, jint container)
{
    if (auto store = Store())
        summit::sincelastvisit::UntrackPage(*store, ToString(env, pageURL), Partition(container));
}

// The tracked pages, the last visited first: [{"key", "address", "container"}].
SUMMIT_SLV_JNI(jstring, pages)(JNIEnv* env, jclass)
{
    auto pages = nlohmann::json::array();
    if (auto store = Store()) {
        for (const auto& page : store->Pages()) {
            const std::string address(summit::sincelastvisit::KeyPage(page.key));
            const std::string partition = page.key.size() > address.size() ? page.key.substr(0, page.key.size() - address.size() - 1) : "";
            pages.push_back({ { "key", page.key }, { "address", address },
                { "container", partition.starts_with("container-") ? std::atoi(partition.c_str() + 10) : 0 } });
        }
    }
    return env->NewStringUTF(pages.dump().c_str());
}

SUMMIT_SLV_JNI(void, untrackKey)(JNIEnv* env, jclass, jstring key)
{
    if (auto store = Store())
        store->Untrack(ToString(env, key));
}

SUMMIT_SLV_JNI(jlong, count)(JNIEnv*, jclass)
{
    auto store = Store();
    return store ? static_cast<jlong>(store->Count()) : 0;
}

SUMMIT_SLV_JNI(void, forgetAll)(JNIEnv*, jclass)
{
    if (auto store = Store())
        store->ForgetAll();
}

// Clearing site data (Store::ForgetSiteData): sites and kept are JSON arrays
// of site names, since is seconds (0: all time).
SUMMIT_SLV_JNI(void, forgetSiteData)(JNIEnv* env, jclass, jstring sitesJson, jlong since, jstring keptJson)
{
    auto list = [&](jstring text) {
        std::vector<std::string> names;
        const auto parsed = nlohmann::json::parse(ToString(env, text), nullptr, false);
        if (parsed.is_array())
            for (const auto& name : parsed)
                if (name.is_string() && !name.get<std::string>().empty()) names.push_back(name);
        return names;
    };
    if (auto store = Store())
        store->ForgetSiteData(list(sitesJson), since > 0 ? static_cast<int64_t>(since) * 1000 : 0, list(keptJson));
}

SUMMIT_SLV_JNI(void, prune)(JNIEnv*, jclass, jint days)
{
    if (auto store = Store())
        store->Prune(summit::sincelastvisit::Now(), days);
}
