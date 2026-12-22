// What the Android app does to pages by the shared rules: Dark Pages (#739,
// core/DarkPages.h). Kotlin: works.airos.summit.browser.PagesNative. Main
// thread only.
#include "core/DarkPages.h"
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

// ASCII only: NewStringUTF takes modified UTF-8.
jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// What the private tabs' pages say, until the last of them closes.
summit::darkpages::Verdicts gPrivateSites;

summit::darkpages::Verdicts& Sites(bool privateTab) { return privateTab ? gPrivateSites : gProfile.darkPageSites; }

} // namespace

#define PAGES_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_PagesNative_##name

PAGES_JNI(jstring, darkScripts)(JNIEnv* env, jclass)
{
    return ToJava(env, json::array({ summit::darkpages::kWorldName, summit::darkpages::kHandlerName, summit::darkpages::kScript, summit::darkpages::kStopScript,
        summit::darkpages::StyleSheet() }));
}

// The URL patterns of the pages to darken.
PAGES_JNI(jstring, darkPatterns)(JNIEnv* env, jclass, jboolean privateTab)
{
    std::lock_guard lock(gLock);
    auto patterns = summit::darkpages::Patterns(gProfile.darkPages, Sites(privateTab));
    // A site taken for dark that the person darkened (SetSite) has Page Tweaks' dark style, which is the same one.
    for (const auto& [host, tweak] : gProfile.pageTweaks)
        if (tweak.dark) patterns.push_back("*://" + host + "/*");
    return ToJava(env, patterns);
}

// Whether the patterns changed; the profile is to be saved when unsaved() says so.
PAGES_JNI(jboolean, darkMessage)(JNIEnv* env, jclass, jstring text, jboolean privateTab)
{
    const auto report = summit::darkpages::ParseMessage(ToString(env, text));
    std::lock_guard lock(gLock);
    return report && Sites(privateTab).Learn(*report, std::time(nullptr));
}

PAGES_JNI(jboolean, darkUnsaved)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return gProfile.darkPageSites.TakeUnsaved();
}

PAGES_JNI(void, forgetPrivateDark)(JNIEnv*, jclass) { gPrivateSites.Clear(); }

PAGES_JNI(jboolean, darkens)(JNIEnv* env, jclass, jstring url, jboolean privateTab)
{
    std::lock_guard lock(gLock);
    return summit::darkpages::Darkens(gProfile.darkPages, Sites(privateTab), gProfile.pageTweaks, summit::PageTweakHost(ToString(env, url)));
}

PAGES_JNI(jboolean, setDarkSite)(JNIEnv* env, jclass, jstring url, jboolean privateTab, jboolean dark)
{
    std::lock_guard lock(gLock);
    return summit::darkpages::SetSite(gProfile.darkPages, Sites(privateTab), gProfile.pageTweaks, summit::PageTweakHost(ToString(env, url)), dark);
}
