// Window › Task Manager (#640): see TaskManagerWindow.h.
#if SUMMIT_MODERN_WEBKIT
#include "TaskManagerWindow.h"
#include "FontSize.h"
#include "FeatureMessages.h"
#include "BrowserWindow.h"
#include "McpService.h"
#include <Application.h>
#include <Button.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <WebKit/WebKitDiagnostics.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <nlohmann/json.hpp>
#include <OS.h>
#include <algorithm>
#include <cstring>
#include <set>
#include <signal.h>

namespace summit {
namespace {
constexpr uint32 kRefresh = 'tmrf', kSelected = 'tmsl', kEnd = 'tmen', kUnload = 'tmun', kReload = 'tmrl', kShow = 'tmsh';
constexpr bigtime_t kPeriod = 2000000;

class TaskRow final : public BRow {
public:
    explicit TaskRow(size_t index) : fIndex(index) { }
    size_t fIndex;
};
}

// Resident memory, as ProcessController counts it: the RAM of the team's
// areas, without the screen buffer every web process maps from app_server.
int64 ResidentBytes(team_id team)
{
    int64 bytes = 0;
    area_info area;
    ssize_t cookie = 0;
    while (get_next_area_info(team, &cookie, &area) == B_OK)
        if (std::strcmp(area.name, "direct present back buffer")) bytes += area.ram_size;
    return bytes;
}

TaskSnapshot TakeTaskSnapshot()
{
    TaskSnapshot snapshot;
    // Tabs first: their windows answer from their own threads.
    for (const auto& window : McpAllWindows()) {
        BMessage ask(kTaskManagerTabs), reply;
        if (window.messenger.SendMessage(&ask, &reply, 500000, 500000) != B_OK) continue;
        const auto tabs = nlohmann::json::parse(reply.GetString("tabs", "[]"), nullptr, false);
        if (!tabs.is_array()) continue;
        for (const auto& item : tabs) {
            energy::TaskTab tab;
            tab.id = item.value("id", "");
            tab.title = item.value("title", "");
            tab.url = item.value("url", "");
            tab.pid = item.value("pid", 0);
            tab.shown = item.value("shown", false);
            tab.unloaded = item.value("unloaded", false);
            tab.privateWindow = item.value("private", false);
            tab.locked = item.value("locked", false);
            snapshot.tabTargets[tab.id] = { window.messenger, item.value("tab", int64(0)) };
            snapshot.tabs.push_back(std::move(tab));
        }
    }
    // The engine's pages that are not tabs': extensions' background pages
    // and popups (private windows' are not named).
    const auto report = nlohmann::json::parse(BWebKitDiagnostics(500000), nullptr, false);
    if (report.is_object()) {
        for (const auto& process : report.value("webProcesses", nlohmann::json::array())) {
            const int team = process.value("team", 0);
            for (const auto& page : process.value("pages", nlohmann::json::array())) {
                const std::string url = page.value("url", "");
                if (url.empty() || url == "(private window)" || url == "about:blank") continue;
                const bool tabPage = std::any_of(snapshot.tabs.begin(), snapshot.tabs.end(),
                    [&](const energy::TaskTab& tab) { return tab.pid == team && (tab.url == url || tab.privateWindow || tab.locked); });
                // A watched page out of sight can be of a locked space (#1377).
                if (!tabPage) snapshot.pages.push_back({ team, AnySpaceShut() && !summit::IsExtensionPageURL(url) ? "A page out of sight" : url });
            }
        }
    }
    for (team_id team : McpSummitTeams()) {
        team_usage_info usage;
        if (get_team_usage_info(team, B_TEAM_USAGE_SELF, &usage) != B_OK) continue;
        snapshot.processes.push_back({ int(team), McpTeamRole(team), int64_t(usage.user_time + usage.kernel_time), ResidentBytes(team) });
    }
    snapshot.at = system_time();
    return snapshot;
}

std::vector<energy::TaskRow> TaskRowsBetween(const TaskSnapshot& before, const TaskSnapshot& now)
{
    return energy::TaskRows(before.processes, now.processes, before.at ? now.at - before.at : 0, now.tabs, now.pages);
}

TaskManagerWindow::TaskManagerWindow()
    : BWindow(BRect(140, 140, 860, 560), "Task manager", B_TITLED_WINDOW, B_AUTO_UPDATE_SIZE_LIMITS | B_ASYNCHRONOUS_CONTROLS)
{
    fList = new BColumnListView("tasks", B_NAVIGABLE, B_FANCY_BORDER, true);
    fList->AddColumn(new BStringColumn("Task", Scaled(380), Scaled(120), Scaled(1000), B_TRUNCATE_END), 0);
    fList->AddColumn(new BStringColumn("CPU", Scaled(70), Scaled(50), Scaled(120), B_TRUNCATE_END, B_ALIGN_RIGHT), 1);
    fList->AddColumn(new BStringColumn("Memory", Scaled(90), Scaled(60), Scaled(140), B_TRUNCATE_END, B_ALIGN_RIGHT), 2);
    fList->AddColumn(new BStringColumn("Process", Scaled(70), Scaled(50), Scaled(120), B_TRUNCATE_END, B_ALIGN_RIGHT), 3);
    fList->SetSortingEnabled(false);
    fList->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fList->SetSelectionMessage(new BMessage(kSelected));
    fList->SetInvocationMessage(new BMessage(kShow));
    fEnd = new BButton("end", "End process", new BMessage(kEnd));
    fUnload = new BButton("unload", "Unload", new BMessage(kUnload));
    fReload = new BButton("reload", "Reload", new BMessage(kReload));
    fSummary = new BStringView("summary", "Measuring…");
    fSummary->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
        .SetInsets(B_USE_WINDOW_SPACING)
        .Add(fList)
        .AddGroup(B_HORIZONTAL)
            .Add(fSummary)
            .AddGlue()
            .Add(fReload)
            .Add(fUnload)
            .Add(fEnd)
        .End();
    UpdateButtons();
    fLast = TakeTaskSnapshot();
    BMessage refresh(kRefresh);
    fRunner = std::make_unique<BMessageRunner>(BMessenger(this), &refresh, kPeriod);
    // The first rows at once (memory; CPU from the next sample).
    PostMessage(kRefresh);
}

TaskManagerWindow::~TaskManagerWindow() = default;

bool TaskManagerWindow::QuitRequested()
{
    fRunner.reset();
    return true;
}

void TaskManagerWindow::Refresh()
{
    TaskSnapshot now = TakeTaskSnapshot();
    const bool first = fRows.empty() && fLast.at && now.at - fLast.at < kPeriod / 2;
    auto rows = TaskRowsBetween(first ? TaskSnapshot { } : fLast, now);
    if (!first) fLast = std::move(now);
    // Keep the selection on the same process or tab.
    std::string selected;
    if (auto* row = dynamic_cast<TaskRow*>(fList->CurrentSelection()); row && row->fIndex < fRows.size()) {
        const auto& was = fRows[row->fIndex];
        selected = was.pid ? std::to_string(was.pid) : (was.tabs.empty() ? std::string() : was.tabs.front());
    }
    fRows = std::move(rows);
    fList->Clear();
    double cores = 0;
    int64 memory = 0;
    for (size_t i = 0; i < fRows.size(); ++i) {
        const auto& item = fRows[i];
        cores += item.cpu;
        memory += item.memoryBytes;
        auto* row = new TaskRow(i);
        row->SetField(new BStringField(item.title.c_str()), 0);
        row->SetField(new BStringField(item.pid && !first ? energy::CpuText(item.cpu).c_str() : ""), 1);
        row->SetField(new BStringField(item.pid ? energy::MemoryText(item.memoryBytes).c_str() : ""), 2);
        row->SetField(new BStringField(item.pid ? std::to_string(item.pid).c_str() : ""), 3);
        fList->AddRow(row);
        const std::string key = item.pid ? std::to_string(item.pid) : (item.tabs.empty() ? std::string() : item.tabs.front());
        if (!selected.empty() && key == selected) fList->AddToSelection(row);
    }
    fSummary->SetText(("Summit: " + energy::CpuText(cores) + " of a core, " + energy::MemoryText(memory)
        + (energy::SavingNow() ? " · Energy saver is on" : "")).c_str());
    UpdateButtons();
}

void TaskManagerWindow::UpdateButtons()
{
    auto* row = dynamic_cast<TaskRow*>(fList->CurrentSelection());
    const energy::TaskRow* item = row && row->fIndex < fRows.size() ? &fRows[row->fIndex] : nullptr;
    fEnd->SetEnabled(item && item->pid > 0 && item->role != "browser");
    fUnload->SetEnabled(item && !item->tabs.empty() && item->role != "unloaded");
    fReload->SetEnabled(item && !item->tabs.empty());
}

void TaskManagerWindow::Act(const char* action)
{
    auto* row = dynamic_cast<TaskRow*>(fList->CurrentSelection());
    if (!row || row->fIndex >= fRows.size()) return;
    const auto& item = fRows[row->fIndex];
    if (!std::strcmp(action, "end")) {
        // Its pages show that their process ended, as after a crash.
        if (item.pid > 0 && item.role != "browser") kill_team(item.pid);
    } else {
        for (const auto& name : item.tabs) {
            auto target = fLast.tabTargets.find(name);
            if (target == fLast.tabTargets.end()) continue;
            BMessage message(kTaskManagerAction);
            message.AddString("action", action);
            message.AddInt64("id", target->second.second);
            target->second.first.SendMessage(&message);
            if (!std::strcmp(action, "show")) break;
        }
    }
    PostMessage(kRefresh);
}

void TaskManagerWindow::MessageReceived(BMessage* message)
{
    switch (message->what) {
        case kRefresh: Refresh(); break;
        case kSelected: UpdateButtons(); break;
        case kEnd: Act("end"); break;
        case kUnload: Act("unload"); break;
        case kReload: Act("reload"); break;
        case kShow: Act("show"); break;
        default: BWindow::MessageReceived(message);
    }
}

}
#endif
