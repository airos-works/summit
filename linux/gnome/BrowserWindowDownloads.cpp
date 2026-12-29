// Summit for GNOME: the downloads panel of a browser window
// (linux/common/Downloads.h), a popover under its header bar button, as
// GNOME Web and Firefox have it.
#include "BrowserWindow.h"

using summit::desktop::Browser;
using summit::desktop::Downloads;

namespace summit::gnome {

namespace {

constexpr const char* kDownloadKey = "summit-download";

Browser& browser()
{
    return Browser::shared();
}

uint64_t DownloadOf(GObject* object)
{
    return GPOINTER_TO_SIZE(g_object_get_data(object, kDownloadKey));
}

GtkWidget* RowButton(const char* icon, const char* tooltip, uint64_t id, void (*run)(uint64_t))
{
    auto* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_tooltip_text(button, tooltip);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(button, "flat");
    gtk_widget_add_css_class(button, "circular");
    g_object_set_data(G_OBJECT(button), kDownloadKey, GSIZE_TO_POINTER(id));
    g_object_set_data(G_OBJECT(button), "summit-run", reinterpret_cast<gpointer>(run));
    // It runs after the click: it can change the list, which makes the rows,
    // and so the button, again.
    g_signal_connect(button, "clicked", G_CALLBACK((+[](GtkButton* button, gpointer) {
        struct Call {
            void (*run)(uint64_t);
            uint64_t id;
        };
        auto* call = new Call { reinterpret_cast<void (*)(uint64_t)>(g_object_get_data(G_OBJECT(button), "summit-run")), DownloadOf(G_OBJECT(button)) };
        g_idle_add_once([](gpointer data) {
            auto* call = static_cast<Call*>(data);
            call->run(call->id);
            delete call;
        }, call);
    })), nullptr);
    return button;
}

constexpr const char* kDragged = "summit-dragged-download";

// A finished download's row drags its file, always as a copy. One whose file
// is gone doesn't.
GdkContentProvider* PrepareDrag(GtkDragSource* source, double, double y, GtkListBox* list)
{
    auto* row = gtk_list_box_get_row_at_y(list, static_cast<int>(y));
    const uint64_t id = row ? DownloadOf(G_OBJECT(row)) : 0;
    const std::string path = id ? browser().downloads().fileToDrag(id) : "";
    if (path.empty())
        return nullptr;
    g_object_set_data(G_OBJECT(source), kDownloadKey, GSIZE_TO_POINTER(id));
    auto* widget = GTK_WIDGET(list);
    g_autofree char* type = g_content_type_guess(path.c_str(), nullptr, 0, nullptr);
    g_autoptr(GIcon) icon = g_content_type_get_icon(type);
    g_autoptr(GtkIconPaintable) picture = gtk_icon_theme_lookup_by_gicon(gtk_icon_theme_get_for_display(gtk_widget_get_display(widget)), icon, 48,
        gtk_widget_get_scale_factor(widget), gtk_widget_get_direction(widget), static_cast<GtkIconLookupFlags>(0));
    gtk_drag_source_set_icon(source, GDK_PAINTABLE(picture), 0, 0);
    g_autoptr(GFile) file = g_file_new_for_path(path.c_str());
    GFile* files[] = { file };
    auto* dragged = gdk_file_list_new_from_array(files, 1);
    auto* content = gdk_content_provider_new_typed(GDK_TYPE_FILE_LIST, dragged);
    g_boxed_free(GDK_TYPE_FILE_LIST, dragged);
    return content;
}

// What the row is made for: its state, and which buttons that brings.
int StateOf(const Downloads::Item& item)
{
    const auto& downloads = browser().downloads();
    return static_cast<int>(item.record.state) + 1 + (downloads.canPause(item) ? 100 : 0) + (downloads.canResume(item) ? 200 : 0);
}

} // namespace

bool BrowserWindow::dragsDownload(GdkDrop* drop)
{
    auto* drag = gdk_drop_get_drag(drop);
    return drag && g_object_get_data(G_OBJECT(drag), kDragged);
}

GtkWidget* BrowserWindow::buildDownloadsButton()
{
    fDownloadsButton = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fDownloadsButton), "folder-download-symbolic");
    gtk_widget_set_tooltip_text(fDownloadsButton, "Downloads");
    // (Else its popover's buttons are in its name too.)
    gtk_accessible_update_property(GTK_ACCESSIBLE(fDownloadsButton), GTK_ACCESSIBLE_PROPERTY_LABEL, "Downloads", -1);

    auto* popover = gtk_popover_new();
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scrolled), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scrolled), 440);
    gtk_widget_set_size_request(scrolled, 380, -1);
    fDownloadsList = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(fDownloadsList), GTK_SELECTION_NONE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(fDownloadsList), GTK_ACCESSIBLE_PROPERTY_LABEL, "Downloads", -1);
    // Room for the list's shadow, which the scrolled window would cut off.
    for (auto* margin : { gtk_widget_set_margin_top, gtk_widget_set_margin_bottom, gtk_widget_set_margin_start, gtk_widget_set_margin_end })
        margin(fDownloadsList, 4);
    auto* empty = adw_status_page_new();
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(empty), "folder-download-symbolic");
    adw_status_page_set_title(ADW_STATUS_PAGE(empty), "No Downloads");
    gtk_widget_add_css_class(empty, "compact");
    gtk_list_box_set_placeholder(GTK_LIST_BOX(fDownloadsList), empty);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), fDownloadsList);
    // A finished download's row opens its file.
    g_signal_connect(fDownloadsList, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, BrowserWindow* self) {
        browser().downloads().open(DownloadOf(G_OBJECT(row)));
        gtk_menu_button_popdown(GTK_MENU_BUTTON(self->fDownloadsButton));
    }), this);
    auto* drag = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag, GDK_ACTION_COPY);
    g_signal_connect(drag, "prepare", G_CALLBACK(PrepareDrag), fDownloadsList);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkDragSource*, GdkDrag* drag, BrowserWindow* self) {
        g_object_set_data(G_OBJECT(drag), kDragged, GINT_TO_POINTER(1));
        // The page under the list may be where it goes.
        gtk_menu_button_popdown(GTK_MENU_BUTTON(self->fDownloadsButton));
    }), this);
    g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkDragSource* source, GdkDrag*, gboolean, gpointer) {
        browser().downloads().draggedAway(DownloadOf(G_OBJECT(source)));
    }), nullptr);
    gtk_widget_add_controller(fDownloadsList, GTK_EVENT_CONTROLLER(drag));
    gtk_box_append(GTK_BOX(box), scrolled);

    auto* footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    auto* clear = gtk_button_new_with_mnemonic("_Clear List");
    g_signal_connect(clear, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { browser().downloads().clear(); }), nullptr);
    auto* folder = gtk_button_new_with_mnemonic("Open Downloads _Folder");
    gtk_widget_set_hexpand(folder, TRUE);
    gtk_widget_set_halign(folder, GTK_ALIGN_END);
    g_signal_connect(folder, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
        browser().downloads().show(0);
        gtk_menu_button_popdown(GTK_MENU_BUTTON(self->fDownloadsButton));
    }), this);
    gtk_box_append(GTK_BOX(footer), clear);
    gtk_box_append(GTK_BOX(footer), folder);
    gtk_box_append(GTK_BOX(box), footer);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    g_signal_connect(popover, "show", G_CALLBACK(+[](GtkPopover*, BrowserWindow* self) { self->fillDownloads(); }), this);
    // Whether the pointer is over it. The controller's own answer stays yes
    // after a row was dragged out: the popover closes under the drag.
    auto* pointer = gtk_event_controller_motion_new();
    g_signal_connect(pointer, "enter", G_CALLBACK(+[](GtkEventController*, double, double, GObject* popover) {
        g_object_set_data(popover, "summit-pointer", GINT_TO_POINTER(1));
    }), popover);
    g_signal_connect(pointer, "leave", G_CALLBACK(+[](GtkEventController*, GObject* popover) {
        g_object_set_data(popover, "summit-pointer", nullptr);
    }), popover);
    gtk_widget_add_controller(popover, pointer);
    // Opened with its button it is an ordinary one again.
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover* popover, gpointer) {
        if (const guint away = GPOINTER_TO_UINT(g_object_steal_data(G_OBJECT(popover), "summit-away")))
            g_source_remove(away);
        g_object_set_data(G_OBJECT(popover), "summit-pointer", nullptr);
        gtk_popover_set_autohide(popover, TRUE);
    }), nullptr);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(fDownloadsButton), popover);
    // Shown once there is something to show.
    gtk_widget_set_visible(fDownloadsButton, !browser().downloads().items().empty());
    return fDownloadsButton;
}

void BrowserWindow::showDownloads()
{
    gtk_widget_set_visible(fDownloadsButton, TRUE);
    // Shown by itself, it has no keyboard.
    auto* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(fDownloadsButton));
    if (gtk_widget_get_visible(GTK_WIDGET(popover)) && !gtk_popover_get_autohide(popover))
        gtk_popover_popdown(popover);
    withChrome([this] { gtk_menu_button_popup(GTK_MENU_BUTTON(fDownloadsButton)); });
}

// The list shows by itself for a moment. It leaves the keyboard with the page:
// one that closes on a click elsewhere takes every key, shortcuts too.
void BrowserWindow::downloadStarted()
{
    auto* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(fDownloadsButton));
    if (!gtk_window_is_active(GTK_WINDOW(fWindow)) || gtk_widget_get_visible(GTK_WIDGET(popover)))
        return;
    gtk_popover_set_autohide(popover, FALSE);
    showDownloads();
    const guint away = g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 5, [](gpointer popover) -> gboolean {
        if (g_object_get_data(G_OBJECT(popover), "summit-pointer"))
            return G_SOURCE_CONTINUE;
        g_object_set_data(G_OBJECT(popover), "summit-away", nullptr);
        // The focus stays where it was: closing gives it to the button. An
        // address half typed stays too: its field does not hear of it, and
        // the text is not selected (the next key would replace it).
        auto* window = GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(popover)));
        auto* focus = window ? gtk_window_get_focus(window) : nullptr;
        if (focus && !gtk_widget_is_ancestor(focus, GTK_WIDGET(popover)))
            g_object_ref(focus);
        else
            focus = nullptr;
        g_object_set_data(G_OBJECT(popover), "summit-closing", GINT_TO_POINTER(1));
        gtk_popover_popdown(GTK_POPOVER(popover));
        if (focus) {
            if (gtk_widget_get_mapped(focus)) {
                if (GTK_IS_TEXT(focus))
                    gtk_text_grab_focus_without_selecting(GTK_TEXT(focus));
                else
                    gtk_widget_grab_focus(focus);
            }
            g_object_unref(focus);
        }
        g_object_set_data(G_OBJECT(popover), "summit-closing", nullptr);
        return G_SOURCE_REMOVE;
    }, g_object_ref(popover), g_object_unref);
    g_object_set_data(G_OBJECT(popover), "summit-away", GUINT_TO_POINTER(away));
}

bool BrowserWindow::downloadsClosing() const
{
    auto* popover = fDownloadsButton ? gtk_menu_button_get_popover(GTK_MENU_BUTTON(fDownloadsButton)) : nullptr;
    return popover && g_object_get_data(G_OBJECT(popover), "summit-closing");
}

void BrowserWindow::downloadsChanged()
{
    auto& downloads = browser().downloads();
    gtk_widget_set_visible(fDownloadsButton, !downloads.items().empty());
    // The button shows that something is downloading.
    if (downloads.running())
        gtk_widget_add_css_class(fDownloadsButton, "accent");
    else
        gtk_widget_remove_css_class(fDownloadsButton, "accent");
    auto* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(fDownloadsButton));
    if (popover && gtk_widget_get_visible(GTK_WIDGET(popover)))
        fillDownloads();
}

void BrowserWindow::fillDownloads()
{
    using State = summit::DownloadStatus::State;
    auto& downloads = browser().downloads();
    // The same downloads in the same states: the rows change in place (a
    // click on one of their buttons is not lost to rows made again).
    {
        size_t index = 0;
        bool same = !downloads.items().empty();
        for (auto& item : downloads.items()) {
            auto* row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(fDownloadsList), static_cast<int>(index++));
            if (!row || DownloadOf(G_OBJECT(row)) != item->id
                || GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "summit-state")) != StateOf(*item)) {
                same = false;
                break;
            }
        }
        if (same && !gtk_list_box_get_row_at_index(GTK_LIST_BOX(fDownloadsList), static_cast<int>(index)))  {
            index = 0;
            for (auto& item : downloads.items()) {
                auto* row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(fDownloadsList), static_cast<int>(index++));
                // Its name is known once the server has answered.
                if (auto* title = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(row), "summit-title")); title && !item->record.filename.empty())
                    gtk_label_set_text(GTK_LABEL(title), item->record.filename.c_str());
                if (auto* status = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(row), "summit-status")))
                    gtk_label_set_text(GTK_LABEL(status), downloads.statusText(*item).c_str());
                if (auto* progress = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(row), "summit-progress"))) {
                    double fraction = downloads.fraction(*item);
                    if (fraction >= 0)
                        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progress), fraction);
                    else
                        gtk_progress_bar_pulse(GTK_PROGRESS_BAR(progress));
                }
            }
            return;
        }
    }
    // Row by row: gtk_list_box_remove_all() takes the status page with them.
    while (auto* row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(fDownloadsList), 0))
        gtk_list_box_remove(GTK_LIST_BOX(fDownloadsList), GTK_WIDGET(row));
    // The card is the rows'; without any the status page shows.
    if (downloads.items().empty())
        gtk_widget_remove_css_class(fDownloadsList, "boxed-list");
    else
        gtk_widget_add_css_class(fDownloadsList, "boxed-list");
    for (auto& owned : downloads.items()) {
        auto& item = *owned;
        auto* row = gtk_list_box_row_new();
        g_object_set_data(G_OBJECT(row), kDownloadKey, GSIZE_TO_POINTER(item.id));
        g_object_set_data(G_OBJECT(row), "summit-state", GINT_TO_POINTER(StateOf(item)));
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), item.record.state == State::Succeeded);
        auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_margin_top(line, 6);
        gtk_widget_set_margin_bottom(line, 6);
        gtk_widget_set_margin_start(line, 12);
        gtk_widget_set_margin_end(line, 6);
        auto* text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(text, TRUE);
        std::string name = item.record.filename.empty() ? item.record.url : item.record.filename;
        auto* title = gtk_label_new(name.c_str());
        gtk_label_set_xalign(GTK_LABEL(title), 0);
        gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_max_width_chars(GTK_LABEL(title), 36);
        gtk_box_append(GTK_BOX(text), title);
        g_object_set_data(G_OBJECT(row), "summit-title", title);
        if (item.record.state == State::Active || item.record.state == State::Paused) {
            auto* progress = gtk_progress_bar_new();
            double fraction = downloads.fraction(item);
            if (fraction >= 0)
                gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progress), fraction);
            else
                gtk_progress_bar_pulse(GTK_PROGRESS_BAR(progress));
            gtk_box_append(GTK_BOX(text), progress);
            g_object_set_data(G_OBJECT(row), "summit-progress", progress);
        }
        auto* status = gtk_label_new(downloads.statusText(item).c_str());
        gtk_label_set_xalign(GTK_LABEL(status), 0);
        gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(status, "dim-label");
        gtk_widget_add_css_class(status, "caption");
        gtk_box_append(GTK_BOX(text), status);
        g_object_set_data(G_OBJECT(row), "summit-status", status);
        // For a screen reader, on the row that the arrow keys reach.
        gtk_accessible_update_relation(GTK_ACCESSIBLE(row), GTK_ACCESSIBLE_RELATION_LABELLED_BY, title, nullptr,
            GTK_ACCESSIBLE_RELATION_DESCRIBED_BY, status, nullptr, -1);
        gtk_box_append(GTK_BOX(line), text);
        switch (item.record.state) {
        case State::Active:
            if (downloads.canPause(item))
                gtk_box_append(GTK_BOX(line), RowButton("media-playback-pause-symbolic", "Pause", item.id, [](uint64_t id) { browser().downloads().pause(id); }));
            gtk_box_append(GTK_BOX(line), RowButton("process-stop-symbolic", "Cancel", item.id, [](uint64_t id) { browser().downloads().cancel(id); }));
            break;
        case State::Succeeded:
            gtk_box_append(GTK_BOX(line), RowButton("folder-open-symbolic", "Show in Folder", item.id, [](uint64_t id) { browser().downloads().show(id); }));
            break;
        case State::Paused:
            gtk_box_append(GTK_BOX(line), RowButton("media-playback-start-symbolic", "Resume", item.id, [](uint64_t id) { browser().downloads().resume(id); }));
            gtk_box_append(GTK_BOX(line), RowButton("process-stop-symbolic", "Cancel", item.id, [](uint64_t id) { browser().downloads().cancel(id); }));
            break;
        default:
            if (downloads.canResume(item))
                gtk_box_append(GTK_BOX(line), RowButton("media-playback-start-symbolic", "Resume", item.id, [](uint64_t id) { browser().downloads().resume(id); }));
            else
                gtk_box_append(GTK_BOX(line), RowButton("view-refresh-symbolic", "Try Again", item.id, [](uint64_t id) { browser().downloads().retry(id); }));
            gtk_box_append(GTK_BOX(line), RowButton("edit-clear-symbolic", "Remove from List", item.id, [](uint64_t id) { browser().downloads().remove(id); }));
            break;
        }
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), line);
        gtk_list_box_append(GTK_LIST_BOX(fDownloadsList), row);
    }
}

} // namespace summit::gnome
