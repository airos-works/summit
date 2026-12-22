// The Android app's bridge to the shared rules for tabs (docs/tabs-and-links.md):
// names and icons (#712), archived tabs (#741), the tab that already shows a link (#731). Kotlin: works.airos.summit.browser.TabRules.
#include "core/FrequentSites.h"
#include "core/Profile.h"
#include "core/TabHygiene.h"
#include "core/TabOrganizer.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

using nlohmann::json;

// SummitCoreJni.cpp's.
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

// Through JSON with escapes, so that text outside the BMP (emoji) is modified UTF-8's too.
jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

json List(const std::string& text)
{
    auto list = json::parse(text, nullptr, false);
    return list.is_array() ? list : json::array();
}

} // namespace

#define TABS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_TabRules_##name

// What a typed name and icon become: ["name", "icon"].
TABS_JNI(jstring, cleanLabel)(JNIEnv* env, jclass, jstring name, jstring icon)
{
    return ToJava(env, json::array({summit::CleanTabName(ToString(env, name)), summit::CleanTabIcon(ToString(env, icon))}));
}

// Archived tabs (#741): the profile's "closed because they were not used" list.
TABS_JNI(jstring, archiveDue)(JNIEnv* env, jclass, jstring list)
{
    std::vector<summit::HygieneTab> tabs;
    for (const auto& tab : List(ToString(env, list))) {
        summit::HygieneTab entry;
        entry.id = tab.value("id", int64_t {});
        entry.lastUsed = tab.value("lastUsed", int64_t {});
        entry.pinned = tab.value("pinned", false);
        entry.grouped = tab.value("grouped", false);
        entry.audible = tab.value("audible", false);
        entry.shown = tab.value("shown", false);
        tabs.push_back(std::move(entry));
    }
    int64_t age;
    {
        std::lock_guard lock(gLock);
        age = int64_t { 3600 } * summit::CloseUnusedHours(gProfile.tabPreferences.closeUnusedHours);
    }
    const auto now = summit::TabUseNow();
    const auto due = summit::TabsToCleanUp(tabs, now, age);
    std::erase_if(tabs, [&](const auto& tab) { return std::find(due.begin(), due.end(), tab.id) != due.end(); });
    return ToJava(env, { { "due", due }, { "delay", summit::CleanUpDelay(summit::NextCleanUpTime(tabs, age), now) } });
}

TABS_JNI(void, recordArchived)(JNIEnv* env, jclass, jstring list)
{
    std::vector<summit::PageRecord> pages;
    for (const auto& page : List(ToString(env, list)))
        pages.push_back({ page.value("url", ""), page.value("title", "") });
    std::lock_guard lock(gLock);
    gProfile.RecordCleanedTabs(std::move(pages), summit::TabUseNow());
}

TABS_JNI(jstring, archived)(JNIEnv* env, jclass)
{
    json pages = json::array();
    std::lock_guard lock(gLock);
    for (auto page = gProfile.recentlyCleaned.rbegin(); page != gProfile.recentlyCleaned.rend(); ++page)
        pages.push_back({ { "url", page->url }, { "title", page->title }, { "time", page->visited } });
    return ToJava(env, pages);
}

TABS_JNI(void, removeArchived)(JNIEnv* env, jclass, jstring address, jlong time)
{
    const auto url = ToString(env, address);
    std::lock_guard lock(gLock);
    auto& pages = gProfile.recentlyCleaned;
    if (url.empty())
        return pages.clear();
    auto found = std::find_if(pages.begin(), pages.end(), [&](const auto& page) { return page.url == url && page.visited == time; });
    if (found != pages.end())
        pages.erase(found);
}

TABS_JNI(jlong, findOpenTab)(JNIEnv* env, jclass, jstring list, jstring url, jint container)
{
    std::vector<summit::LoadedTab> tabs;
    for (const auto& tab : List(ToString(env, list)))
        tabs.push_back({ tab.value("id", int64_t {}), tab.value("url", ""), tab.value("container", 0u), true, tab.value("lastUsed", int64_t {}) });
    std::lock_guard lock(gLock);
    return summit::FindOpenTab(tabs, ToString(env, url), static_cast<uint32_t>(container),
        summit::ParseSwitchToOpen(gProfile.tabPreferences.switchToOpen));
}

TABS_JNI(jstring, frequentSites)(JNIEnv* env, jclass, jint limit)
{
    json sites = json::array();
    std::lock_guard lock(gLock);
    for (const auto& site : summit::FrequentSites(gProfile.history, summit::TabUseNow(), limit))
        sites.push_back({ { "title", site.title }, { "url", site.url } });
    return ToJava(env, sites);
}
