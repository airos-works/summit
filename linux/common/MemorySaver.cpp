// Memory Saver (#735; core's MemorySaver.h): once a minute, Summit's own
// memory and the tabs that can go. The processes' shares of memory
// (/proc/PID/smaps_rollup) take the kernel milliseconds each: read in a
// thread. docs/linux.md.
#include "common/Browser.h"
#include "common/TaskManager.h"

#include "core/EnergySaver.h"
#include "core/MemorySaver.h"

#include <cstdlib>
#include <map>
#include <unistd.h>

namespace summit::desktop {

namespace memory = summit::memory;

namespace {

uint64_t MachineMemory()
{
    // SUMMIT_MEMORY_MIB pretends to have that much (tests).
    if (const char* value = std::getenv("SUMMIT_MEMORY_MIB"); value && *value)
        return std::strtoull(value, nullptr, 10) * memory::kMiB;
    return uint64_t(std::max(0L, sysconf(_SC_PHYS_PAGES))) * uint64_t(std::max(1L, sysconf(_SC_PAGESIZE)));
}

struct Reading {
    std::map<int, int64_t> bytes; // by process
};

} // namespace

void Browser::memorySettingsChanged()
{
    fMemoryPressure = 0;
    saveSoon();
}

void Browser::checkMemory(int64_t now)
{
    const auto mode = memory::ParseMode(fProfile.memorySaver);
    if (mode == memory::Mode::Off || fMemoryReading)
        return;
    // A minute after the start (windows are being restored until then), then
    // each minute, sooner when more had to go than go at once.
    if (!fMemoryCheckAt)
        fMemoryCheckAt = now + 60000;
    if (now < fMemoryCheckAt)
        return;
    fMemoryCheckAt = now + 60000;
    // Nothing could go: nothing to measure.
    size_t hidden = 0;
    for (const auto& window : fWindows)
        for (const auto& tab : window->tabs())
            hidden += tab->view() && !window->onScreen(*tab);
    if (!hidden)
        return;
    fMemoryReading = true;
    auto* reading = new Reading;
    for (const auto& process : taskmanager::Take(*this).processes)
        reading->bytes[process.pid] = 0;
    GTask* task = g_task_new(nullptr, nullptr, [](GObject*, GAsyncResult* result, gpointer) {
        const auto* reading = static_cast<Reading*>(g_task_get_task_data(G_TASK(result)));
        Browser::shared().fMemoryReading = false;
        Browser::shared().saveMemory(reading->bytes);
    }, nullptr);
    g_task_set_task_data(task, reading, [](gpointer data) { delete static_cast<Reading*>(data); });
    g_task_run_in_thread(task, [](GTask* task, gpointer, gpointer data, GCancellable*) {
        for (auto& [pid, bytes] : static_cast<Reading*>(data)->bytes)
            bytes = taskmanager::ProportionalBytes(pid);
        g_task_return_boolean(task, TRUE);
    });
    g_object_unref(task);
}

void Browser::saveMemory(const std::map<int, int64_t>& bytes)
{
    const auto mode = memory::ParseMode(fProfile.memorySaver);
    if (fQuitting || mode == memory::Mode::Off)
        return;
    const auto budget = memory::BudgetFor(mode, MachineMemory());
    uint64_t used = 0;
    for (const auto& [pid, size] : bytes)
        used += uint64_t(std::max<int64_t>(0, size));
    std::map<int, unsigned> sharing;
    for (const auto& window : fWindows)
        for (const auto& tab : window->tabs())
            ++sharing[taskmanager::WebProcessOf(*tab)];
    const int64_t now = g_get_monotonic_time() / 1000;
    std::vector<memory::Tab> tabs;
    for (const auto& window : fWindows) {
        for (const auto& tab : window->tabs()) {
            memory::Tab entry;
            entry.tab = energyTab(*tab, now);
            // Nor private windows' tabs: what they hold is nowhere else.
            entry.tab.offTheRecord = entry.tab.offTheRecord || tab->unrecorded();
            const int pid = taskmanager::WebProcessOf(*tab);
            if (auto found = bytes.find(pid); pid && found != bytes.end())
                entry.memory = uint64_t(std::max<int64_t>(0, found->second)) / sharing[pid];
            entry.pinned = tab->pinned();
            entry.audibleUntil = tab->fAudibleUntil;
            entry.reopened = tab->fReopened;
            std::erase_if(tab->fSelections, [&](int64_t at) { return now - at > 2 * 3600000; });
            entry.switches = uint32_t(tab->fSelections.size());
            tabs.push_back(std::move(entry));
        }
    }
    const auto pressure = memory::PressureOf(used, budget, static_cast<memory::Pressure>(fMemoryPressure));
    fMemoryPressure = static_cast<int>(pressure);
    const auto due = memory::TabsToUnload(tabs, now, used, budget, pressure, fProfile.keepAwakeSites);
    if (due.empty())
        return;
    g_message("Summit: Memory Saver (%s): %s in %zu processes, unloading %zu tabs", memory::ModeName(mode),
        summit::energy::MemoryText(int64_t(used)).c_str(), bytes.size(), due.size());
    if (due.size() == memory::kMaxAtOnce)
        fMemoryCheckAt = now + 10000;
    // What it takes for a tab to go still holds when its page has answered.
    const int64_t idle = pressure == memory::Pressure::Hard ? 60000 : pressure == memory::Pressure::Soft ? 300000 : budget.idle;
    for (uint64_t id : due)
        if (Tab* tab = findTab(id); tab && tab->view())
            unloadUnlessEdited(*tab, idle, UnloadReason::Memory);
}

void Browser::unloadGroup(Window& window, int64_t group)
{
    std::vector<uint64_t> ids;
    for (const auto& tab : window.tabs())
        if (window.inGroup(*tab, group) && tab->view() && !window.onScreen(*tab))
            ids.push_back(tab->id());
    size_t unloaded = 0;
    for (uint64_t id : ids) {
        if (Tab* tab = window.find(id)) {
            discard(*tab);
            unloaded += !tab->view();
        }
    }
    if (window.delegate())
        window.delegate()->notice(!unloaded ? "No tab of the group could be unloaded"
                : "Unloaded " + std::to_string(unloaded) + (unloaded == 1 ? " tab" : " tabs") + "; "
                    + (unloaded == 1 ? "it loads" : "they load") + " again when selected");
}

} // namespace summit::desktop
