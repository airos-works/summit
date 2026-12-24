// The Android app's bridge to Energy Saver (#626, core/EnergySaver.h; as
// linux/common/Energy.cpp). Kotlin: works.airos.summit.browser.EnergyNative.
#include "core/EnergySaver.h"
#include "core/Profile.h"

#include <dlfcn.h>
#include <jni.h>
#include <nlohmann/json.hpp>

#include <mutex>
#include <string>
#include <vector>

using nlohmann::json;
namespace energy = summit::energy;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {

// Functions of the engine, loaded (by wpeview) before a page exists.
void* EngineSymbol(const char* name)
{
    void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
    return webkit ? dlsym(webkit, name) : nullptr;
}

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

#define SUMMIT_ENERGY_JNI(type, name) \
    extern "C" JNIEXPORT type JNICALL Java_works_airos_summit_browser_EnergyNative_##name

// Whether Energy Saver saves now; gives it to the engine (pages' low power
// mode) and to Summit's own periodic work. A phone is on battery most of the
// day, so "battery" follows Android's Battery Saver, not the battery itself.
SUMMIT_ENERGY_JNI(jboolean, update)(JNIEnv*, jclass, jboolean batterySaver)
{
    energy::PowerState power;
    power.known = true;
    power.systemSaver = batterySaver;
    bool saving;
    {
        std::lock_guard lock(gLock);
        saving = energy::Saving(energy::ParseMode(gProfile.energySaver), power);
    }
    energy::SetSavingNow(saving);
    const auto setLowPowerMode = reinterpret_cast<void (*)(int)>(EngineSymbol("webkit_summit_set_low_power_mode"));
    if (setLowPowerMode)
        setLowPowerMode(saving);
    return saving;
}

// tabs: [{"id", "url", "used", "shown", "unloaded", "audible", "capturing",
// "discardable", "visit", "busy", "post", "form"}], times as now (ms).
// {"unload": the tab to unload now, or 0, "next": when to look again, or 0}.
SUMMIT_ENERGY_JNI(jstring, unload)(JNIEnv* env, jclass, jstring tabsJson, jlong now)
{
    std::vector<energy::Tab> tabs;
    const auto list = json::parse(ToString(env, tabsJson), nullptr, false);
    if (list.is_array())
        for (const auto& item : list) {
            energy::Tab tab;
            tab.id = item.value("id", uint64_t(0));
            tab.url = item.value("url", "");
            tab.lastUsed = item.value("used", int64_t(0));
            tab.shown = item.value("shown", false);
            tab.unloaded = item.value("unloaded", false);
            tab.audible = item.value("audible", false);
            tab.capturing = item.value("capturing", false);
            tab.discardable = item.value("discardable", true);
            tab.offTheRecord = item.value("visit", false);
            tab.busy = item.value("busy", false);
            tab.postPage = item.value("post", false);
            tab.editedForm = item.value("form", false);
            tabs.push_back(std::move(tab));
        }
    std::lock_guard lock(gLock);
    const int64_t limit = int64_t(gProfile.unloadUnusedMinutes) * 60000;
    const auto due = energy::TabsToUnload(tabs, now, limit, gProfile.keepAwakeSites, 1);
    const auto next = energy::NextUnloadDue(tabs, now, limit, gProfile.keepAwakeSites);
    return env->NewStringUTF(json({ { "unload", due.empty() ? uint64_t(0) : due.front() }, { "next", next.value_or(0) } }).dump().c_str());
}

SUMMIT_ENERGY_JNI(jstring, editedFormScript)(JNIEnv* env, jclass)
{
    return env->NewStringUTF(energy::kEditedFormScript);
}

// Whether a page uses the camera, the microphone or the screen.
SUMMIT_ENERGY_JNI(jboolean, capturing)(JNIEnv*, jclass, jlong webView)
{
    using CaptureState = int (*)(void*);
    static const CaptureState states[] = {
        reinterpret_cast<CaptureState>(EngineSymbol("webkit_web_view_get_camera_capture_state")),
        reinterpret_cast<CaptureState>(EngineSymbol("webkit_web_view_get_microphone_capture_state")),
        reinterpret_cast<CaptureState>(EngineSymbol("webkit_web_view_get_display_capture_state")),
    };
    if (webView)
        for (auto state : states)
            if (state && state(reinterpret_cast<void*>(webView)))
                return true;
    return false;
}

// Whether a page sends a file.
SUMMIT_ENERGY_JNI(jboolean, sending)(JNIEnv*, jclass, jlong webView)
{
    static const auto sending = reinterpret_cast<int (*)(void*)>(EngineSymbol("webkit_summit_web_view_is_sending"));
    return webView && sending && sending(reinterpret_cast<void*>(webView));
}

// The message after a group's Unload Tabs (#919). kept: what each tab that stays awake would lose, of "form",
// "unknown", "capture" and "sound".
SUMMIT_ENERGY_JNI(jstring, unloadedText)(JNIEnv* env, jclass, jint unloaded, jstring keptJson)
{
    std::vector<energy::Losses> kept;
    const auto list = json::parse(ToString(env, keptJson), nullptr, false);
    if (list.is_array())
        for (const auto& item : list) {
            energy::Losses losses;
            for (const auto& loss : item) {
                if (loss == "form") losses.insert(energy::Loss::Form);
                else if (loss == "unknown") losses.insert(energy::Loss::Unknown);
                else if (loss == "capture") losses.insert(energy::Loss::Capture);
                else if (loss == "sound") losses.insert(energy::Loss::Sound);
            }
            kept.push_back(std::move(losses));
        }
    return env->NewStringUTF(energy::UnloadedText(size_t(unloaded), kept).c_str());
}

// "Unload tabs not used for": [{"minutes", "label"}].
SUMMIT_ENERGY_JNI(jstring, unloadChoices)(JNIEnv* env, jclass)
{
    json choices = json::array();
    for (int minutes : energy::UnloadChoices())
        choices.push_back({ { "minutes", minutes }, { "label", energy::UnloadLabel(minutes) } });
    return env->NewStringUTF(choices.dump().c_str());
}
