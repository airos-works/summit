// Summit for GNOME: the profile's pinned tabs in the sidebar (#1030): the
// favorites' tiles, and the rows of the space's pins with their folders in the
// list of the vertical tabs, above the tabs. What is there and what its menus
// do is common/Pins.cpp's and common/PinMenus.cpp's. Only with
// Window::pinsOn(). docs/linux.md.
#include "BrowserWindow.h"

#include "core/Pins.h"
#include "core/TabHygiene.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

using summit::desktop::Browser;
using summit::desktop::Tab;
using summit::desktop::Window;

G_DECLARE_FINAL_TYPE(SummitPin, summit_pin, SUMMIT, PIN, GObject)

// A pin in a list model: its id alone, so that its row stays while it changes.
struct _SummitPin {
    GObject parent;
    char* id;
    bool folder;
};
G_DEFINE_FINAL_TYPE(SummitPin, summit_pin, G_TYPE_OBJECT)

static void summit_pin_finalize(GObject* object)
{
    g_free(SUMMIT_PIN(object)->id);
    G_OBJECT_CLASS(summit_pin_parent_class)->finalize(object);
}

static void summit_pin_class_init(SummitPinClass* type)
{
    G_OBJECT_CLASS(type)->finalize = summit_pin_finalize;
}

static void summit_pin_init(SummitPin*) { }

namespace summit::gnome {

namespace {

constexpr int kIndent = 14;
constexpr guint kOpenFolder = 700; // a drag that rests on a closed folder
constexpr const char* kMarks[] = { "summit-pin-line-above", "summit-pin-line-below", "summit-pin-line-left", "summit-pin-line-right", "summit-pin-into" };

// What is dragged, in any window of this process: a pin or folder, or a tab.
struct Dragged {
    std::string pin;
    uint64_t tab = 0;
} gDragged;

Browser& browser() { return Browser::shared(); }

const char* IdOf(gpointer object)
{
    return object && SUMMIT_IS_PIN(object) ? SUMMIT_PIN(object)->id : nullptr;
}

const char* PinOf(GtkWidget* widget)
{
    return static_cast<const char*>(g_object_get_data(G_OBJECT(widget), "summit-pin"));
}

bool IsFolder(GtkWidget* widget)
{
    return g_object_get_data(G_OBJECT(widget), "summit-pin-folder") != nullptr;
}

GtkWidget* Part(GtkWidget* widget, const char* name)
{
    return static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(widget), name));
}

void Class(GtkWidget* widget, const char* name, bool on)
{
    if (on)
        gtk_widget_add_css_class(widget, name);
    else
        gtk_widget_remove_css_class(widget, name);
}

std::string Escaped(const std::string& label)
{
    std::string text;
    for (char c : label)
        text += c == '_' ? std::string("__") : std::string(1, c);
    return text;
}

// The × of a loaded pin: while its row is selected or has the pointer on it.
// Its place stays free, so that the title keeps its length.
void ShowClose(GtkWidget* row)
{
    auto* motion = GTK_EVENT_CONTROLLER_MOTION(Part(row, "motion"));
    const bool on = g_object_get_data(G_OBJECT(row), "summit-shown") || gtk_event_controller_motion_contains_pointer(motion);
    auto* close = Part(row, "close");
    gtk_widget_set_opacity(close, on ? 1 : 0);
    gtk_widget_set_can_target(close, on);
    gtk_widget_set_focusable(close, on);
}

void MarkRow(GtkWidget* row, bool shown)
{
    g_object_set_data(G_OBJECT(row), "summit-shown", GINT_TO_POINTER(shown));
    ShowClose(row);
}

void Style()
{
    static bool styled = false;
    if (styled)
        return;
    styled = true;
    std::string css =
        ".summit-pin-line-above { box-shadow: 0 -2px 0 0 @accent_color; }"
        ".summit-pin-line-below { box-shadow: 0 2px 0 0 @accent_color; }"
        ".summit-pin-line-left { box-shadow: -2px 0 0 0 @accent_color; }"
        ".summit-pin-line-right { box-shadow: 2px 0 0 0 @accent_color; }"
        ".summit-pin-into { box-shadow: inset 0 0 0 2px @accent_color; border-radius: 6px; }"
        ".summit-pinned-grid:drop(active), .summit-tab-sidebar listview:drop(active) { box-shadow: none; }"
        // Between the pins and the tabs.
        ".summit-tab-sidebar listview > header { padding: 0; margin: 0; min-height: 0; border: none; background: none; box-shadow: none; }"
        ".summit-tab-sidebar listview > header > separator { margin: 5px 6px; }";
    for (const auto& color : summit::desktop::kTabGroupColors) {
        char code[8];
        std::snprintf(code, sizeof(code), "#%06x", color.rgb);
        css += std::string(".summit-pin-") + color.name + " { color: " + code + "; }";
    }
    auto* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css.c_str());
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

SummitPin* NewPin(const Window::PinRow& row)
{
    auto* pin = SUMMIT_PIN(g_object_new(summit_pin_get_type(), nullptr));
    pin->id = g_strdup(row.id.c_str());
    pin->folder = row.folder;
    return pin;
}

// The model as the rows are now; those that stay keep their widgets, and one
// of them may have the keyboard. True when any was made again.
bool Sync(GListStore* store, const std::vector<Window::PinRow>& rows)
{
    const guint count = g_list_model_get_n_items(G_LIST_MODEL(store));
    std::vector<std::string> have;
    for (guint i = 0; i < count; ++i) {
        auto* item = g_list_model_get_item(G_LIST_MODEL(store), i);
        have.push_back(IdOf(item));
        g_object_unref(item);
    }
    size_t start = 0, same = 0;
    while (start < have.size() && start < rows.size() && have[start] == rows[start].id)
        ++start;
    while (same + start < have.size() && same + start < rows.size() && have[have.size() - 1 - same] == rows[rows.size() - 1 - same].id)
        ++same;
    std::vector<gpointer> made;
    for (size_t i = start; i + same < rows.size(); ++i)
        made.push_back(NewPin(rows[i]));
    if (made.empty() && start + same == have.size())
        return false;
    g_list_store_splice(store, guint(start), guint(have.size() - same - start), made.data(), guint(made.size()));
    for (auto* pin : made)
        g_object_unref(pin);
    return true;
}

} // namespace

// ---------------------------------------------------------------- the models

void BrowserWindow::installPins()
{
    if (fPinItems || !fModel->pinsOn())
        return;
    Style();
    fPinItems = g_list_store_new(summit_pin_get_type());
    fFavoriteItems = g_list_store_new(summit_pin_get_type());
    // (The window keeps them, as the filters.)
    g_object_set_data_full(G_OBJECT(fWindow), "summit-pin-items", fPinItems, g_object_unref);
    g_object_set_data_full(G_OBJECT(fWindow), "summit-favorite-items", fFavoriteItems, g_object_unref);
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
        return self->pinKey(key, state);
    }), this);
    gtk_widget_add_controller(fTabList, keys);
    // The arrow keys go on through the tabs too, which they select: the page
    // does not take the keyboard for it.
    auto* moves = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(moves, GTK_PHASE_CAPTURE);
    g_signal_connect(moves, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, BrowserWindow* self) -> gboolean {
        for (const guint move : { GDK_KEY_Up, GDK_KEY_Down, GDK_KEY_Home, GDK_KEY_End, GDK_KEY_Page_Up, GDK_KEY_Page_Down })
            self->fKeepFocus |= key == move;
        if (self->fKeepFocus && !self->fKeepSoon)
            self->fKeepSoon = g_idle_add(+[](gpointer data) -> gboolean {
                auto* self = static_cast<BrowserWindow*>(data);
                self->fKeepFocus = false;
                self->fKeepSoon = 0;
                return G_SOURCE_REMOVE;
            }, self);
        return FALSE;
    }), this);
    gtk_widget_add_controller(fTabList, moves);
    g_signal_connect(fTabList, "activate", G_CALLBACK(+[](GtkListView* list, guint position, BrowserWindow* self) {
        auto* item = g_list_model_get_item(G_LIST_MODEL(gtk_list_view_get_model(list)), position);
        if (const char* id = IdOf(item))
            if (const auto found = self->fPinWidgets.find(id); found != self->fPinWidgets.end())
                self->openPin(found->second);
        g_object_unref(item);
    }), this);
    // A line above the tabs.
    auto* headers = gtk_signal_list_item_factory_new();
    g_signal_connect(headers, "bind", G_CALLBACK(+[](GtkListItemFactory*, GtkListHeader* header, gpointer) {
        gtk_list_header_set_child(header, gtk_list_header_get_start(header) ? gtk_separator_new(GTK_ORIENTATION_HORIZONTAL) : nullptr);
    }), nullptr);
    gtk_list_view_set_header_factory(GTK_LIST_VIEW(fTabList), headers);
    g_object_unref(headers);
    for (auto* list : { fTabList, fPinnedGrid })
        acceptPinDrops(list);
}

// The pins above the tabs, as one list: the keyboard goes from one to the other.
GListModel* BrowserWindow::sidebarModel(GListModel* tabs)
{
    installPins();
    if (!fPinItems)
        return tabs;
    auto* parts = g_list_store_new(G_TYPE_LIST_MODEL);
    g_list_store_append(parts, fPinItems);
    g_list_store_append(parts, tabs);
    g_object_unref(tabs);
    return G_LIST_MODEL(gtk_flatten_list_model_new(G_LIST_MODEL(parts)));
}

void BrowserWindow::pinsChanged()
{
    if (!fModel || !fPinItems || !fTabSelection)
        return;
    fPinRows = fModel->pinRows();
    fFavorites = fModel->favorites();
    // The row that has the keyboard.
    auto* focus = gtk_root_get_focus(GTK_ROOT(fWindow));
    while (focus && gtk_widget_get_parent(focus) != fTabList)
        focus = gtk_widget_get_parent(focus);
    auto* row = focus ? gtk_widget_get_first_child(focus) : nullptr;
    const char* pin = row ? PinOf(row) : nullptr;
    const std::string focused = pin ? pin : "";
    if (Sync(fPinItems, fPinRows))
        keepPinsPlace(focused);
    Sync(fFavoriteItems, fFavorites);
    gtk_widget_set_visible(fPinnedGrid, !fFavorites.empty());
    gtk_widget_set_visible(fSidebarDivider, fPinRows.empty());
    for (auto& [id, widget] : fPinWidgets)
        fillPin(widget);
    syncTabSelection();
}

// GTK gives the keyboard of a row that goes to the next one, and scrolls there:
// a pin that moved has it at its new place, and the sidebar stays.
void BrowserWindow::keepPinsPlace(const std::string& focused)
{
    auto* viewport = GTK_VIEWPORT(gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(fTabSections)));
    gtk_viewport_set_scroll_to_focus(viewport, FALSE);
    if (!focused.empty())
        fFocusPin = focused;
    if (std::exchange(fPlaceFrames, 2)) // the rows are laid out by then
        return;
    gtk_widget_add_tick_callback(fTabSections, +[](GtkWidget* sections, GdkFrameClock*, gpointer data) -> gboolean {
        auto* self = static_cast<BrowserWindow*>(data);
        if (--self->fPlaceFrames > 0)
            return G_SOURCE_CONTINUE;
        gtk_viewport_set_scroll_to_focus(GTK_VIEWPORT(gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(sections))), TRUE);
        const auto found = self->fPinWidgets.find(std::exchange(self->fFocusPin, {}));
        auto* focus = gtk_root_get_focus(GTK_ROOT(self->fWindow));
        if (found != self->fPinWidgets.end() && (!focus || gtk_widget_is_ancestor(focus, self->fTabList)))
            if (auto* item = gtk_widget_get_parent(found->second); item && gtk_widget_get_parent(item) == self->fTabList)
                gtk_widget_grab_focus(item);
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// A pin's tab looks different.
void BrowserWindow::updatePin(const Tab& tab)
{
    // (Its row may be from before the pin had this tab.)
    if (fPinItems && tab.pinned())
        if (auto* widget = pinWidgetOf(tab))
            fillPin(widget);
}

// The tile of the tab on show, or of the folder it is in.
void BrowserWindow::markFavorite(GtkWidget* tile, const Window::PinRow& row)
{
    const auto* tab = selectedTab();
    Class(tile, "summit-selected", row.folder ? fModel->folderHasSelected(row.id) : tab && tab->pinned() && tab->pinID() == row.id);
}

void BrowserWindow::markPins()
{
    if (!fPinItems)
        return;
    for (const auto& row : fFavorites)
        if (const auto found = fPinWidgets.find(row.id); found != fPinWidgets.end())
            markFavorite(found->second, row);
    const auto* tab = selectedTab();
    for (const auto& row : fPinRows)
        if (const auto found = fPinWidgets.find(row.id); found != fPinWidgets.end())
            MarkRow(found->second, tab && !row.folder && fModel->tabOfPin(row.id) == tab);
}

void BrowserWindow::pinIconChanged(const std::string& url)
{
    for (const auto* rows : { &fPinRows, &fFavorites })
        for (const auto& row : *rows)
            if (!row.tab && !row.folder && row.url == url)
                if (const auto found = fPinWidgets.find(row.id); found != fPinWidgets.end())
                    fillPin(found->second);
}

// A pinned tab goes: its row stays, without it.
void BrowserWindow::updatePinsSoon()
{
    if (!fPinItems || fPinsSoon)
        return;
    fPinsSoon = g_idle_add_full(G_PRIORITY_HIGH_IDLE, +[](gpointer data) -> gboolean {
        auto* self = static_cast<BrowserWindow*>(data);
        self->fPinsSoon = 0;
        self->pinsChanged();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void BrowserWindow::endPins()
{
    if (const guint source = std::exchange(fPinsSoon, 0))
        g_source_remove(source);
    for (guint* timer : { &fPinHover, &fPinScroll, &fKeepSoon, &fSpaceHover })
        if (const guint source = std::exchange(*timer, 0))
            g_source_remove(source);
    while (!fPinWidgets.empty())
        forgetPin(fPinWidgets.begin()->second);
    fPinItems = fFavoriteItems = nullptr;
}

// ---------------------------------------------------------------- a row, a tile

// tile: a favorite's.
GtkWidget* BrowserWindow::pinWidget(const std::string& id, bool tile)
{
    auto* widget = tile ? gtk_button_new() : gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    auto* icon = gtk_image_new();
    auto* unread = gtk_label_new(nullptr);
    auto* indicator = gtk_button_new();
    auto* sign = gtk_image_new();
    gtk_button_set_child(GTK_BUTTON(indicator), sign);
    gtk_widget_add_css_class(indicator, "flat");
    gtk_widget_add_css_class(indicator, "circular");
    gtk_widget_add_css_class(unread, "summit-unread-badge");
    gtk_widget_set_can_target(unread, FALSE);
    const auto part = [&](const char* name, GtkWidget* child) { g_object_set_data(G_OBJECT(widget), name, child); };
    // It is on another page than its pin's (#1357).
    auto* left = gtk_image_new_from_icon_name("edit-undo-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(left), 11);
    gtk_widget_add_css_class(left, "dim-label");
    gtk_accessible_update_state(GTK_ACCESSIBLE(left), GTK_ACCESSIBLE_STATE_HIDDEN, TRUE, -1); // the row says it
    part("left", left);
    part("icon", icon);
    part("unread", unread);
    part("indicator", indicator);
    part("sign", sign);
    if (tile) {
        gtk_widget_add_css_class(widget, "flat");
        gtk_widget_add_css_class(widget, "summit-pinned-tile");
        gtk_widget_add_css_class(indicator, "summit-pinned-badge");
        auto* overlay = gtk_overlay_new();
        gtk_image_set_pixel_size(GTK_IMAGE(icon), 16);
        gtk_widget_set_halign(icon, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
        gtk_overlay_set_child(GTK_OVERLAY(overlay), icon);
        gtk_widget_set_halign(indicator, GTK_ALIGN_END);
        gtk_widget_set_halign(unread, GTK_ALIGN_START);
        for (auto* child : { indicator, unread }) {
            gtk_widget_set_valign(child, GTK_ALIGN_START);
            gtk_overlay_add_overlay(GTK_OVERLAY(overlay), child);
        }
        gtk_widget_set_halign(left, GTK_ALIGN_END);
        gtk_widget_set_valign(left, GTK_ALIGN_END);
        gtk_widget_set_can_target(left, FALSE);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), left);
        gtk_button_set_child(GTK_BUTTON(widget), overlay);
        g_signal_connect(widget, "clicked", G_CALLBACK(+[](GtkWidget* widget, BrowserWindow* self) { self->openPin(widget); }), this);
    } else {
        // As a tree's rows: the arrow of a folder, and its place for a page.
        auto* arrow = gtk_image_new();
        auto* title = gtk_label_new(nullptr);
        auto* close = gtk_button_new_from_icon_name("window-close-symbolic");
        gtk_label_set_xalign(GTK_LABEL(title), 0);
        gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(title, TRUE);
        gtk_widget_set_valign(unread, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(close, "flat");
        gtk_widget_add_css_class(close, "circular");
        gtk_widget_set_tooltip_text(close, "Close Tab, Keep Pin");
        part("arrow", arrow);
        part("title", title);
        part("close", close);
        for (auto* child : { arrow, icon, left, title, unread, indicator, close })
            gtk_box_append(GTK_BOX(widget), child);
        g_signal_connect(close, "clicked", G_CALLBACK(+[](GtkWidget* button, BrowserWindow* self) {
            self->closePin(PinOf(gtk_widget_get_parent(button)));
        }), this);
        auto* motion = gtk_event_controller_motion_new();
        g_object_set_data(G_OBJECT(widget), "motion", motion);
        g_signal_connect_swapped(motion, "notify::contains-pointer", G_CALLBACK(ShowClose), widget);
        gtk_widget_add_controller(widget, motion);
    }
    g_signal_connect(indicator, "clicked", G_CALLBACK(+[](GtkWidget*, GtkWidget* widget) {
        auto* self = static_cast<BrowserWindow*>(g_object_get_data(G_OBJECT(widget), "summit-window"));
        if (Tab* tab = self->fModel->tabOfPin(PinOf(widget)); tab && (tab->muted() || tab->playingAudio()))
            browser().setMuted(*tab, !tab->muted());
    }), widget);
    g_object_set_data(G_OBJECT(widget), "summit-window", this);
    g_object_set_data_full(G_OBJECT(widget), "summit-pin", g_strdup(id.c_str()), g_free);
    g_object_set_data(G_OBJECT(widget), "summit-tile", GINT_TO_POINTER(tile));
    const auto* row = pinRowOf(id);
    attachPinControls(widget, row && row->folder);
    fPinWidgets[id] = widget;
    g_signal_connect(widget, "destroy", G_CALLBACK(+[](GtkWidget* widget, BrowserWindow* self) { self->forgetPin(widget); }), this);
    fillPin(widget);
    return widget;
}

// The list's row for a pin; false: the item is a tab.
bool BrowserWindow::bindPin(GtkListItem* item)
{
    const char* id = IdOf(gtk_list_item_get_item(item));
    if (!id)
        return false;
    // The keyboard passes it, and the tab that is shown stays: Enter or a
    // click opens it.
    gtk_list_item_set_selectable(item, FALSE);
    auto* widget = pinWidget(id, false);
    gtk_list_item_set_child(item, widget);
    fillPin(widget); // with the row's own part, which it has now
    return true;
}

void BrowserWindow::unbindPin(GtkListItem* item)
{
    auto* widget = gtk_list_item_get_child(item);
    const char* id = widget ? PinOf(widget) : nullptr;
    if (!id) {
        gtk_list_item_set_selectable(item, TRUE);
        return;
    }
    forgetPin(widget);
}

void BrowserWindow::forgetPin(GtkWidget* widget)
{
    g_signal_handlers_disconnect_matched(widget, GSignalMatchType(G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_DATA),
        g_signal_lookup("destroy", GTK_TYPE_WIDGET), 0, nullptr, nullptr, this);
    const char* id = PinOf(widget);
    if (const auto found = id ? fPinWidgets.find(id) : fPinWidgets.end(); found != fPinWidgets.end() && found->second == widget)
        fPinWidgets.erase(found);
}

bool BrowserWindow::bindFavorites()
{
    installPins();
    if (!fPinItems)
        return false;
    gtk_flow_box_bind_model(GTK_FLOW_BOX(fPinnedGrid), G_LIST_MODEL(fFavoriteItems), +[](gpointer item, gpointer self) -> GtkWidget* {
        return static_cast<BrowserWindow*>(self)->pinWidget(IdOf(item), true);
    }, this, nullptr);
    return true;
}

// The list selected an item, by a click or the arrow keys.
bool BrowserWindow::selectPin(gpointer item)
{
    const char* id = IdOf(item);
    if (!id)
        return false;
    const std::string pin = id;
    if (const auto* tab = selectedTab(); tab && fModel->tabOfPin(pin) == tab)
        return true;
    fModel->showPin(pin);
    return true;
}

GtkWidget* BrowserWindow::pinWidgetAt(GtkWidget* container, double x, double y) const
{
    auto* widget = fPinItems ? gtk_widget_pick(container, x, y, GTK_PICK_DEFAULT) : nullptr;
    while (widget && widget != container && !PinOf(widget))
        widget = gtk_widget_get_parent(widget);
    return widget && widget != container ? widget : nullptr;
}

Tab* BrowserWindow::pinTabOf(GtkWidget* widget) const
{
    return IsFolder(widget) ? nullptr : fModel->tabOfPin(PinOf(widget));
}

GtkWidget* BrowserWindow::pinWidgetOf(const Tab& tab) const
{
    const auto found = tab.pinID().empty() ? fPinWidgets.end() : fPinWidgets.find(tab.pinID());
    return found == fPinWidgets.end() ? nullptr : found->second;
}

GtkWidget* BrowserWindow::pinOfPage(AdwTabPage* page) const
{
    const Tab* tab = fPinItems && page && adw_tab_page_get_pinned(page) ? tabForPage(page) : nullptr;
    for (const auto& row : fPinRows)
        if (tab && row.id == tab->pinID())
            if (const auto found = fPinWidgets.find(row.id); found != fPinWidgets.end())
                return found->second;
    return nullptr;
}

bool BrowserWindow::isPinOfPage(gpointer item, AdwTabPage* page) const
{
    const char* id = IdOf(item);
    if (!id || !adw_tab_page_get_pinned(page))
        return false;
    const Tab* tab = fModel->tabOfPin(id);
    return tab && tab == tabForPage(page);
}

const Window::PinRow* BrowserWindow::pinRowOf(const std::string& id) const
{
    for (const auto* rows : { &fPinRows, &fFavorites })
        for (const auto& row : *rows)
            if (row.id == id)
                return &row;
    return nullptr;
}

void BrowserWindow::fillPin(GtkWidget* widget)
{
    const std::string id = PinOf(widget);
    const auto* row = pinRowOf(id);
    if (!row)
        return;
    const bool tile = g_object_get_data(G_OBJECT(widget), "summit-tile"), narrow = sidebarCollapsed();
    // (row->tab may be gone by now.)
    const Tab* tab = row->folder ? nullptr : fModel->tabOfPin(id);
    const bool shown = tab && tab == selectedTab(), asleep = !row->folder && !shown && (!tab || tab->unloaded());
    const std::string title = tab ? tab->displayTitle() : row->title;
    auto* icon = GTK_IMAGE(Part(widget, "icon"));

    // The icon: a folder's own or the desktop's symbol, a page's own.
    for (const auto& color : summit::desktop::kTabGroupColors)
        Class(GTK_WIDGET(icon), (std::string("summit-pin-") + color.name).c_str(), row->folder && row->icon.empty() && row->color == color.name);
    GdkTexture* texture = nullptr;
    const int unread = tab ? tab->unread().count : 0;
    if (row->folder) {
        if (!row->icon.empty())
            texture = IconTexture(DrawTabIcon(row->icon));
        else
            gtk_image_set_from_icon_name(icon, "folder-symbolic");
    } else {
        if (tab)
            texture = TabIconTexture(tab->icon(), asleep, false);
        else if (const auto site = browser().siteIcon(row->url))
            texture = TabIconTexture(*site, true, false);
        if (!texture)
            gtk_image_set_from_gicon(icon, adw_tab_view_get_default_icon(ADW_TAB_VIEW(fTabView)));
    }
    gtk_widget_set_opacity(GTK_WIDGET(icon), asleep && !texture ? 0.6 : 1);
    if (texture) {
        gtk_image_set_from_paintable(icon, GDK_PAINTABLE(texture));
        g_object_unref(texture);
    }

    const std::string badge = summit::UnreadBadgeText(unread);
    auto* count = Part(widget, "unread");
    gtk_label_set_text(GTK_LABEL(count), badge.c_str());
    gtk_widget_set_visible(count, (unread || row->unread) && !(narrow && !tile));
    Class(count, "summit-unread-dot", badge.empty());

    // Its sound, container or highlight, as its page has it.
    auto* page = tab ? pageForTab(*tab) : nullptr;
    auto* sign = page ? adw_tab_page_get_indicator_icon(page) : nullptr;
    auto* indicator = Part(widget, "indicator");
    gtk_widget_set_visible(indicator, sign != nullptr && !(narrow && !tile));
    if (sign) {
        gtk_image_set_from_gicon(GTK_IMAGE(Part(widget, "sign")), sign);
        gtk_widget_set_tooltip_text(indicator, adw_tab_page_get_indicator_tooltip(page));
        gtk_widget_set_can_target(indicator, adw_tab_page_get_indicator_activatable(page));
    }

    const bool left = tab && tab->leftPin();
    gtk_widget_set_visible(Part(widget, "left"), left && !(narrow && !tile));
    const char* back = left && !tile ? "Back to Pinned Page" : nullptr;
    for (const char* part : { "icon", "left" })
        gtk_widget_set_tooltip_text(Part(widget, part), back);
    std::string says = row->folder ? row->says : title;
    if (left)
        says += ", not on its pinned page";
    if (!row->folder && !tab)
        says += ", not loaded";
    if (unread > 0)
        says += ", " + std::to_string(unread) + " unread";
    gtk_widget_set_tooltip_text(widget, row->folder ? row->says.c_str() : title.c_str());
    if (tile) {
        markFavorite(widget, *row);
        gtk_accessible_update_property(GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE_PROPERTY_LABEL, says.c_str(), -1);
        return;
    }
    auto* arrow = Part(widget, "arrow");
    // A page's icon is below a folder's, where there are folders.
    const bool folders = std::any_of(fPinRows.begin(), fPinRows.end(), [](const auto& each) { return each.folder; });
    gtk_widget_set_visible(arrow, !narrow && folders);
    if (row->folder)
        gtk_image_set_from_icon_name(GTK_IMAGE(arrow), row->closed ? "pan-end-symbolic" : "pan-down-symbolic");
    else
        gtk_image_clear(GTK_IMAGE(arrow));
    gtk_image_set_pixel_size(GTK_IMAGE(arrow), 16);
    gtk_widget_set_margin_start(widget, narrow ? 0 : row->depth * kIndent);
    gtk_widget_set_hexpand(GTK_WIDGET(icon), narrow);
    auto* label = Part(widget, "title");
    gtk_label_set_text(GTK_LABEL(label), title.c_str());
    gtk_widget_set_visible(label, !narrow && !g_object_get_data(G_OBJECT(label), "summit-editing"));
    Class(label, "dim-label", asleep);
    gtk_widget_set_visible(Part(widget, "close"), !narrow && tab && !tab->unloaded());
    MarkRow(widget, shown);
    if (auto* item = gtk_widget_get_parent(widget)) {
        gtk_accessible_update_property(GTK_ACCESSIBLE(item), GTK_ACCESSIBLE_PROPERTY_LABEL, says.c_str(), -1);
        gtk_accessible_update_property(GTK_ACCESSIBLE(item), GTK_ACCESSIBLE_PROPERTY_LEVEL, row->depth + 1, -1);
        if (row->folder)
            gtk_accessible_update_state(GTK_ACCESSIBLE(item), GTK_ACCESSIBLE_STATE_EXPANDED, !row->closed, -1);
    }
}

// ---------------------------------------------------------------- using one

void BrowserWindow::showPinFolder(const std::string& id)
{
    fFocusPin = id;
    keepPinsPlace(id);
    gtk_viewport_set_scroll_to_focus(GTK_VIEWPORT(gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(fTabSections))), TRUE);
}

void BrowserWindow::openPin(GtkWidget* widget)
{
    const std::string id = PinOf(widget);
    const auto* row = pinRowOf(id);
    if (!row)
        return;
    if (!row->folder)
        fModel->showPin(id);
    else if (g_object_get_data(G_OBJECT(widget), "summit-tile"))
        showPinPanel(widget, id);
    else
        fModel->togglePinFolder(id);
}

// In its row, or for a tile or the narrow sidebar in a dialog.
// After the click, which gives its row or the page the keyboard.
void BrowserWindow::renamePinSoon(const std::string& id)
{
    struct Ask {
        uint64_t window;
        std::string pin;
    };
    auto* ask = new Ask;
    ask->window = fModel->id();
    ask->pin = id;
    g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE, 50, +[](gpointer data) -> gboolean {
        auto* ask = static_cast<Ask*>(data);
        if (auto* self = BrowserWindow::fromWindowId(ask->window))
            if (const auto found = self->fPinWidgets.find(ask->pin); found != self->fPinWidgets.end())
                self->renamePin(found->second);
        return G_SOURCE_REMOVE;
    }, ask, +[](gpointer data) { delete static_cast<Ask*>(data); });
}

void BrowserWindow::renamePin(GtkWidget* widget)
{
    const std::string id = PinOf(widget);
    const auto names = fModel->pinNames(id);
    if (!names)
        return;
    const char* says = names->folder ? "Folder name" : "Pin name";
    const auto done = [id](BrowserWindow& self, const std::string& name) { self.fModel->renamePin(id, name); };
    if (g_object_get_data(G_OBJECT(widget), "summit-tile") || sidebarCollapsed())
        askText(names->folder ? "Name Folder" : "Rename Pin", names->folder ? "" : "Leave it empty for the page's title.", says, names->shown, false, done);
    else
        editName(Part(widget, "title"), names->shown, names->own, says, done);
}

// As a click on a pinned tab's close button: by Preferences it unloads or closes.
void BrowserWindow::closePin(const std::string& id)
{
    if (Tab* tab = fModel->tabOfPin(id); tab && !tab->unloaded())
        fModel->closeByUser(*tab);
    else
        notice("This pinned tab is not open.");
}

void BrowserWindow::showPinMenu(GtkWidget* widget, double x, double y)
{
    const std::string id = PinOf(widget);
    const auto* row = pinRowOf(id);
    if (!row)
        return;
    closeGroupPanel();
    if (row->folder) {
        fPinCommands.clear();
        auto* menu = g_menu_new();
        fillPinItems(menu, fModel->pinFolderMenu(id));
        PopUpMenu(widget, menu, x, y);
        return;
    }
    // Its menu is a tab's.
    if (Tab* tab = fModel->usePin(id))
        if (auto* page = pageForTab(*tab))
            PopUpTabMenu(widget, viewOfPage(page), page, x, y);
}

void BrowserWindow::fillPinItems(GMenu* menu, const std::vector<Window::PinMenuItem>& items)
{
    auto* section = g_menu_new();
    const auto finish = [&] {
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(section));
        g_object_unref(section);
    };
    for (const auto& item : items) {
        if (item.separator) {
            finish();
            section = g_menu_new();
            continue;
        }
        const std::string label = Escaped((item.checked ? "● " : "") + item.label);
        if (!item.items.empty()) {
            auto* sub = g_menu_new();
            fillPinItems(sub, item.items);
            g_menu_append_submenu(section, label.c_str(), G_MENU_MODEL(sub));
            g_object_unref(sub);
            continue;
        }
        auto* entry = g_menu_item_new(label.c_str(), nullptr);
        // One that cannot be chosen has an action that is not there.
        g_menu_item_set_action_and_target_value(entry, item.enabled ? "win.pin-do" : "win.pin-no", g_variant_new_string(std::to_string(fPinCommands.size()).c_str()));
        g_menu_append_item(section, entry);
        g_object_unref(entry);
        fPinCommands.push_back(item);
    }
    finish();
}

void BrowserWindow::runPinItem(size_t index)
{
    if (index >= fPinCommands.size())
        return;
    const auto item = fPinCommands[index];
    if (item.ask == Window::PinMenuItem::Ask::Nothing) {
        fModel->pinCommand(item.command);
        return;
    }
    const bool icon = item.ask == Window::PinMenuItem::Ask::Icon, rename = item.command.what == Window::PinCommand::Do::Name;
    askText(icon ? "Change Folder Icon" : rename ? "Name Folder" : "New Folder", icon ? "An emoji, or one or two letters." : "",
        icon ? "Folder icon" : "Folder name", icon || rename ? item.value : "Folder", icon, [item](BrowserWindow& self, const std::string& text) {
            auto command = item.command;
            command.text = text;
            self.fModel->pinCommand(command);
        });
}

void BrowserWindow::askText(const std::string& title, const std::string& about, const std::string& label, const std::string& value, bool icon,
    std::function<void(BrowserWindow&, const std::string&)> done)
{
    auto* dialog = adw_alert_dialog_new(title.c_str(), about.empty() ? nullptr : about.c_str());
    auto* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), value.c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), label.c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(), -1);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), icon ? IconChoice(entry) : entry);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", nullptr);
    if (icon && !value.empty())
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "none", "_Folder Symbol", nullptr);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "save", icon ? "C_hange" : "_Save", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    using Done = std::function<void(BrowserWindow&, const std::string&)>;
    g_object_set_data_full(G_OBJECT(dialog), "summit-done", new Done(std::move(done)), +[](gpointer data) { delete static_cast<Done*>(data); });
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (!g_strcmp0(response, "cancel") || !self->fModel)
            return;
        const std::string typed = g_strcmp0(response, "save") ? "" : gtk_editable_get_text(GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), "summit-entry")));
        (*static_cast<Done*>(g_object_get_data(G_OBJECT(dialog), "summit-done")))(*self, typed);
    }), this);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), entry);
}

// What a folder among the favorites holds, also in the folders in it.
void BrowserWindow::showPinPanel(GtkWidget* anchor, const std::string& folder)
{
    std::vector<PanelLine> lines;
    std::vector<GObject*> icons;
    for (const auto& row : fModel->pinsInFolder(folder)) {
        PanelLine line { .pin = row.id, .text = row.title, .url = row.tab ? row.tab->url() : row.url, .shown = row.tab && row.tab == selectedTab() };
        if (row.parent != folder)
            line.detail = fModel->pinFolderTitle(row.parent);
        const auto site = row.tab ? nullptr : browser().siteIcon(row.url);
        if (auto* texture = row.tab ? IconTexture(row.tab->icon()) : site ? IconTexture(*site) : nullptr) {
            line.icon = G_ICON(texture);
            icons.push_back(G_OBJECT(texture));
        }
        lines.push_back(std::move(line));
    }
    showPanel(anchor, 0, fModel->pinFolderTitle(folder), lines, true, true);
    for (auto* icon : icons)
        g_object_unref(icon);
}

// The keyboard on a pin's row: a tree's keys, and the menu's.
bool BrowserWindow::pinKey(guint key, GdkModifierType state)
{
    auto* focus = gtk_window_get_focus(GTK_WINDOW(fWindow));
    while (focus && gtk_widget_get_parent(focus) != fTabList)
        focus = gtk_widget_get_parent(focus);
    auto* widget = focus ? gtk_widget_get_first_child(focus) : nullptr;
    const std::string id = widget && PinOf(widget) ? PinOf(widget) : "";
    const auto place = std::find_if(fPinRows.begin(), fPinRows.end(), [&](const auto& row) { return row.id == id; });
    if (place == fPinRows.end())
        return false;
    if (key == GDK_KEY_Menu || (key == GDK_KEY_F10 && (state & GDK_SHIFT_MASK))) {
        showPinMenu(widget, 24, gtk_widget_get_height(widget));
        return true;
    }
    if (state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_SHIFT_MASK))
        return false;
    const auto go = [&](const std::string& to) {
        const auto found = std::find_if(fPinRows.begin(), fPinRows.end(), [&](const auto& row) { return row.id == to; });
        if (found != fPinRows.end())
            gtk_list_view_scroll_to(GTK_LIST_VIEW(fTabList), guint(found - fPinRows.begin()), GTK_LIST_SCROLL_FOCUS, nullptr);
    };
    const bool forward = gtk_widget_get_direction(fTabList) != GTK_TEXT_DIR_RTL;
    if (key == (forward ? GDK_KEY_Right : GDK_KEY_Left) || key == GDK_KEY_plus || key == GDK_KEY_KP_Add) {
        if (!place->folder)
            return false;
        if (place->closed)
            fModel->togglePinFolder(id);
        else if (std::next(place) != fPinRows.end() && std::next(place)->parent == id)
            go(std::next(place)->id);
        return true;
    }
    if (key == (forward ? GDK_KEY_Left : GDK_KEY_Right) || key == GDK_KEY_minus || key == GDK_KEY_KP_Subtract) {
        if (place->folder && !place->closed)
            fModel->togglePinFolder(id);
        else if (!place->parent.empty())
            go(std::string(place->parent));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- the pointer

void BrowserWindow::attachPinControls(GtkWidget* widget, bool folder)
{
    auto* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 0);
    g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int presses, double x, double y, BrowserWindow* self) {
        auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        const auto button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
        // A double click on its name edits that. The list does not get it: its
        // "activate" would open the pin again.
        graphene_rect_t name;
        auto* title = Part(widget, "title");
        if (button == GDK_BUTTON_PRIMARY && presses == 2 && title && gtk_widget_get_visible(title) && gtk_widget_compute_bounds(title, widget, &name)
            && x >= name.origin.x && x < name.origin.x + name.size.width) {
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
            const std::string id = PinOf(widget);
            // The first click opened or closed the folder.
            if (IsFolder(widget))
                self->fModel->togglePinFolder(id);
            self->renamePinSoon(id);
            return;
        }
        if (button == GDK_BUTTON_MIDDLE && !IsFolder(widget))
            self->closePin(PinOf(widget));
        if (button != GDK_BUTTON_SECONDARY)
            return;
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        self->showPinMenu(widget, x, y);
    }), this);
    g_signal_connect(click, "released", G_CALLBACK(+[](GtkGestureClick* gesture, int presses, double x, double y, BrowserWindow* self) {
        // (A folder's row opens and closes with a click anywhere on it.)
        auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        if (gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture)) != GDK_BUTTON_PRIMARY
            || g_object_get_data(G_OBJECT(widget), "summit-tile") || !gtk_widget_contains(widget, x, y) || presses > 1)
            return;
        // On the icon of a pin that is on another page: back to its own.
        const auto on = [&](const char* part) {
            graphene_rect_t at;
            auto* child = Part(widget, part);
            return gtk_widget_get_visible(child) && gtk_widget_compute_bounds(child, widget, &at) && x >= at.origin.x - 2
                && x < at.origin.x + at.size.width + 2;
        };
        if (Tab* tab = self->fModel->tabOfPin(PinOf(widget)); tab && tab->leftPin() && (on("icon") || on("left"))) {
            self->fModel->backToPin(*tab);
            return;
        }
        self->openPin(widget);
    }), this);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(click));
    g_object_set_data(G_OBJECT(widget), "summit-pin-folder", GINT_TO_POINTER(folder));

    auto* drag = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag, GDK_ACTION_MOVE);
    auto* pin = SUMMIT_PIN(g_object_new(summit_pin_get_type(), nullptr));
    pin->id = g_strdup(PinOf(widget));
    auto* content = gdk_content_provider_new_typed(summit_pin_get_type(), pin);
    g_object_unref(pin);
    gtk_drag_source_set_content(drag, content);
    g_object_unref(content);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkDragSource* source, GdkDrag*, BrowserWindow* self) {
        auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
        gDragged.pin = PinOf(widget);
        gDragged.tab = 0;
        self->closeGroupPanel();
        auto* picture = gtk_widget_paintable_new(widget);
        gtk_drag_source_set_icon(source, picture, 12, gtk_widget_get_height(widget) / 2);
        g_object_unref(picture);
    }), this);
    g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkDragSource*, GdkDrag*, gboolean, gpointer) { gDragged = {}; }), nullptr);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));
    if (g_object_get_data(G_OBJECT(widget), "summit-tile")) {
        auto* keys = gtk_event_controller_key_new();
        g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey* controller, guint key, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
            if (key != GDK_KEY_Menu && !(key == GDK_KEY_F10 && (state & GDK_SHIFT_MASK)))
                return FALSE;
            auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller));
            self->showPinMenu(widget, 8, gtk_widget_get_height(widget));
            return TRUE;
        }), this);
        gtk_widget_add_controller(widget, keys);
    }
}

void BrowserWindow::tabDragged(uint64_t tab)
{
    gDragged = { "", tab };
}

// ---------------------------------------------------------------- drops

GType BrowserWindow::pinDragType()
{
    return summit_pin_get_type();
}

Tab* BrowserWindow::draggedPinTab()
{
    return gDragged.pin.empty() || !fModel->pinsOn() ? nullptr : fModel->usePin(gDragged.pin);
}

// A space's mark: what is dropped on it goes there, and resting on it shows
// that space (#1360).
void BrowserWindow::acceptSpaceDrops(GtkWidget* mark)
{
    auto* drop = gtk_drop_target_new(G_TYPE_INVALID, GDK_ACTION_MOVE);
    GType types[] = { summit_pin_get_type(), ADW_TYPE_TAB_PAGE };
    gtk_drop_target_set_gtypes(drop, types, 2);
    static const auto space = +[](gpointer target) {
        return std::string(static_cast<const char*>(g_object_get_data(G_OBJECT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target))), "summit-space")) + 1);
    };
    const auto motion = +[](GtkDropTarget* target, double, double, BrowserWindow* self) -> GdkDragAction {
        const std::string id = space(target);
        self->hoverSpace(id);
        return self->fModel->dropsOnSpace(gDragged.pin, self->fModel->find(gDragged.tab), id) ? GDK_ACTION_MOVE : static_cast<GdkDragAction>(0);
    };
    g_signal_connect(drop, "enter", G_CALLBACK(motion), this);
    g_signal_connect(drop, "motion", G_CALLBACK(motion), this);
    g_signal_connect(drop, "leave", G_CALLBACK(+[](GtkDropTarget*, BrowserWindow* self) { self->hoverSpace({}); }), this);
    g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget* target, const GValue*, double, double, BrowserWindow* self) -> gboolean {
        self->hoverSpace({});
        struct Drop {
            uint64_t window;
            uint64_t tab;
            std::string pin;
            std::string space;
        };
        auto* dropped = new Drop;
        dropped->window = self->fModel->id();
        dropped->tab = gDragged.tab;
        dropped->pin = gDragged.pin;
        dropped->space = space(target);
        // When the drag is over: the marks and the rows are made again.
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Drop> drop(static_cast<Drop*>(data));
            if (auto* self = BrowserWindow::fromWindowId(drop->window))
                self->fModel->dropOnSpace(drop->pin, self->fModel->find(drop->tab), drop->space);
        }, dropped);
        return TRUE;
    }), this);
    gtk_widget_add_controller(mark, GTK_EVENT_CONTROLLER(drop));
}

void BrowserWindow::hoverSpace(const std::string& id)
{
    if (id == fHoveredSpace && !id.empty())
        return;
    fHoveredSpace = id;
    if (const guint source = std::exchange(fSpaceHover, 0))
        g_source_remove(source);
    if (!id.empty() && id != fModel->activeSpace().id)
        fSpaceHover = g_timeout_add(Window::kShowSpace, +[](gpointer data) -> gboolean {
            auto* self = static_cast<BrowserWindow*>(data);
            self->fSpaceHover = 0;
            // (No question for a password in the middle of a drag.)
            if (Browser::shared().mayShowSpace(self->fHoveredSpace))
                self->fModel->selectSpace(std::string(self->fHoveredSpace));
            return G_SOURCE_REMOVE;
        }, this);
}

void BrowserWindow::acceptPinDrops(GtkWidget* list)
{
    auto* drop = gtk_drop_target_new(G_TYPE_INVALID, GDK_ACTION_MOVE);
    GType types[] = { summit_pin_get_type(), ADW_TYPE_TAB_PAGE };
    gtk_drop_target_set_gtypes(drop, types, 2);
    const auto motion = +[](GtkDropTarget* target, double x, double y, BrowserWindow* self) -> GdkDragAction {
        auto* list = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
        self->scrollForDrag(list, x, y);
        GtkWidget* marked = nullptr;
        const char* mark = nullptr;
        const auto command = self->pinDropAt(list, x, y, &marked, &mark);
        self->markPinDrop(marked, mark);
        return command ? GDK_ACTION_MOVE : static_cast<GdkDragAction>(0);
    };
    g_signal_connect(drop, "enter", G_CALLBACK(motion), this);
    g_signal_connect(drop, "motion", G_CALLBACK(motion), this);
    g_signal_connect(drop, "leave", G_CALLBACK(+[](GtkDropTarget*, BrowserWindow* self) {
        self->markPinDrop(nullptr, nullptr);
        if (const guint source = std::exchange(self->fPinScroll, 0))
            g_source_remove(source);
    }), this);
    g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget* target, const GValue*, double x, double y, BrowserWindow* self) -> gboolean {
        const auto command = self->pinDropAt(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target)), x, y, nullptr, nullptr);
        self->markPinDrop(nullptr, nullptr);
        if (!command)
            return FALSE;
        // When the drag is over: the rows it goes through may be made again.
        struct Drop {
            uint64_t window;
            Window::PinCommand command;
        };
        auto* dropped = new Drop;
        dropped->window = self->fModel->id();
        dropped->command = *command;
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Drop> drop(static_cast<Drop*>(data));
            if (auto* self = BrowserWindow::fromWindowId(drop->window))
                self->fModel->pinCommand(drop->command);
        }, dropped);
        return TRUE;
    }), this);
    gtk_widget_add_controller(list, GTK_EVENT_CONTROLLER(drop));
}

// Where what is dragged would go, and the widget that shows it.
std::optional<Window::PinCommand> BrowserWindow::pinDropAt(GtkWidget* list, double x, double y, GtkWidget** marked, const char** mark)
{
    using Do = Window::PinCommand::Do;
    const bool tiles = list == fPinnedGrid;
    const Tab* tab = gDragged.tab ? fModel->find(gDragged.tab) : nullptr;
    if (gDragged.tab ? !tab || !fModel->mayPin(*tab) : gDragged.pin.empty())
        return std::nullopt;
    // The pointer's row or tile, or the last one above it.
    GtkWidget *over = nullptr, *inside = nullptr;
    graphene_rect_t box;
    for (auto* child = gtk_widget_get_first_child(list); child; child = gtk_widget_get_next_sibling(child)) {
        graphene_rect_t bounds;
        if (!gtk_widget_get_mapped(child) || !g_strcmp0(gtk_widget_get_css_name(child), "header") || !gtk_widget_compute_bounds(child, list, &bounds))
            continue;
        const bool above = tiles ? bounds.origin.y <= y && (bounds.origin.y + bounds.size.height < y || bounds.origin.x <= x) : bounds.origin.y <= y;
        if (over && !above)
            break;
        over = child;
        box = bounds;
    }
    inside = over ? gtk_widget_get_first_child(over) : nullptr;
    if (!inside)
        return std::nullopt;
    const double share = std::clamp(tiles ? (x - box.origin.x) / box.size.width : (y - box.origin.y) / box.size.height, 0.0, 1.0);
    const auto show = [&](GtkWidget* widget, const char* name) {
        if (marked) {
            *marked = widget;
            *mark = name;
        }
    };
    const auto& rows = tiles ? fFavorites : fPinRows;
    const auto widgetOf = [&](size_t row) {
        const auto found = fPinWidgets.find(rows[row].id);
        return found == fPinWidgets.end() ? nullptr : found->second;
    };
    Window::PinCommand command { .what = Do::Place, .pin = gDragged.pin, .tab = gDragged.tab, .space = tiles ? std::string(summit::kFavorites) : fModel->activeSpace().id };
    const char* id = PinOf(inside);
    if (!id) {
        // Between the tabs: a pin that is dropped there is one no more. (Tabs
        // among tabs are the rows' own, see AttachTabControls.)
        auto* part = Part(inside, "summit-tab-part");
        const Tab* at = part ? tabOfWidget(part) : nullptr;
        const auto* dragged = pinRowOf(gDragged.pin);
        if (!at || gDragged.pin.empty() || (dragged && dragged->folder))
            return std::nullopt;
        const auto strip = fModel->stripTabs();
        const auto place = std::find(strip.begin(), strip.end(), at);
        const bool below = share > 0.5;
        const auto next = below && place != strip.end() ? std::next(place) : place;
        command.what = Do::PlaceTab;
        command.beforeTab = next == strip.end() ? 0 : (*next)->id();
        show(part, below ? kMarks[1] : kMarks[0]);
        return command;
    }
    std::vector<summit::PinRowShape> shapes;
    int row = -1, dragged = -1;
    for (size_t i = 0; i < rows.size(); ++i) {
        shapes.push_back({ rows[i].depth, rows[i].folder, rows[i].closed || tiles });
        if (rows[i].id == id)
            row = int(i);
        if (rows[i].id == gDragged.pin)
            dragged = int(i);
    }
    if (row < 0)
        return std::nullopt;
    const auto drop = summit::PinDropAt(shapes, size_t(row), share, dragged);
    if (!drop)
        return std::nullopt;
    command.into = drop->parent < 0 ? std::string() : rows[size_t(drop->parent)].id;
    command.before = drop->before < 0 ? std::string() : rows[size_t(drop->before)].id;
    if (!gDragged.pin.empty() && !fModel->canPlacePin(gDragged.pin, command.space, command.into))
        return std::nullopt;
    if (marked) {
        if (drop->into)
            show(widgetOf(size_t(drop->parent)), kMarks[4]);
        else if (drop->line < rows.size())
            show(widgetOf(drop->line), tiles ? kMarks[2] : kMarks[0]);
        else
            show(widgetOf(rows.size() - 1), tiles ? kMarks[3] : kMarks[1]);
    }
    return command;
}

void BrowserWindow::markPinDrop(GtkWidget* widget, const char* mark)
{
    if (widget == fPinMarked && fPinMark == mark)
        return;
    if (fPinMarked)
        gtk_widget_remove_css_class(fPinMarked, fPinMark);
    if (const guint source = std::exchange(fPinHover, 0))
        g_source_remove(source);
    g_set_weak_pointer(&fPinMarked, widget);
    fPinMark = mark;
    if (!widget)
        return;
    gtk_widget_add_css_class(widget, mark);
    // Resting on a closed folder opens it.
    const auto* row = mark == kMarks[4] && !g_object_get_data(G_OBJECT(widget), "summit-tile") ? pinRowOf(PinOf(widget)) : nullptr;
    if (row && row->closed)
        fPinHover = g_timeout_add(kOpenFolder, +[](gpointer data) -> gboolean {
            auto* self = static_cast<BrowserWindow*>(data);
            self->fPinHover = 0;
            if (self->fPinMarked)
                self->fModel->togglePinFolder(PinOf(self->fPinMarked));
            return G_SOURCE_REMOVE;
        }, this);
}

// Held at the edge of the sidebar, a drag scrolls it.
void BrowserWindow::scrollForDrag(GtkWidget* list, double x, double y)
{
    graphene_point_t point;
    const auto from = GRAPHENE_POINT_INIT(static_cast<float>(x), static_cast<float>(y));
    if (!gtk_widget_compute_point(list, fTabSections, &from, &point))
        return;
    const double height = gtk_widget_get_height(fTabSections);
    fPinScrollStep = point.y < 24 ? -8 : point.y > height - 24 ? 8 : 0;
    fDragPoint = point;
    if (!fPinScrollStep || fPinScroll)
        return;
    fPinScroll = g_timeout_add(16, +[](gpointer data) -> gboolean {
        auto* self = static_cast<BrowserWindow*>(data);
        auto* adjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(self->fTabSections));
        gtk_adjustment_set_value(adjustment, gtk_adjustment_get_value(adjustment) + self->fPinScrollStep);
        if (self->fPinScrollStep) {
            // Another row is under the pointer now.
            graphene_point_t point;
            GtkWidget* marked = nullptr;
            const char* mark = nullptr;
            if (gtk_widget_compute_point(self->fTabSections, self->fTabList, &self->fDragPoint, &point)
                && self->pinDropAt(self->fTabList, point.x, point.y, &marked, &mark))
                self->markPinDrop(marked, mark);
            return G_SOURCE_CONTINUE;
        }
        self->fPinScroll = 0;
        return G_SOURCE_REMOVE;
    }, this);
}

} // namespace summit::gnome
