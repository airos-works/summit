// Summit for Linux: the task manager's data (#640); see TaskManager.h.
#include "TaskManager.h"

#include "Browser.h"
#include "core/LogText.h"

#include <glib.h>
#include <nlohmann/json.hpp>
#include <wpe/webkit.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <unistd.h>

// The engine's diagnostics (UIProcess/API/wpe/SummitDiagnosticsWPE.cpp).
extern "C" {
int webkit_summit_web_view_get_web_process_id(WebKitWebView*);
char* webkit_summit_engine_report(void);
}

namespace summit::desktop::taskmanager {

namespace energy = summit::energy;

namespace {

std::string ReadSmall(const std::string& path)
{
    std::ifstream file(path);
    std::string text;
    std::getline(file, text, '\0');
    return text;
}

std::string TabName(const Window& window, const Tab& tab)
{
    return std::to_string(window.id()) + "." + std::to_string(tab.id());
}

Tab* TabNamed(Browser& browser, const std::string& name)
{
    for (const auto& window : browser.windows())
        for (const auto& tab : window->tabs())
            if (TabName(*window, *tab) == name)
                return tab.get();
    return nullptr;
}

} // namespace

int64_t CpuMicros(int pid)
{
    const std::string text = ReadSmall("/proc/" + std::to_string(pid) + "/stat");
    // The name may hold spaces and parentheses: the fields follow the last ')'.
    const auto close = text.rfind(')');
    if (close == std::string::npos)
        return -1;
    std::istringstream rest(text.substr(close + 1));
    std::string field;
    // state(3) ... utime(14) stime(15).
    unsigned long long utime = 0, stime = 0;
    for (int index = 3; index <= 15 && rest >> field; ++index) {
        if (index == 14)
            utime = std::strtoull(field.c_str(), nullptr, 10);
        else if (index == 15)
            stime = std::strtoull(field.c_str(), nullptr, 10);
    }
    static const long ticks = std::max(1L, sysconf(_SC_CLK_TCK));
    return static_cast<int64_t>((utime + stime) * 1000000ULL / static_cast<unsigned long long>(ticks));
}

int64_t ResidentBytes(int pid)
{
    std::ifstream file("/proc/" + std::to_string(pid) + "/statm");
    long long size = 0, resident = 0;
    if (!(file >> size >> resident))
        return 0;
    static const long page = std::max(1L, sysconf(_SC_PAGESIZE));
    return resident * page;
}

int64_t ProportionalBytes(int pid)
{
    std::ifstream file("/proc/" + std::to_string(pid) + "/smaps_rollup");
    std::string line;
    while (std::getline(file, line)) {
        if (line.starts_with("Pss:"))
            return std::strtoll(line.c_str() + 4, nullptr, 10) * 1024;
    }
    return ResidentBytes(pid);
}

int WebProcessOf(const Tab& tab)
{
    return tab.view() ? std::max(0, webkit_summit_web_view_get_web_process_id(tab.view())) : 0;
}

Snapshot Take(Browser& browser)
{
    Snapshot snapshot;
    snapshot.at = g_get_monotonic_time();
    std::set<int> seen;
    auto add = [&](int pid, const char* role) {
        if (pid <= 0 || !seen.insert(pid).second)
            return;
        const int64_t cpu = CpuMicros(pid);
        if (cpu < 0)
            return;
        snapshot.processes.push_back({ pid, role, cpu, ResidentBytes(pid) });
    };
    add(getpid(), "browser");
    std::set<std::pair<int, std::string>> tabPages;
    for (const auto& window : browser.windows()) {
        for (const auto& tab : window->tabs()) {
            energy::TaskTab entry;
            entry.id = TabName(*window, *tab);
            // A private window's or off-the-record tab is named, never shown.
            entry.privateWindow = tab->unrecorded();
            if (!entry.privateWindow && !browser.mayShow(*tab))
                entry.title = "A page of a locked space";
            else if (!entry.privateWindow) {
                entry.title = tab->title();
                entry.url = tab->url();
            }
            entry.pid = WebProcessOf(*tab);
            entry.shown = window->onScreen(*tab);
            entry.unloaded = !tab->view();
            add(entry.pid, "web");
            tabPages.insert({ entry.pid, tab->url() });
            snapshot.tabs.push_back(std::move(entry));
        }
    }
    // The engine's own list: spare and extension pages' web processes, the
    // network process.
    char* text = webkit_summit_engine_report();
    auto report = nlohmann::json::parse(text ? text : "{}", nullptr, false);
    g_free(text);
    if (report.is_object()) {
        if (auto found = report.find("webProcesses"); found != report.end() && found->is_array()) {
            for (const auto& process : *found) {
                const int pid = process.value("pid", 0);
                add(pid, "web");
                if (auto pages = process.find("pages"); pages != process.end() && pages->is_array()) {
                    for (const auto& page : *pages) {
                        if (page.value("private", false))
                            continue;
                        const std::string url = page.value("url", "");
                        // The tabs' pages are rows' tabs already.
                        if (url.empty() || tabPages.contains({ pid, url }))
                            continue;
                        snapshot.pages.push_back({ pid, url });
                    }
                }
            }
        }
        if (auto found = report.find("networkProcesses"); found != report.end() && found->is_array())
            for (const auto& process : *found)
                add(process.value("pid", 0), "network");
    }
    return snapshot;
}

std::vector<energy::TaskRow> Rows(const Snapshot& before, const Snapshot& now)
{
    const int64_t elapsed = before.at ? now.at - before.at : 0;
    return energy::TaskRows(elapsed > 0 ? before.processes : std::vector<energy::TaskProcess>(), now.processes, elapsed, now.tabs, now.pages);
}

std::string Summary(const Browser& browser, const std::vector<energy::TaskRow>& rows)
{
    double cores = 0;
    int64_t memory = 0;
    for (const auto& row : rows) {
        cores += row.cpu;
        memory += row.memoryBytes;
    }
    return "Summit: " + energy::CpuText(cores) + " of a core, " + energy::MemoryText(memory)
        + (browser.energySaving() ? " · Energy Saver is on" : "");
}

bool CanEnd(const energy::TaskRow& row)
{
    return row.pid > 0 && row.role != "browser" && row.pid != getpid();
}

bool CanUnload(const energy::TaskRow& row)
{
    return !row.tabs.empty() && row.role != "unloaded";
}

bool CanReload(const energy::TaskRow& row)
{
    return !row.tabs.empty();
}

std::string Act(Browser& browser, const energy::TaskRow& row, const std::string& action, Ask ask)
{
    if (action == "end") {
        if (!CanEnd(row))
            return "Summit's own process can't be ended here: quit Summit instead.";
        // Only a process this snapshot found as Summit's.
        const auto now = Take(browser);
        if (std::none_of(now.processes.begin(), now.processes.end(), [&](const auto& process) { return process.pid == row.pid; }))
            return "The process has ended already.";
        g_message("Summit: Task Manager ended process %d (%s)", row.pid, log::Plain(row.role));
        return kill(row.pid, SIGKILL) ? "The process could not be ended." : "";
    }
    std::vector<uint64_t> unload;
    for (const auto& name : row.tabs) {
        Tab* tab = TabNamed(browser, name);
        if (!tab)
            continue;
        if (action == "unload") {
            if (tab->view() && !tab->window().onScreen(*tab))
                unload.push_back(tab->id());
        } else if (action == "reload") {
            browser.reload(*tab);
        } else if (action == "show") {
            tab->window().select(*tab);
            if (auto* delegate = tab->window().delegate())
                delegate->presentWindow();
            return "";
        }
    }
    if (action != "unload")
        return "";
    if (unload.empty())
        return "Tabs on screen are not unloaded.";
    // Asks first when something would be lost (#919).
    browser.unloadByUser(unload, { }, std::move(ask));
    return "";
}

} // namespace summit::desktop::taskmanager
