// Summit for GNOME: files and links dropped on the window (#734) open in
// tabs at that place. What opens is Browser's (common/Drops.cpp).
#include "BrowserWindow.h"
#include "WebViewWidget.h"
#include "common/PageDrops.h"

#include "core/Address.h"

using summit::desktop::Browser;
using summit::desktop::PageDrop;
using summit::desktop::PageDrops;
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

bool OffersList(GdkContentFormats* formats)
{
    return gdk_content_formats_contain_gtype(formats, GDK_TYPE_FILE_LIST) || gdk_content_formats_contain_mime_type(formats, "text/uri-list")
        || gdk_content_formats_contain_mime_type(formats, "application/vnd.portal.filetransfer");
}

bool OffersText(GdkContentFormats* formats)
{
    return gdk_content_formats_contain_gtype(formats, G_TYPE_STRING) || gdk_content_formats_contain_mime_type(formats, "text/plain;charset=utf-8")
        || gdk_content_formats_contain_mime_type(formats, "text/plain");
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

namespace {

// What was dropped on a page, while it is read.
struct PageDropRead {
    GdkDrop* drop;
    GtkWidget* page;
    uint64_t window;
    double x, y;
    size_t index;
    bool own;
    PageDrop what;
    std::vector<std::string> urls;

    PageDropRead(GdkDrop* drop, GtkWidget* page, uint64_t window, double x, double y, size_t index)
        : drop(GDK_DROP(g_object_ref(drop)))
        , page(GTK_WIDGET(g_object_ref(page)))
        , window(window)
        , x(x)
        , y(y)
        , index(index)
        , own(gdk_drop_get_drag(drop) && !BrowserWindow::dragsDownload(drop))
    {
    }
    ~PageDropRead()
    {
        g_object_unref(drop);
        g_object_unref(page);
    }
};

GdkDragAction Accepted(GdkDrop* drop)
{
    const auto actions = gdk_drop_get_actions(drop);
    return actions & GDK_ACTION_COPY ? GDK_ACTION_COPY : actions & GDK_ACTION_LINK ? GDK_ACTION_LINK : static_cast<GdkDragAction>(0);
}

} // namespace

// The page has the first word about what is dropped on it (#756). What it
// does not take is the window's.
void BrowserWindow::installPageDrops(GtkWidget* page)
{
    auto* target = gtk_drop_target_async_new(nullptr, static_cast<GdkDragAction>(GDK_ACTION_COPY | GDK_ACTION_LINK | GDK_ACTION_MOVE));
    g_signal_connect(target, "accept", G_CALLBACK(+[](GtkDropTargetAsync*, GdkDrop* drop, BrowserWindow*) -> gboolean {
        auto* formats = gdk_drop_get_formats(drop);
        return !gdk_content_formats_contain_gtype(formats, ADW_TYPE_TAB_PAGE) && Accepted(drop) && (OffersList(formats) || OffersText(formats));
    }), this);
    auto motion = +[](GtkDropTargetAsync* target, GdkDrop* drop, double x, double y, BrowserWindow*) -> GdkDragAction {
        auto* page = SUMMIT_WEB_VIEW_WIDGET(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target)));
        if (summit_web_view_widget_drag_goes_on(page, drop, x, y, FALSE))
            return Accepted(drop);
        auto* formats = gdk_drop_get_formats(drop);
        // The kinds: what it is comes with the drop.
        PageDrop what;
        if (OffersList(formats) && OffersFiles(drop) && (!gdk_drop_get_drag(drop) || dragsDownload(drop)))
            what.files = { "" };
        else {
            what.uris = OffersList(formats) ? "x" : "";
            what.text = OffersText(formats) ? "x" : "";
            what.html = gdk_content_formats_contain_mime_type(formats, "text/html") ? "x" : "";
        }
        auto* view = summit_web_view_widget_get_web_view(page);
        double left = x, top = y;
        summit_web_view_widget_page_position(page, &left, &top);
        // Taken in any case: the page's answer comes later, and what it does
        // not want is the window's (nothing happens to it in an app's).
        if (view)
            PageDrops::over(view, left, top, what);
        return Accepted(drop);
    };
    g_signal_connect(target, "drag-enter", G_CALLBACK(motion), this);
    g_signal_connect(target, "drag-motion", G_CALLBACK(motion), this);
    g_signal_connect(target, "drag-leave", G_CALLBACK(+[](GtkDropTargetAsync* target, GdkDrop* drop, BrowserWindow*) {
        auto* page = SUMMIT_WEB_VIEW_WIDGET(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target)));
        if (!summit_web_view_widget_drag_goes_on(page, drop, -1, -1, FALSE))
            PageDrops::left();
    }), this);
    g_signal_connect(target, "drop", G_CALLBACK(+[](GtkDropTargetAsync* target, GdkDrop* drop, double x, double y, BrowserWindow* self) -> gboolean {
        auto* page = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
        if (summit_web_view_widget_drag_goes_on(SUMMIT_WEB_VIEW_WIDGET(page), drop, x, y, TRUE)) {
            gdk_drop_finish(drop, Accepted(drop));
            return TRUE;
        }
        GtkWidget* place = nullptr;
        const char* mark = nullptr;
        const size_t index = self->dropIndexAt(page, x, y, &place, &mark);
        summit_web_view_widget_page_position(SUMMIT_WEB_VIEW_WIDGET(page), &x, &y);
        readPageDrop(new PageDropRead(drop, page, self->fModel->id(), x, y, index), 0);
        return TRUE;
    }), this);
    gtk_widget_add_controller(page, GTK_EVENT_CONTROLLER(target));
}

// One kind after the other: the list, the text, the markup.
void BrowserWindow::readPageDrop(void* data, int kind)
{
    auto* read = static_cast<PageDropRead*>(data);
    auto* formats = gdk_drop_get_formats(read->drop);
    const auto value = [](GObject* object, GAsyncResult* result, gpointer data) {
        auto* read = static_cast<PageDropRead*>(data);
        const GValue* value = gdk_drop_read_value_finish(GDK_DROP(object), result, nullptr);
        if (value) {
            read->urls = Dropped(value);
            for (auto* item = static_cast<GSList*>(g_value_get_boxed(value)); item; item = item->next) {
                // What is dragged out of Summit may be a page's own choice:
                // it does not get to name the files here.
                g_autofree char* path = g_file_get_path(G_FILE(item->data));
                g_autofree char* uri = g_file_get_uri(G_FILE(item->data));
                if (g_str_has_prefix(uri, "file:")) {
                    if (path && !read->own)
                        read->what.files.push_back(path);
                } else if (const std::string address = summit::WebActionURL(uri); !address.empty())
                    read->what.uris += address + "\r\n";
            }
        }
        readPageDrop(read, 1);
    };
    if (kind == 0 && OffersList(formats))
        return gdk_drop_read_value_async(read->drop, GDK_TYPE_FILE_LIST, G_PRIORITY_DEFAULT, nullptr, value, read);
    // A file manager's drag names the folders in its text.
    const bool files = std::any_of(read->urls.begin(), read->urls.end(), [](const auto& url) { return url.starts_with("file:"); });
    if (kind <= 1 && !files && OffersText(formats) && read->what.text.empty())
        return gdk_drop_read_value_async(read->drop, G_TYPE_STRING, G_PRIORITY_DEFAULT, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
            auto* read = static_cast<PageDropRead*>(data);
            const GValue* value = gdk_drop_read_value_finish(GDK_DROP(object), result, nullptr);
            if (value && g_value_get_string(value)) {
                read->what.text = g_value_get_string(value);
                if (read->urls.empty())
                    read->urls = Dropped(value);
            }
            readPageDrop(read, 2);
        }, read);
    if (kind <= 2 && !files && gdk_content_formats_contain_mime_type(formats, "text/html")) {
        static const char* const types[] = { "text/html", nullptr };
        return gdk_drop_read_async(read->drop, const_cast<const char**>(types), G_PRIORITY_DEFAULT, nullptr,
            +[](GObject* object, GAsyncResult* result, gpointer data) {
                g_autoptr(GInputStream) stream = gdk_drop_read_finish(GDK_DROP(object), result, nullptr, nullptr);
                if (!stream)
                    return readPageDrop(data, 3);
                g_autoptr(GOutputStream) memory = g_memory_output_stream_new_resizable();
                g_output_stream_splice_async(memory, stream, static_cast<GOutputStreamSpliceFlags>(G_OUTPUT_STREAM_SPLICE_CLOSE_SOURCE | G_OUTPUT_STREAM_SPLICE_CLOSE_TARGET),
                    G_PRIORITY_DEFAULT, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
                        auto* memory = G_MEMORY_OUTPUT_STREAM(object);
                        if (g_output_stream_splice_finish(G_OUTPUT_STREAM(object), result, nullptr) > 0)
                            static_cast<PageDropRead*>(data)->what.html.assign(static_cast<const char*>(g_memory_output_stream_get_data(memory)),
                                g_memory_output_stream_get_data_size(memory));
                        readPageDrop(data, 3);
                    }, data);
            }, read);
    }
    gdk_drop_finish(read->drop, Accepted(read->drop));
    auto done = [read](bool taken) {
        std::unique_ptr<PageDropRead> dropped(read);
        auto* self = fromWindowId(dropped->window);
        if (!self)
            return;
        if (!taken && (!self->fModel->webApp().empty() || dropped->urls.empty()
            || !Browser::shared().openDropped(*self->fModel, dropped->urls, dropped->index, dropped->own)))
            return;
        gtk_window_present(GTK_WINDOW(self->fWindow));
        if (taken && gtk_widget_get_mapped(dropped->page))
            gtk_widget_grab_focus(dropped->page);
    };
    auto* view = summit_web_view_widget_get_web_view(SUMMIT_WEB_VIEW_WIDGET(read->page));
    if (!view || read->what.empty())
        return PageDrops::left(), done(false);
    PageDrops::drop(view, read->x, read->y, read->what, done);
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
            if (urls.empty() || !Browser::shared().openDropped(*self->fModel, urls, index, drop && gdk_drop_get_drag(drop) && !dragsDownload(drop)))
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
