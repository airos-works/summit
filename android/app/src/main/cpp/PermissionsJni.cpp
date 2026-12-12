// The Android app's site permissions with a duration (#344, #485), as air/OS's
// and Linux's: answers kept "for 24 hours" or "for a week" are saved with
// their end in the shared profile (Profile::SetSitePermission's until) and
// dropped once it passed; "this visit" stays in the app (Permissions.kt).
// Also the switch for preloading and connecting ahead (#416, the profile's
// preloadPages). Kotlin: works.airos.summit.browser.PermissionsNative.
#include "core/Profile.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <ctime>
#include <mutex>
#include <string>

using nlohmann::json;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {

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

jstring ToJava(JNIEnv* env, const std::string& value)
{
    return env->NewStringUTF(value.c_str());
}

int64_t Now()
{
    return static_cast<int64_t>(std::time(nullptr));
}

} // namespace

#define SUMMIT_PERMISSIONS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_PermissionsNative_##name

// Drops the answers whose time is up; true when one went (the app saves).
SUMMIT_PERMISSIONS_JNI(jboolean, dropExpired)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return !gProfile.DropExpiredSitePermissions(Now()).empty();
}

// Saves an answer ("allow" or "deny") until a time (seconds since 1970, 0 for
// always), or forgets it (""). False for permissions and origins the profile
// does not keep (screen sharing, the clipboard).
SUMMIT_PERMISSIONS_JNI(jboolean, setAnswer)(JNIEnv* env, jclass, jstring permission, jstring origin, jstring answer, jlong until)
{
    std::lock_guard lock(gLock);
    const std::string value = ToString(env, answer);
    std::optional<bool> allowed;
    if (value == "allow") allowed = true;
    else if (value == "deny") allowed = false;
    return gProfile.SetSitePermission(ToString(env, permission), ToString(env, origin), allowed, until > 0 ? until : 0);
}

// Whether the profile keeps answers for permission (SitePermissionNames).
SUMMIT_PERMISSIONS_JNI(jboolean, rememberable)(JNIEnv* env, jclass, jstring permission)
{
    const std::string name = ToString(env, permission);
    for (const auto& known : summit::SitePermissionNames()) {
        if (known == name)
            return JNI_TRUE;
    }
    return JNI_FALSE;
}

// Settings › Privacy › Preload pages and connect ahead (#416).
SUMMIT_PERMISSIONS_JNI(jboolean, preloadPages)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return gProfile.preloadPages;
}

SUMMIT_PERMISSIONS_JNI(void, setPreloadPages)(JNIEnv*, jclass, jboolean on)
{
    std::lock_guard lock(gLock);
    gProfile.preloadPages = on;
}
