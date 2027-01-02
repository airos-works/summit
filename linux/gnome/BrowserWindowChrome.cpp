// Summit for GNOME: Compact Mode and Focus Mode (#686), as air/OS's
// (src/ui/BrowserWindowCompact.cpp); the shared part is
// linux/common/WindowChrome.cpp. While a mode is on the pages reach the
// window's top edge and the top bars slide over them (AdwToolbarView's
// extend-content-to-top-edge), so showing them does not lay the page out
// again; the vertical tabs' sidebar pushes it aside. docs/browser-ui.md.
#include "BrowserWindow.h"
#include "SlidePane.h"
#include "WebViewWidget.h"

#include <algorithm>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::gnome {

namespace {

// A menu, a panel or an extension's popup open somewhere under WIDGET.
bool PopoverOpen(GtkWidget* widget)
{
    for (GtkWidget* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child)) {
        if (!gtk_widget_get_visible(child))
            continue;
        if (GTK_IS_POPOVER(child) ? gtk_widget_get_mapped(child) : PopoverOpen(child))
            return true;
    }
    return false;
}

} // namespace

void BrowserWindow::installChrome()
{
    // Focus Mode's thin line along the window's top: the toolbar is up there.
    {
        static bool styled = false;
        if (!styled) {
            styled = true;
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider,
                ".summit-reveal-strip { background-color: alpha(@window_fg_color, 0.22); min-height: 3px; }");
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
    }
    fRevealStrip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(fRevealStrip, "summit-reveal-strip");
    gtk_widget_set_valign(fRevealStrip, GTK_ALIGN_START);
    gtk_widget_set_can_target(fRevealStrip, FALSE);
    gtk_widget_set_visible(fRevealStrip, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(fActionOverlay), fRevealStrip);

    // Every pointer move in the window, the page's included, and those of a
    // drag (a tab from this strip or another window's).
    auto moved = +[](GtkEventController* controller, double x, double y, BrowserWindow* self) {
        if (!self->fModel || !self->fModel->chromeTracksPointer())
            return;
        auto* window = gtk_event_controller_get_widget(controller);
        graphene_point_t in = GRAPHENE_POINT_INIT(static_cast<float>(x), static_cast<float>(y)), out;
        if (!gtk_widget_compute_point(window, self->fActionOverlay, &in, &out))
            return;
        // No button is down any more (a drag's release goes to the drag).
        if (GTK_IS_EVENT_CONTROLLER_MOTION(controller)
            && !(gtk_event_controller_get_current_event_state(controller) & (GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK)))
            self->fChromePressed = false;
        self->fModel->chromePointerMoved(out.x, out.y, gtk_widget_get_width(self->fActionOverlay), gtk_widget_get_height(self->fActionOverlay));
    };
    auto left = +[](GtkEventController*, BrowserWindow* self) {
        if (self->fModel)
            self->fModel->chromePointerLeft();
    };
    for (auto* controller : { gtk_event_controller_motion_new(), gtk_drop_controller_motion_new() }) {
        gtk_event_controller_set_propagation_phase(controller, GTK_PHASE_CAPTURE);
        // Not "enter": it also comes when a menu closes, with a place the
        // pointer may never have been at.
        g_signal_connect(controller, "motion", G_CALLBACK(moved), this);
        g_signal_connect(controller, "leave", G_CALLBACK(left), this);
        gtk_widget_add_controller(fWindow, controller);
    }
    auto* buttons = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(buttons, GTK_PHASE_CAPTURE);
    g_signal_connect(buttons, "event", G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* event, BrowserWindow* self) -> gboolean {
        const auto type = gdk_event_get_event_type(event);
        if (type == GDK_BUTTON_RELEASE || type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL)
            self->fChromePressed = false;
        else if ((type == GDK_BUTTON_PRESS || type == GDK_TOUCH_BEGIN) && self->fModel && self->fModel->chromeTracksPointer()) {
            const auto use = self->chromeExtent();
            double x = 0;
            double y = 0;
            gdk_event_get_position(event, &x, &y);
            const auto shown = self->fModel->chromeShown();
            self->fChromePressed = (shown.top && y <= use.top) || (shown.side && (Browser::shared().sidebarOnRight() ? gtk_widget_get_width(self->fWindow) - x : x) <= use.side);
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(fWindow, buttons);

    // The sidebar begins under the bars while both are revealed.
    g_signal_connect(fToolbarView, "notify::top-bar-height", G_CALLBACK(+[](AdwToolbarView*, GParamSpec*, BrowserWindow* self) {
        self->placeSidebar();
        self->slideBars();
    }), this);
    // Going on from the address field with Tab: the sidebar shows as well,
    // to be reached by the keyboard.
    g_signal_connect(fWindow, "notify::focus-widget", G_CALLBACK(+[](GtkWindow* window, GParamSpec*, BrowserWindow* self) {
        if (self->fModel && self->fModel->chromeHides() && gtk_window_get_focus_visible(window) && self->focusInChrome() && !self->addressHasFocus())
            self->fModel->revealChrome(true, true);
    }), this);

    for (const char* name : { "compact-mode", "focus-mode" }) {
        const bool compact = !strcmp(name, "compact-mode");
        auto* toggle = g_simple_action_new_stateful(name, nullptr, g_variant_new_boolean(compact ? fModel->compactMode() : fModel->focusMode()));
        g_signal_connect(toggle, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, BrowserWindow* self) {
            if (!self->fModel)
                return;
            if (!strcmp(g_action_get_name(G_ACTION(action)), "compact-mode"))
                self->fModel->setCompactMode(!self->fModel->compactMode());
            else
                self->fModel->setFocusMode(!self->fModel->focusMode());
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(toggle));
        g_object_unref(toggle);
    }
    chromeChanged();
}

BrowserWindow::ChromeInUse BrowserWindow::chromeExtent() const
{
    ChromeInUse use;
    use.top = fBarsSliding ? fBarsHeight : adw_toolbar_view_get_top_bar_height(ADW_TOOLBAR_VIEW(fToolbarView));
    use.side = gtk_widget_get_visible(fTabSidebar) ? gtk_widget_get_width(fTabSidebar) : 0;
    return use;
}

// The keyboard's focus is in the bars or the sidebar.
bool BrowserWindow::focusInChrome() const
{
    auto* focus = gtk_root_get_focus(GTK_ROOT(fWindow));
    if (!focus)
        return false;
    for (GtkWidget* part : { fTitleBar, fToolbar, fBookmarksRow, fTabSidebar })
        if (part && (focus == part || gtk_widget_is_ancestor(focus, part)))
            return true;
    return false;
}

BrowserWindow::ChromeInUse BrowserWindow::chromeInUse()
{
    auto use = chromeExtent();
    use.held = fChromePressed || fChromeWanted || addressHasFocus()
        // Reached with Tab, not left focused by a click.
        || (gtk_window_get_focus_visible(GTK_WINDOW(fWindow)) && focusInChrome())
        || adw_tab_view_get_is_transferring_page(ADW_TAB_VIEW(fTabView))
        || adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(fWindow)) || PopoverOpen(fWindow);
    return use;
}

void BrowserWindow::placeSidebar()
{
    if (!fModel || !fTabSidebar)
        return;
    const int height = fModel->chromeModeHides() ? adw_toolbar_view_get_top_bar_height(ADW_TOOLBAR_VIEW(fToolbarView)) : 0;
    if (gtk_widget_get_margin_top(fTabSidebar) != height)
        gtk_widget_set_margin_top(fTabSidebar, height);
}

// The page begins where the bars end, in every step of their slide.
void BrowserWindow::slideBars()
{
    if (!fSlidePane)
        return;
    const int height = adw_toolbar_view_get_top_bar_height(ADW_TOOLBAR_VIEW(fToolbarView));
    SetSlidePaneOffset(fSlidePane, fBarsSliding ? height : 0);
    // They are back: now the page gets its size below them.
    if (fBarsSliding && fBarsBack && height >= fBarsHeight && fModel && !fModel->chromeScrolledAway()) {
        g_source_remove(fBarsBack);
        fBarsBack = g_idle_add(+[](gpointer data) -> gboolean {
            auto* self = static_cast<BrowserWindow*>(data);
            self->fBarsBack = 0;
            self->fBarsSliding = false;
            self->chromeChanged();
            return G_SOURCE_REMOVE;
        }, this);
    }
}

void BrowserWindow::chromeChanged()
{
    if (!fModel || !fRevealStrip)
        return;
    const auto shown = fModel->chromeShown();
    for (const auto& [name, on] : { std::pair { "compact-mode", fModel->compactMode() }, std::pair { "focus-mode", fModel->focusMode() } })
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), name)) {
            g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(on));
            g_simple_action_set_enabled(G_SIMPLE_ACTION(action), fModel->type() != "popup");
        }
    // The focus does not stay in bars that go.
    if (!shown.top && focusInChrome())
        focusPage();
    const bool away = fModel->chromeScrolledAway() && !fFullscreenPage;
    if (fBarsBack)
        g_source_remove(std::exchange(fBarsBack, 0));
    if (away && !fBarsSliding) {
        fBarsSliding = true;
        fBarsHeight = adw_toolbar_view_get_top_bar_height(ADW_TOOLBAR_VIEW(fToolbarView));
    } else if (fModel->chromeModeHides() || fFullscreenPage) {
        fBarsSliding = false;
    } else if (!away && fBarsSliding) {
        // Back in their place soon (slideBars), or surely by then.
        fBarsBack = g_timeout_add(500, +[](gpointer data) -> gboolean {
            auto* self = static_cast<BrowserWindow*>(data);
            self->fBarsBack = 0;
            self->fBarsSliding = false;
            self->chromeChanged();
            return G_SOURCE_REMOVE;
        }, this);
    }
    slideBars();
    adw_toolbar_view_set_extend_content_to_top_edge(ADW_TOOLBAR_VIEW(fToolbarView), fModel->chromeModeHides() || fBarsSliding);
    adw_toolbar_view_set_reveal_top_bars(ADW_TOOLBAR_VIEW(fToolbarView), !fFullscreenPage && shown.top);
    gtk_widget_set_visible(fRevealStrip, shown.strip && !fFullscreenPage);
    if (!shown.status)
        gtk_widget_set_visible(fStatus, FALSE);
    updateTabLayout();
    placeSidebar();
}

void BrowserWindow::focusPage()
{
    auto* tab = selectedTab();
    if (auto* page = tab ? webWidget(*tab) : nullptr)
        gtk_widget_grab_focus(page);
    else
        gtk_window_set_focus(GTK_WINDOW(fWindow), nullptr);
}

// Runs THEN with the top bars shown and in their place: at once, or when
// hidden ones have slid in (a menu asked for with the keyboard opens at its
// button).
void BrowserWindow::withChrome(std::function<void()> then)
{
    if (!fModel || !fModel->chromeHides() || (fModel->chromeShown().top && !fChromeWanted)) {
        then();
        return;
    }
    struct Wait {
        uint64_t window;
        std::function<void()> then;
        int height = -1, frames = 0;
    };
    ++fChromeWanted;
    fModel->revealChrome(true);
    gtk_widget_add_tick_callback(fWindow, +[](GtkWidget*, GdkFrameClock*, gpointer data) -> gboolean {
        auto* wait = static_cast<Wait*>(data);
        auto* self = BrowserWindow::fromWindowId(wait->window);
        if (!self)
            return G_SOURCE_REMOVE;
        const int height = self->fAddressAside ? gtk_widget_get_height(self->fSideAddress) : adw_toolbar_view_get_top_bar_height(ADW_TOOLBAR_VIEW(self->fToolbarView));
        const bool settled = height > 0 && height == wait->height;
        wait->height = height;
        if (!settled && ++wait->frames < 60)
            return G_SOURCE_CONTINUE;
        --self->fChromeWanted;
        wait->then();
        return G_SOURCE_REMOVE;
    }, new Wait { fModel->id(), std::move(then) }, [](gpointer data) { delete static_cast<Wait*>(data); });
}

// Escape in the bars (not in the address field or a menu) goes back to the
// page, and F10 opens the main menu of hidden bars.
bool BrowserWindow::chromeKey(guint keyval, GdkModifierType state)
{
    if (!fModel || !fModel->chromeHides())
        return false;
    if (keyval == GDK_KEY_F10 && !(state & gtk_accelerator_get_default_mod_mask()) && !fModel->chromeShown().top) {
        withChrome([this] {
            gtk_menu_button_popup(GTK_MENU_BUTTON(fMenuButton));
            // Closed without a choice, the menu gives the focus back to the
            // page it was called from, and the bars go again.
            if (auto* menu = gtk_menu_button_get_popover(GTK_MENU_BUTTON(fMenuButton)))
                g_signal_connect(menu, "closed", G_CALLBACK(+[](GtkPopover* menu, gpointer id) {
                    g_signal_handlers_disconnect_matched(menu, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, id);
                    g_idle_add_once([](gpointer id) {
                        auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(id));
                        if (self && self->focusInChrome() && !self->addressHasFocus() && !adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(self->fWindow)))
                            self->focusPage();
                    }, id);
                }), GSIZE_TO_POINTER(fModel->id()));
        });
        return true;
    }
    if (keyval == GDK_KEY_Escape && focusInChrome() && !addressHasFocus()) {
        if (gtk_widget_get_ancestor(gtk_root_get_focus(GTK_ROOT(fWindow)), GTK_TYPE_POPOVER))
            return false;
        focusPage();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- the address field in the sidebar

// Moves the toolbar's parts to the vertical tabs' sidebar and back (#1036).
void BrowserWindow::placeAddress()
{
    const bool aside = fModel && fModel->addressInSidebar();
    // (Not before the window is built.)
    if (aside == fAddressAside || !fSuggestions)
        return;
    if (addressHasFocus()) {
        fMovingAddress = true;
        if (!gtk_editable_get_selection_bounds(GTK_EDITABLE(fAddress), &fMovedFrom, &fMovedTo))
            fMovedFrom = fMovedTo = gtk_editable_get_position(GTK_EDITABLE(fAddress));
    }
    fAddressAside = aside;
    hideSuggestions();
    for (auto* part : { fNavigation, fShield, fAddressArea, fMenuButton, fToolbarEnd })
        g_object_ref(part);
    auto* row = gtk_window_handle_get_child(GTK_WINDOW_HANDLE(fSideBar));
    if (aside) {
        auto* header = ADW_HEADER_BAR(fToolbar);
        for (auto* part : { fNavigation, fShield, fMenuButton, fToolbarEnd })
            adw_header_bar_remove(header, part);
        adw_header_bar_set_title_widget(header, nullptr);
        gtk_box_insert_child_after(GTK_BOX(row), fNavigation, gtk_widget_get_first_child(row));
        gtk_box_insert_child_after(GTK_BOX(row), fMenuButton, gtk_widget_get_prev_sibling(gtk_widget_get_last_child(row)));
        gtk_box_append(GTK_BOX(fSideAddress), fShield);
        gtk_box_append(GTK_BOX(fSideAddress), fAddressArea);
        gtk_box_insert_child_after(GTK_BOX(fTabHeader), fToolbarEnd, fCollapseTabs);
    } else {
        gtk_box_remove(GTK_BOX(row), fNavigation);
        gtk_box_remove(GTK_BOX(row), fMenuButton);
        gtk_box_remove(GTK_BOX(fSideAddress), fShield);
        gtk_box_remove(GTK_BOX(fSideAddress), fAddressArea);
        gtk_box_remove(GTK_BOX(fTabHeader), fToolbarEnd);
        auto* header = ADW_HEADER_BAR(fToolbar);
        adw_header_bar_pack_start(header, fNavigation);
        adw_header_bar_pack_start(header, fShield);
        adw_header_bar_set_title_widget(header, fAddressArea);
        adw_header_bar_pack_end(header, fMenuButton);
        adw_header_bar_pack_end(header, fToolbarEnd);
    }
    for (auto* part : { fNavigation, fShield, fAddressArea, fMenuButton, fToolbarEnd })
        g_object_unref(part);
    gtk_box_set_spacing(GTK_BOX(fNavigation), aside ? 0 : 6);
    gtk_box_set_spacing(GTK_BOX(fToolbarEnd), aside ? 0 : 6);
    gtk_widget_set_halign(fSuggestions, aside ? GTK_ALIGN_START : GTK_ALIGN_FILL);
    gtk_widget_set_visible(fSideBar, aside);
    gtk_widget_set_visible(fSideAddress, aside);
    limitTabPane();
    applySlots();
    extensionActionsChanged();
}

// Once its new place shows (updateTabLayout). What is typed goes on: the
// field hears nothing of the move, and its text is not selected.
void BrowserWindow::refocusAddress()
{
    if (!fMovingAddress)
        return;
    if (auto* text = gtk_editable_get_delegate(GTK_EDITABLE(fAddress)); GTK_IS_TEXT(text))
        gtk_text_grab_focus_without_selecting(GTK_TEXT(text));
    gtk_editable_select_region(GTK_EDITABLE(fAddress), fMovedFrom, fMovedTo);
    fMovingAddress = false;
    if (!addressHasFocus()) {
        fEditingAddress = false;
        updateAddress(true);
    }
}

// The sidebar is at least as wide as the buttons in it, but for a drag of its
// edge, which can collapse it.
void BrowserWindow::limitTabPane()
{
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fTabSidebar),
        fAddressAside && !fTabPanePressed ? GTK_POLICY_NEVER : GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
}

// ---------------------------------------------------------------- narrow windows

GtkWidget* BrowserWindow::headerSlot(GtkWidget* button, int gives)
{
    // The button hides and shows itself for its own reasons.
    auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_append(GTK_BOX(box), button);
    gtk_widget_set_visible(box, gtk_widget_get_visible(button));
    fSlots.push_back({ box, button, gives });
    g_signal_connect(button, "notify::visible", G_CALLBACK(+[](GtkWidget*, GParamSpec*, BrowserWindow* self) { self->applySlots(); }), this);
    if (GTK_IS_MENU_BUTTON(button))
        g_signal_connect(button, "notify::active", G_CALLBACK(+[](GtkWidget* button, GParamSpec*, BrowserWindow* self) {
            if (!gtk_menu_button_get_active(GTK_MENU_BUTTON(button)))
                self->hideRevealed(button);
        }), this);
    return box;
}

void BrowserWindow::applySlots()
{
    for (const auto& slot : fSlots)
        // Forward has its place in the sidebar.
        gtk_widget_set_visible(slot.box, gtk_widget_get_visible(slot.button)
            && (narrow() < slot.gives || slot.button == fRevealed || (fAddressAside && slot.button == fForward)));
}

void BrowserWindow::setNarrow(int narrow)
{
    if (fNarrow == narrow)
        return;
    const bool collapsed = sidebarCollapsed();
    fNarrow = narrow;
    if (fModel)
        fModel->setNarrow(narrow > 1);
    applySlots();
    extensionActionsChanged();
    gtk_editable_set_width_chars(GTK_EDITABLE(fAddress), narrow > 1 ? 3 : 8);
    if (sidebarCollapsed() != collapsed && Browser::shared().profile().verticalTabs)
        windowChromeChanged();
}

bool BrowserWindow::sidebarCollapsed() const
{
    return Browser::shared().profile().verticalTabsCollapsed || fNarrow > 1;
}

void BrowserWindow::addBreakpoints()
{
    // What a window with breakpoints has to be told.
    gtk_widget_set_size_request(fWindow, 320, 200);
    // The last one that fits counts.
    for (const auto& [condition, narrow] : { std::pair { "max-width: 760sp", 1 }, std::pair { "max-width: 540sp", 2 } }) {
        auto* breakpoint = adw_breakpoint_new(adw_breakpoint_condition_parse(condition));
        g_object_set_data(G_OBJECT(breakpoint), "summit-narrow", GINT_TO_POINTER(narrow));
        g_signal_connect(breakpoint, "apply", G_CALLBACK(+[](GObject* breakpoint, BrowserWindow* self) {
            self->setNarrow(GPOINTER_TO_INT(g_object_get_data(breakpoint, "summit-narrow")));
        }), this);
        g_signal_connect(breakpoint, "unapply", G_CALLBACK(+[](GObject*, BrowserWindow* self) { self->setNarrow(0); }), this);
        adw_application_window_add_breakpoint(ADW_APPLICATION_WINDOW(fWindow), breakpoint);
    }
}

void BrowserWindow::revealSlot(GtkWidget* button, std::function<void()> show)
{
    auto* box = gtk_widget_get_parent(button);
    if (!box || gtk_widget_get_visible(box))
        return show();
    fRevealed = button;
    applySlots();
    // At the second frame the button has its place, for the menu to point to.
    struct Wait { std::function<void()> show; int frames = 0; };
    gtk_widget_add_tick_callback(fWindow, [](GtkWidget*, GdkFrameClock*, gpointer data) -> gboolean {
        auto* wait = static_cast<Wait*>(data);
        if (++wait->frames < 2)
            return G_SOURCE_CONTINUE;
        wait->show();
        return G_SOURCE_REMOVE;
    }, new Wait { std::move(show) }, [](gpointer data) { delete static_cast<Wait*>(data); });
}

void BrowserWindow::hideRevealed(GtkWidget* button)
{
    if (fRevealed != button)
        return;
    fRevealed = nullptr;
    applySlots();
}

} // namespace summit::gnome
