// Locked spaces (#1377, core/SpaceLock.h). Kotlin: works.airos.summit.browser.SpaceLockNative. Which spaces are locked comes
// with SummitCore.sidebar().
#include "core/Profile.h"
#include "core/SpaceLock.h"
#include "core/Spaces.h"
#include "core/TabHygiene.h"

#include <jni.h>

#include <mutex>
#include <string>

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {
std::string ToString(JNIEnv* env, jstring value)
{
    const char* text = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    std::string result = text ? text : "";
    if (text) env->ReleaseStringUTFChars(value, text);
    return result;
}
}

namespace spacelock = summit::spacelock;
#define LOCK_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_SpaceLockNative_##name

// "": the one space of a profile without any, which becomes a real one.
LOCK_JNI(jboolean, add)(JNIEnv* env, jclass, jstring space)
{
    auto id = ToString(env, space);
    std::lock_guard lock(gLock);
    if (gProfile.spaces.empty() && id.empty()) {
        id = summit::kDefaultSpaceID;
        gProfile.spaces.emplace(id, summit::Space { summit::kDefaultSpaceName, "", "", 0 });
    }
    return spacelock::AddLock(gProfile, id);
}

LOCK_JNI(jboolean, remove)(JNIEnv* env, jclass, jstring space)
{
    std::lock_guard lock(gLock);
    return spacelock::RemoveLock(gProfile, ToString(env, space));
}

// Only after the person was asked.
LOCK_JNI(void, unlock)(JNIEnv* env, jclass, jstring space)
{
    std::lock_guard lock(gLock);
    spacelock::Unlock(gProfile, ToString(env, space), summit::TabUseNow());
}

// "" for all.
LOCK_JNI(jboolean, lock)(JNIEnv* env, jclass, jstring space)
{
    const auto id = ToString(env, space);
    std::lock_guard lock(gLock);
    return id.empty() ? spacelock::LockAll(gProfile) : spacelock::Lock(gProfile, id);
}

LOCK_JNI(void, used)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    spacelock::Used(gProfile, summit::TabUseNow());
}

// Locks what was not used for long enough: whether it did.
LOCK_JNI(jboolean, lockUnused)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return spacelock::LockUnused(gProfile, summit::TabUseNow());
}

// Seconds until something is to be locked, -1 for never.
LOCK_JNI(jlong, delay)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return summit::CleanUpDelay(spacelock::NextLock(gProfile), summit::TabUseNow());
}

LOCK_JNI(jint, minutes)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return gProfile.spaceLocks.minutes;
}

LOCK_JNI(jboolean, withScreen)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return gProfile.spaceLocks.withScreen;
}

LOCK_JNI(void, set)(JNIEnv*, jclass, jint minutes, jboolean withScreen)
{
    std::lock_guard lock(gLock);
    gProfile.spaceLocks.minutes = minutes;
    gProfile.spaceLocks.withScreen = withScreen;
}
