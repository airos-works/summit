#include "Browser.h"
#include "PanelDialog.h"
#include "Processes.h"
#include "core/EnergySaver.h"
#include <WebKit/WKPagePrivate.h>
#include <charconv>
#include <commctrl.h>
#include <psapi.h>
#include <set>

// The Task Manager (docs/task-manager.md): Summit's processes with the tabs
// each serves, their processor time and memory. The rows are core's.
namespace summit::win {
namespace {
struct Measured {
    int64_t at = 0;
    std::vector<energy::TaskProcess> processes;
};

Measured measure()
{
    Measured now;
    LARGE_INTEGER count, frequency;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    now.at = int64_t(double(count.QuadPart) * 1e6 / double(frequency.QuadPart));
    for (const auto& process : processes()) {
        const auto handle = openProcess(process.id);
        if (!handle) continue;
        PROCESS_MEMORY_COUNTERS_EX counters { sizeof(counters) };
        K32GetProcessMemoryInfo(handle.get(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters));
        const std::string kind = role(process);
        now.processes.push_back({ int(process.id), kind == "other" ? DisplayText(process.name, 80) : kind == "tor" ? "Tor" : kind == "sync" ? "Sync" : kind,
            int64_t(processTime(handle.get()) / 10), int64_t(counters.WorkingSetSize) });
    }
    return now;
}

class TaskManager final : public PanelDialog {
public:
    explicit TaskManager(Application& app) : app(app) { }
    void toFront() const
    {
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
    }
    void close() { finish(IDCANCEL); }

private:
    enum { List = 10, End, Unload, ReloadTabs, Summary };
    enum Column { Task, Processor, Memory, ProcessID };

    HWND create() override
    {
        add(L"STATIC", L"&Processes", 0, -1);
        const auto list = add(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, List);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        LVCOLUMNW column { LVCF_TEXT | LVCF_FMT };
        for (const auto* name : { L"Task", L"CPU", L"Memory", L"Process" }) {
            column.pszText = const_cast<wchar_t*>(name);
            column.fmt = column.iSubItem ? LVCFMT_RIGHT : LVCFMT_LEFT;
            ListView_InsertColumn(list, column.iSubItem, &column);
            ++column.iSubItem;
        }
        add(L"STATIC", L"", SS_NOPREFIX, Summary);
        add(L"BUTTON", L"&End process", WS_TABSTOP, End);
        add(L"BUTTON", L"&Unload", WS_TABSTOP, Unload);
        add(L"BUTTON", L"&Reload", WS_TABSTOP, ReloadTabs);
        add(L"BUTTON", L"&Show tab", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        fill();
        ListView_SetItemState(list, 0, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
        SetTimer(hwnd, 1, 2000, nullptr);
        return list;
    }

    void layout(int width, int height) override
    {
        const int margin = px(14), gap = px(8), button = px(30), inside = width - 2 * margin;
        int y = height - margin - button, x = margin;
        for (int id : { int(End), int(Unload), int(ReloadTabs), int(IDOK) }) {
            const int wide = buttonWidth(id);
            place(id, x, y, wide, button);
            x += wide + gap;
        }
        const int close = buttonWidth(IDCANCEL);
        place(IDCANCEL, width - margin - close, y, close, button);
        y -= px(10) + px(20);
        place(Summary, margin, y, inside, px(20));
        y -= gap;
        const auto list = item(List);
        place(GetWindow(list, GW_HWNDPREV), margin, margin, inside, px(20));
        place(List, margin, margin + px(22), inside, y - margin - px(22));
        const int number = px(84), room = inside - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi) - 2 * GetSystemMetricsForDpi(SM_CXBORDER, dpi);
        ListView_SetColumnWidth(list, Task, room - 3 * number);
        for (int column : { Processor, Memory, ProcessID }) ListView_SetColumnWidth(list, column, number);
    }

    // The processes and tabs of now; the choice and the place in the list stay.
    void fill()
    {
        auto now = measure();
        std::vector<energy::TaskTab> tabs;
        for (const auto& window : app.windows) {
            if (window->closing) continue;
            for (const auto& tab : window->tabs) {
                energy::TaskTab entry;
                entry.id = std::to_string(tab->id);
                // A private window's tab is named, never shown.
                entry.privateWindow = tab->unrecorded();
                if (tab->lockedAway()) entry.title = "A tab in a locked space";
                else if (!entry.privateWindow) {
                    entry.title = DisplayText(tab->record.title, 200);
                    entry.url = DisplayText(tab->record.url, 200);
                }
                entry.pid = tab->page ? WKPageGetProcessIdentifier(tab->page) : 0;
                entry.shown = window->onScreen(*tab);
                entry.unloaded = !tab->page;
                if (entry.unloaded && entry.title.empty() && entry.url.empty() && !entry.privateWindow) continue; // the new tab page
                tabs.push_back(std::move(entry));
            }
        }
        const auto kept = chosen() ? std::optional(name(*chosen())) : std::nullopt;
        const int64_t elapsed = before.at ? now.at - before.at : 0;
        rows = energy::TaskRows(before.processes, now.processes, elapsed, tabs, {});
        before = std::move(now);
        double cores = 0;
        int64_t memory = 0;
        const auto list = item(List);
        filling = true;
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        while (ListView_GetItemCount(list) > int(rows.size())) ListView_DeleteItem(list, ListView_GetItemCount(list) - 1);
        for (int i = 0; i < int(rows.size()); ++i) {
            const auto& row = rows[size_t(i)];
            cores += row.cpu;
            memory += row.memoryBytes;
            if (i >= ListView_GetItemCount(list)) {
                LVITEMW made { LVIF_TEXT, i };
                made.pszText = const_cast<wchar_t*>(L"");
                ListView_InsertItem(list, &made);
            }
            write(i, Task, wide(row.title));
            write(i, Processor, !row.pid || !elapsed ? std::wstring() : wide(energy::CpuText(row.cpu)));
            write(i, Memory, row.pid ? wide(energy::MemoryText(row.memoryBytes)) : std::wstring());
            write(i, ProcessID, row.pid ? std::to_wstring(row.pid) : std::wstring());
            const UINT state = kept && name(row) == *kept ? LVIS_SELECTED | LVIS_FOCUSED : 0;
            if (kept && ListView_GetItemState(list, i, LVIS_SELECTED | LVIS_FOCUSED) != state) ListView_SetItemState(list, i, state, LVIS_SELECTED | LVIS_FOCUSED);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        filling = false;
        const auto words = "Summit: " + (elapsed ? energy::CpuText(cores) + " of a core, " : std::string()) + energy::MemoryText(memory);
        SetWindowTextW(item(Summary), wide(words).c_str());
        changed();
    }

    // Only what differs, so that a screen reader is not told all of it again.
    void write(int row, int column, const std::wstring& text)
    {
        wchar_t shown[1024] {};
        ListView_GetItemText(item(List), row, column, shown, int(std::size(shown)));
        if (text != shown) ListView_SetItemText(item(List), row, column, const_cast<wchar_t*>(text.c_str()));
    }

    static std::string name(const energy::TaskRow& row) { return row.pid ? std::to_string(row.pid) : "tab " + (row.tabs.empty() ? std::string() : row.tabs.front()); }

    const energy::TaskRow* chosen() const
    {
        const int at = ListView_GetNextItem(item(List), -1, LVNI_SELECTED);
        return at >= 0 && size_t(at) < rows.size() ? &rows[size_t(at)] : nullptr;
    }

    std::vector<Tab*> tabsOf(const energy::TaskRow& row) const
    {
        std::vector<Tab*> list;
        for (const auto& id : row.tabs) {
            int64_t number = 0;
            std::from_chars(id.data(), id.data() + id.size(), number);
            for (const auto& window : app.windows)
                if (auto* tab = window->closing ? nullptr : window->findTab(number)) list.push_back(tab);
        }
        return list;
    }

    void changed()
    {
        const auto* row = chosen();
        const auto tabs = row ? tabsOf(*row) : std::vector<Tab*>();
        const auto focus = GetFocus();
        EnableWindow(item(End), row && row->pid && row->role != "browser");
        EnableWindow(item(Unload), std::ranges::any_of(tabs, [](Tab* tab) { return tab->page && !tab->window.onScreen(*tab); }));
        EnableWindow(item(ReloadTabs), !tabs.empty());
        EnableWindow(item(IDOK), !tabs.empty());
        if (focus && !IsWindowEnabled(focus)) SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(List)), TRUE);
    }

    bool notify(const NMHDR& said) override
    {
        if (said.idFrom != List || filling) return false;
        if (said.code == LVN_ITEMCHANGED) changed();
        else if (said.code == NM_DBLCLK) command(IDOK, 0);
        else return false;
        return true;
    }

    void command(int id, int) override
    {
        const auto* row = chosen();
        if (!row) return;
        const auto tabs = tabsOf(*row);
        if (id == End && row->pid && row->role != "browser") {
            // Only one that is still Summit's own.
            const auto ours = processes();
            if (std::ranges::find(ours, DWORD(row->pid), &Process::id) != ours.end())
                if (const Handle process(OpenProcess(PROCESS_TERMINATE, FALSE, DWORD(row->pid))); process) TerminateProcess(process.get(), 1);
        } else if (id == Unload) {
            std::vector<int64_t> ids;
            for (const auto* tab : tabs) ids.push_back(tab->id);
            Application::shared->unloadByUser(std::move(ids), hwnd);
        } else if (id == ReloadTabs) {
            for (auto* tab : tabs) {
                if (tab->page) {
                    tab->loadStart = LoadStart::Person;
                    tab->quiet.Starts(true);
                    WKPageReload(tab->page);
                }
                else if (!tab->record.url.empty()) tab->navigate(tab->record.url);
            }
        } else if (id == IDOK && !tabs.empty()) {
            auto& window = tabs.front()->window;
            if (window.privateMode && app.unlockFirst()) return;
            window.selectTab(tabs.front()->id);
            if (IsIconic(window.hwnd)) ShowWindow(window.hwnd, SW_RESTORE);
            SetForegroundWindow(window.hwnd);
        }
        fill();
    }

    void timer(UINT_PTR) override { if (!IsIconic(hwnd)) fill(); }
    void ended() override;

    Application& app;
    Measured before;
    std::vector<energy::TaskRow> rows;
    bool filling = false;
};

TaskManager* shown = nullptr;
void TaskManager::ended()
{
    shown = nullptr;
    delete this;
}
}

// One window, beside all others.
void showTaskManager(Application& app)
{
    if (shown) return shown->toFront();
    auto* dialog = shown = new TaskManager(app);
    if (dialog->open(L"Task Manager", 620, 460, true) || shown != dialog) return;
    shown = nullptr;
    delete dialog;
}

void closeTaskManager() { if (shown) shown->close(); }
}
