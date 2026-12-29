// The Android app's bridge to Energy Saver (#626, core/EnergySaver.h; as
// linux/common/Energy.cpp). Kotlin: works.airos.summit.browser.EnergyNative.
#include "core/EnergySaver.h"
#include "core/Profile.h"
#include "core/TabFreezing.h"

#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <nlohmann/json.hpp>

#include <ctime>
#include <map>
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

// Freezing hidden tabs (#1105): one freezer per tab, all on the main thread.
struct HiddenPage {
    void* view = nullptr;
    summit::TabFreezer freezer;
    int64_t askedAt = 0;
};
static std::map<int64_t, HiddenPage> gHiddenPages;

static int64_t UptimeMs()
{
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now); // SystemClock.uptimeMillis()
    return int64_t(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

static const summit::FreezeTimings& Timings()
{
    static const summit::FreezeTimings timings = summit::FreezeTimings::FromEnvironment();
    return timings;
}

SUMMIT_ENERGY_JNI(jlongArray, freeze)(JNIEnv* env, jclass, jlongArray tabIds, jlongArray webViews, jbooleanArray shownTabs, jbooleanArray awakeTabs, jbooleanArray askedTabs, jlong now)
{
    using SetFrozen = void (*)(void*, int frozen, void (*answer)(void*, int frozen, const char* blocker, void*), void* userData);
    const jsize count = env->GetArrayLength(tabIds);
    if (!count) {
        gHiddenPages.clear();
        return env->NewLongArray(1);
    }
    static const auto setFrozen = reinterpret_cast<SetFrozen>(EngineSymbol("webkit_summit_web_view_set_frozen"));
    std::vector<jlong> ids(count), views(count), answer { 0 };
    std::vector<jboolean> shown(count), awake(count), asked(count);
    env->GetLongArrayRegion(tabIds, 0, count, ids.data());
    env->GetLongArrayRegion(webViews, 0, count, views.data());
    env->GetBooleanArrayRegion(shownTabs, 0, count, shown.data());
    env->GetBooleanArrayRegion(awakeTabs, 0, count, awake.data());
    env->GetBooleanArrayRegion(askedTabs, 0, count, asked.data());
    bool enabled;
    {
        std::lock_guard lock(gLock);
        enabled = gProfile.freezeHiddenTabs;
    }
    std::map<int64_t, HiddenPage> kept;
    for (jsize i = 0; setFrozen && i < count; ++i) {
        auto& page = kept[ids[i]];
        auto* view = reinterpret_cast<void*>(views[i]);
        // A page that was unloaded and loaded again begins anew.
        if (const auto found = gHiddenPages.find(ids[i]); found != gHiddenPages.end() && found->second.view == view)
            page = found->second;
        page.view = view;
    }
    gHiddenPages = std::move(kept);
    for (jsize i = 0; setFrozen && i < count; ++i) {
        auto& page = gHiddenPages[ids[i]];
        if (shown[i])
            page.askedAt = 0;
        const auto before = page.freezer;
        const auto action = page.freezer.Update({ enabled, bool(shown[i]), bool(awake[i]) }, now, Timings());
        auto next = page.freezer.NextCheck();
        if (action == summit::FreezeAction::Freeze && !asked[i]) {
            // Whether it has a changed form comes first; the answer looks here again at once. Without one, the page is
            // asked again after a minute.
            page.freezer = before;
            if (!page.askedAt || now - page.askedAt >= Timings().retryMs) {
                page.askedAt = now;
                answer.push_back(ids[i]);
            }
            next = page.askedAt + Timings().retryMs;
        } else if (action != summit::FreezeAction::None) {
            setFrozen(page.view, action == summit::FreezeAction::Freeze, +[](void* view, int frozen, const char* blocker, void* data) {
                const auto id = int64_t(reinterpret_cast<intptr_t>(data));
                const auto found = gHiddenPages.find(id);
                if (found == gHiddenPages.end() || found->second.view != view)
                    return;
                found->second.freezer.Answered(frozen, blocker && *blocker, UptimeMs(), Timings());
                __android_log_print(ANDROID_LOG_INFO, "Summit", "tab %lld is %s%s%s", static_cast<long long>(id), frozen ? "frozen" : "awake",
                    blocker && *blocker ? ": " : "", blocker ? blocker : "");
            }, reinterpret_cast<void*>(static_cast<intptr_t>(ids[i])));
        }
        // Uploads and changes to site permissions have no end notification.
        if (enabled && awake[i] && !next)
            next = now + Timings().retryMs;
        if (next && (!answer[0] || next < answer[0]))
            answer[0] = next;
    }
    const auto result = env->NewLongArray(jsize(answer.size()));
    if (result)
        env->SetLongArrayRegion(result, 0, jsize(answer.size()), answer.data());
    return result;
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
