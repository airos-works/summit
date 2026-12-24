#include "Browser.h"
#include "Downloads.h"
#include "MainThread.h"
#include "PictureInPicture.h"
#include "Script.h"
#include "core/EnergySaver.h"
#include <WebKit/WKPagePrivate.h>

// Energy Saver (docs/energy-saver.md, #948) by the rules every platform
// shares, core/EnergySaver.h. Windows says when it changes to the battery or
// to its own battery saver.
namespace summit::win {
namespace {
constexpr UINT kCheck = 10000;
int64_t clockNow() { return TabUseNow() * 1000; } // the clock of Tab::lastUsed

energy::PowerState powerState()
{
    energy::PowerState state;
    SYSTEM_POWER_STATUS status {};
    if (GetSystemPowerStatus(&status)) {
        // 128: no battery; 255: not known.
        const bool battery = status.BatteryFlag != 255 && !(status.BatteryFlag & 128);
        state.onBattery = battery && status.ACLineStatus == 0;
        state.systemSaver = status.SystemStatusFlag == 1; // Windows 10 and later
        state.known = battery || state.systemSaver;
    }
    // SUMMIT_ON_BATTERY=1 pretends to run on the battery, 0 on mains (tests).
    wchar_t pretended[4] {};
    if (GetEnvironmentVariableW(L"SUMMIT_ON_BATTERY", pretended, 4)) {
        state.known = true;
        state.onBattery = pretended[0] == L'1';
        state.systemSaver = false;
    }
    return state;
}

// An engine without it: pages keep their frames, the rest works.
void lowPowerPages(bool on)
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
    if (const auto set = engine ? reinterpret_cast<void (*)(bool)>(GetProcAddress(engine, "WKSummitSetLowPowerMode")) : nullptr) set(on);
}
}

void Application::updateEnergySaver()
{
    const bool saving = energy::Saving(energy::ParseMode(profile.energySaver), powerState());
    if (saving != energy::SavingNow()) {
        energy::SetSavingNow(saving);
        lowPowerPages(saving);
    }
    if (saving == bool(energyTimer)) return;
    if (energyTimer) KillTimer(nullptr, std::exchange(energyTimer, 0));
    else energyTimer = SetTimer(nullptr, 0, kCheck, [](HWND, UINT, UINT_PTR, DWORD) {
        if (shared) shared->unloadUnusedTabs();
    });
}

// What Energy Saver and Memory Saver go by.
energy::Tab Application::energyTab(const Tab& tab) const
{
    const auto& window = tab.window;
    energy::Tab entry;
    entry.id = uint64_t(tab.id);
    entry.url = tab.record.url;
    entry.lastUsed = tab.lastUsed * 1000;
    entry.shown = window.onScreen(tab) || (window.preview.frame && window.preview.source == tab.id);
    entry.unloaded = !tab.page;
    entry.audible = tab.audible;
    entry.capturing = tab.captureKinds();
    entry.busy = tab.failed || tab.loading || tab.popped || tab.readerActive || window.fullscreenTab == &tab || (pip && pip->shows(tab));
    entry.postPage = tab.postPage;
    entry.editedForm = tab.editedUntil > clockNow();
    // What a private page holds is nowhere else.
    entry.offTheRecord = window.privateMode;
    entry.downloading = downloads && std::ranges::any_of(downloads->items(), [&](auto& item) { return item->active() && item->tab == tab.id; });
    return entry;
}

// The tab goes when its page says that no form on it was changed, and it has
// still not been used for idle milliseconds.
void Application::unloadUnlessEdited(Tab& tab, int64_t idle)
{
    static const auto question = "String(" + std::string(energy::kEditedFormScript) + ")";
    askWorld(tab, L"summit-energy-saver", question, [idle, visit = tab.visit](Tab& tab, std::optional<std::string> edited) {
        const auto uses = [&](const Tab& tab) {
            return tab.visit != visit || !tab.page || tab.loading || tab.audible || tab.captureKinds() || tab.window.onScreen(tab)
                || clockNow() - tab.lastUsed * 1000 < idle;
        };
        if (uses(tab)) return;
        // No answer: a page that may hold something stays.
        if (edited != "false") {
            tab.editedUntil = clockNow() + (edited ? 600000 : 60000);
            return;
        }
        // Not inside its page's own answer.
        onMain([id = tab.id, visit] {
            auto* tab = tabWithID(id);
            if (!tab || !tab->page || tab->visit != visit || tab->window.onScreen(*tab)) return;
            tab->unload();
            tab->unloadedAt = TabUseNow();
            tab->window.invalidate();
        });
    });
}

// One at a time, the longest unused first.
void Application::unloadUnusedTabs()
{
    if (ending || restoring || profile.unloadUnusedMinutes <= 0) return;
    const auto now = clockNow(), limit = int64_t(profile.unloadUnusedMinutes) * 60000;
    std::vector<energy::Tab> tabs;
    for (const auto& window : windows)
        for (const auto& tab : window->tabs) tabs.push_back(energyTab(*tab));
    for (const auto id : energy::TabsToUnload(tabs, now, limit, profile.keepAwakeSites, 1))
        if (auto* tab = tabWithID(int64_t(id)); tab && tab->page) unloadUnlessEdited(*tab, limit);
}
}
