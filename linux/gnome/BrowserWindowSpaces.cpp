// Summit for GNOME: spaces (#685), as air/OS's
// (src/ui/BrowserWindowSpaces.cpp); the shared part is
// linux/common/Spaces.cpp. AdwTabBar shows every page of its view, so the
// pages of the other spaces' tabs wait in a second view that is never shown
// (fParkedView): both presentations of the tabs follow by themselves. The
// sidebar's foot has the spaces' marks. docs/spaces.md.
#include "BrowserWindow.h"
#include "SpaceThemes.h"

#include <algorithm>
#include <cstring>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::gnome {

namespace {

Browser& browser()
{
    return Browser::shared();
}

void AppendItem(GMenu* menu, const std::string& label, const char* action, const std::string& target)
{
    auto* item = g_menu_item_new(label.c_str(), nullptr);
    g_menu_item_set_action_and_target_value(item, action, g_variant_new_string(target.c_str()));
    g_menu_append_item(menu, item);
    g_object_unref(item);
}

void AppendSection(GMenu* menu, GMenu* section)
{
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(section));
    g_object_unref(section);
}

void AppendSubmenu(GMenu* menu, const char* label, GMenu* submenu)
{
    g_menu_append_submenu(menu, label, G_MENU_MODEL(submenu));
    g_object_unref(submenu);
}

// Menu labels take underscores as mnemonics' marks.
std::string SpaceLabel(const summit::SpaceEntry& entry)
{
    std::string label;
    for (char c : summit::SpaceMark(entry.space) + "  " + entry.space.name)
        label += c == '_' ? std::string("__") : std::string(1, c);
    return label;
}

// The marks, and the tints of the sidebar: a rule for each colour.
void InstallStyle()
{
    static bool styled = false;
    if (std::exchange(styled, true))
        return;
    std::string css =
        ".summit-space-marks { padding: 3px 6px; }"
        ".summit-space-marks > flowboxchild { padding: 1px; background: none; min-width: 0; min-height: 0; }"
        "button.summit-space { min-width: 22px; min-height: 22px; padding: 0; margin: 1px; border-radius: 9999px; font-size: 9pt;"
        " font-weight: normal; background: none; color: alpha(currentColor, 0.75);"
        " box-shadow: inset 0 0 0 1.3px alpha(@window_fg_color, 0.3); }"
        "button.summit-space:hover { background-color: alpha(@window_fg_color, 0.1); }"
        "button.summit-space:drop(active) { box-shadow: inset 0 0 0 2px @accent_color; background-color: alpha(@accent_bg_color, 0.35); }"
        "button.summit-space.active { font-weight: bold; color: @window_fg_color;"
        " background-color: alpha(@window_fg_color, 0.15); box-shadow: inset 0 0 0 2px alpha(@window_fg_color, 0.55); }"
        "button.summit-space.plus { box-shadow: none; }"
        ".summit-lock-badge { margin: 0 1px 1px 0; }"
        ".themed button.summit-space.plus { color: @window_fg_color; }"
        "button.summit-space.plus image { -gtk-icon-size: 14px; }";
    for (const auto& color : summit::desktop::kTabGroupColors) {
        char rgb[8];
        g_snprintf(rgb, sizeof(rgb), "#%06x", color.rgb & 0xffffff);
        const std::string name = std::string(".space-") + color.name, value = rgb;
        css += "button.summit-space" + name + " { box-shadow: inset 0 0 0 1.3px alpha(" + value + ", 0.65); }"
            + "button.summit-space" + name + ":hover { background-color: alpha(" + value + ", 0.18); }"
            + "button.summit-space.active" + name + " { background-color: alpha(" + value + ", 0.35); box-shadow: inset 0 0 0 2px " + value + "; }"
            // On a theme its colour alone could be lost, or the letter in it.
            + ".themed button.summit-space" + name + " { color: @window_fg_color; box-shadow: inset 0 0 0 1.3px alpha(@window_fg_color, 0.8); }"
            + ".themed button.summit-space.active" + name + " { background-color: mix(@window_bg_color, " + value + ", 0.35);"
            + " box-shadow: inset 0 0 0 2px " + value + "; }"
            + ".summit-tab-sidebar" + name + " { background-color: alpha(" + value + ", 0.13); }";
    }
    auto* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css.c_str());
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

} // namespace

void BrowserWindow::installSpaces()
{
    InstallStyle();
    // The other spaces' pages. Never shown, and no keys of its own.
    fParkedView = GTK_WIDGET(adw_tab_view_new());
    adw_tab_view_set_shortcuts(ADW_TAB_VIEW(fParkedView), ADW_TAB_VIEW_SHORTCUT_NONE);
    gtk_widget_set_visible(fParkedView, FALSE);
    g_signal_connect(fParkedView, "close-page", G_CALLBACK(+[](AdwTabView* view, AdwTabPage* page, gpointer) -> gboolean {
        adw_tab_view_close_page_finish(view, page, TRUE);
        return GDK_EVENT_STOP;
    }), nullptr);
    gtk_overlay_add_overlay(GTK_OVERLAY(fPageOverlay), fParkedView);

    // The sidebar's foot.
    fSpaceFoot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(fSpaceFoot), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    fSpaceMarks = gtk_flow_box_new();
    gtk_widget_add_css_class(fSpaceMarks, "summit-space-marks");
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(fSpaceMarks), GTK_SELECTION_NONE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(fSpaceMarks), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fSpaceMarks), 32);
    gtk_widget_set_halign(fSpaceMarks, GTK_ALIGN_START);
    gtk_accessible_update_property(GTK_ACCESSIBLE(fSpaceMarks), GTK_ACCESSIBLE_PROPERTY_LABEL, "Spaces", -1);
    gtk_box_append(GTK_BOX(fSpaceFoot), fSpaceMarks);
    gtk_box_append(GTK_BOX(fTabColumn), fSpaceFoot);

    // A sideways swipe anywhere over the sidebar.
    auto* scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    gtk_event_controller_set_propagation_phase(scroll, GTK_PHASE_CAPTURE);
    auto ended = +[](GtkEventControllerScroll*, BrowserWindow* self) {
        if (self->fModel)
            self->fModel->swipeSpacesEnded();
    };
    g_signal_connect(scroll, "scroll-begin", G_CALLBACK(ended), this);
    g_signal_connect(scroll, "scroll-end", G_CALLBACK(ended), this);
    g_signal_connect(scroll, "scroll", G_CALLBACK(+[](GtkEventControllerScroll* scroll, double dx, double dy, BrowserWindow* self) -> gboolean {
        const bool fingers = gtk_event_controller_scroll_get_unit(scroll) == GDK_SCROLL_UNIT_SURFACE;
        return self->fModel && self->fModel->swipeSpaces(dx, dy, fingers) && dx != 0;
    }), this);
    gtk_widget_add_controller(fTabSidebar, scroll);
}

void BrowserWindow::installSpaceActions()
{
    using Run = void (*)(GSimpleAction*, GVariant*, gpointer);
    auto add = [this](const char* name, bool target, const char* state, Run run) {
        auto* type = target ? G_VARIANT_TYPE_STRING : nullptr;
        auto* action = state ? g_simple_action_new_stateful(name, type, g_variant_new_string(state)) : g_simple_action_new(name, type);
        g_signal_connect(action, "activate", G_CALLBACK(run), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    };
    // Targets: a space's id, and for the choices ID:CHOICE.
    add("space-select", true, "", +[](GSimpleAction*, GVariant* id, gpointer self) {
        static_cast<BrowserWindow*>(self)->fModel->selectSpace(g_variant_get_string(id, nullptr));
    });
    add("next-space", false, nullptr, +[](GSimpleAction*, GVariant*, gpointer self) { static_cast<BrowserWindow*>(self)->fModel->switchSpace(1); });
    add("previous-space", false, nullptr, +[](GSimpleAction*, GVariant*, gpointer self) { static_cast<BrowserWindow*>(self)->fModel->switchSpace(-1); });
    add("new-space", false, nullptr, +[](GSimpleAction*, GVariant*, gpointer self) { static_cast<BrowserWindow*>(self)->editSpace({}, true); });
    add("space-rename", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        static_cast<BrowserWindow*>(self)->editSpace(g_variant_get_string(id, nullptr), false);
    });
    add("space-color", true, "", +[](GSimpleAction*, GVariant* choice, gpointer) {
        const std::string text = g_variant_get_string(choice, nullptr);
        const auto colon = text.find(':');
        browser().setSpaceColor(text.substr(0, colon), text.substr(colon + 1));
    });
    add("space-theme", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        static_cast<BrowserWindow*>(self)->editSpaceTheme(g_variant_get_string(id, nullptr));
    });
    add("space-container", true, "", +[](GSimpleAction*, GVariant* choice, gpointer) {
        const std::string text = g_variant_get_string(choice, nullptr);
        const auto colon = text.find(':');
        browser().setSpaceContainer(text.substr(0, colon), static_cast<uint32_t>(g_ascii_strtoull(text.c_str() + colon + 1, nullptr, 10)));
    });
    add("space-earlier", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer) { browser().moveSpace(g_variant_get_string(id, nullptr), -1); });
    add("space-later", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer) { browser().moveSpace(g_variant_get_string(id, nullptr), 1); });
    add("space-lock", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        browser().lockSpace(*static_cast<BrowserWindow*>(self)->fModel, g_variant_get_string(id, nullptr));
    });
    add("space-unlock", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        static_cast<BrowserWindow*>(self)->fModel->selectSpace(g_variant_get_string(id, nullptr));
    });
    add("space-remove-lock", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        browser().removeSpaceLock(*static_cast<BrowserWindow*>(self)->fModel, g_variant_get_string(id, nullptr));
    });
    add("space-delete", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        browser().deleteSpace(*static_cast<BrowserWindow*>(self)->fModel, g_variant_get_string(id, nullptr));
    });
    for (const auto id : desktop::WindowCommands()) {
        auto* action = g_simple_action_new(("command-" + std::string(id)).c_str(), nullptr);
        g_object_set_data(G_OBJECT(action), "summit-command", const_cast<char*>(id.data())); // a literal
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, gpointer self) {
            static_cast<BrowserWindow*>(self)->fModel->runWindowCommand(static_cast<const char*>(g_object_get_data(G_OBJECT(action), "summit-command")));
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    }
    add("command-move-to-space", false, nullptr, +[](GSimpleAction*, GVariant*, gpointer self) { static_cast<BrowserWindow*>(self)->askSpace(); });
    add("command-new-pin-folder", false, nullptr, +[](GSimpleAction*, GVariant*, gpointer self) {
        auto* window = static_cast<BrowserWindow*>(self);
        if (!window->fModel->pinsOn())
            return;
        window->askText("New Folder", "", "Folder name", "Folder", false, [](BrowserWindow& window, const std::string& name) {
            window.fModel->pinCommand({ .what = PinCommand::Do::NewFolder, .text = name });
        });
    });
    add("space-links", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        static_cast<BrowserWindow*>(self)->fModel->copySpaceLinks(g_variant_get_string(id, nullptr));
    });
    add("space-clear", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        static_cast<BrowserWindow*>(self)->fModel->clearSpace(g_variant_get_string(id, nullptr));
    });
    add("space-return-pins", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer self) {
        static_cast<BrowserWindow*>(self)->fModel->returnPins(g_variant_get_string(id, nullptr));
    });
    // The tab menu's Move Tab to Space ▸ (empty: a new one).
    add("tab-move-space", true, nullptr, +[](GSimpleAction*, GVariant* id, gpointer data) {
        auto* self = static_cast<BrowserWindow*>(data);
        Tab* tab = self->fModel->find(self->fMenuTab);
        const std::string space = g_variant_get_string(id, nullptr);
        if (tab && space == "+")
            self->editSpace({}, true, tab->id());
        else if (tab)
            self->fModel->moveTabToSpace(*tab, space);
    });
}

AdwTabView* BrowserWindow::viewOfPage(AdwTabPage* page) const
{
    auto* view = gtk_widget_get_ancestor(adw_tab_page_get_child(page), ADW_TYPE_TAB_VIEW);
    return view ? ADW_TAB_VIEW(view) : nullptr;
}

int BrowserWindow::stripPosition(const Tab& tab) const
{
    int position = 0;
    for (const auto& other : fModel->tabs()) {
        if (other.get() == &tab)
            break;
        position += fModel->inStrip(*other);
    }
    return position;
}

void BrowserWindow::syncStrip()
{
    if (!fModel || fSyncingStrip)
        return;
    fSyncingStrip = true;
    auto* view = ADW_TAB_VIEW(fTabView);
    auto* parked = ADW_TAB_VIEW(fParkedView);
    for (const auto& tab : fModel->tabs())
        if (auto* page = pageForTab(*tab); page && !fModel->inStrip(*tab) && viewOfPage(page) == view)
            adw_tab_view_transfer_page(view, page, parked, adw_tab_page_get_pinned(page) ? 0 : adw_tab_view_get_n_pages(parked));
    int position = 0;
    for (const Tab* tab : fModel->stripTabs()) {
        // Not one that a drag holds (it comes back to its place).
        auto* page = pageForTab(*tab);
        if (!page)
            continue;
        if (viewOfPage(page) != view)
            adw_tab_view_transfer_page(parked, page, view, position);
        else if (adw_tab_view_get_page_position(view, page) != position)
            adw_tab_view_reorder_page(view, page, position);
        ++position;
    }
    if (const Tab* selected = fModel->selected())
        if (auto* page = pageForTab(*selected); page && viewOfPage(page) == view && adw_tab_view_get_selected_page(view) != page)
            adw_tab_view_set_selected_page(view, page);
    fSyncingStrip = false;
    syncTabSelection();
    if (const auto& space = fModel->activeSpace().id; std::exchange(fRevealedSpace, space) != space)
        revealSelectedTab();
}

void BrowserWindow::spacesChanged()
{
    if (!fModel || !fSpaceFoot)
        return;
    updateSmallWindow();
    syncStrip();
    updateSidebarRowsSoon();
    fillSpaceFoot();
    liveFoldersChanged();
    browser().liveFoldersShown();
    const bool on = fModel->spacesOn(), several = on && browser().spaces().size() > 1;
    for (const char* name : { "next-space", "previous-space", "space-delete" })
        g_simple_action_set_enabled(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(fWindow), name)), several);
    for (const char* name : { "space-select", "new-space" })
        g_simple_action_set_enabled(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(fWindow), name)), on);
    g_simple_action_set_state(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(fWindow), "space-select")),
        g_variant_new_string(fModel->activeSpace().id.c_str()));
}

void BrowserWindow::fillSpaceFoot()
{
    const bool on = fModel->spacesOn();
    gtk_widget_set_visible(fSpaceFoot, on);
    // Its theme, or a light tint of its colour.
    const auto theme = on ? fModel->activeSpace().space.theme : std::nullopt;
    const std::string tint = on && !theme ? fModel->activeSpace().space.color : std::string();
    std::optional<uint32_t> rgb;
    for (const auto& color : summit::desktop::kTabGroupColors) {
        const std::string name = std::string("space-") + color.name;
        if (tint == color.name) {
            gtk_widget_add_css_class(fTabColumn, name.c_str());
            rgb = color.rgb & 0xffffff;
        } else
            gtk_widget_remove_css_class(fTabColumn, name.c_str());
    }
    SetColumnTheme(fTabColumn, theme, {}, rgb);
    const bool collapsed = sidebarCollapsed();
    // Only another one is shown: the marks stay, also for a drag over them.
    const std::string active = fModel->activeSpace().id;
    std::string shape = on && !collapsed ? "marks\n" : std::string();
    if (!shape.empty())
        for (const auto& entry : browser().spaces())
            shape += entry.id + "\n" + summit::SpaceMark(entry.space) + "\n" + entry.space.name + "\n" + entry.space.color + "\n" + (browser().mayShowSpace(entry.id) ? "" : "locked") + "\n";
    if (std::exchange(fSpaceShape, shape) == shape && !shape.empty()) {
        for (auto* cell = gtk_widget_get_first_child(fSpaceMarks); cell; cell = gtk_widget_get_next_sibling(cell)) {
            auto* button = gtk_flow_box_child_get_child(GTK_FLOW_BOX_CHILD(cell));
            const bool shown = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-space")) == "s" + active;
            if (gtk_widget_has_css_class(button, "plus"))
                continue;
            (shown ? gtk_widget_add_css_class : gtk_widget_remove_css_class)(button, "active");
            gtk_accessible_update_state(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_STATE_PRESSED, shown ? GTK_ACCESSIBLE_TRISTATE_TRUE : GTK_ACCESSIBLE_TRISTATE_FALSE, -1);
        }
        return;
    }
    // Which mark the keyboard's focus was on.
    std::string focused;
    if (auto* focus = gtk_window_get_focus(GTK_WINDOW(fWindow)); focus && gtk_widget_is_ancestor(focus, fSpaceMarks))
        if (const auto* id = static_cast<const char*>(g_object_get_data(G_OBJECT(focus), "summit-space")))
            focused = id;
    gtk_flow_box_remove_all(GTK_FLOW_BOX(fSpaceMarks));
    if (!on)
        return;
    gtk_widget_set_halign(fSpaceMarks, collapsed ? GTK_ALIGN_CENTER : GTK_ALIGN_START);
    GtkWidget* refocus = nullptr;
    auto add = [&](GtkWidget* button, const std::string& key, const char* name) {
        gtk_widget_add_css_class(button, "flat");
        gtk_widget_add_css_class(button, "summit-space");
        gtk_widget_set_tooltip_text(button, name);
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
        g_object_set_data_full(G_OBJECT(button), "summit-space", g_strdup(key.c_str()), g_free);
        gtk_flow_box_append(GTK_FLOW_BOX(fSpaceMarks), button);
        // The button takes the focus, not the cell around it.
        gtk_widget_set_focusable(gtk_widget_get_parent(button), FALSE);
        if (key == focused)
            refocus = button;
    };
    for (const auto& entry : browser().spaces()) {
        // Collapsed: the window's space alone, whose click lists them all.
        if (collapsed && entry.id != active)
            continue;
        auto* label = gtk_label_new(summit::SpaceMark(entry.space).c_str());
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 3);
        gtk_widget_set_halign(label, GTK_ALIGN_CENTER);
        auto* button = gtk_button_new();
        const bool locked = !browser().mayShowSpace(entry.id);
        if (locked) {
            auto* overlay = gtk_overlay_new();
            gtk_overlay_set_child(GTK_OVERLAY(overlay), label);
            auto* badge = gtk_image_new_from_icon_name("system-lock-screen-symbolic");
            gtk_image_set_pixel_size(GTK_IMAGE(badge), 9);
            gtk_widget_set_halign(badge, GTK_ALIGN_END);
            gtk_widget_set_valign(badge, GTK_ALIGN_END);
            gtk_widget_add_css_class(badge, "summit-lock-badge");
            gtk_overlay_add_overlay(GTK_OVERLAY(overlay), badge);
            gtk_button_set_child(GTK_BUTTON(button), overlay);
        } else
            gtk_button_set_child(GTK_BUTTON(button), label);
        if (entry.id == active)
            gtk_widget_add_css_class(button, "active");
        if (!entry.space.color.empty())
            gtk_widget_add_css_class(button, ("space-" + entry.space.color).c_str());
        add(button, "s" + entry.id, (entry.space.name + (locked ? " (locked)" : "")).c_str());
        gtk_accessible_update_state(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_STATE_PRESSED,
            entry.id == active ? GTK_ACCESSIBLE_TRISTATE_TRUE : GTK_ACCESSIBLE_TRISTATE_FALSE, -1);
        if (!collapsed)
            acceptSpaceDrops(button);
        // Switching makes the marks again, so not inside the click.
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkWidget* button, BrowserWindow* self) {
            const std::string id = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-space")) + 1;
            if (self->sidebarCollapsed()) {
                self->showSpaceMenu(button, {}, true);
                return;
            }
            struct Choice { uint64_t window; std::string space; };
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<Choice> choice(static_cast<Choice*>(data));
                if (auto* self = BrowserWindow::fromWindowId(choice->window))
                    self->fModel->selectSpace(choice->space);
            }, new Choice { self->fModel->id(), id });
        }), this);
        auto* click = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
        g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double, double, BrowserWindow* self) {
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
            auto* button = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
            self->showSpaceMenu(button, static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-space")) + 1, false);
        }), this);
        gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(click));
        // The Menu key and Shift+F10.
        auto* keys = gtk_event_controller_key_new();
        g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey* keys, guint key, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
            if (key != GDK_KEY_Menu && !(key == GDK_KEY_F10 && (state & GDK_SHIFT_MASK)))
                return FALSE;
            auto* button = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys));
            self->showSpaceMenu(button, static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-space")) + 1, false);
            return TRUE;
        }), this);
        gtk_widget_add_controller(button, keys);
    }
    if (!collapsed) {
        auto* plus = gtk_button_new_from_icon_name("list-add-symbolic");
        gtk_widget_add_css_class(plus, "plus");
        add(plus, "+", "New Space…");
        gtk_actionable_set_action_name(GTK_ACTIONABLE(plus), "win.new-space");
    }
    if (refocus)
        gtk_widget_grab_focus(refocus);
}

void BrowserWindow::showSpaceMenu(GtkWidget* mark, const std::string& id, bool list)
{
    auto* menu = g_menu_new();
    if (list) {
        // The collapsed sidebar's one mark: every space, then New Space.
        appendSpaceChoices(menu);
        auto* section = g_menu_new();
        g_menu_append(section, "New Space…", "win.new-space");
        auto* current = g_menu_new();
        fillSpaceMenu(current, fModel->activeSpace().id);
        AppendSubmenu(section, "Current Space", current);
        AppendSection(menu, section);
    } else
        fillSpaceMenu(menu, id);
    auto* popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    // On the foot: the marks are made again as a space changes.
    gtk_widget_set_parent(popover, fSpaceFoot);
    graphene_rect_t bounds;
    if (gtk_widget_compute_bounds(mark, fSpaceFoot, &bounds)) {
        GdkRectangle at { static_cast<int>(bounds.origin.x), static_cast<int>(bounds.origin.y), static_cast<int>(bounds.size.width),
            static_cast<int>(bounds.size.height) };
        gtk_popover_set_pointing_to(GTK_POPOVER(popover), &at);
    }
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_TOP);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, gpointer) {
        // After its item (if one was chosen) has run.
        g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); }, popover);
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(popover));
}

// Move Tab to Space, run from the address field or with a key.
void BrowserWindow::askSpace()
{
    const Tab* tab = selectedTab();
    if (!tab || !fModel->spacesOn() || browser().spaces().size() < 2)
        return;
    auto* dialog = adw_alert_dialog_new("Move Tab to Space", nullptr);
    auto* rows = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(rows), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(rows, "boxed-list");
    for (const auto& entry : browser().spaces()) {
        if (entry.id == fModel->spaceOf(*tab).id)
            continue;
        auto* row = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), SpaceLabel(entry).c_str());
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
        g_object_set_data_full(G_OBJECT(row), "summit-space", g_strdup(entry.id.c_str()), g_free);
        gtk_list_box_append(GTK_LIST_BOX(rows), row);
    }
    struct Ask {
        uint64_t window;
        uint64_t tab;
    };
    g_object_set_data_full(G_OBJECT(rows), "summit-ask", new Ask { fModel->id(), tab->id() }, +[](gpointer ask) { delete static_cast<Ask*>(ask); });
    g_signal_connect(rows, "row-activated", G_CALLBACK(+[](GtkListBox* rows, GtkListBoxRow* row, AdwDialog* dialog) {
        const auto ask = *static_cast<Ask*>(g_object_get_data(G_OBJECT(rows), "summit-ask"));
        const std::string space = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-space"));
        adw_dialog_close(dialog);
        if (auto* self = BrowserWindow::fromWindowId(ask.window))
            if (Tab* tab = self->fModel->find(ask.tab))
                self->fModel->moveTabToSpace(*tab, space);
    }), dialog);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), rows);
    adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "cancel", "Cancel");
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
    gtk_widget_grab_focus(gtk_widget_get_first_child(rows));
}

void BrowserWindow::appendSpaceChoices(GMenu* menu)
{
    auto* section = g_menu_new();
    for (const auto& entry : browser().spaces())
        AppendItem(section, SpaceLabel(entry) + (browser().mayShowSpace(entry.id) ? "" : " (locked)"), "win.space-select", entry.id);
    AppendSection(menu, section);
}

void BrowserWindow::fillSpaceMenu(GMenu* menu, const std::string& id)
{
    const auto& spaces = browser().spaces();
    const auto& entry = summit::ResolveSpace(spaces, id);
    auto action = [this](const char* name) { return G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(fWindow), name)); };
    auto* section = g_menu_new();
    AppendItem(section, "Edit…", "win.space-rename", id);
    auto* colors = g_menu_new();
    auto* named = g_menu_new();
    for (const auto& color : summit::desktop::kTabGroupColors)
        AppendItem(named, color.label, "win.space-color", id + ":" + color.name);
    AppendSection(colors, named);
    auto* none = g_menu_new();
    AppendItem(none, "None", "win.space-color", id + ":");
    AppendSection(colors, none);
    AppendSubmenu(section, "Color", colors);
    AppendItem(section, "Theme…", "win.space-theme", id);
    // One menu shows at a time: the choices' marks are this space's.
    g_simple_action_set_state(action("space-color"), g_variant_new_string(entry.space.theme ? "" : (id + ":" + entry.space.color).c_str()));
    // The container its new tabs open in.
    auto* containers = g_menu_new();
    AppendItem(containers, "No Container", "win.space-container", id + ":0");
    for (const auto& container : browser().containers())
        if (!browser().isTemporaryContainer(container.id))
            AppendItem(containers, container.name, "win.space-container", id + ":" + std::to_string(container.id));
    AppendSubmenu(section, "Container for New Tabs", containers);
    g_simple_action_set_state(action("space-container"),
        g_variant_new_string((id + ":" + std::to_string(browser().findContainer(entry.container) ? entry.container : 0)).c_str()));
    AppendSection(menu, section);
    // With the tabs across the top there is no foot with a left and right.
    const bool vertical = browser().profile().verticalTabs;
    section = g_menu_new();
    AppendItem(section, vertical ? "Move Space Left" : "Move Space Earlier", "win.space-earlier", id);
    AppendItem(section, vertical ? "Move Space Right" : "Move Space Later", "win.space-later", id);
    g_simple_action_set_enabled(action("space-earlier"), spaces.front().id != entry.id);
    g_simple_action_set_enabled(action("space-later"), spaces.back().id != entry.id);
    AppendSection(menu, section);
    section = g_menu_new();
    const bool locked = !browser().mayShowSpace(entry.id);
    if (locked)
        AppendItem(section, "Unlock…", "win.space-unlock", id);
    else
        AppendItem(section, browser().hasLock(entry.id) ? "Lock" : "Lock This Space…", "win.space-lock", id);
    if (browser().hasLock(entry.id))
        AppendItem(section, "Remove the Lock…", "win.space-remove-lock", id);
    AppendSection(menu, section);
    section = g_menu_new();
    // (Of a locked one they would say what is in it.)
    if (!locked) {
    AppendItem(section, "Close Unpinned Tabs", "win.space-clear", id);
    g_simple_action_set_enabled(action("space-clear"), !fModel->clearableTabs(id).empty());
    if (fModel->pinsOn()) {
        AppendItem(section, "Return All Pinned Tabs to Their Pages", "win.space-return-pins", id);
        g_simple_action_set_enabled(action("space-return-pins"), fModel->leftPins(id));
    }
    AppendItem(section, "Copy Links", "win.space-links", id);
    }
    AppendSection(menu, section);
    section = g_menu_new();
    AppendItem(section, locked ? "Delete Space…" : "Delete Space", "win.space-delete", id);
    AppendSection(menu, section);
}

// View › Spaces, filled as the main menu opens.
void BrowserWindow::fillSpacesMenu()
{
    if (!fSpacesMenu)
        return;
    g_menu_remove_all(fSpacesMenu);
    // (Filled while the window is built, too, before it has its actions.)
    if (!fModel->spacesOn() || !g_action_map_lookup_action(G_ACTION_MAP(fWindow), "space-color"))
        return;
    auto* menu = g_menu_new();
    appendSpaceChoices(menu);
    auto* section = g_menu_new();
    g_menu_append(section, "Next Space", "win.next-space");
    g_menu_append(section, "Previous Space", "win.previous-space");
    AppendSection(menu, section);
    section = g_menu_new();
    g_menu_append(section, "New Space…", "win.new-space");
    auto* current = g_menu_new();
    fillSpaceMenu(current, fModel->activeSpace().id);
    AppendSubmenu(section, "Current Space", current);
    AppendSection(menu, section);
    AppendSubmenu(fSpacesMenu, "Spaces", menu);
}

// The tab menu's Move Tab to Space ▸, as it opens.
void BrowserWindow::fillTabSpaceMenu(const Tab& tab)
{
    // Pinned tabs show by their container instead.
    if (!fModel->spacesOn() || tab.pinned())
        return;
    auto* spaces = g_menu_new();
    auto* others = g_menu_new();
    for (const auto& entry : browser().spaces())
        if (entry.id != fModel->spaceOf(tab).id)
            AppendItem(others, SpaceLabel(entry), "win.tab-move-space", entry.id);
    AppendSection(spaces, others);
    auto* fresh = g_menu_new();
    AppendItem(fresh, "New Space…", "win.tab-move-space", "+");
    AppendSection(spaces, fresh);
    AppendSubmenu(fTabMoveMenu, "Space", spaces); // emptied by fillTabChangeMenus
}

// The name and icon of a new space (into which a tab may move), or of one
// to rename.
void BrowserWindow::editSpace(const std::string& id, bool fresh, uint64_t moving)
{
    const summit::Space space = fresh ? summit::Space {} : summit::ResolveSpace(browser().spaces(), id).space;
    auto* dialog = adw_alert_dialog_new(fresh ? "New Space" : "Edit Space", nullptr);
    auto* rows = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(rows), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(rows, "boxed-list");
    auto field = [rows](const char* title, const std::string& text, int limit) {
        auto* row = adw_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        gtk_editable_set_text(GTK_EDITABLE(row), text.c_str());
        adw_entry_row_set_activates_default(ADW_ENTRY_ROW(row), TRUE);
        if (auto* delegate = gtk_editable_get_delegate(GTK_EDITABLE(row)); GTK_IS_TEXT(delegate))
            gtk_text_set_max_length(GTK_TEXT(delegate), limit);
        gtk_list_box_append(GTK_LIST_BOX(rows), row);
        return row;
    };
    auto* name = field("Name", space.name, summit::kMaxSpaceName);
    auto* icon = field("Icon (an emoji or a letter or two)", space.icon, summit::kMaxSpaceIcon);
    gtk_widget_set_tooltip_text(icon, "Empty: the name's first letter");
    GtkWidget* hours = nullptr;
    if (!fresh) {
        static constexpr const char* times[] = { "As in Preferences", "Never", "8 hours", "12 hours", "1 day", "7 days", "30 days", nullptr };
        static_assert(std::size(times) == std::size(summit::kCloseUnusedChoices) + 2);
        hours = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(hours), "Close tabs not used for");
        adw_combo_row_set_model(ADW_COMBO_ROW(hours), G_LIST_MODEL(gtk_string_list_new(times)));
        for (guint i = 0; i < std::size(summit::kCloseUnusedChoices); ++i)
            if (summit::kCloseUnusedChoices[i] == space.hours)
                adw_combo_row_set_selected(ADW_COMBO_ROW(hours), i + 1);
        gtk_list_box_append(GTK_LIST_BOX(rows), hours);
    }
    auto* alert = ADW_ALERT_DIALOG(dialog);
    gtk_widget_set_size_request(rows, 400, -1);
    adw_alert_dialog_set_extra_child(alert, rows);
    adw_alert_dialog_add_responses(alert, "cancel", "_Cancel", "done", fresh ? "C_reate" : "_Done", nullptr);
    adw_alert_dialog_set_response_appearance(alert, "done", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(alert, "done");
    adw_alert_dialog_set_close_response(alert, "cancel");
    auto check = +[](GtkEditable* name, AdwAlertDialog* dialog) {
        adw_alert_dialog_set_response_enabled(dialog, "done", !summit::Trim(gtk_editable_get_text(name)).empty());
    };
    check(GTK_EDITABLE(name), alert);
    g_signal_connect_object(name, "changed", G_CALLBACK(check), dialog, G_CONNECT_DEFAULT);
    struct Edit {
        uint64_t window;
        std::string space;
        bool fresh;
        uint64_t moving;
        GtkEditable *name, *icon;
        GtkWidget* hours;
    };
    auto* edit = new Edit { fModel->id(), id, fresh, moving, GTK_EDITABLE(name), GTK_EDITABLE(icon), hours };
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, Edit* edit) {
        auto* self = BrowserWindow::fromWindowId(edit->window);
        if (!self || g_strcmp0(response, "done"))
            return;
        const std::string name = gtk_editable_get_text(edit->name);
        const std::string icon = gtk_editable_get_text(edit->icon);
        if (!edit->fresh) {
            browser().renameSpace(edit->space, name, icon);
            const guint chosen = adw_combo_row_get_selected(ADW_COMBO_ROW(edit->hours));
            browser().setSpaceHours(edit->space, chosen && chosen <= std::size(summit::kCloseUnusedChoices) ? summit::kCloseUnusedChoices[chosen - 1] : -1);
            return;
        }
        Tab* tab = edit->moving ? self->fModel->find(edit->moving) : nullptr;
        if ((!edit->moving || tab) && !self->fModel->newSpace(name, icon, tab))
            self->notice("There can be at most " + std::to_string(summit::kMaxSpaces) + " spaces.");
    }), edit, +[](gpointer edit, GClosure*) { delete static_cast<Edit*>(edit); }, G_CONNECT_DEFAULT);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), name);
}

} // namespace summit::gnome
