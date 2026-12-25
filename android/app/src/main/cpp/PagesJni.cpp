// What the Android app does to pages by the shared rules: automatic Picture
// in Picture (#719, core/AutoPictureInPicture.h), Dark Pages (#739,
// core/DarkPages.h) and forms sent again (#912, core/FormResend.h). Kotlin: works.airos.summit.browser.PagesNative. Main
// thread only.
#include "core/AutoPictureInPicture.h"
#include "core/DarkPages.h"
#include "core/FormResend.h"
#include "core/Profile.h"
#include "ui/PageScripts.h"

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

summit::autopip::Controller gPicture;
// What the private tabs' pages say, until the last of them closes.
summit::darkpages::Verdicts gPrivateSites;

summit::darkpages::Verdicts& Sites(bool privateTab) { return privateTab ? gPrivateSites : gProfile.darkPageSites; }

} // namespace

#define PAGES_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_PagesNative_##name

// ---- Automatic Picture in Picture ----

PAGES_JNI(jstring, pictureScripts)(JNIEnv* env, jclass)
{
    // With the marks first, the engine finds the video by what the page cannot see.
    return ToJava(env, json::array({ summit::autopip::kWorldName, summit::autopip::kHandlerName,
        std::string(summit::kVideoMarks) + "\n" + summit::autopip::kScript, summit::autopip::kStopScript }));
}

PAGES_JNI(void, pictureMessage)(JNIEnv* env, jclass, jlong tab, jstring text) { gPicture.PageMessage(tab, ToString(env, text)); }
PAGES_JNI(void, picturePageGone)(JNIEnv*, jclass, jlong tab) { gPicture.PageGone(tab); }

// The token of the video to show, or "".
PAGES_JNI(jstring, pictureTabLeft)(JNIEnv* env, jclass, jlong tab, jstring url, jboolean audible, jboolean muted, jboolean capturing)
{
    std::lock_guard lock(gLock);
    const summit::autopip::TabState state { ToString(env, url), static_cast<bool>(audible), static_cast<bool>(muted), static_cast<bool>(capturing), false };
    return env->NewStringUTF(gPicture.TabLeft(tab, state, gProfile.autoPictureInPicture).value_or("").c_str());
}

PAGES_JNI(jboolean, pictureTabShown)(JNIEnv*, jclass, jlong tab) { return gPicture.TabShown(tab); }
PAGES_JNI(void, pictureClosed)(JNIEnv*, jclass, jboolean byPerson) { gPicture.Closed(byPerson); }

PAGES_JNI(jboolean, pictureAllowed)(JNIEnv* env, jclass, jstring url)
{
    std::lock_guard lock(gLock);
    return summit::autopip::AllowedOn(gProfile.autoPictureInPicture, ToString(env, url));
}

PAGES_JNI(jboolean, setPictureAllowed)(JNIEnv* env, jclass, jstring url, jboolean allowed)
{
    std::lock_guard lock(gLock);
    return summit::autopip::SetAllowedOn(gProfile.autoPictureInPicture, ToString(env, url), allowed);
}

// The sites it is off for.
PAGES_JNI(jstring, pictureOffSites)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, gProfile.autoPictureInPicture.offSites);
}

// ---- Dark Pages ----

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

// ---- A form that would be sent again (#912): FormResends.kt ----

#define FORM_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_FormResendNative_##name

namespace {
std::string Bytes(JNIEnv* env, jbyteArray value)
{
    std::string result(value ? env->GetArrayLength(value) : 0, 0);
    if (value)
        env->GetByteArrayRegion(value, 0, static_cast<jsize>(result.size()), reinterpret_cast<jbyte*>(result.data()));
    return result;
}
}

FORM_JNI(jint, decide)(JNIEnv*, jclass, jint start, jboolean onScreen, jboolean questionOpen, jboolean refused)
{
    summit::FormResendFacts facts;
    facts.start = start == 1 ? summit::LoadStart::Person : start == 2 ? summit::LoadStart::Summit : summit::LoadStart::Page;
    facts.onScreen = onScreen;
    facts.questionOpen = questionOpen;
    facts.refused = refused;
    switch (summit::BeforeFormIsSentAgain(facts)) {
    case summit::FormResend::Ask:
        return 1;
    case summit::FormResend::ShowTabAndAsk:
        return 2;
    default:
        return 0;
    }
}

FORM_JNI(jstring, question)(JNIEnv* env, jclass, jbyteArray url)
{
    const auto text = summit::AskToSendFormAgain(Bytes(env, url));
    return ToJava(env, { { "title", text.title }, { "text", text.text }, { "confirm", text.confirm }, { "cancel", text.cancel } });
}
