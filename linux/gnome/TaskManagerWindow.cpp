// Summit for GNOME: the Task Manager (#640); see TaskManagerWindow.h. The
// rows come from common/TaskManager (the MCP tool task_manager's too).
#include "TaskManagerWindow.h"

#include "BrowserWindow.h"
#include "common/Browser.h"
#include "common/TaskManager.h"

#include <adwaita.h>

#include <cstring>
#include <string>
#include <vector>

namespace summit::gnome {

namespace {

using summit::desktop::Browser;
namespace taskmanager = summit::desktop::taskmanager;
namespace energy = summit::energy;

struct TaskManager {
    GtkWidget* window = nullptr;
    GtkWidget* list = nullptr;
    GtkWidget* summary = nullptr;
    GtkWidget* toasts = nullptr;
    GtkWidget* end = nullptr;
    GtkWidget* unload = nullptr;
    GtkWidget* reload = nullptr;
    guint timer = 0;
    bool measured = false;
    taskmanager::Snapshot last;
    std::vector<energy::TaskRow> rows;
};

TaskManager* sOpen = nullptr;

// What keeps a row selected across refreshes: its process, or an unloaded
// tab's name.
std::string RowKey(const energy::TaskRow& row)
{
    return row.pid ? std::to_string(row.pid) : (row.tabs.empty() ? std::string() : row.tabs.front());
}

const energy::TaskRow* SelectedRow(TaskManager* manager)
{
    auto* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(manager->list));
    if (!row)
        return nullptr;
    const size_t index = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(row), "summit-index"));
    return index < manager->rows.size() ? &manager->rows[index] : nullptr;
}

void UpdateButtons(TaskManager* manager)
{
    const auto* row = SelectedRow(manager);
    gtk_widget_set_sensitive(manager->end, row && taskmanager::CanEnd(*row));
    gtk_widget_set_sensitive(manager->unload, row && taskmanager::CanUnload(*row));
    gtk_widget_set_sensitive(manager->reload, row && taskmanager::CanReload(*row));
}

GtkWidget* Cell(const std::string& text, int width, bool end)
{
    auto* label = gtk_label_new(text.c_str());
    if (width) {
        gtk_label_set_width_chars(GTK_LABEL(label), width);
        gtk_label_set_xalign(GTK_LABEL(label), end ? 1 : 0);
        gtk_widget_add_css_class(label, "numeric");
    } else {
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(label, TRUE);
    }
    return label;
}

GtkWidget* Line(const std::string& task, const std::string& cpu, const std::string& memory, const std::string& process)
{
    auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_box_append(GTK_BOX(box), Cell(task, 0, false));
    gtk_box_append(GTK_BOX(box), Cell(cpu, 8, true));
    gtk_box_append(GTK_BOX(box), Cell(memory, 9, true));
    gtk_box_append(GTK_BOX(box), Cell(process, 8, true));
    return box;
}

void Refresh(TaskManager* manager)
{
    auto& browser = Browser::shared();
    auto now = taskmanager::Take(browser);
    const bool first = !manager->last.at;
    manager->measured = !first;
    std::string selected;
    if (const auto* row = SelectedRow(manager))
        selected = RowKey(*row);
    manager->rows = taskmanager::Rows(manager->last, now);
    manager->last = std::move(now);
    gtk_list_box_remove_all(GTK_LIST_BOX(manager->list));
    for (size_t i = 0; i < manager->rows.size(); ++i) {
        const auto& item = manager->rows[i];
        auto* line = Line(item.title, item.pid && manager->measured ? energy::CpuText(item.cpu) : std::string(),
            item.pid ? energy::MemoryText(item.memoryBytes) : std::string(), item.pid ? std::to_string(item.pid) : std::string());
        if (!item.pages.empty()) {
            std::string pages;
            for (const auto& page : item.pages)
                pages += (pages.empty() ? "" : "\n") + page;
            gtk_widget_set_tooltip_text(line, pages.c_str());
        }
        gtk_list_box_append(GTK_LIST_BOX(manager->list), line);
        auto* row = gtk_widget_get_parent(line);
        g_object_set_data(G_OBJECT(row), "summit-index", GSIZE_TO_POINTER(i));
        if (!selected.empty() && RowKey(item) == selected)
            gtk_list_box_select_row(GTK_LIST_BOX(manager->list), GTK_LIST_BOX_ROW(row));
    }
    gtk_label_set_text(GTK_LABEL(manager->summary),
        manager->measured ? taskmanager::Summary(browser, manager->rows).c_str() : "Measuring…");
    UpdateButtons(manager);
}

void Act(TaskManager* manager, const char* action)
{
    const auto* row = SelectedRow(manager);
    if (!row)
        return;
    const auto item = *row;
    const std::string error = taskmanager::Act(Browser::shared(), item, action,
        [](const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer) {
            // Over this window, which stays above the browser's.
            if (sOpen)
                ConfirmOver(sOpen->window, title, message, accept, std::move(answer));
        });
    if (!error.empty())
        adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(manager->toasts), adw_toast_new(error.c_str()));
    else if (!strcmp(action, "show") && !item.tabs.empty()) {
        // "WINDOW.TAB": its window forward.
        if (auto* window = BrowserWindow::fromWindowId(std::stoull(item.tabs.front())))
            gtk_window_present(window->gtkWindow());
        // Not now: the row being activated would go.
        return;
    }
    Refresh(manager);
}

GtkWidget* Button(TaskManager* manager, const char* label, const char* action)
{
    auto* button = gtk_button_new_with_mnemonic(label);
    g_object_set_data(G_OBJECT(button), "summit-action", const_cast<char*>(action));
    g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, TaskManager* manager) {
        Act(manager, static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-action")));
    }), manager);
    return button;
}

} // namespace

void ShowTaskManager(GtkWindow* parent)
{
    if (sOpen) {
        // Over the window it is asked for in now: that one may stay above
        // others (#841).
        if (parent)
            gtk_window_set_transient_for(GTK_WINDOW(sOpen->window), parent);
        gtk_window_present(GTK_WINDOW(sOpen->window));
        return;
    }
    auto* manager = new TaskManager;
    sOpen = manager;
    manager->window = adw_window_new();
    gtk_window_set_title(GTK_WINDOW(manager->window), "Task Manager");
    gtk_window_set_default_size(GTK_WINDOW(manager->window), 680, 440);
    if (parent)
        gtk_window_set_transient_for(GTK_WINDOW(manager->window), parent);

    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());

    auto* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    auto* heading = Line("Task", "CPU", "Memory", "Process");
    gtk_widget_add_css_class(heading, "heading");
    gtk_box_append(GTK_BOX(content), heading);
    gtk_box_append(GTK_BOX(content), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    manager->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(manager->list), GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(manager->list), FALSE);
    g_signal_connect(manager->list, "row-selected", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow*, TaskManager* manager) {
        UpdateButtons(manager);
    }), manager);
    // A double click or Enter shows the row's tab.
    g_signal_connect(manager->list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow*, TaskManager* manager) {
        Act(manager, "show");
    }), manager);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), manager->list);
    gtk_widget_set_vexpand(scroller, TRUE);
    gtk_box_append(GTK_BOX(content), scroller);

    auto* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(bar, 12);
    gtk_widget_set_margin_end(bar, 12);
    gtk_widget_set_margin_top(bar, 8);
    gtk_widget_set_margin_bottom(bar, 8);
    manager->summary = gtk_label_new("Measuring…");
    gtk_label_set_xalign(GTK_LABEL(manager->summary), 0);
    gtk_label_set_ellipsize(GTK_LABEL(manager->summary), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(manager->summary, TRUE);
    gtk_widget_add_css_class(manager->summary, "dim-label");
    gtk_box_append(GTK_BOX(bar), manager->summary);
    manager->reload = Button(manager, "_Reload", "reload");
    manager->unload = Button(manager, "_Unload", "unload");
    manager->end = Button(manager, "_End Process", "end");
    gtk_widget_add_css_class(manager->end, "destructive-action");
    gtk_box_append(GTK_BOX(bar), manager->reload);
    gtk_box_append(GTK_BOX(bar), manager->unload);
    gtk_box_append(GTK_BOX(bar), manager->end);
    gtk_box_append(GTK_BOX(content), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_box_append(GTK_BOX(content), bar);

    manager->toasts = adw_toast_overlay_new();
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(manager->toasts), content);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), manager->toasts);
    adw_window_set_content(ADW_WINDOW(manager->window), view);

    // Escape closes it, as a dialog.
    auto* keys = gtk_shortcut_controller_new();
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(keys),
        gtk_shortcut_new(gtk_keyval_trigger_new(GDK_KEY_Escape, GdkModifierType(0)), gtk_named_action_new("window.close")));
    gtk_widget_add_controller(manager->window, keys);

    manager->timer = g_timeout_add_seconds(taskmanager::kRefreshSeconds, +[](gpointer data) -> gboolean {
        Refresh(static_cast<TaskManager*>(data));
        return G_SOURCE_CONTINUE;
    }, manager);
    g_signal_connect(manager->window, "destroy", G_CALLBACK(+[](GtkWidget*, TaskManager* manager) {
        g_source_remove(manager->timer);
        if (sOpen == manager)
            sOpen = nullptr;
        delete manager;
    }), manager);
    Refresh(manager);
    gtk_window_present(GTK_WINDOW(manager->window));
}

} // namespace summit::gnome
