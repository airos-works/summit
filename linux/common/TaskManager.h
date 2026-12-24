// Summit for Linux: the task manager's data (#640, docs/task-manager.md), as
// air/OS's Window › Task Manager: Summit's processes (the browser, each tab's
// web process, the engine's other web and network processes) with their CPU
// and resident memory, and the tabs and pages each serves. GNOME's and KDE's
// windows and the MCP tool task_manager show it; the rows are core's
// (energy::TaskRows). Main loop only.
#pragma once

#include "core/EnergySaver.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;

namespace taskmanager {

// The CPU time the process used in all (µs, from /proc/PID/stat), -1 when
// it is gone; its resident memory (bytes, /proc/PID/statm).
int64_t CpuMicros(int pid);
int64_t ResidentBytes(int pid);
// Its share of the memory it maps (bytes, "Pss" of /proc/PID/smaps_rollup:
// pages shared with other processes count in part), or its resident memory
// where the kernel does not tell. Slow: not in the main loop.
int64_t ProportionalBytes(int pid);
// The tab's web process, 0 while it has no page.
int WebProcessOf(const Tab&);

struct Snapshot {
    int64_t at = 0; // g_get_monotonic_time
    std::vector<summit::energy::TaskProcess> processes;
    std::vector<summit::energy::TaskTab> tabs;
    std::vector<summit::energy::TaskPage> pages;
};
Snapshot Take(Browser&);
// The rows: CPU over the time between the snapshots (none for the first).
std::vector<summit::energy::TaskRow> Rows(const Snapshot& before, const Snapshot& now);
// "Summit: 12% of a core, 840 MB · Energy Saver is on".
std::string Summary(const Browser&, const std::vector<summit::energy::TaskRow>&);

// The window's buttons for a row: "end" (the process gets SIGKILL: its pages
// show that it ended, as after a crash; never Summit's own process), "unload"
// (its tabs that are not on screen), "reload" (its tabs) and "show" (selects
// its first tab and brings its window forward). "" or why not. ask: the
// window's question before an "unload" that would lose something (#919).
using Ask = std::function<void(const std::string& title, const std::string& message, const std::string& accept,
    std::function<void(bool)> answer)>;
std::string Act(Browser&, const summit::energy::TaskRow&, const std::string& action, Ask ask = { });
// Which buttons a row has.
bool CanEnd(const summit::energy::TaskRow&);
bool CanUnload(const summit::energy::TaskRow&);
bool CanReload(const summit::energy::TaskRow&);

// The windows refresh every 2 s.
inline constexpr unsigned kRefreshSeconds = 2;

} // namespace taskmanager
} // namespace summit::desktop
