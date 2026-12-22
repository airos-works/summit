// Summit for GNOME: files and links dropped on the window (#734) open in
// tabs at that place. What opens is Browser's (common/Drops.cpp).
#include "BrowserWindow.h"

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::gnome {

namespace {

const char* const kMarks[] = { "summit-drop-left", "summit-drop-right", "summit-drop-above", "summit-drop-below" };

std::vector<std::string> Dropped(const GValue* value)
{
    std::vector<std::string> urls;
    if (G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST)) {
        auto* files = static_cast<GSList*>(g_value_get_boxed(value));
        for (auto* item = files; item; item = item->next) {
            g_autofree char* uri = g_file_get_uri(G_FILE(item->data));
            urls.push_back(uri);
        }
    } else if (G_VALUE_HOLDS(value, G_TYPE_STRING) && g_value_get_string(value))
        urls = Browser::droppedAddresses(g_value_get_string(value));
    return urls;
}

// Files, not a link (whose drag has its page's markup or title too).
bool OffersFiles(GdkDrop* drop)
{
    auto* formats = gdk_drop_get_formats(drop);
    return gdk_content_formats_contain_mime_type(formats, "text/uri-list")
        && !gdk_content_formats_contain_mime_type(formats, "text/html")
        && !gdk_content_formats_contain_mime_type(formats, "text/x-moz-url");
}

} // namespace

// Where a drop at a place of the window goes, and the tab to mark for it.
size_t BrowserWindow::dropIndexAt(GtkWidget* from, double x, double y, GtkWidget** widget, const char** mark)
{
    const size_t end = fModel->tabs().size();
    for (auto* container : { fTabBar, fTabSidebar }) {
        graphene_point_t point;
        const auto start = GRAPHENE_POINT_INIT(static_cast<float>(x), static_cast<float>(y));
        if (!container || !gtk_widget_get_mapped(container) || !gtk_widget_compute_point(from, container, &start, &point)
            || !gtk_widget_contains(container, point.x, point.y))
            continue;
        auto* place = tabWidgetAt(container, point.x, point.y);
        Tab* tab = place ? tabOfWidget(place) : nullptr;
        const auto index = tab ? fModel->indexOf(*tab) : std::nullopt;
        graphene_point_t inside;
        if (!index || !gtk_widget_compute_point(container, place, &point, &inside))
            return end;
        // Tiles of pinned tabs are side by side, rows one under the other.
        const bool rows = container == fTabSidebar && !tab->pinned();
        const bool after = rows ? inside.y > gtk_widget_get_height(place) / 2.0 : inside.x > gtk_widget_get_width(place) / 2.0;
        *widget = place;
        *mark = kMarks[(rows ? 2 : 0) + (after ? 1 : 0)];
        return *index + (after ? 1 : 0);
    }
    // The toolbar and the page: next to the tab shown.
    Tab* tab = selectedTab();
    const auto index = tab ? fModel->indexOf(*tab) : std::nullopt;
    return index ? *index + 1 : end;
}

void BrowserWindow::markDrop(GtkWidget* widget, const char* mark)
{
    if (fDropMarked) {
        for (const char* name : kMarks)
            gtk_widget_remove_css_class(fDropMarked, name);
    }
    g_set_weak_pointer(&fDropMarked, widget);
    if (widget)
        gtk_widget_add_css_class(widget, mark);
}

void BrowserWindow::installDrops()
{
    // An app's window has one page.
    if (!fModel->webApp().empty())
        return;
    static bool styled = false;
    if (!styled) {
        styled = true;
        auto* provider = gtk_css_provider_new();
        gtk_css_provider_load_from_string(provider,
            ".summit-drop-left { box-shadow: inset 2px 0 @accent_color; } .summit-drop-right { box-shadow: inset -2px 0 @accent_color; }"
            ".summit-drop-above { box-shadow: inset 0 2px @accent_color; } .summit-drop-below { box-shadow: inset 0 -2px @accent_color; }");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(provider);
    }
    auto add = [this](GtkWidget* widget, bool filesOnly) {
        auto* target = gtk_drop_target_new(G_TYPE_INVALID, static_cast<GdkDragAction>(GDK_ACTION_COPY | GDK_ACTION_LINK | GDK_ACTION_MOVE));
        GType types[] = { GDK_TYPE_FILE_LIST, G_TYPE_STRING };
        gtk_drop_target_set_gtypes(target, types, filesOnly ? 1 : 2);
        if (filesOnly) {
            gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(target), GTK_PHASE_CAPTURE);
            g_signal_connect(target, "accept", G_CALLBACK(+[](GtkDropTarget*, GdkDrop* drop, BrowserWindow*) -> gboolean {
                return OffersFiles(drop);
            }), this);
        }
        auto motion = +[](GtkDropTarget* target, double x, double y, BrowserWindow* self) -> GdkDragAction {
            GtkWidget* place = nullptr;
            const char* mark = nullptr;
            self->dropIndexAt(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target)), x, y, &place, &mark);
            self->markDrop(place, mark);
            auto* drop = gtk_drop_target_get_current_drop(target);
            const auto actions = drop ? gdk_drop_get_actions(drop) : GDK_ACTION_COPY;
            // Never as a move: the file stays where it is.
            return actions & GDK_ACTION_COPY ? GDK_ACTION_COPY : actions & GDK_ACTION_LINK ? GDK_ACTION_LINK : static_cast<GdkDragAction>(0);
        };
        g_signal_connect(target, "enter", G_CALLBACK(motion), this);
        g_signal_connect(target, "motion", G_CALLBACK(motion), this);
        g_signal_connect(target, "leave", G_CALLBACK(+[](GtkDropTarget*, BrowserWindow* self) { self->markDrop(nullptr, nullptr); }), this);
        g_signal_connect(target, "drop", G_CALLBACK(+[](GtkDropTarget* target, const GValue* value, double x, double y, BrowserWindow* self) -> gboolean {
            GtkWidget* place = nullptr;
            const char* mark = nullptr;
            const size_t index = self->dropIndexAt(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target)), x, y, &place, &mark);
            self->markDrop(nullptr, nullptr);
            const auto urls = Dropped(value);
            auto* drop = gtk_drop_target_get_current_drop(target);
            if (urls.empty() || !Browser::shared().openDropped(*self->fModel, urls, index, drop && gdk_drop_get_drag(drop)))
                return FALSE;
            gtk_window_present(GTK_WINDOW(self->fWindow));
            return TRUE;
        }), this);
        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(target));
    };
    // What a part of the window takes itself (text in the address field,
    // links on the bookmarks bar) comes first; files on the field open too.
    add(fActionOverlay, false);
    add(fAddress, true);
}

} // namespace summit::gnome
