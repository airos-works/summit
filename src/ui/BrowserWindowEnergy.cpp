// Energy Saver (#626, docs/energy-saver.md) and busy background tabs (#640,
// docs/task-manager.md): a window's side. The application sends kEnergyTick
// every 10 s; the rules are core/EnergySaver's.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "FeatureMessages.h"
#include "MemorySaverService.h"
#include "NoticeBar.h"
#include "SharedProfile.h"
#include "core/LinkPrivacy.h"
#include "core/PrivacyStats.h"
#include <StringView.h>
#include <WebKit/WebKitView.h>
#include <OS.h>
#include <algorithm>
#include <set>

namespace summit {
namespace {
constexpr uint64 kEnergyFormQuery = 0x656e7267'00000001ULL;
constexpr uint64 kMemoryFormQuery = 0x656e7267'00000002ULL;
// How long Memory Saver remembers a tab's selections.
constexpr bigtime_t kSelectionsKept = 7200000000LL;
int64 Milliseconds(bigtime_t time) { return time / 1000; }
}

bool BrowserWindow::OnScreenNow(const Tab& tab) const
{
    return !IsMinimized() && !IsHidden() && (TabOnScreen(tab.id) || fPreview.source == tab.id);
}

// The tab's last use as TabHygiene keeps it (#633: selected, left, restored;
// seconds since the epoch, kept across restarts) on this clock, or the last
// time it was selected or on screen if later.
bigtime_t BrowserWindow::LastUsed(const Tab& tab) const
{
    const bigtime_t used = tab.lastUsed > 0 ? system_time() - std::max<int64>(0, TabUseNow() - tab.lastUsed) * 1000000 : 0;
    return std::max({ tab.lastSelected, tab.lastOnScreen, used });
}

void BrowserWindow::EnergyTick()
{
    const bigtime_t now = system_time();
    for (auto& tab : fTabs)
        if (OnScreenNow(tab)) tab.lastOnScreen = now;
    CheckBusyTabs(now);
    PublishTabsToMemorySaver(now);
    if (energy::SavingNow()) UnloadUnusedTabs(now);
}

// A web process that used at least 0.7 of a core over two minutes while all
// its tabs were hidden (#640): sampled only while some loaded tab is hidden.
void BrowserWindow::CheckBusyTabs(bigtime_t now)
{
    const auto [warn, keepAwake] = fShared->Read([](const Profile& profile) {
        return std::pair { profile.busyTabWarnings, profile.keepAwakeSites };
    });
    std::vector<energy::BusyMonitor::TabInfo> tabs;
    for (const auto& tab : fTabs) {
        if (tab.processID <= 0 || !tab.deferredURL.empty() || tab.processExited) continue;
        energy::BusyMonitor::TabInfo info;
        info.id = uint64(tab.id);
        info.pid = tab.processID;
        info.url = tab.url;
        info.hidden = !OnScreenNow(tab);
        info.hiddenSince = Milliseconds(LastUsed(tab));
        info.exempt = Unrecorded(tab) || tab.playingAudio || tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen
            || fPictureInPictureTab == tab.id || energy::KeepAwake(keepAwake, tab.url);
        tabs.push_back(std::move(info));
    }
    if (!warn || !energy::BusyMonitor::Wanted(tabs)) {
        // Sampling starts over when it is wanted again.
        fBusy.Record(Milliseconds(now), { });
        return;
    }
    std::set<int> processes;
    for (const auto& tab : tabs) processes.insert(tab.pid);
    std::vector<energy::BusyMonitor::Sample> samples;
    for (int pid : processes) {
        team_usage_info usage;
        if (get_team_usage_info(pid, B_TEAM_USAGE_SELF, &usage) == B_OK)
            samples.push_back({ pid, int64_t(usage.user_time + usage.kernel_time) });
    }
    fBusy.Record(Milliseconds(now), samples);
    auto warnings = fBusy.Warnings(Milliseconds(now), tabs);
    if (warnings.empty() || fBusyWarning) return;
    const auto& first = warnings.front();
    BusyWarning warning { first.site, { }, first.cores };
    for (auto id : first.tabs) warning.tabs.push_back(int64(id));
    fBusyWarning = std::move(warning);
    std::fprintf(stderr, "Summit: a background tab uses %.0f%% of a core (busy-tab notice)\n", first.cores * 100);
    RefreshNoticeBar();
}

bool BrowserWindow::BusyNotice()
{
    if (!fBusyWarning) return false;
    // Its tabs may have gone, been unloaded or shown since.
    auto& tabs = fBusyWarning->tabs;
    tabs.erase(std::remove_if(tabs.begin(), tabs.end(), [&](int64 id) {
        const Tab* tab = FindTabByID(id);
        return !tab || !tab->deferredURL.empty() || OnScreenNow(*tab);
    }), tabs.end());
    if (tabs.empty()) {
        fBusyWarning.reset();
        return false;
    }
    auto answer = [](const char* action) {
        auto* message = new BMessage(kBusyNoticeAnswer);
        message->AddString("action", action);
        return message;
    };
    const std::string text = DisplayText(fBusyWarning->site, 60) + " is using a lot of power in a background tab ("
        + energy::CpuText(fBusyWarning->cores) + " of a processor core for two minutes).";
    fNoticeBar->SetNotice(text, {{"Keep running", answer("keep")}, {"Always for this site", answer("always")},
        {tabs.size() > 1 ? "Unload tabs" : "Unload tab", answer("unload")}});
    return true;
}

void BrowserWindow::BusyNoticeAnswer(const BMessage& message)
{
    if (!fBusyWarning) return;
    const std::string action = message.GetString("action", "keep");
    const auto warning = std::move(*fBusyWarning);
    fBusyWarning.reset();
    if (action == "keep")
        fBusy.Quiet(warning.site, Milliseconds(system_time()));
    else if (action == "always") {
        // The keep-awake list: never warned about or unloaded by Energy Saver.
        const std::string site = warning.site;
        fShared->Change([site](Profile& profile) -> uint32 {
            if (std::find(profile.keepAwakeSites.begin(), profile.keepAwakeSites.end(), site) != profile.keepAwakeSites.end()) return 0;
            profile.keepAwakeSites.push_back(site);
            return SharedProfile::kSettingsChanged;
        }, BMessenger(this));
    } else if (action == "unload") {
        int unloaded = 0;
        for (auto id : warning.tabs)
            if (DiscardTab(id).empty()) ++unloaded;
        if (unloaded)
            fStatus->SetText(("Unloaded " + std::to_string(unloaded) + (unloaded == 1 ? " tab" : " tabs") + " of "
                + DisplayText(warning.site, 60) + "; " + (unloaded == 1 ? "it loads" : "they load") + " again when selected.").c_str());
    }
    RefreshNoticeBar();
}

// The tabs as the unloading rules see them.
std::vector<energy::Tab> BrowserWindow::EnergyTabs(bigtime_t now) const
{
    std::set<int64> downloading;
    for (const auto& [identifier, tab] : fDownloadTabs) downloading.insert(tab);
    std::vector<energy::Tab> tabs;
    for (const auto& tab : fTabs) {
        energy::Tab state;
        state.id = uint64(tab.id);
        state.url = tab.url;
        state.lastUsed = Milliseconds(LastUsed(tab));
        state.shown = TabOnScreen(tab.id) || fPreview.source == tab.id;
        state.unloaded = !tab.deferredURL.empty() || !tab.view || tab.processID <= 0;
        state.audible = tab.playingAudio;
        state.capturing = tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen;
        state.keepsScreenOn = tab.keepScreenAwake;
        state.discardable = tab.autoDiscardable;
        state.offTheRecord = tab.offTheRecord || !tab.offTheRecordPending.empty();
        state.busy = tab.closeQueued || tab.closeRequested || tab.devTools.IsValid() || tab.crashView || tab.errorView
            || tab.readerActive || fPictureInPictureTab == tab.id || fFullScreenTab == tab.id || tab.loading;
        state.postPage = tab.postPage;
        state.editedForm = tab.editedFormUntil > now;
        state.downloading = downloading.contains(tab.id);
        tabs.push_back(std::move(state));
    }
    return tabs;
}

// Energy Saver (#626): while it saves, a background tab not used for the
// chosen time is unloaded, one a check, unless a veto keeps it. Its page is
// asked first whether a form has changes not sent.
void BrowserWindow::UnloadUnusedTabs(bigtime_t now)
{
    const auto [minutes, keepAwake] = fShared->Read([](const Profile& profile) {
        return std::pair { profile.unloadUnusedMinutes, profile.keepAwakeSites };
    });
    if (minutes <= 0) return;
    // One question at a time; an answer that never came is given up on.
    if (fEnergyFormCheck && now - fEnergyFormCheckAt < 30000000) return;
    fEnergyFormCheck = 0;
    const auto tabs = EnergyTabs(now);
    const auto due = energy::TabsToUnload(tabs, Milliseconds(now), int64_t(minutes) * 60000, keepAwake, 1);
    if (due.empty()) return;
    Tab* tab = FindTabByID(int64(due.front()));
    if (!tab || !tab->view) return;
    fEnergyFormCheck = tab->id;
    fEnergyFormCheckAt = now;
    tab->view->EvaluateJavaScriptIsolated(energy::kEditedFormScript, BMessenger(this), kEnergyFormQuery, tab->loadGeneration);
}

bool BrowserWindow::EnergyFormResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kEnergyFormQuery) return false;
    const int64 id = std::exchange(fEnergyFormCheck, 0);
    Tab* tab = FindTabByID(id);
    BMessenger view;
    if (!tab || message.FindMessenger("view", &view) != B_OK || !tab->view || view != BMessenger(tab->view)) return true;
    const bigtime_t now = system_time();
    const std::string result = message.GetString("result", "");
    if (message.HasString("error") || (result != "false" && result != "true")) {
        // No answer (the page changed or was busy): asked again later.
        tab->editedFormUntil = now + 60000000;
        return true;
    }
    if (result == "true") {
        // Asked again after ten minutes.
        tab->editedFormUntil = now + 600000000;
        std::fprintf(stderr, "Summit: Energy Saver kept a tab with a changed form\n");
        return true;
    }
    // Still due: the tab may have been selected or started playing meanwhile.
    if (!energy::SavingNow() || message.GetUInt64("generation", 0) != tab->loadGeneration) return true;
    const auto minutes = fShared->Read([](const Profile& profile) { return profile.unloadUnusedMinutes; });
    if (minutes <= 0 || OnScreenNow(*tab) || now - LastUsed(*tab) < bigtime_t(minutes) * 60000000) return true;
    const std::string title = tab->title;
    if (const auto error = DiscardTab(id); error.empty()) {
        std::fprintf(stderr, "Summit: Energy Saver unloaded a tab unused for %d minutes\n", minutes);
        if (const auto* unloaded = FindTabByID(id); unloaded && MayShow(*unloaded))
            fStatus->SetText(("Energy saver unloaded “" + DisplayText(title, 60) + "”, unused for "
            + energy::UnloadLabel(minutes) + "; it loads again when you select it.").c_str());
    }
    return true;
}

// ---- Memory Saver (#735) ----------------------------------------------------

void BrowserWindow::PublishTabsToMemorySaver(bigtime_t now)
{
    std::vector<MemorySaverTab> published;
    if (!fClosingWindow && !fRestoringSession) {
        const auto tabs = EnergyTabs(now);
        for (size_t i = 0; i < tabs.size(); ++i) {
            auto& tab = fTabs[i];
            if (tab.playingAudio && !tab.audioMuted) tab.audibleAt = now;
            std::erase_if(tab.selections, [&](bigtime_t at) { return now - at > kSelectionsKept; });
            MemorySaverTab entry;
            entry.tab.tab = tabs[i];
            // A private tab's back and forward lists are kept nowhere, so
            // unloading would lose them: it counts, but stays.
            if (Unrecorded(tab)) entry.tab.tab.offTheRecord = true;
            entry.tab.pinned = tab.pinned;
            entry.tab.audibleUntil = Milliseconds(tab.audibleAt);
            entry.tab.reopened = Milliseconds(tab.reopenedAt);
            entry.tab.switches = uint32(tab.selections.size());
            entry.process = tab.processID;
            published.push_back(std::move(entry));
        }
    }
    PublishMemorySaverTabs(fKey, BMessenger(this), std::move(published));
}

void BrowserWindow::MemorySaverUnload(int64 id)
{
    Tab* tab = FindTabByID(id);
    const bigtime_t now = system_time();
    // Asked already; an answer that never came is given up on.
    if (!tab || !tab->view || !tab->deferredURL.empty() || (tab->saveAsked && now - tab->saveAsked < 30000000)) return;
    tab->saveAsked = now;
    tab->view->EvaluateJavaScriptIsolated(energy::kEditedFormScript, BMessenger(this), kMemoryFormQuery, tab->loadGeneration);
}

bool BrowserWindow::MemorySaverFormResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kMemoryFormQuery) return false;
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return true;
    auto tab = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& candidate) { return candidate.view && view == BMessenger(candidate.view); });
    if (tab == fTabs.end() || !std::exchange(tab->saveAsked, 0)) return true;
    const bigtime_t now = system_time();
    const std::string result = message.GetString("result", "");
    if (message.HasString("error") || result != "false") {
        // Changes not sent stay for ten minutes; no answer: a minute.
        tab->editedFormUntil = now + (result == "true" ? 600000000 : 60000000);
        return true;
    }
    // Selected or playing again meanwhile.
    if (message.GetUInt64("generation", 0) != tab->loadGeneration || OnScreenNow(*tab) || now - LastUsed(*tab) < 60000000) return true;
    const std::string title = DisplayText(tab->ShownTitle(), 60);
    const int64 id = tab->id;
    if (!DiscardTab(id).empty()) return true;
    if (Tab* unloaded = FindTabByID(id)) unloaded->savedAt = now;
    if (const auto* unloaded = FindTabByID(id); unloaded && MayShow(*unloaded))
        fStatus->SetText(("Memory saver unloaded “" + title + "”; it loads again when you select it.").c_str());
    return true;
}

void BrowserWindow::UnloadTabGroup(int64 group)
{
    std::vector<int64> ids;
    for (const auto& tab : fTabs) if (InGroup(tab, group) && tab.deferredURL.empty()) ids.push_back(tab.id);
    size_t unloaded = 0;
    for (const int64 id : ids) unloaded += DiscardTab(id).empty();
    const size_t kept = ids.size() - unloaded;
    fStatus->SetText((ids.empty() ? std::string("The group's tabs are unloaded already.")
        : "Unloaded " + std::to_string(unloaded) + (unloaded == 1 ? " tab" : " tabs")
            + (kept ? "; " + std::to_string(kept) + (kept == 1 ? " is" : " are") + " shown or busy." : ".")).c_str());
}

nlohmann::json BrowserWindow::TaskManagerTabs() const
{
    auto tabs = nlohmann::json::array();
    for (const auto& tab : fTabs) {
        const bool locked = !MayShow(tab), hidden = fPrivate || tab.offTheRecord || locked;
        tabs.push_back({{"id", std::to_string(fKey) + "." + std::to_string(tab.id)}, {"tab", tab.id},
            {"title", hidden ? std::string() : tab.title}, {"url", hidden ? std::string() : tab.url},
            {"pid", tab.deferredURL.empty() ? tab.processID : 0}, {"shown", TabOnScreen(tab.id)},
            {"unloaded", !tab.deferredURL.empty()}, {"private", hidden}, {"locked", locked}});
    }
    return tabs;
}

} // namespace summit
#endif
