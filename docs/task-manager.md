# Task manager and busy background tabs (#640)

## Task Manager

**Window › Task Manager** (also **Shift+Esc**, as in Chrome) lists Summit's
processes, refreshed every 2 s:

- **Summit** (the browser), then each web process with the tab it shows
  ("Tab: <title>", "+N more" when it serves several; private windows' tabs
  say "Private tab"), extension pages and workers that are not tabs
  ("Extension", "Page: <host>"), then Network and the other engine
  processes, and last the unloaded tabs (no process).
- **CPU**: the share of one processor core over the last 2 s, as
  ProcessController and `top` count it (user plus kernel time of all the
  team's threads). **Memory**: resident memory, the RAM of the process's
  areas (without the screen buffer every web process maps from app_server).
- **End Process** ends the selected process (never the browser): its tabs
  show that their page's process ended, as after a crash, and load again
  from there. **Unload** unloads its tabs (with Unload Tab's rules,
  [tab-discarding.md](tab-discarding.md)); **Reload** reloads them.
  Double-click shows the tab.
- The MCP tool `task_manager` gives the same rows (`title`, `role`, `pid`,
  `tabs` as `WINDOW.TAB`, `pages`, `cpuPercent`, `memoryMiB`) measured over
  `sample_ms`, and whether Energy Saver saves now.

## Busy background tabs

A web process that used at least 0.7 of a core over two minutes, while every
tab it shows had been out of sight for two minutes, gets a notice in its
window: "<site> is using a lot of power in a background tab (N % of a
processor core for two minutes)", with:

- **Keep Running**: nothing more about that site for two hours (the notice
  itself starts those two hours);
- **Always for This Site**: the site goes on Energy Saver's keep-awake list
  ([energy-saver.md](energy-saver.md)) and is never named again;
- **Unload Tab(s)**: its tabs are unloaded.

Tabs playing sound, capturing, in Picture in Picture, in private windows or
off the record, and kept-awake sites are never named. The notice goes when
its tabs are shown, closed or unloaded. On Linux the selected tab of a
window out of view (minimised, or suspended by the Wayland compositor, as on
another workspace) is out of sight too, and its notice shows in a window that
is in view (#695). Preferences › Browsing › Energy
turns it off ("Tell me when a background tab keeps using a lot of power").

**What it costs.** Each window samples its tabs' web processes every 10 s
(`get_team_usage_info`, one system call each; Linux reads
`/proc/<pid>/stat`), and only while one of its loaded tabs is out of sight;
otherwise nothing is sampled.

## Unresponsive pages

When WebKit reports that the shown page stopped responding (its
responsiveness timer), the notice bar says "This page isn't responding",
with **Wait** and **Stop Page** (air/OS) or **End This Page** (Linux, new
with #640); either ends the page's process.

## How

- `src/core/EnergySaver.{h,cpp}`: `BusyMonitor` (samples, the two-minute
  window, quiet times, grouping per site), `TaskRows()`/`TaskRowsJSON()`.
- air/OS: `BrowserWindowEnergy.cpp` (the application's `kEnergyTick` every
  10 s; the notice in `RefreshNoticeBar`), `TaskManagerWindow.cpp` (also
  `TakeTaskSnapshot()` for the MCP tool): windows answer
  `kTaskManagerTabs`, `BWebKitDiagnostics()` names the engine's other
  pages, `McpSummitTeams()` the processes.
- Mac: [Window → Task Manager](apple.md) and Shift-Escape.
  `apple/SummitTasks.mm` reads the bundled WebKit's processes and macOS
  resident memory and CPU counters. `TaskManager.swift` shows the shared
  rows and rechecks the process and tabs before an action. `BusyTabs.swift`
  monitors background processes across windows. The Mac app does not
  implement the MCP tool.
- Windows: `windows/TaskManager.cpp` (rows and window, **⋯ → More tools → Task manager**, #948) and `windows/Processes.cpp`: Summit and
  every process it and they started.
- Linux: `linux/common/TaskManager.cpp` (rows, actions, the MCP tool) and
  `Energy.cpp` (busy tabs, the unresponsive notice), with
  `TaskManagerWindow` dialogs in `linux/gnome` and `linux/kde`.

## Tests

- Host: `tests/EnergySaverTests.cpp` (the busy monitor: a warning after two
  minutes and only once, quiet for two hours after Keep Running, never for a
  tab shown or hidden less than two minutes ago, nor a site kept awake;
  rows, their order and titles, the JSON).
- air/OS VM, 18 December 2026: a page spinning a worker in a tab opened in
  the background got the notice 125 s after it opened ("10.0.2.2 is using a
  lot of power in a background tab (100 % of a processor core for two
  minutes)"); the idle background tab beside it never did. The Task Manager
  said 99.9 % CPU and 203.3 MB for its process; `top` over the same 5 s gave
  its worker thread 4999.6 ms (100 %), and the RAM of its areas
  (`listarea`, without the back buffer) was 203.26 MiB. With five hidden
  loaded tabs being sampled every 10 s, the browser process used 0.12 % of a
  core both with the notice on and off (ABBA, 60 s each): the sampling's
  cost is below what the VM resolves.
- Linux (GNOME, Ubuntu 24.04 container, weston headless): the same spinning
  page was named after about 130 s; the Task Manager said 99.9 %.
