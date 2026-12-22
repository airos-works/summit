#if SUMMIT_MODERN_WEBKIT
#include "MemorySaverService.h"

#include "FeatureMessages.h"
#include "McpService.h"
#include "TaskManagerWindow.h"
#include <Message.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

namespace summit {
namespace {
struct Published {
    BMessenger messenger;
    std::vector<MemorySaverTab> tabs;
};
std::mutex sLock;
std::map<uint64, Published> sWindows;
constexpr bigtime_t kCheckInterval = 60000000;

bool Tracing()
{
    static const bool tracing = std::getenv("SUMMIT_MEMORY_SAVER_TRACE") != nullptr;
    return tracing;
}
}

void PublishMemorySaverTabs(uint64 window, const BMessenger& messenger, std::vector<MemorySaverTab> tabs)
{
    std::lock_guard lock(sLock);
    if (tabs.empty()) sWindows.erase(window);
    else sWindows[window] = { messenger, std::move(tabs) };
}

uint64 MemorySaverRAM()
{
    if (const char* set = std::getenv("SUMMIT_MEMORY_MIB")) return std::strtoull(set, nullptr, 10) * memory::kMiB;
    system_info info;
    return get_system_info(&info) == B_OK ? uint64(info.max_pages) * B_PAGE_SIZE : 0;
}

std::string MemorySaverText(memory::Mode mode)
{
    const auto budget = memory::BudgetFor(mode, MemorySaverRAM());
    if (!budget.awake) return "Tabs stay loaded, unless the settings below unload them.";
    return "Keeps about " + std::to_string(budget.awake) + " tabs loaded; others are unloaded after "
        + std::to_string(budget.idle / 60000) + " minutes, or sooner when Summit uses much memory.";
}

void MemorySaverService::Tick(memory::Mode mode, const std::vector<std::string>& keepAwake)
{
    const bigtime_t now = system_time();
    if (mode == memory::Mode::Off) {
        fMoreDue = false;
        fPressure = memory::Pressure::None;
        return;
    }
    if (now - fChecked < kCheckInterval && !fMoreDue) return;
    fChecked = now;
    fMoreDue = false;
    // All windows' tabs in one list, numbered by their place in it.
    std::vector<std::pair<BMessenger, int64>> owners;
    std::vector<memory::Tab> tabs;
    std::map<int, int> perProcess;
    std::vector<int> processes;
    {
        std::lock_guard lock(sLock);
        for (const auto& [key, window] : sWindows)
            for (const auto& published : window.tabs) {
                owners.emplace_back(window.messenger, int64(published.tab.tab.id));
                tabs.push_back(published.tab);
                tabs.back().tab.id = owners.size() - 1;
                processes.push_back(published.tab.tab.unloaded ? 0 : published.process);
            }
        for (int process : processes) if (process > 0) ++perProcess[process];
        // Nothing hidden to unload: no need to measure.
        if (std::none_of(tabs.begin(), tabs.end(), [](const auto& tab) { return !tab.tab.unloaded && !tab.tab.shown; })) return;
        for (size_t i = 0; i < tabs.size(); ++i) tabs[i].memory = processes[i] > 0 ? uint64(processes[i]) : 0;
    }
    uint64 used = 0;
    std::map<int, uint64> sizes;
    for (const team_id team : McpSummitTeams()) used += sizes[team] = uint64(std::max<int64>(0, ResidentBytes(team)));
    std::erase_if(fLeaving, [&](const auto& entry) { return now - entry.second > 2 * kCheckInterval || !sizes.count(entry.first); });
    for (const auto& [process, since] : fLeaving) {
        // Told just now: its page is still asked about its form.
        if (perProcess.count(process) && now - since < 15000000) { fMoreDue = true; return; }
        if (!perProcess.count(process)) used -= std::min(used, sizes[process]);
    }
    for (auto& tab : tabs)
        if (const int process = int(tab.memory)) tab.memory = sizes[process] / uint64(perProcess[process]);
    const auto budget = memory::BudgetFor(mode, MemorySaverRAM());
    fPressure = memory::PressureOf(used, budget, fPressure);
    const auto due = memory::TabsToUnload(tabs, now / 1000, used, budget, fPressure, keepAwake);
    if (Tracing()) {
        const auto loaded = std::count_if(tabs.begin(), tabs.end(), [](const auto& tab) { return !tab.tab.unloaded; });
        std::fprintf(stderr, "Summit: Memory Saver: %zu tabs, %d loaded (keeps %zu), %llu MiB in %zu processes (limits %llu, %llu), unloads %zu, "
            "checked in %.1f ms\n", tabs.size(), int(loaded), budget.awake, static_cast<unsigned long long>(used / memory::kMiB), sizes.size(),
            static_cast<unsigned long long>(budget.soft / memory::kMiB), static_cast<unsigned long long>(budget.hard / memory::kMiB), due.size(),
            double(system_time() - now) / 1000);
    }
    for (const uint64 index : due) {
        BMessage unload(kMemorySaverUnload);
        unload.AddInt64("id", owners[index].second);
        owners[index].first.SendMessage(&unload);
        if (processes[index] > 0 && perProcess[processes[index]] == 1) fLeaving[processes[index]] = now;
    }
    fMoreDue = due.size() >= memory::kMaxAtOnce;
}

} // namespace summit
#endif
