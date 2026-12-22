#pragma once
// Window › Task Manager (#640, docs/task-manager.md): Summit's processes with
// the tabs, extension pages and workers each one serves, their CPU and
// memory, with End Process, Unload and Reload. The MCP tool task_manager
// gives the same rows.
#include "core/EnergySaver.h"
#include <Messenger.h>
#include <Window.h>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class BButton;
class BColumnListView;
class BMessageRunner;
class BStringView;

namespace summit {

// What the task manager reads at one moment: the processes (CPU time and
// resident memory), every window's tabs and the engine's pages that are not
// tabs'. tabTargets: a tab's name -> its window and tab id.
struct TaskSnapshot {
    bigtime_t at = 0;
    std::vector<energy::TaskProcess> processes;
    std::vector<energy::TaskTab> tabs;
    std::vector<energy::TaskPage> pages;
    std::map<std::string, std::pair<BMessenger, int64>> tabTargets;
};
TaskSnapshot TakeTaskSnapshot();
// The RAM of a team's areas. Any thread.
int64 ResidentBytes(team_id team);
std::vector<energy::TaskRow> TaskRowsBetween(const TaskSnapshot& before, const TaskSnapshot& now);

class TaskManagerWindow final : public BWindow {
public:
    TaskManagerWindow();
    ~TaskManagerWindow() override;
    void MessageReceived(BMessage* message) override;
    bool QuitRequested() override;

private:
    void Refresh();
    void UpdateButtons();
    void Act(const char* action);
    BColumnListView* fList;
    BButton* fEnd;
    BButton* fUnload;
    BButton* fReload;
    BStringView* fSummary;
    std::unique_ptr<BMessageRunner> fRunner;
    TaskSnapshot fLast;
    std::vector<energy::TaskRow> fRows;
};

}
