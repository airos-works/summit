// The Android app's off-the-record question (#345, Request-OTR) for the sites
// on Brave's list (resources/request-otr, and a request-otr.json of the same
// format in the profile folder), with core/RequestOtr's parser and site
// rules, as air/OS's. Kotlin: works.airos.summit.browser.OffTheRecordNative.
#include "core/RequestOtr.h"

#include <jni.h>

#include <mutex>
#include <set>
#include <string>

namespace {

std::mutex gOtrLock;
std::set<std::string> gOtrHosts;

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value)
        return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string result(chars ? chars : "");
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    return result;
}

} // namespace

#define SUMMIT_OTR_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_OffTheRecordNative_##name

// Adds a list's hosts; returns how many it had.
SUMMIT_OTR_JNI(jint, addList)(JNIEnv* env, jclass, jstring text)
{
    const auto hosts = summit::requestotr::ParseList(ToString(env, text));
    std::lock_guard lock(gOtrLock);
    gOtrHosts.insert(hosts.begin(), hosts.end());
    return static_cast<jint>(hosts.size());
}

SUMMIT_OTR_JNI(jstring, visitSite)(JNIEnv* env, jclass, jstring url)
{
    return env->NewStringUTF(summit::requestotr::VisitSite(ToString(env, url)).c_str());
}

// The site an off-the-record visit of url keeps to when url's host (or a
// domain above it) is listed, else "".
SUMMIT_OTR_JNI(jstring, listedSite)(JNIEnv* env, jclass, jstring urlString)
{
    const std::string url = ToString(env, urlString);
    const std::string site = summit::requestotr::VisitSite(url);
    if (site.empty())
        return env->NewStringUTF("");
    bool listed = false;
    {
        std::lock_guard lock(gOtrLock);
        for (const auto& host : gOtrHosts) {
            if (summit::requestotr::OnSite(url, host)) {
                listed = true;
                break;
            }
        }
    }
    return env->NewStringUTF(listed ? site.c_str() : "");
}
