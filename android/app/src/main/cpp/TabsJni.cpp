// The Android app's bridge to the shared rules for tabs (docs/tabs-and-links.md):
// names and icons (#712), groups, Tidy Tabs and archived tabs (#741, #723), the tab that already shows a link (#731). Kotlin: works.airos.summit.browser.TabRules.
#include "ContainerHistoryJni.h"
#include "core/ChangeStack.h"
#include "core/EnergySaver.h"
#include "core/FrequentSites.h"
#include "core/InternalPages.h"
#include "core/MemorySaver.h"
#include "core/Pins.h"
#include "core/Spaces.h"
#include "core/TabGroups.h"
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

std::vector<int64_t> Ids(JNIEnv* env, jlongArray values)
{
    std::vector<int64_t> result(env->GetArrayLength(values));
    if (!result.empty())
        env->GetLongArrayRegion(values, 0, static_cast<jsize>(result.size()), reinterpret_cast<jlong*>(result.data()));
    return result;
}

jlongArray ToJava(JNIEnv* env, const std::vector<int64_t>& ids)
{
    auto result = env->NewLongArray(static_cast<jsize>(ids.size()));
    if (!ids.empty())
        env->SetLongArrayRegion(result, 0, static_cast<jsize>(ids.size()), reinterpret_cast<const jlong*>(ids.data()));
    return result;
}

std::vector<summit::TidyTab> TidyTabs(const std::string& text)
{
    std::vector<summit::TidyTab> tabs;
    const auto list = json::parse(text, nullptr, false);
    if (!list.is_array())
        return tabs;
    for (const auto& tab : list) {
        if (tab.is_object())
            tabs.push_back({tab.value("id", int64_t{}), tab.value("url", ""), tab.value("title", ""),
                tab.value("group", int64_t{}), tab.value("fixed", false)});
    }
    return tabs;
}

} // namespace

#define TABS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_TabRules_##name

// What a typed name and icon become: ["name", "icon"].
TABS_JNI(jstring, cleanLabel)(JNIEnv* env, jclass, jstring name, jstring icon)
{
    return ToJava(env, json::array({summit::CleanTabName(ToString(env, name)), summit::CleanTabIcon(ToString(env, icon))}));
}

// Browser.tabRecord; undecided when it isn't said.
static summit::TabRecord Record(const json& tab)
{
    const auto name = tab.value("record", "");
    return name == "allowed" ? summit::TabRecord::Allowed : name == "never" ? summit::TabRecord::Never : name == "own" ? summit::TabRecord::OwnHistory : summit::TabRecord::Undecided;
}

static std::vector<summit::HygieneTab> HygieneTabs(const std::string& list)
{
    std::vector<summit::HygieneTab> tabs;
    for (const auto& tab : List(list)) {
        summit::HygieneTab entry;
        entry.record = Record(tab);
        entry.id = tab.value("id", int64_t {});
        entry.lastUsed = tab.value("lastUsed", int64_t {});
        entry.pinned = tab.value("pinned", false);
        entry.grouped = tab.value("grouped", false);
        entry.audible = tab.value("audible", false);
        entry.capturing = tab.value("capturing", false);
        entry.shown = tab.value("shown", false);
        entry.space = tab.value("space", "");
        entry.container = tab.value("container", 0u);
        tabs.push_back(std::move(entry));
    }
    return tabs;
}

// The ids of a space's unpinned tabs (#1356).
TABS_JNI(jlongArray, toClear)(JNIEnv* env, jclass, jstring list, jstring space)
{
    return ToJava(env, summit::TabsToClear(HygieneTabs(ToString(env, list)), ToString(env, space)));
}

TABS_JNI(jboolean, leftPin)(JNIEnv* env, jclass, jstring pin, jstring page)
{
    return summit::LeftPin(ToString(env, pin), ToString(env, page));
}

// Archived tabs (#741): the profile's "closed because they were not used" list.
TABS_JNI(jstring, archiveDue)(JNIEnv* env, jclass, jstring list)
{
    auto tabs = HygieneTabs(ToString(env, list));
    int hours;
    summit::SpaceMap spaces;
    {
        std::lock_guard lock(gLock);
        hours = summit::CloseUnusedHours(gProfile.tabPreferences.closeUnusedHours);
        spaces = gProfile.spaces;
    }
    const auto now = summit::TabUseNow();
    const auto due = summit::TabsToCleanUp(tabs, now, hours, spaces);
    std::erase_if(tabs, [&](const auto& tab) { return std::find(due.begin(), due.end(), tab.id) != due.end(); });
    return ToJava(env, { { "due", due }, { "delay", summit::CleanUpDelay(summit::NextCleanUpTime(tabs, hours, spaces), now) } });
}

TABS_JNI(void, recordArchived)(JNIEnv* env, jclass, jstring list)
{
    std::vector<summit::CleanedTab> pages;
    for (const auto& page : List(ToString(env, list)))
        pages.emplace_back(page.value("url", ""), page.value("title", ""), page.value("space", ""), page.value("container", 0u), Record(page));
    std::lock_guard lock(gLock);
    gProfile.RecordCleanedTabs(std::move(pages), summit::TabUseNow());
}

// The archive (#1355), newest first: {"tabs", "locked": some of a locked space were left out}.
TABS_JNI(jstring, archived)(JNIEnv* env, jclass)
{
    summit::ArchivePage archive;
    {
        std::lock_guard lock(gLock);
        archive = summit::SelectArchivePage(gProfile);
    }
    json pages = json::array();
    for (const auto& page : archive.tabs) {
        const auto space = page.closedPlace ? page.closedPlace->space : std::string();
        pages.push_back({ { "id", summit::ArchiveID(page) }, { "url", page.url }, { "title", page.title }, { "time", page.visited },
            { "container", summit::ContainerOf(page) },
            { "space", summit::HasSpace(archive.spaces, space) ? summit::ResolveSpace(archive.spaces, space).id : "" },
            { "known", summit::HasSpace(archive.spaces, space) } });
    }
    return ToJava(env, { { "tabs", pages }, { "locked", archive.locked } });
}

TABS_JNI(jint, archivedCount)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    return static_cast<jint>(summit::SelectArchivePage(gProfile).tabs.size());
}

// Takes one out, to open or remove it; "" for all.
TABS_JNI(void, removeArchived)(JNIEnv* env, jclass, jstring id)
{
    const auto one = ToString(env, id);
    std::lock_guard lock(gLock);
    if (one.empty()) gProfile.ClearCleanedTabs();
    else gProfile.TakeCleanedTab(one);
}

TABS_JNI(jboolean, leavesPinnedSite)(JNIEnv* env, jclass, jstring page, jstring destination)
{
    return summit::LeavesPinnedSite(ToString(env, page), ToString(env, destination));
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

TABS_JNI(jstring, frequentSites)(JNIEnv* env, jclass, jint limit, jint container)
{
    json sites = json::array();
    std::lock_guard lock(gLock);
    for (const auto& site : summit::FrequentSites(HistoryFor(container).history, summit::TabUseNow(), limit))
        sites.push_back({ { "title", site.title }, { "url", site.url } });
    return ToJava(env, sites);
}

// ---- Memory Saver (#735): MemorySaver.h. Kotlin: core.SummitCore. ----

#define CORE_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_core_SummitCore_##name

CORE_JNI(jstring, memorySaverTabs)(JNIEnv* env, jclass, jstring list, jlong now, jlong used, jlong ram, jint most, jlong shortage, jboolean severe)
{
    static summit::memory::Pressure pressure = summit::memory::Pressure::None;
    std::vector<summit::memory::Tab> tabs;
    for (const auto& entry : List(ToString(env, list))) {
        summit::memory::Tab tab;
        tab.tab.id = entry.value("id", uint64_t {});
        tab.tab.url = entry.value("url", "");
        tab.tab.lastUsed = entry.value("lastUsed", int64_t {});
        tab.tab.shown = entry.value("shown", false);
        tab.tab.audible = entry.value("audible", false);
        tab.tab.capturing = entry.value("capturing", false);
        tab.tab.postPage = entry.value("post", false);
        tab.tab.discardable = entry.value("discardable", true);
        tab.tab.offTheRecord = entry.value("offTheRecord", false);
        tab.tab.busy = entry.value("busy", false);
        tab.tab.editedForm = entry.value("editedForm", false);
        tab.memory = entry.value("memory", uint64_t {});
        tab.pinned = entry.value("pinned", false);
        tab.audibleUntil = entry.value("audibleUntil", int64_t {});
        tab.reopened = entry.value("reopened", int64_t {});
        tab.switches = entry.value("switches", 0u);
        tabs.push_back(std::move(tab));
    }
    std::lock_guard lock(gLock);
    auto budget = summit::memory::PhoneBudgetFor(summit::memory::ParseMode(gProfile.memorySaver), ram, most);
    pressure = summit::memory::PressureOf(used, budget, pressure);
    const auto needed = summit::memory::WithSystemPressure(budget, used, shortage, severe, pressure);
    return ToJava(env, summit::memory::TabsToUnload(tabs, now, used, budget, needed, gProfile.keepAwakeSites));
}

CORE_JNI(jstring, memorySaverModes)(JNIEnv* env, jclass, jlong ram, jint most)
{
    using summit::memory::Mode;
    json modes = json::array();
    for (const auto mode : { Mode::Off, Mode::Moderate, Mode::Balanced, Mode::Maximum }) {
        const auto budget = summit::memory::PhoneBudgetFor(mode, ram, most);
        modes.push_back({ { "mode", summit::memory::ModeName(mode) }, { "label", summit::memory::ModeLabel(mode) },
            { "awake", budget.awake }, { "minutes", budget.idle / 60000 } });
    }
    return ToJava(env, modes);
}

CORE_JNI(jstring, editedFormScript)(JNIEnv* env, jclass)
{
    return env->NewStringUTF(summit::energy::kEditedFormScript);
}

TABS_JNI(jstring, planTidy)(JNIEnv* env, jclass, jstring tabs, jstring usedColors)
{
    std::vector<std::string> colors;
    const auto used = json::parse(ToString(env, usedColors), nullptr, false);
    if (used.is_array())
        for (const auto& color : used)
            if (color.is_string())
                colors.push_back(color);
    json result = json::array();
    for (const auto& group : summit::PlanTidy(TidyTabs(ToString(env, tabs)), colors))
        result.push_back({{"id", group.id}, {"name", group.name}, {"color", group.color}, {"tabs", group.tabs}});
    return ToJava(env, result);
}

// ["name"]
TABS_JNI(jstring, suggestedName)(JNIEnv* env, jclass, jstring tabs)
{
    return ToJava(env, json::array({summit::SuggestGroupName(TidyTabs(ToString(env, tabs)))}));
}

TABS_JNI(jlongArray, arranged)(JNIEnv* env, jclass, jlongArray tabIds, jlongArray groupIds)
{
    const auto ids = Ids(env, tabIds), groups = Ids(env, groupIds);
    std::vector<summit::groups::Tab> tabs;
    std::vector<summit::groups::Group> known;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto group = i < groups.size() ? groups[i] : 0;
        tabs.push_back({ids[i], group});
        if (group && !summit::groups::Find(known, group))
            known.push_back({group, 0, {}, false});
    }
    return ToJava(env, summit::groups::Arranged(known, tabs));
}

TABS_JNI(jlongArray, orderAfterUndo)(JNIEnv* env, jclass, jlongArray now, jlongArray saved)
{
    return ToJava(env, summit::OrderAfterUndo(Ids(env, now), Ids(env, saved)));
}
