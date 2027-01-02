// Summit for GNOME: how the main menu and the tab menu are laid out. Their
// commands are the window's actions (installActions and the others); the parts
// that change are filled as a menu opens (fillMainMenus, "setup-menu").
//
// GNOME's guidelines ask for a short main menu: what is used often is in it,
// the rest one level down, by what it is about: the page (Print, Save and
// Share; Page Tools), the window (View), and Summit (More Tools). Every item
// is in one place. All of it fits a screen 768 points high: a new item
// goes into a submenu.
#include "BrowserWindow.h"

#include "core/Zoom.h"

namespace summit::gnome {

namespace {

// The menus own their parts: these pointers live as long as MENU.
GMenu* Section(GMenu* menu, const char* label = nullptr)
{
    auto* section = g_menu_new();
    g_menu_append_section(menu, label, G_MENU_MODEL(section));
    g_object_unref(section);
    return section;
}

GMenu* Submenu(GMenu* menu, const char* label)
{
    auto* submenu = g_menu_new();
    g_menu_append_submenu(menu, label, G_MENU_MODEL(submenu));
    g_object_unref(submenu);
    return submenu;
}

void Add(GMenu* menu, const char* label, const char* action)
{
    g_menu_append(menu, label, action);
}

void Add(GMenu* menu, const char* label, const char* action, const char* target)
{
    auto* item = g_menu_item_new(label, nullptr);
    g_menu_item_set_action_and_target(item, action, "s", target);
    g_menu_append_item(menu, item);
    g_object_unref(item);
}

// Only there while it can be used: for what few windows or tabs ever have.
void AddIfEnabled(GMenu* menu, const char* label, const char* action)
{
    auto* item = g_menu_item_new(label, action);
    g_menu_item_set_attribute(item, "hidden-when", "s", "action-disabled");
    g_menu_append_item(menu, item);
    g_object_unref(item);
}

GtkWidget* RowButton(const char* icon, const char* name, const char* action)
{
    auto* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_add_css_class(button, "flat");
    gtk_widget_add_css_class(button, "circular");
    gtk_widget_set_tooltip_text(button, name);
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
    return button;
}

} // namespace

// The zoom row: its buttons leave the menu open, so that a page is zoomed in
// steps; the percentage goes back to the actual size.
GtkWidget* BrowserWindow::buildZoomRow()
{
    auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(row, "summit-zoom-row");
    auto* label = gtk_label_new("Zoom");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_box_append(GTK_BOX(row), label);
    gtk_box_append(GTK_BOX(row), RowButton("zoom-out-symbolic", "Zoom Out", "win.zoom-out"));
    fZoomButton = gtk_button_new_with_label("100%");
    gtk_widget_add_css_class(fZoomButton, "flat");
    gtk_widget_add_css_class(fZoomButton, "numeric");
    gtk_widget_set_tooltip_text(fZoomButton, "Actual Size");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fZoomButton), "win.zoom-reset");
    gtk_box_append(GTK_BOX(row), fZoomButton);
    gtk_box_append(GTK_BOX(row), RowButton("zoom-in-symbolic", "Zoom In", "win.zoom-in"));
    auto* separator = gtk_separator_new(GTK_ORIENTATION_VERTICAL);
    gtk_box_append(GTK_BOX(row), separator);
    gtk_box_append(GTK_BOX(row), RowButton("view-fullscreen-symbolic", "Full Screen", "win.fullscreen"));
    return row;
}

void BrowserWindow::updateZoomRow()
{
    if (!fZoomButton)
        return;
    const auto* tab = selectedTab();
    const auto text = summit::ZoomLabel(tab ? tab->zoom() : 1.0);
    gtk_button_set_label(GTK_BUTTON(fZoomButton), text.c_str());
    gtk_accessible_update_property(GTK_ACCESSIBLE(fZoomButton), GTK_ACCESSIBLE_PROPERTY_LABEL,
        ("Zoom " + text + ", back to actual size").c_str(), -1);
}

GtkWidget* BrowserWindow::buildMainMenu()
{
    const bool isPrivate = fModel->isPrivate();
    auto* menu = g_menu_new();

    auto* open = Section(menu);
    Add(open, "New Tab", "win.new-tab");
    // Containers (#528): none in private and Tor windows. Filled again as
    // extensions change them (containersChanged).
    if (!isPrivate) {
        fContainersMenu = Submenu(open, "New Container Tab");
        containersChanged();
    }
    Add(open, "New Window", "app.new-window");
    Add(open, "New Private Window", "app.new-private-window");
    Add(open, "New Private Window with Tor", "app.new-tor-window");
    if (fModel->isTor())
        Add(open, "New Tor Connection for This Site", "win.new-tor-connection");
    // In a web app's window: its page in a browser window.
    AddIfEnabled(open, "Open in Summit", "win.open-in-browser");

    {
        auto* item = g_menu_item_new(nullptr, nullptr);
        g_menu_item_set_attribute(item, "custom", "s", "zoom");
        g_menu_append_item(Section(menu), item);
        g_object_unref(item);
    }

    // What Summit keeps.
    auto* library = Section(menu);
    {
        auto* history = Submenu(library, "History");
        auto* part = Section(history);
        Add(part, "Show History", "win.history");
        Add(part, "Home", "win.home");
        // Its button leaves a narrow window's header bar.
        Add(part, "Forward", "win.forward");
        part = Section(history);
        Add(part, "Reopen Closed Tab", "win.reopen-tab");
        if (!isPrivate) {
            // Tabs the clean-up closed (#633), filled as the menu opens.
            fCleanedMenu = Submenu(part, "Recently Cleaned");
            Add(part, "Tabs from Other Devices", "win.device-tabs");
        }
        Add(Section(history), "Clear History and Website Data…", "app.clear-data");
    }
    // Their commands, then the bookmarks and the unread pages (fillMainMenus).
    fBookmarksMenu = Submenu(library, "Bookmarks");
    // Inside Bookmarks, which is made anew each time.
    fReadingMenu = g_menu_new();
    g_object_set_data_full(G_OBJECT(fWindow), "summit-reading-menu", fReadingMenu, g_object_unref);
    Add(library, "Downloads", "win.downloads");
    Add(library, "Extensions", "win.extensions");

    auto* page = Section(menu);
    Add(page, "Find…", "win.find");
    {
        auto* share = Submenu(page, "Print, Save and Share");
        auto* part = Section(share);
        Add(part, "Print…", "win.print");
        Add(part, "Save Page As…", "win.save-page");
        Add(part, "Save as PDF…", "win.save-pdf");
        Add(part, "Install as App…", "win.install-app");
        part = Section(share);
        Add(part, "Capture Visible Page", "win.capture-visible");
        Add(part, "Capture Full Page", "win.capture-page");
        Add(part, "Capture Area", "win.capture-area");
        part = Section(share);
        Add(part, "Copy Address", "win.copy-address");
        Add(part, "Copy Clean Link", "win.copy-clean-link");
        Add(part, "Copy Link with Highlight", "win.copy-highlight-link");
        Add(part, "Copy as Markdown", "win.copy-markdown");
        part = Section(share);
        Add(part, "Share…", "win.share");
        Add(part, "E-mail Page Address", "win.email-page");
        // Send to Device for this page (#725), filled as the menu opens.
        if (!isPrivate)
            fSendPageMenu = Section(part);
    }
    {
        auto* tools = Submenu(page, "Page Tools");
        auto* part = Section(tools);
        Add(part, "Reader View", "win.reader");
        Add(part, "Translate Page…", "win.translate-page");
        Add(part, "Translate Text…", "win.translate-text");
        // The page's largest video (as air/OS's View menu).
        Add(part, "Picture in Picture", "win.picture-in-picture", "largest");
        fPageOffersMenu = Section(part);
        part = Section(tools);
        Add(part, "Start Speaking", "win.start-speaking");
        Add(part, "Stop Speaking", "win.stop-speaking");
        part = Section(tools);
        Add(part, "Find and Replace…", "win.find-replace");
        Add(part, "Use Selection for Find", "win.find-selection");
        Add(part, "Jump to Selection", "win.jump-to-selection");
        // As air/OS's Edit menu (also Preferences › Browsing).
        Add(part, "Check Spelling While Typing", "win.spell-checking");
        part = Section(tools, "This Site");
        Add(part, "Page Tweaks…", "win.page-tweaks");
        Add(part, "Dark Page", "win.dark-page-site");
        Add(part, "Automatic Picture in Picture", "win.auto-pip-site");
        Add(part, "Hardened Mode", "win.hardened");
    }

    {
        auto* view = Submenu(page, "View");
        auto* part = Section(view);
        Add(part, "Bookmarks Bar", "win.bookmarks-bar");
        Add(part, "Vertical Tabs", "win.vertical-tabs");
        Add(part, "Collapse Sidebar", "win.collapse-tabs");
        auto* sides = Section(Submenu(part, "Sidebar"));
        Add(sides, "Left", "win.sidebar-place::left");
        Add(sides, "Right", "win.sidebar-place::right");
        Add(part, "Compact Mode", "win.compact-mode");
        Add(part, "Focus Mode", "win.focus-mode");
        Add(part, "Dark Pages", "win.dark-pages");
        auto* reader = readerMenu();
        g_menu_append_submenu(part, "Reader Appearance", G_MENU_MODEL(reader));
        g_object_unref(reader);
        part = Section(view);
        // Spaces ▸ (#685), filled as the menu opens.
        fSpacesMenu = Section(part);
        // Tab tiling (#336).
        auto* tiling = Submenu(part, "Tiling");
        auto* tiles = Section(tiling);
        Add(tiles, "Tile with Previous Tab", "win.tile-previous-tab");
        Add(tiles, "Untile", "win.untile");
        tiles = Section(tiling);
        Add(tiles, "Side by Side", "win.tile-arrange", "side-by-side");
        Add(tiles, "Stacked", "win.tile-arrange", "stacked");
        Add(tiles, "Grid", "win.tile-arrange", "grid");
        tiles = Section(tiling);
        Add(tiles, "Next Tile", "win.next-tile");
        Add(tiles, "Previous Tile", "win.previous-tile");
        Add(tiles, "Follower Mode", "win.tile-follower");
        // The extensions' sidebars (#389), filled as the menu opens.
        fSidebarMenu = Submenu(part, "Extension Sidebar");
        if (!isPrivate)
            Add(part, "New Live Folder…", "win.new-live-folder");
        if (!fModel->isTor())
            Add(part, "New Small Window", "win.new-small-window");
        // Accessibility aids, as air/OS's View menu (Browser::setAid).
        auto* aids = Submenu(Section(view), "Accessibility");
        Add(aids, "Caret Browsing", "win.aid-caret-browsing");
        Add(aids, "Zoom Text Only", "win.aid-zoom-text-only");
        Add(aids, "Reduce Motion", "win.aid-reduce-motion");
        Add(aids, "Increase Contrast", "win.aid-increase-contrast");
        Add(aids, "Override Page Colors", "win.aid-override-colors");
    }
    {
        auto* tools = Submenu(page, "More Tools");
        auto* part = Section(tools);
        // Profiles (#157): each opens a window of its own Summit.
        fProfilesMenu = Submenu(part, "Profiles");
        Add(part, "Open File…", "win.open-file");
        Add(part, "Import from Another Browser…", "win.import-browser");
        Add(part, "Export Bookmarks…", "win.export-bookmarks");
        Add(part, "Export Spaces…", "win.export-spaces");
        part = Section(tools);
        Add(part, "Privacy Report", "win.privacy-report");
        Add(part, "Lock Private Windows", "win.lock-private-windows");
        fVpnMenu = Section(part);
        part = Section(tools);
        Add(part, "Task Manager", "win.task-manager");
        Add(part, "View Page Source", "win.view-source");
        Add(part, "Web Inspector", "win.inspector");
        Add(part, "Responsive Design Mode", "win.responsive-design");
        part = Section(tools);
        Add(part, "Run Setup Again…", "win.run-setup");
        Add(part, "Check for Updates…", "win.check-updates");
        Add(part, "Quit", "app.quit");
    }

    auto* app = Section(menu);
    Add(app, "Preferences", "app.preferences");
    Add(app, "Keyboard Shortcuts", "win.show-help-overlay");
    Add(app, "About Summit", "app.about");

    auto* button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(button), "open-menu-symbolic");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(button), G_MENU_MODEL(menu));
    gtk_menu_button_set_primary(GTK_MENU_BUTTON(button), TRUE);
    gtk_widget_set_tooltip_text(button, "Main Menu");
    g_object_unref(menu);
    if (auto* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(button)); GTK_IS_POPOVER_MENU(popover))
        gtk_popover_menu_add_child(GTK_POPOVER_MENU(popover), buildZoomRow(), "zoom");
    g_signal_connect(button, "notify::active", G_CALLBACK(+[](GtkMenuButton* button, GParamSpec*, BrowserWindow* self) {
        if (gtk_menu_button_get_active(button))
            self->fillMainMenus();
    }), this);
    if (auto* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(button))) {
        // What had the keys before the menu takes them gets them back when it
        // closes (#1204), as from a menu bar: GTK leaves them to the button.
        const auto id = GSIZE_TO_POINTER(fModel->id());
        g_signal_connect(popover, "map", G_CALLBACK(+[](GtkWidget*, gpointer id) {
            auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(id));
            if (!self)
                return;
            auto* focus = gtk_root_get_focus(GTK_ROOT(self->fWindow));
            g_set_weak_pointer(&self->fMenuFocus, self->focusInMenuButton() ? nullptr : focus);
        }), id);
        g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover*, gpointer id) {
            // After what was chosen, which can have moved them itself.
            g_idle_add_once(LeaveMenuButton, id);
        }), id);
    }
    return button;
}

void BrowserWindow::LeaveMenuButton(gpointer id)
{
    auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(id));
    if (!self || !self->fMenuFocus)
        return;
    // A dialog from the menu gives the keys to the button when it closes.
    if (auto* dialog = adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(self->fWindow))) {
        g_signal_connect(dialog, "closed", G_CALLBACK(+[](AdwDialog*, gpointer id) { g_idle_add_once(LeaveMenuButton, id); }), id);
        return;
    }
    auto* wanted = self->fMenuFocus;
    g_clear_weak_pointer(&self->fMenuFocus);
    if ((self->focusInMenuButton() || !gtk_root_get_focus(GTK_ROOT(self->fWindow))) && gtk_widget_get_mapped(wanted))
        gtk_widget_grab_focus(wanted);
}

// Its popover is a child of it.
bool BrowserWindow::focusInMenuButton() const
{
    auto* focus = gtk_root_get_focus(GTK_ROOT(fWindow));
    return focus && (focus == fMenuButton || gtk_widget_is_ancestor(focus, fMenuButton));
}

// The tab menu: the tab, where it can go, its address, more about it and all
// tabs, and closing. The parts that depend on the tab are filled as it opens.
GMenu* BrowserWindow::buildTabMenu()
{
    const bool isPrivate = fModel->isPrivate();
    auto* menu = g_menu_new();

    auto* tab = Section(menu);
    Add(tab, "Reload", "win.tab-reload");
    Add(tab, "Duplicate Tab", "win.tab-duplicate");
    Add(tab, "Rename Tab…", "win.rename-tab");
    Add(tab, "Pin Tab", "win.tab-pinned");
    fPinMenu = Section(tab);
    Add(tab, "Mute Tab", "win.tab-muted");
    fMuteMenu = Section(tab);

    auto* place = Section(menu);
    // Tab groups, as air/OS's: a new one or one of the window's; for a
    // grouped tab its group's items too, and for a pinned one its folder's.
    fGroupMenu = g_menu_new(); // in fGroupSection while the tab is not pinned
    fGroupSection = Section(place);
    AddIfEnabled(place, "Remove from Group", "win.tab-group-remove");
    fTabMoveMenu = Submenu(place, "Move Tab to");
    // Containers (#634, #635): none in private and Tor windows.
    fContainerSection = Section(place);
    // Tab tiling (#336): the window's other tabs.
    fTileWithSection = Section(place);
    AddIfEnabled(place, "Untile Tab", "win.tab-untile");

    auto* address = Section(menu);
    // Copy Address, or Copy Addresses for highlighted tabs (#633).
    fCopyAddressMenu = Section(address);
    fSendTabMenu = Section(address);

    auto* more = Section(menu);
    {
        auto* about = Submenu(more, "More for This Tab");
        auto* part = Section(about);
        Add(part, "Change Icon…", "win.tab-icon");
        Add(part, "Show Tab Details", "win.tab-details");
        // As air/OS's tab menu: frees what the page holds; it loads again
        // when selected.
        Add(part, "Unload Tab", "win.tab-unload");
        // Off the record (#345), and Forget This Site… (#328).
        part = Section(about);
        fOtrSection = Section(part);
        if (!isPrivate)
            Add(part, "Forget This Site…", "win.tab-forget-site");
    }
    {
        auto* all = Submenu(more, "All Tabs");
        auto* part = Section(all);
        Add(part, "Tidy Tabs", "win.tidy-tabs");
        Add(part, "Sort by Site", "win.tab-sort", "site");
        Add(part, "Sort by Title", "win.tab-sort", "title");
        part = Section(all);
        Add(part, "Bookmark All Tabs", "win.bookmark-all-tabs");
        Add(part, "Unload Other Tabs", "win.tab-unload-others");
        Add(part, "Close Duplicate Tabs", "win.tab-close-duplicates");
        fMergeSection = Section(all);
    }

    // Undo and Redo of tab changes (#724), while there are any.
    fTabUndoMenu = Section(menu);

    auto* close = Section(menu);
    Add(close, "Close Tab", "win.tab-close");
    Add(close, "Close Other Tabs", "win.tab-close-others");
    Add(close, "Close Tabs to the Left", "win.tab-close-left");
    Add(close, "Close Tabs to the Right", "win.tab-close-right");
    Add(close, "Reopen Closed Tab", "win.reopen-tab");
    return menu;
}

} // namespace summit::gnome
