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
void OpenSinceLastVisit(const std::filesystem::path& profileDirectory, bool enabled, int keepDays)
{
    auto store = std::make_shared<sincelastvisit::Store>(profileDirectory / "since-last-visit");
    {
        std::lock_guard lock(gStoreLock);
        gStore = store;
    }
    // Pages not visited for longer than the setting, a while after start.
    std::thread([store, enabled, keepDays] {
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

void ForgetSinceLastVisitSite(const std::string& site)
{
    if (auto store = Store())
        std::thread([store, site] { store->ForgetSite(site); }).detach();
}
} // namespace summit::android

#define SUMMIT_SLV_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_SinceLastVisitNative_##name

SUMMIT_SLV_JNI(jstring, script)(JNIEnv* env, jclass)
{
    return env->NewStringUTF(summit::sincelastvisit::kSinceLastVisitScript);
}

// A page script message: {"reply": what the page gets, "turnedOff": true
// when the site was just turned off (the profile then needs saving)}.
SUMMIT_SLV_JNI(jstring, handle)(JNIEnv* env, jclass, jstring pageURL, jstring body, jboolean unrecorded, jint container)
{
    auto store = Store();
    summit::SinceLastVisitPreferences preferences;
    {
        std::lock_guard lock(gLock);
        preferences = gProfile.sinceLastVisit;
    }
    nlohmann::json result = { { "reply", "{}" }, { "turnedOff", false } };
    if (store) {
        auto outcome = summit::sincelastvisit::Handle(*store, preferences, ToString(env, pageURL), ToString(env, body),
            summit::sincelastvisit::Now(), unrecorded, summit::sincelastvisit::ContainerPartition(container > 0 ? container : 0));
        result["reply"] = outcome.reply;
        if (!outcome.turnOff.empty()) {
            std::lock_guard lock(gLock);
            result["turnedOff"] = gProfile.sinceLastVisit.offSites.insert(outcome.turnOff).second;
        }
    }
    return env->NewStringUTF(result.dump().c_str());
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
