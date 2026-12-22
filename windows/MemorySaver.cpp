#include "Browser.h"
#include "Extensions.h"
#include "MainThread.h"
#include "PictureInPicture.h"
#include "Script.h"
#include "core/MemorySaver.h"
#include <psapi.h>
#include <set>
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKWebsiteDataStoreRef.h>

// Memory Saver (#735; core/MemorySaver.h): once a minute, the memory of
// Summit's processes and the tabs that can go. docs/windows.md.
namespace summit::win {
namespace {
// The clock of Tab::lastUsed, in the shared rules' milliseconds.
int64_t clockNow() { return TabUseNow() * 1000; }

uint64_t machineMemory()
{
    // SUMMIT_MEMORY_MIB pretends to have that much (tests).
    wchar_t pretended[32] {};
    if (GetEnvironmentVariableW(L"SUMMIT_MEMORY_MIB", pretended, 32))
        if (const auto value = _wcstoui64(pretended, nullptr, 10)) return value * memory::kMiB;
    MEMORYSTATUSEX status { sizeof(status) };
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
}

// All a process has allocated for itself. Windows moves the pages of idle
// tabs out of RAM when that is short: what is left there (processMemory)
// would be least when unloading helps most.
uint64_t committedMemory(DWORD pid)
{
    std::unique_ptr<void, decltype(&CloseHandle)> process(pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr, CloseHandle);
    PROCESS_MEMORY_COUNTERS_EX counters {};
    return process && K32GetProcessMemoryInfo(process.get(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) ? counters.PrivateUsage : 0;
}
}

uint64_t processMemory(DWORD pid)
{
    if (!pid) return 0;
    std::unique_ptr<void, decltype(&CloseHandle)> process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
    if (!process) return 0;
    // Its own memory that is in RAM, which Task Manager shows too. Windows
    // before 10 22H2 gives what it has committed instead.
    struct Counters : PROCESS_MEMORY_COUNTERS_EX {
        SIZE_T privateWorkingSet = 0;
        ULONG64 sharedCommit = 0;
    } counters {};
    if (K32GetProcessMemoryInfo(process.get(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) && counters.privateWorkingSet) return counters.privateWorkingSet;
    PROCESS_MEMORY_COUNTERS_EX older {};
    return K32GetProcessMemoryInfo(process.get(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&older), sizeof(older)) ? older.PrivateUsage : 0;
}

void Application::startMemorySaver()
{
    const bool wanted = memory::ParseMode(profile.memorySaver) != memory::Mode::Off;
    memoryPressure = 0;
    if (memoryTimer) KillTimer(nullptr, std::exchange(memoryTimer, 0));
    if (wanted) checkMemoryIn(60000);
}

void Application::checkMemoryIn(unsigned delay)
{
    if (memoryTimer) KillTimer(nullptr, memoryTimer);
    memoryTimer = SetTimer(nullptr, 0, delay, [](HWND, UINT, UINT_PTR timer, DWORD) {
        if (shared && shared->memoryTimer == timer) shared->checkMemory();
    });
}

void Application::checkMemory()
{
    checkMemoryIn(60000);
    // Nothing could go: nothing to measure.
    const bool hidden = std::ranges::any_of(windows, [](auto& window) {
        return std::ranges::any_of(window->tabs, [&](auto& tab) { return tab->page && !window->onScreen(*tab); });
    });
    if (!hidden || restoring || ending) return;

    const auto mode = memory::ParseMode(profile.memorySaver);
    const auto budget = memory::BudgetFor(mode, machineMemory());
    std::set<DWORD> processes { GetCurrentProcessId() };
    std::map<DWORD, unsigned> sharing;
    auto network = [&](bool privateMode) { processes.insert(DWORD(WKWebsiteDataStoreGetNetworkProcessIdentifier(dataStore(privateMode)))); };
    network(false);
    for (const auto& window : windows) {
        if (window->privateMode && !window->tor) network(true);
        for (const auto& tab : window->tabs) {
            if (!tab->page) continue;
            const auto pid = DWORD(WKPageGetProcessIdentifier(tab->page));
            ++sharing[pid];
            processes.insert(pid);
            processes.insert(DWORD(WKPageGetGPUProcessIdentifier(tab->page)));
        }
    }
    std::map<DWORD, uint64_t> bytes;
    uint64_t used = 0;
    for (auto pid : processes) used += bytes[pid] = committedMemory(pid);

    const auto now = clockNow();
    std::vector<memory::Tab> all;
    for (const auto& window : windows) {
        for (const auto& tab : window->tabs) {
            memory::Tab entry;
            entry.tab.id = uint64_t(tab->id);
            entry.tab.url = tab->record.url;
            entry.tab.lastUsed = tab->lastUsed * 1000;
            entry.tab.shown = window->onScreen(*tab) || (window->preview.frame && window->preview.source == tab->id);
            entry.tab.unloaded = !tab->page;
            entry.tab.audible = tab->audible;
            entry.tab.capturing = tab->captureKinds();
            entry.tab.busy = tab->failed || tab->loading || tab->popped || tab->readerActive || window->fullscreenTab == tab.get() || (pip && pip->shows(*tab));
            entry.tab.postPage = tab->postPage;
            // What a private page holds is nowhere else.
            entry.tab.offTheRecord = window->privateMode;
            if (tab->page) {
                const auto pid = DWORD(WKPageGetProcessIdentifier(tab->page));
                if (sharing[pid]) entry.memory = bytes[pid] / sharing[pid];
            }
            const auto* place = window->strip.Find(tab->id);
            entry.pinned = place && place->pinned;
            entry.audibleUntil = tab->audibleUntil * 1000;
            entry.reopened = tab->reopened * 1000;
            std::erase_if(tab->selections, [&](int64_t at) { return now - at * 1000 > 2 * 3600000; });
            entry.switches = uint32_t(tab->selections.size());
            all.push_back(std::move(entry));
        }
    }
    const auto pressure = memory::PressureOf(used, budget, memory::Pressure(memoryPressure));
    memoryPressure = int(pressure);
    const auto due = memory::TabsToUnload(all, now, used, budget, pressure, profile.keepAwakeSites);
    if (due.empty()) return;
    if (due.size() == memory::kMaxAtOnce) checkMemoryIn(10000);
    // What it takes for a tab to go still holds when its page has answered
    // whether a form on it was edited.
    const int64_t idle = pressure == memory::Pressure::Hard ? 60000 : pressure == memory::Pressure::Soft ? 300000 : budget.idle;
    static const auto question = "String(" + std::string(energy::kEditedFormScript) + ")";
    for (const auto id : due)
        if (auto* tab = tabWithID(int64_t(id)); tab && tab->page)
            askWorld(*tab, L"summit-energy-saver", question, [idle, visit = tab->visit](Tab& tab, std::optional<std::string> edited) {
                // No answer: a page that may hold something stays.
                if (edited != "false" || tab.visit != visit || !tab.page || tab.loading || tab.audible || tab.captureKinds()
                    || tab.window.onScreen(tab) || clockNow() - tab.lastUsed * 1000 < idle) return;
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

// Unload tabs in a group's menu.
void Window::unloadGroup(int64_t id)
{
    size_t count = 0;
    for (auto member : strip.Members(id)) {
        auto* tab = findTab(member);
        if (!tab || !tab->page || onScreen(*tab) || (tab->audible && !tab->muted) || tab->captureKinds()) continue;
        tab->unload();
        ++count;
    }
    if (app.extensions) app.extensions->changed(*this);
    invalidate();
    showToast(!count ? std::wstring(L"No tab of the group could be unloaded.")
        : L"Unloaded " + std::to_wstring(count) + (count == 1 ? L" tab. It loads" : L" tabs. They load") + L" again when selected.");
}
}
