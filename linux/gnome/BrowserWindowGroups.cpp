// Summit for GNOME: tab groups in the vertical tabs, one inside another, the
// folders of pinned tabs, and the panel that lists what a closed one holds
// (#736). The rules are core/TabGroups.h's, the window's side
// common/TabNesting.cpp. docs/linux.md.
#include "BrowserWindow.h"

#include "core/Suggest.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::gnome {

// The panel of a closed group or of a folder of pinned tabs: its tabs, with a
// filter. One at a time in a window.
struct BrowserWindow::GroupPanel {
    GtkWidget *popover = nullptr, *anchor = nullptr, *filter = nullptr, *list = nullptr;
    int64_t id = 0;
    bool folder = false, hovered = false;
    guint open = 0, leave = 0;
    ~GroupPanel()
    {
        for (guint source : { open, leave })
            if (source)
                g_source_remove(source);
    }
};

namespace {

constexpr int kIndent = 12;
constexpr guint kPanelDelay = 450, kPanelLeave = 300;
constexpr const char* kHeaders = "summit-headers"; // a row's box of headers

std::string Escaped(const std::string& label)
{
    std::string text;
    for (char c : label)
        text += c == '_' ? std::string("__") : std::string(1, c);
    return text;
}

void Append(GMenu* menu, const std::string& label, const char* action, const std::string& target)
{
    GMenuItem* item = g_menu_item_new(Escaped(label).c_str(), nullptr);
    g_menu_item_set_action_and_target_value(item, action, g_variant_new_string(target.c_str()));
    g_menu_append_item(menu, item);
    g_object_unref(item);
}

void Submenu(GMenu* menu, const std::string& label, GMenu* sub)
{
    g_menu_append_submenu(menu, Escaped(label).c_str(), G_MENU_MODEL(sub));
    g_object_unref(sub);
}

std::string TitleOf(const summit::desktop::Window::TabGroup& group) { return group.title.empty() ? "Unnamed group" : group.title; }
std::string TitleOf(const summit::desktop::Window::PinFolder& folder) { return folder.title.empty() ? "Folder" : folder.title; }
std::string CountOf(size_t tabs) { return std::to_string(tabs) + (tabs == 1 ? " tab" : " tabs"); }
std::string TitleOf(const Tab& tab)
{
    const std::string title = tab.displayTitle();
    return title.empty() ? summit::ShortAddress(tab.url()) : title;
}

int64_t IdOf(gpointer object, const char* name = "summit-id")
{
    const auto* text = static_cast<const char*>(g_object_get_data(G_OBJECT(object), name));
    return text ? std::strtoll(text, nullptr, 10) : 0;
}
void SetId(gpointer object, int64_t id, const char* name = "summit-id")
{
    g_object_set_data_full(G_OBJECT(object), name, g_strdup(std::to_string(id).c_str()), g_free);
}

void Style()
{
    static bool styled = false;
    if (styled)
        return;
    styled = true;
    auto* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider,
        "button.summit-group-header { padding: 2px 4px; min-height: 26px; border-radius: 6px; }"
        // The row's own look is the tab's alone, not the headers'.
        ".navigation-sidebar > row.summit-headed, .navigation-sidebar > row.summit-headed:hover,"
        " .navigation-sidebar > row.summit-headed:selected { background: none; }"
        ".navigation-sidebar > row.summit-headed .summit-tab-part { border-radius: 6px; padding: 2px 4px; margin: 0 -4px; }"
        ".navigation-sidebar > row.summit-headed .summit-tab-part:hover { background-color: alpha(currentColor, 0.07); }"
        ".navigation-sidebar > row.summit-headed:selected .summit-tab-part { background-color: alpha(currentColor, 0.1); }"
        ".summit-group-drop { box-shadow: inset 0 0 0 2px @accent_color; }"
        ".summit-group-panel > contents { padding: 6px; }");
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}


} // namespace

// A menu at a place of a widget, gone once closed (after its item has run).
void PopUpMenu(GtkWidget* widget, GMenu* model, double x, double y)
{
    auto* menu = gtk_popover_menu_new_from_model(G_MENU_MODEL(model));
    g_object_unref(model);
    gtk_widget_set_parent(menu, widget);
    const GdkRectangle point { int(x), int(y), 1, 1 };
    gtk_popover_set_pointing_to(GTK_POPOVER(menu), &point);
    g_signal_connect(menu, "closed", G_CALLBACK(+[](GtkWidget* menu, gpointer) {
        g_object_ref(gtk_widget_get_parent(menu));
        g_idle_add_once([](gpointer data) {
            auto* menu = GTK_WIDGET(data);
            auto* parent = gtk_widget_get_parent(menu);
            gtk_widget_unparent(menu);
            g_object_unref(parent);
        }, menu);
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(menu));
}

// ---------------------------------------------------------------- the rows

// A row of the vertical tabs: the headers above the tab, then the tab.
GtkWidget* BrowserWindow::sidebarRow(AdwTabPage* page, GtkWidget* tab)
{
    Style();
    auto* row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    auto* headers = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(tab, "summit-tab-part");
    // The tab fills its row, which is higher than an icon; the list doesn't grow with it.
    gtk_widget_set_vexpand(tab, TRUE);
    gtk_widget_set_vexpand(row, FALSE);
    gtk_box_append(GTK_BOX(row), headers);
    gtk_box_append(GTK_BOX(row), tab);
    g_object_set_data(G_OBJECT(row), kHeaders, headers);
    g_object_set_data(G_OBJECT(row), "summit-tab-part", tab);
    // A group dropped on a tab goes to its place.
    auto* drop = gtk_drop_target_new(G_TYPE_INT64, GDK_ACTION_MOVE);
    g_object_set_data(G_OBJECT(drop), "summit-page", page); // the row's, which has it
    g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget* target, const GValue* value, double, double y, BrowserWindow* self) -> gboolean {
        auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
        Tab* at = self->tabForPage(ADW_TAB_PAGE(g_object_get_data(G_OBJECT(target), "summit-page")));
        const int64_t id = g_value_get_int64(value);
        if (!at || !self->fModel->group(id) || self->fModel->inGroup(*at, id))
            return FALSE;
        // Its place among the tabs that do not move with the group.
        int index = 0;
        for (const auto& other : self->fModel->tabs()) {
            if (other.get() == at)
                break;
            index += !self->fModel->inGroup(*other, id);
        }
        self->fModel->moveGroup(id, index + (y > gtk_widget_get_height(widget) / 2.0));
        return TRUE;
    }), this);
    gtk_widget_add_controller(tab, GTK_EVENT_CONTROLLER(drop));
    return row;
}

GtkWidget* BrowserWindow::groupHeader(int64_t id)
{
    auto* header = gtk_button_new();
    SetId(header, id);
    gtk_widget_add_css_class(header, "flat");
    gtk_widget_add_css_class(header, "summit-group-header");
    auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    auto* arrow = gtk_image_new();
    auto* dot = gtk_image_new();
    auto* title = gtk_label_new(nullptr);
    auto* count = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(title, TRUE);
    gtk_widget_add_css_class(title, "heading");
    gtk_widget_add_css_class(count, "dim-label");
    for (auto* child : { arrow, dot, title, count })
        gtk_box_append(GTK_BOX(box), child);
    gtk_button_set_child(GTK_BUTTON(header), box);
    g_object_set_data(G_OBJECT(header), "arrow", arrow);
    g_object_set_data(G_OBJECT(header), "dot", dot);
    g_object_set_data(G_OBJECT(header), "title", title);
    g_object_set_data(G_OBJECT(header), "count", count);

    g_signal_connect(header, "clicked", G_CALLBACK(+[](GtkWidget* header, BrowserWindow* self) {
        self->closeGroupPanel();
        self->toggleGroup(IdOf(header));
    }), this);
    auto* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
    g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, BrowserWindow* self) {
        auto* header = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        self->closeGroupPanel();
        if (auto* menu = self->groupMenu(IdOf(header)))
            PopUpMenu(header, menu, x, y);
    }), this);
    gtk_widget_add_controller(header, GTK_EVENT_CONTROLLER(click));
    // The Menu key and Shift+F10, and the panel with Down.
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey* controller, guint key, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
        auto* header = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller));
        const int64_t id = IdOf(header);
        const auto* group = self->fModel->group(id);
        if (!group)
            return FALSE;
        if (key == GDK_KEY_Menu || (key == GDK_KEY_F10 && (state & GDK_SHIFT_MASK))) {
            if (auto* menu = self->groupMenu(id))
                PopUpMenu(header, menu, 8, gtk_widget_get_height(header));
            return TRUE;
        }
        if (key == GDK_KEY_F2) {
            self->nameGroup(id);
            return TRUE;
        }
        // As a tree's rows: Right opens, Left closes.
        if ((key == GDK_KEY_Right && group->collapsed) || (key == GDK_KEY_Left && !group->collapsed)) {
            self->toggleGroup(id);
            return TRUE;
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(header, keys);
    watchPanelAnchor(header, false);

    auto* drag = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag, GDK_ACTION_MOVE);
    auto* content = gdk_content_provider_new_typed(G_TYPE_INT64, static_cast<gint64>(id));
    gtk_drag_source_set_content(drag, content);
    g_object_unref(content);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkDragSource*, GdkDrag*, BrowserWindow* self) { self->closeGroupPanel(); }), this);
    gtk_widget_add_controller(header, GTK_EVENT_CONTROLLER(drag));
    acceptTabDrops(header, false);
    return header;
}

// Tabs, and for a group other groups, dropped on it go into it.
void BrowserWindow::acceptTabDrops(GtkWidget* widget, bool folder)
{
    auto* drop = gtk_drop_target_new(G_TYPE_INVALID, GDK_ACTION_MOVE);
    GType types[] = { ADW_TYPE_TAB_PAGE, G_TYPE_INT64 };
    gtk_drop_target_set_gtypes(drop, types, folder ? 1 : 2);
    g_object_set_data(G_OBJECT(drop), "summit-folder", GINT_TO_POINTER(folder));
    g_signal_connect(drop, "enter", G_CALLBACK(+[](GtkDropTarget* target, double, double, gpointer) -> GdkDragAction {
        gtk_widget_add_css_class(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target)), "summit-group-drop");
        return GDK_ACTION_MOVE;
    }), nullptr);
    g_signal_connect(drop, "leave", G_CALLBACK(+[](GtkDropTarget* target, gpointer) {
        gtk_widget_remove_css_class(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target)), "summit-group-drop");
    }), nullptr);
    g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget* target, const GValue* value, double, double, BrowserWindow* self) -> gboolean {
        auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
        gtk_widget_remove_css_class(widget, "summit-group-drop");
        const int64_t id = IdOf(widget);
        if (G_VALUE_HOLDS_INT64(value)) {
            const int64_t moving = g_value_get_int64(value);
            if (!self->fModel->canPutGroup(moving, id))
                return FALSE;
            self->fModel->putGroup(moving, id);
            return TRUE;
        }
        Tab* tab = self->tabForPage(ADW_TAB_PAGE(g_value_get_object(value)));
        if (!tab || &tab->window() != self->fModel)
            return FALSE;
        if (g_object_get_data(G_OBJECT(target), "summit-folder"))
            return self->fModel->putInFolder(*tab, id) != 0;
        return !tab->pinned() && self->fModel->groupTabs({ tab }, id) != 0;
    }), this);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drop));
}

void BrowserWindow::toggleGroup(int64_t id)
{
    if (const auto* group = fModel->group(id))
        fModel->updateGroup(id, std::nullopt, std::nullopt, !group->collapsed);
}

// The row's headers, its indent and whether its tab shows, as they are now.
void BrowserWindow::fillSidebarRow(GtkWidget* row)
{
    auto* headers = GTK_WIDGET(g_object_get_data(G_OBJECT(row), kHeaders));
    auto* part = GTK_WIDGET(g_object_get_data(G_OBJECT(row), "summit-tab-part"));
    if (!headers || !part)
        return;
    const Tab* tab = tabOfWidget(part);
    const auto found = tab ? fSidebarRows.find(tab->id()) : fSidebarRows.end();
    static const summit::desktop::Window::SidebarRow plain;
    const auto& info = found == fSidebarRows.end() ? plain : found->second;
    const bool narrow = sidebarCollapsed();
    gtk_widget_set_margin_start(part, narrow ? 0 : info.depth * kIndent);
    gtk_widget_set_visible(part, info.shown);
    // The same headers are kept: one of them may have the keyboard.
    std::vector<int64_t> have;
    for (auto* header = gtk_widget_get_first_child(headers); header; header = gtk_widget_get_next_sibling(header))
        have.push_back(IdOf(header));
    if (have != info.headers) {
        while (auto* header = gtk_widget_get_first_child(headers)) {
            if (fGroupPanel && fGroupPanel->anchor == header)
                closeGroupPanel();
            gtk_box_remove(GTK_BOX(headers), header);
        }
        for (int64_t id : info.headers)
            gtk_box_append(GTK_BOX(headers), groupHeader(id));
    }
    for (auto* header = gtk_widget_get_first_child(headers); header; header = gtk_widget_get_next_sibling(header)) {
        const int64_t id = IdOf(header);
        const auto* group = fModel->group(id);
        if (!group)
            continue;
        const std::string name = TitleOf(*group), count = CountOf(fModel->tabsInGroup(id).size());
        auto part = [&](const char* which) { return GTK_WIDGET(g_object_get_data(G_OBJECT(header), which)); };
        gtk_widget_set_margin_start(header, narrow ? 0 : (fModel->groupDepth(id) - 1) * kIndent);
        gtk_image_set_from_icon_name(GTK_IMAGE(part("arrow")), group->collapsed ? "pan-end-symbolic" : "pan-down-symbolic");
        gtk_widget_set_visible(part("arrow"), !narrow);
        gtk_label_set_text(GTK_LABEL(part("title")), name.c_str());
        gtk_widget_set_visible(part("title"), !narrow);
        gtk_label_set_text(GTK_LABEL(part("count")), count.substr(0, count.find(' ')).c_str());
        gtk_widget_set_visible(part("count"), !narrow && group->collapsed);
        char code[8];
        std::snprintf(code, sizeof(code), "#%06x", summit::desktop::TabGroupRGB(group->color));
        GdkTexture* dot = ContainerDot(code);
        gtk_image_set_from_paintable(GTK_IMAGE(part("dot")), GDK_PAINTABLE(dot));
        g_object_unref(dot);
        // Open, its tabs are below; closed, the panel lists them.
        gtk_widget_set_tooltip_text(header, narrow || !group->collapsed ? (name + ", " + count).c_str() : nullptr);
        gtk_accessible_update_property(GTK_ACCESSIBLE(header), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Group " + name + ", " + count).c_str(), -1);
        gtk_accessible_update_state(GTK_ACCESSIBLE(header), GTK_ACCESSIBLE_STATE_EXPANDED, !group->collapsed, -1);
    }
    if (auto* item = gtk_widget_get_parent(row)) {
        if (info.headers.empty())
            gtk_widget_remove_css_class(item, "summit-headed");
        else
            gtk_widget_add_css_class(item, "summit-headed");
    }
}

void BrowserWindow::updateSidebarRows()
{
    if (!fTabSelection || fUpdatingSidebar)
        return;
    fUpdatingSidebar = true;
    auto rows = fModel->groups().empty() ? decltype(fSidebarRows)() : fModel->sidebarRows();
    const bool changed = rows != fSidebarRows;
    fSidebarRows = std::move(rows);
    if (changed) {
        closeGroupPanel();
        gtk_filter_changed(fUnpinnedFilter, GTK_FILTER_CHANGE_DIFFERENT);
        syncTabSelection();
    }
    for (auto* item = gtk_widget_get_first_child(fTabList); item; item = gtk_widget_get_next_sibling(item))
        if (auto* row = gtk_widget_get_first_child(item))
            fillSidebarRow(row);
    updatePinFolders();
    fUpdatingSidebar = false;
}

// Tabs came, went or moved: once, before the next frame.
void BrowserWindow::updateSidebarRowsSoon()
{
    if (!fTabSelection || fSidebarRowsSoon || (fModel->groups().empty() && fSidebarRows.empty() && fModel->pinFolders().empty() && fPinTiles.empty()))
        return;
    fSidebarRowsSoon = g_idle_add_full(G_PRIORITY_HIGH_IDLE, +[](gpointer data) -> gboolean {
        auto* self = static_cast<BrowserWindow*>(data);
        self->fSidebarRowsSoon = 0;
        self->updateSidebarRows();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// Whether the sidebar has a row for the page: not for a tab of a closed
// group, unless its headers are there.
bool BrowserWindow::sidebarHas(AdwTabPage* page) const
{
    if (adw_tab_page_get_pinned(page))
        return false;
    const Tab* tab = fSidebarRows.empty() ? nullptr : tabForPage(page);
    const auto found = tab ? fSidebarRows.find(tab->id()) : fSidebarRows.end();
    return found == fSidebarRows.end() || found->second.shown || !found->second.headers.empty();
}

// ---------------------------------------------------------------- the menus

GMenu* BrowserWindow::groupMenu(int64_t id)
{
    const auto* group = fModel->group(id);
    if (!group)
        return nullptr;
    const std::string target = std::to_string(id);
    auto* menu = g_menu_new();
    if (fTabSelection)
        Append(menu, group->collapsed ? "Expand" : "Collapse", "win.group-toggle", target);
    Append(menu, "Name Group…", "win.group-name", target);
    auto* colors = g_menu_new();
    for (const auto& color : summit::desktop::kTabGroupColors)
        Append(colors, std::string(group->color == color.name ? "● " : "") + color.label, "win.group-color", target + ":" + color.name);
    Submenu(menu, "Color", colors);
    auto* sort = g_menu_new();
    Append(sort, "By Site", "win.group-sort-site", target);
    Append(sort, "By Title", "win.group-sort-title", target);
    Submenu(menu, "Sort Tabs", sort);
    auto* into = g_menu_new();
    if (group->parent)
        Append(into, "Top Level", "win.group-put", target + ":0");
    for (const auto& other : fModel->groups())
        if (fModel->canPutGroup(id, other.id))
            Append(into, fModel->groupTitle(other.id), "win.group-put", target + ":" + std::to_string(other.id));
    if (g_menu_model_get_n_items(G_MENU_MODEL(into)))
        Submenu(menu, "Move Group Into", into);
    else
        g_object_unref(into);
    Append(menu, "New Tab in Group", "win.group-new-tab", target);
    Append(menu, "Tile Group", "win.group-tile", target);
    Append(menu, "Copy Links", "win.group-links", target);
    Append(menu, "Unload Tabs", "win.group-unload", target);
    Append(menu, "Ungroup", "win.group-ungroup", target);
    Append(menu, "Close Group", "win.group-close", target);
    return menu;
}

// The tab menu's part: the groups to go to, then its own and those around it.
void BrowserWindow::fillTabGroupMenu(const Tab& tab)
{
    g_menu_remove_all(fGroupMenu);
    g_menu_remove_all(fGroupSection);
    if (fModel->pinsOn()) {
        // The profile's pins (#1030): where this one can go.
        fPinCommands.clear();
        fillPinItems(fGroupSection, fModel->pinMenu(tab));
        if (tab.pinned())
            return;
    }
    if (tab.pinned()) {
        // Pinned tabs are in no group but may be in a folder.
        auto* folders = g_menu_new();
        g_menu_append(folders, "New Folder", "win.tab-folder-new");
        for (const auto& folder : fModel->pinFolders())
            if (folder.id != tab.pinFolder())
                Append(folders, TitleOf(folder), "win.tab-folder-add", std::to_string(folder.id));
        Submenu(fGroupSection, "Move to Folder", folders);
        if (const auto* folder = fModel->pinFolder(tab.pinFolder())) {
            Append(fGroupSection, "Name Folder…", "win.folder-name", std::to_string(folder->id));
            g_menu_append(fGroupSection, "Remove from Folder", "win.tab-folder-remove");
        }
        return;
    }
    g_menu_append(fGroupMenu, "New Group", "win.tab-group-new");
    if (tab.group() && fModel->groupDepth(tab.group()) < summit::groups::kMaxDepth)
        g_menu_append(fGroupMenu, "New Group Inside This One", "win.tab-group-inside");
    auto* existing = g_menu_new();
    for (const auto& group : fModel->groups())
        if (group.id != tab.group())
            Append(existing, fModel->groupTitle(group.id), "win.tab-group-add", std::to_string(group.id));
    g_menu_append_section(fGroupMenu, nullptr, G_MENU_MODEL(existing));
    g_object_unref(existing);
    g_menu_append_submenu(fGroupSection, "Add to Group", G_MENU_MODEL(fGroupMenu));
    for (const auto* group = fModel->group(tab.group()); group; group = fModel->group(group->parent))
        if (auto* menu = groupMenu(group->id))
            Submenu(fGroupSection, "Group “" + TitleOf(*group) + "”", menu);
}

void BrowserWindow::installGroupActions()
{
    auto add = [this](const char* name, bool target, void (*run)(BrowserWindow*, const std::string&)) {
        auto* action = g_simple_action_new(name, target ? G_VARIANT_TYPE_STRING : nullptr);
        g_object_set_data(G_OBJECT(action), "summit-run", reinterpret_cast<gpointer>(run));
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant* target, BrowserWindow* self) {
            reinterpret_cast<void (*)(BrowserWindow*, const std::string&)>(g_object_get_data(G_OBJECT(action), "summit-run"))(self,
                target ? g_variant_get_string(target, nullptr) : "");
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    };
    static const auto number = [](const std::string& text) { return static_cast<int64_t>(std::strtoll(text.c_str(), nullptr, 10)); };
    add("group-toggle", true, [](BrowserWindow* self, const std::string& id) { self->toggleGroup(number(id)); });
    add("group-sort-site", true, [](BrowserWindow* self, const std::string& id) { self->fModel->sortGroup(number(id), summit::TabSort::Site); });
    add("group-sort-title", true, [](BrowserWindow* self, const std::string& id) { self->fModel->sortGroup(number(id), summit::TabSort::Title); });
    add("group-put", true, [](BrowserWindow* self, const std::string& target) {
        if (const auto colon = target.find(':'); colon != std::string::npos)
            self->fModel->putGroup(number(target), number(target.substr(colon + 1)));
    });
    add("tab-group-inside", false, [](BrowserWindow* self, const std::string&) {
        if (auto* tab = self->menuTab())
            if (const int64_t id = self->fModel->newGroupInside(*tab))
                self->nameGroup(id);
    });
    add("tab-folder-new", false, [](BrowserWindow* self, const std::string&) {
        if (auto* tab = self->menuTab())
            if (const int64_t id = self->fModel->putInFolder(*tab, 0))
                self->nameFolder(id);
    });
    add("tab-folder-add", true, [](BrowserWindow* self, const std::string& id) {
        if (auto* tab = self->menuTab())
            self->fModel->putInFolder(*tab, number(id));
    });
    add("tab-folder-remove", false, [](BrowserWindow* self, const std::string&) {
        if (auto* tab = self->menuTab())
            self->fModel->takeFromFolder(*tab);
    });
    add("pin-do", true, [](BrowserWindow* self, const std::string& index) { self->runPinItem(static_cast<size_t>(number(index))); });
    add("folder-name", true, [](BrowserWindow* self, const std::string& id) { self->nameFolder(number(id)); });
    add("folder-remove", true, [](BrowserWindow* self, const std::string& id) { self->fModel->removePinFolder(number(id)); });
}

void BrowserWindow::nameFolder(int64_t id)
{
    const auto* folder = fModel->pinFolder(id);
    if (!folder)
        return;
    auto* dialog = adw_alert_dialog_new("Name Folder", nullptr);
    auto* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), folder->title.c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Folder name");
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, "Folder name", -1);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), entry);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "save", "_Save", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    SetId(dialog, id);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (!g_strcmp0(response, "save"))
            self->fModel->namePinFolder(IdOf(dialog), gtk_editable_get_text(GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), "summit-entry"))));
    }), this);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), entry);
}

// ---------------------------------------------------------------- folders of pinned tabs

// Whether the grid has a tile for the page: the first pin of a folder stands
// for all of them.
bool BrowserWindow::pinGridHas(AdwTabPage* page) const
{
    if (!adw_tab_page_get_pinned(page))
        return false;
    const Tab* tab = !fModel || fModel->pinFolders().empty() ? nullptr : tabForPage(page);
    return !tab || !tab->pinFolder() || fModel->tabsInFolder(tab->pinFolder()).front() == tab;
}

// The folder's tile, or null when the page has one of its own.
GtkWidget* BrowserWindow::folderTile(AdwTabPage* page)
{
    const Tab* first = tabForPage(page);
    const auto* folder = first ? fModel->pinFolder(first->pinFolder()) : nullptr;
    if (!folder)
        return nullptr;
    Style();
    const auto tabs = fModel->tabsInFolder(folder->id);
    auto* tile = gtk_button_new();
    SetId(tile, folder->id);
    gtk_widget_add_css_class(tile, "flat");
    gtk_widget_add_css_class(tile, "summit-pinned-tile");
    // The icons of its first four pins.
    auto* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 2);
    gtk_widget_set_halign(grid, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(grid, GTK_ALIGN_CENTER);
    for (size_t i = 0; i < tabs.size() && i < 4; ++i) {
        auto* image = gtk_image_new();
        gtk_image_set_pixel_size(GTK_IMAGE(image), 12);
        if (auto* pin = pageForTab(*tabs[i]))
            g_object_bind_property_full(pin, "icon", image, "gicon", G_BINDING_SYNC_CREATE,
                [](GBinding*, const GValue* value, GValue* result, gpointer view) -> gboolean {
                    auto* icon = g_value_get_object(value);
                    g_value_set_object(result, icon ? icon : adw_tab_view_get_default_icon(ADW_TAB_VIEW(view)));
                    return TRUE;
                }, nullptr, fTabView, nullptr);
        gtk_grid_attach(GTK_GRID(grid), image, int(i % 2), int(i / 2), 1, 1);
    }
    gtk_button_set_child(GTK_BUTTON(tile), grid);
    if (std::find(tabs.begin(), tabs.end(), selectedTab()) != tabs.end())
        gtk_widget_add_css_class(tile, "summit-selected");
    gtk_accessible_update_property(GTK_ACCESSIBLE(tile), GTK_ACCESSIBLE_PROPERTY_LABEL,
        ("Folder " + TitleOf(*folder) + ", " + CountOf(tabs.size())).c_str(), -1);
    g_signal_connect(tile, "clicked", G_CALLBACK(+[](GtkWidget* tile, BrowserWindow* self) {
        self->showGroupPanel(tile, IdOf(tile), true, true);
    }), this);
    auto* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
    g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, BrowserWindow* self) {
        auto* tile = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        self->closeGroupPanel();
        const std::string target = std::to_string(IdOf(tile));
        auto* menu = g_menu_new();
        Append(menu, "Name Folder…", "win.folder-name", target);
        Append(menu, "Remove Folder", "win.folder-remove", target);
        PopUpMenu(tile, menu, x, y);
    }), this);
    gtk_widget_add_controller(tile, GTK_EVENT_CONTROLLER(click));
    watchPanelAnchor(tile, true);
    acceptTabDrops(tile, true);
    return tile;
}

// The grid is made again when a folder, what is in it or the selection of a
// tab in it changed.
void BrowserWindow::updatePinFolders()
{
    std::string tiles;
    const Tab* selected = selectedTab();
    for (const auto& folder : fModel->pinFolders()) {
        tiles += std::to_string(folder.id) + "=" + folder.title + ":";
        for (const Tab* tab : fModel->tabsInFolder(folder.id))
            tiles += std::to_string(tab->id()) + (tab == selected ? "*," : ",");
        tiles += ";";
    }
    if (tiles == fPinTiles)
        return;
    fPinTiles = tiles;
    if (fGroupPanel && fGroupPanel->folder)
        closeGroupPanel();
    gtk_filter_changed(fPinnedFilter, GTK_FILTER_CHANGE_DIFFERENT);
    bindPinnedTiles();
}

// ---------------------------------------------------------------- the panel

void BrowserWindow::closeGroupPanel(bool ending)
{
    if (!fGroupPanel)
        return;
    const auto panel = std::exchange(fGroupPanel, nullptr);
    if (panel->anchor)
        g_object_remove_weak_pointer(G_OBJECT(panel->anchor), reinterpret_cast<gpointer*>(&panel->anchor));
    if (panel->popover) {
        g_signal_handlers_disconnect_by_data(panel->popover, this);
        if (ending) {
            gtk_widget_unparent(panel->popover);
            return;
        }
        gtk_popover_popdown(GTK_POPOVER(panel->popover));
        // After the click in it that closed it.
        g_idle_add_once([](gpointer popover) {
            if (gtk_widget_get_parent(GTK_WIDGET(popover)))
                gtk_widget_unparent(GTK_WIDGET(popover));
            g_object_unref(popover);
        }, g_object_ref(panel->popover));
    }
}

// The pointer on a closed group's header or a folder's tile, after a moment.
void BrowserWindow::watchPanelAnchor(GtkWidget* anchor, bool folder)
{
    auto* motion = gtk_event_controller_motion_new();
    g_object_set_data(G_OBJECT(motion), "summit-folder", GINT_TO_POINTER(folder));
    g_signal_connect(motion, "enter", G_CALLBACK(+[](GtkEventControllerMotion* motion, double, double, BrowserWindow* self) {
        auto* anchor = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(motion));
        const bool folder = g_object_get_data(G_OBJECT(motion), "summit-folder");
        const int64_t id = IdOf(anchor);
        if (self->fGroupPanel && self->fGroupPanel->popover && self->fGroupPanel->anchor == anchor) {
            self->fGroupPanel->hovered = true;
            return;
        }
        const auto* group = folder ? nullptr : self->fModel->group(id);
        if (!folder && (!group || !group->collapsed))
            return;
        self->closeGroupPanel();
        self->fGroupPanel = std::make_shared<GroupPanel>();
        auto* panel = self->fGroupPanel.get();
        panel->id = id;
        panel->folder = folder;
        panel->hovered = true;
        g_set_weak_pointer(&panel->anchor, anchor);
        panel->open = g_timeout_add_full(G_PRIORITY_DEFAULT, kPanelDelay, +[](gpointer data) -> gboolean {
            auto* self = static_cast<BrowserWindow*>(data);
            const auto panel = self->fGroupPanel;
            panel->open = 0;
            if (panel->anchor && gtk_widget_get_mapped(panel->anchor) && gtk_window_is_active(GTK_WINDOW(self->fWindow)))
                self->showGroupPanel(panel->anchor, panel->id, panel->folder, false);
            return G_SOURCE_REMOVE;
        }, self, nullptr);
    }), this);
    g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion*, BrowserWindow* self) { self->groupPanelLeft(); }), this);
    gtk_widget_add_controller(anchor, motion);
}

// The pointer left the anchor or the panel: closed unless it comes back or
// the filter is being used.
void BrowserWindow::groupPanelLeft()
{
    const auto panel = fGroupPanel;
    if (!panel)
        return;
    panel->hovered = false;
    if (!panel->popover) {
        closeGroupPanel();
        return;
    }
    if (panel->leave)
        g_source_remove(panel->leave);
    panel->leave = g_timeout_add(kPanelLeave, +[](gpointer data) -> gboolean {
        auto* self = static_cast<BrowserWindow*>(data);
        const auto panel = self->fGroupPanel;
        panel->leave = 0;
        auto* focus = gtk_window_get_focus(GTK_WINDOW(self->fWindow));
        const bool used = focus && panel->popover && gtk_widget_is_ancestor(focus, panel->popover);
        if (!panel->hovered && !used)
            self->closeGroupPanel();
        return G_SOURCE_REMOVE;
    }, this);
}

void BrowserWindow::showGroupPanel(GtkWidget* anchor, int64_t id, bool folder, bool focus)
{
    const auto* group = folder ? nullptr : fModel->group(id);
    const auto* pins = folder ? fModel->pinFolder(id) : nullptr;
    if (!group && !pins)
        return;
    std::vector<PanelLine> lines;
    for (Tab* tab : folder ? fModel->tabsInFolder(id) : fModel->tabsInGroup(id)) {
        auto* page = pageForTab(*tab);
        lines.push_back({ .id = tab->id(), .text = TitleOf(*tab), .url = tab->url(), .icon = page ? adw_tab_page_get_icon(page) : nullptr,
            .page = page, .shown = tab == selectedTab() });
    }
    showPanel(anchor, id, folder ? TitleOf(*pins) : TitleOf(*group), lines, folder, focus);
}

void BrowserWindow::showPanel(GtkWidget* anchor, int64_t id, const std::string& name, const std::vector<PanelLine>& lines, bool folder, bool focus)
{
    closeGroupPanel();
    fGroupPanel = std::make_shared<GroupPanel>();
    auto* panel = fGroupPanel.get();
    panel->id = id;
    panel->folder = folder;
    panel->hovered = true;
    g_set_weak_pointer(&panel->anchor, anchor);

    panel->popover = gtk_popover_new();
    gtk_widget_add_css_class(panel->popover, "summit-group-panel");
    gtk_accessible_update_property(GTK_ACCESSIBLE(panel->popover), GTK_ACCESSIBLE_PROPERTY_LABEL, name.c_str(), -1);
    gtk_popover_set_position(GTK_POPOVER(panel->popover), folder ? GTK_POS_BOTTOM : Browser::shared().sidebarOnRight() ? GTK_POS_LEFT : GTK_POS_RIGHT);
    gtk_popover_set_autohide(GTK_POPOVER(panel->popover), focus);
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* title = gtk_label_new(name.c_str());
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(title), 32);
    gtk_widget_add_css_class(title, "heading");
    panel->filter = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(panel->filter), "Filter tabs");
    gtk_accessible_update_property(GTK_ACCESSIBLE(panel->filter), GTK_ACCESSIBLE_PROPERTY_LABEL, "Filter tabs", -1);
    panel->list = gtk_list_box_new();
    gtk_widget_add_css_class(panel->list, "navigation-sidebar");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(panel->list), GTK_SELECTION_NONE);
    auto* none = gtk_label_new("No tabs found");
    gtk_widget_add_css_class(none, "dim-label");
    gtk_list_box_set_placeholder(GTK_LIST_BOX(panel->list), none);
    for (const auto& entry : lines) {
        auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        auto* icon = gtk_image_new();
        gtk_image_set_from_gicon(GTK_IMAGE(icon), entry.icon ? entry.icon : adw_tab_view_get_default_icon(ADW_TAB_VIEW(fTabView)));
        auto* label = gtk_label_new(entry.text.c_str());
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(label, TRUE);
        if (entry.shown)
            gtk_widget_add_css_class(label, "heading");
        gtk_box_append(GTK_BOX(line), icon);
        gtk_box_append(GTK_BOX(line), label);
        if (!entry.detail.empty()) {
            auto* detail = gtk_label_new(entry.detail.c_str());
            gtk_label_set_ellipsize(GTK_LABEL(detail), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(detail), 12);
            gtk_widget_add_css_class(detail, "dim-label");
            gtk_box_append(GTK_BOX(line), detail);
        }
        auto* row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), line);
        gtk_widget_set_tooltip_text(row, entry.text.c_str());
        SetId(row, static_cast<int64_t>(entry.id));
        g_object_set_data_full(G_OBJECT(row), "summit-pin", entry.pin.empty() ? nullptr : g_strdup(entry.pin.c_str()), g_free);
        g_autofree char* folded = g_utf8_casefold((entry.text + "\n" + entry.detail + "\n" + entry.url).c_str(), -1);
        g_object_set_data_full(G_OBJECT(row), "summit-text", g_strdup(folded), g_free);
        // A pin in a folder has no tile: its menu is here.
        if (entry.page) {
            g_object_set_data_full(G_OBJECT(row), "page", g_object_ref(entry.page), g_object_unref);
            AttachTabControls(row, ADW_TAB_VIEW(fTabView));
        } else if (!entry.pin.empty())
            attachPinControls(row, false);
        gtk_list_box_append(GTK_LIST_BOX(panel->list), row);
    }
    gtk_list_box_set_filter_func(GTK_LIST_BOX(panel->list), +[](GtkListBoxRow* row, gpointer filter) -> gboolean {
        g_autofree char* wanted = g_utf8_casefold(gtk_editable_get_text(GTK_EDITABLE(filter)), -1);
        return strstr(static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-text")), g_strstrip(wanted)) != nullptr;
    }, panel->filter, nullptr);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), 320);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), panel->list);
    gtk_widget_set_size_request(scroller, 260, -1);
    for (auto* child : { title, panel->filter, scroller })
        gtk_box_append(GTK_BOX(box), child);
    gtk_popover_set_child(GTK_POPOVER(panel->popover), box);

    g_signal_connect(panel->filter, "search-changed", G_CALLBACK(+[](GtkWidget*, GtkListBox* list) { gtk_list_box_invalidate_filter(list); }), panel->list);
    g_signal_connect(panel->filter, "stop-search", G_CALLBACK(+[](GtkWidget*, BrowserWindow* self) { self->closeGroupPanel(); }), this);
    // Return in the filter: the first tab found.
    g_signal_connect(panel->filter, "activate", G_CALLBACK(+[](GtkWidget*, BrowserWindow* self) {
        gtk_list_box_invalidate_filter(GTK_LIST_BOX(self->fGroupPanel->list));
        for (auto* row = gtk_widget_get_first_child(self->fGroupPanel->list); row; row = gtk_widget_get_next_sibling(row))
            if (GTK_IS_LIST_BOX_ROW(row) && gtk_widget_get_child_visible(row)) {
                self->openFromPanel(GTK_WIDGET(row));
                return;
            }
    }), this);
    g_signal_connect(panel->list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, BrowserWindow* self) {
        self->openFromPanel(GTK_WIDGET(row));
    }), this);
    auto* motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(+[](GtkEventControllerMotion*, double, double, BrowserWindow* self) {
        if (self->fGroupPanel)
            self->fGroupPanel->hovered = true;
    }), this);
    g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion*, BrowserWindow* self) { self->groupPanelLeft(); }), this);
    gtk_widget_add_controller(panel->popover, motion);
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, BrowserWindow* self) -> gboolean {
        if (key != GDK_KEY_Escape)
            return FALSE;
        self->closeGroupPanel();
        return TRUE;
    }), this);
    gtk_widget_add_controller(panel->popover, keys);
    g_signal_connect(panel->popover, "closed", G_CALLBACK(+[](GtkPopover*, BrowserWindow* self) { self->closeGroupPanel(); }), this);
    gtk_widget_set_parent(panel->popover, fTabSidebar);
    graphene_rect_t bounds;
    if (gtk_widget_compute_bounds(anchor, fTabSidebar, &bounds)) {
        const GdkRectangle place { int(bounds.origin.x), int(bounds.origin.y), int(bounds.size.width), int(bounds.size.height) };
        gtk_popover_set_pointing_to(GTK_POPOVER(panel->popover), &place);
    }
    gtk_popover_popup(GTK_POPOVER(panel->popover));
    if (focus)
        gtk_widget_grab_focus(panel->filter);
}

void BrowserWindow::openFromPanel(GtkWidget* row)
{
    const auto id = static_cast<uint64_t>(IdOf(row));
    const auto* text = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-pin"));
    const std::string pin = text ? text : "";
    closeGroupPanel();
    if (!pin.empty())
        fModel->showPin(pin);
    else if (auto* tab = fModel->find(id))
        fModel->select(*tab);
}

void BrowserWindow::endGroups()
{
    closeGroupPanel(true);
    endPins();
    if (const guint source = std::exchange(fSidebarRowsSoon, 0))
        g_source_remove(source);
    // The filters ask this object, which is gone before the lists are: an open
    // menu keeps the window's widgets for a while, and they tell of changes.
    if (fTabSelection)
        g_signal_handlers_disconnect_by_data(fTabSelection, this);
    fTabSelection = nullptr;
    gtk_list_view_set_model(GTK_LIST_VIEW(fTabList), nullptr);
    gtk_flow_box_bind_model(GTK_FLOW_BOX(fPinnedGrid), nullptr, nullptr, nullptr, nullptr);
    for (auto* filter : { fPinnedFilter, fUnpinnedFilter })
        gtk_custom_filter_set_filter_func(GTK_CUSTOM_FILTER(filter), nullptr, nullptr, nullptr);
}

} // namespace summit::gnome
