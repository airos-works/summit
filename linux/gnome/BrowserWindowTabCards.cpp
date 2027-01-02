// Summit for GNOME: the card of the tab under the pointer (#713) and the
// cards of the tabs while Ctrl+Tab is held (#714). What they say is
// common/TabCards.cpp's. docs/browser-ui.md.
#include "Announce.h"
#include "BrowserWindow.h"

#include "common/Look.h"
#include "common/TabCards.h"

#include <algorithm>
#include <cstring>

using summit::desktop::Browser;
using summit::desktop::Tab;
using summit::desktop::TabCard;
using summit::desktop::TabCards;

namespace summit::gnome {

struct BrowserWindow::CardWidgets {
    // The hover card, made for the strip or the sidebar it points into.
    GtkWidget* popover = nullptr;
    GtkWidget *picture = nullptr, *title = nullptr, *address = nullptr, *state = nullptr, *pin = nullptr, *mute = nullptr;
    GtkWidget *media = nullptr, *play = nullptr, *position = nullptr, *played = nullptr;
    gint64 moved = 0; // when the person moved the position
    uint64_t hovered = 0; // the tab under the pointer
    uint64_t shown = 0; // the tab whose card shows
    bool focused = false; // opened with Show Tab Details
    guint open = 0, leave = 0;
    // The switcher, over the window.
    GtkWidget* switcher = nullptr;
};

namespace {

Browser& browser()
{
    return Browser::shared();
}

GdkTexture* PictureTexture(const summit::desktop::Icon& icon)
{
    g_autoptr(GBytes) bytes = g_bytes_new(icon.pixels.data(), icon.pixels.size());
    return gdk_memory_texture_new(icon.width, icon.height, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, icon.stride);
}

// The picture at the size it is shown (the widget would ask for the pixels'
// size), as wide as the place, from the page's top.
GdkPaintable* CardPicture(const summit::desktop::Icon& icon, int width, int height)
{
    g_autoptr(GdkTexture) texture = PictureTexture(icon);
    auto* snapshot = gtk_snapshot_new();
    const auto place = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
    const float scale = std::max(static_cast<float>(width) / icon.width, static_cast<float>(height) / icon.height);
    const auto whole = GRAPHENE_RECT_INIT(0, 0, icon.width * scale, icon.height * scale);
    gtk_snapshot_push_clip(snapshot, &place);
    gtk_snapshot_append_scaled_texture(snapshot, texture, GSK_SCALING_FILTER_TRILINEAR, &whole);
    gtk_snapshot_pop(snapshot);
    const auto size = GRAPHENE_SIZE_INIT(static_cast<float>(width), static_cast<float>(height));
    return gtk_snapshot_free_to_paintable(snapshot, &size);
}

constexpr int kCardWidth = TabCards::kPictureWidth * 9 / 10, kCardHeight = TabCards::kPictureHeight * 9 / 10;

// The page of a tab's widget: the tab bar's own (AdwTab, which has it as a
// property) or a row or tile of the sidebar ("page").
AdwTabPage* PageOfWidget(GtkWidget* widget)
{
    if (auto* page = g_object_get_data(G_OBJECT(widget), "page"))
        return ADW_IS_TAB_PAGE(page) ? ADW_TAB_PAGE(page) : nullptr;
    if (strcmp(G_OBJECT_TYPE_NAME(widget), "AdwTab"))
        return nullptr;
    auto* property = g_object_class_find_property(G_OBJECT_GET_CLASS(widget), "page");
    if (!property || !g_type_is_a(property->value_type, ADW_TYPE_TAB_PAGE))
        return nullptr;
    AdwTabPage* page = nullptr;
    g_object_get(widget, "page", &page, nullptr);
    if (page)
        g_object_unref(page); // the tab holds it
    return page;
}

// The outermost widget of a tab at a place of the strip or the sidebar.
GtkWidget* TabWidgetAt(GtkWidget* container, double x, double y)
{
    GtkWidget* found = nullptr;
    for (auto* widget = gtk_widget_pick(container, x, y, GTK_PICK_DEFAULT); widget && widget != container; widget = gtk_widget_get_parent(widget))
        if (PageOfWidget(widget))
            found = widget;
    return found;
}

} // namespace

GtkWidget* BrowserWindow::tabWidgetAt(GtkWidget* container, double x, double y)
{
    return TabWidgetAt(container, x, y);
}

Tab* BrowserWindow::tabOfWidget(GtkWidget* widget) const
{
    auto* page = PageOfWidget(widget);
    return page ? tabForPage(page) : nullptr;
}

namespace {

GtkWidget* TabWidgetOf(GtkWidget* parent, AdwTabPage* page)
{
    for (auto* child = gtk_widget_get_first_child(parent); child; child = gtk_widget_get_next_sibling(child)) {
        if (!gtk_widget_get_mapped(child))
            continue;
        if (PageOfWidget(child) == page)
            return child;
        if (auto* found = TabWidgetOf(child, page))
            return found;
    }
    return nullptr;
}

GtkWidget* CardLabel(const char* css, PangoEllipsizeMode ellipsize)
{
    auto* label = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label), ellipsize);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 36);
    if (css)
        gtk_widget_add_css_class(label, css);
    return label;
}

} // namespace

void BrowserWindow::installTabCards()
{
    fCards = std::make_shared<CardWidgets>();
    static bool styled = false;
    if (!styled) {
        styled = true;
        auto* provider = gtk_css_provider_new();
        gtk_css_provider_load_from_string(provider,
            ".summit-tab-card > contents { padding: 10px; }"
            ".summit-card-picture { border-radius: 8px; background-color: alpha(currentColor, 0.07);"
            " box-shadow: 0 0 0 1px alpha(currentColor, 0.15); }"
            ".summit-tab-card scale { padding: 4px 2px; }"
            ".summit-switcher { background-color: @popover_bg_color; color: @popover_fg_color; border-radius: 16px; padding: 14px;"
            " box-shadow: 0 0 0 1px alpha(currentColor, 0.12), 0 8px 32px alpha(black, 0.35); }"
            ".summit-switcher .summit-switcher-card { padding: 8px; border-radius: 12px; }"
            ".summit-switcher .summit-switcher-card:hover { background-color: alpha(currentColor, 0.07); }"
            ".summit-switcher .summit-current { background-color: alpha(@accent_bg_color, 0.25);"
            " box-shadow: inset 0 0 0 2px @accent_bg_color; }"
            ".summit-switcher .summit-current:hover { background-color: alpha(@accent_bg_color, 0.32); }");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(provider);
    }
    for (auto* container : { fTabBar, fTabSidebar }) {
        auto* motion = gtk_event_controller_motion_new();
        gtk_event_controller_set_propagation_phase(motion, GTK_PHASE_CAPTURE);
        g_signal_connect(motion, "motion", G_CALLBACK(+[](GtkEventControllerMotion* motion, double x, double y, BrowserWindow* self) {
            self->tabHovered(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(motion)), x, y,
                gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(motion)));
        }), this);
        g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion*, BrowserWindow* self) { self->tabCardLeft(); }), this);
        gtk_widget_add_controller(container, motion);
        // A press is for the tab: its card goes, and stays away until the
        // pointer is on another one.
        auto* press = gtk_event_controller_legacy_new();
        gtk_event_controller_set_propagation_phase(press, GTK_PHASE_CAPTURE);
        g_signal_connect(press, "event", G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* event, BrowserWindow* self) -> gboolean {
            const auto type = gdk_event_get_event_type(event);
            if (type == GDK_BUTTON_PRESS || type == GDK_TOUCH_BEGIN || type == GDK_SCROLL)
                self->closeTabCard(true);
            return FALSE;
        }), this);
        gtk_widget_add_controller(container, press);
    }
}

void BrowserWindow::tabHovered(GtkWidget* container, double x, double y, GdkModifierType state)
{
    if (!fModel || fCards->focused)
        return;
    GtkWidget* widget = TabWidgetAt(container, x, y);
    Tab* tab = widget ? tabForPage(PageOfWidget(widget)) : nullptr;
    bool wanted = browser().profile().tabPreferences.hoverCards && fModel->type() == "normal";
    // A pin's row or tile has one while its page is loaded, else its tooltip.
    if (!widget && (widget = pinWidgetAt(container, x, y))) {
        tab = pinTabOf(widget);
        wanted = wanted && tab && !tab->unloaded();
    }
    // The card says what the tab's tooltip would.
    if (widget)
        gtk_widget_set_has_tooltip(widget, !wanted);
    if (!wanted || !tab || (state & (GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK)) || !gtk_window_is_active(GTK_WINDOW(fWindow))) {
        tabCardLeft();
        return;
    }
    if (fCards->leave && tab->id() == fCards->shown)
        g_source_remove(std::exchange(fCards->leave, 0));
    if (tab->id() == fCards->hovered)
        return;
    fCards->hovered = tab->id();
    if (fCards->open)
        g_source_remove(std::exchange(fCards->open, 0));
    if (fCards->leave)
        g_source_remove(std::exchange(fCards->leave, 0));
    // From card to card at once.
    if (fCards->shown) {
        showTabCard(tab->id(), false);
        return;
    }
    fCards->open = g_timeout_add(TabCards::kHoverDelay, [](gpointer id) -> gboolean {
        if (auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(id))) {
            self->fCards->open = 0;
            self->showTabCard(self->fCards->hovered, false);
        }
        return G_SOURCE_REMOVE;
    }, GSIZE_TO_POINTER(fModel->id()));
}

void BrowserWindow::tabCardLeft()
{
    if (!fModel || fCards->focused)
        return;
    fCards->hovered = 0;
    if (fCards->open)
        g_source_remove(std::exchange(fCards->open, 0));
    if (!fCards->shown || fCards->leave)
        return;
    // Time to reach the card.
    fCards->leave = g_timeout_add(TabCards::kLeaveDelay, [](gpointer id) -> gboolean {
        if (auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(id))) {
            self->fCards->leave = 0;
            self->closeTabCard(false);
        }
        return G_SOURCE_REMOVE;
    }, GSIZE_TO_POINTER(fModel->id()));
}

void BrowserWindow::closeTabCard(bool keepHovered)
{
    if (!fCards)
        return;
    for (guint* source : { &fCards->open, &fCards->leave })
        if (*source)
            g_source_remove(std::exchange(*source, 0));
    if (!keepHovered)
        fCards->hovered = 0;
    if (auto* popover = std::exchange(fCards->popover, nullptr)) {
        fCards->shown = 0;
        fCards->focused = false;
        browser().tabCards().watch(0);
        gtk_popover_popdown(GTK_POPOVER(popover));
        if (!fModel) { // the window goes
            gtk_widget_unparent(popover);
            return;
        }
        // Not while its own signal runs.
        g_idle_add_once([](gpointer popover) { gtk_widget_unparent(GTK_WIDGET(popover)); g_object_unref(popover); }, g_object_ref(popover));
    }
}

// focus: Show Tab Details, for the keyboard: the card has the focus and
// Escape closes it.
void BrowserWindow::showTabCard(uint64_t id, bool focus)
{
    Tab* tab = fModel ? fModel->find(id) : nullptr;
    if (!tab || adw_tab_view_get_is_transferring_page(ADW_TAB_VIEW(fTabView))) {
        closeTabCard(false);
        return;
    }
    const uint64_t hovered = fCards->hovered;
    const bool vertical = gtk_widget_get_mapped(fTabSidebar);
    GtkWidget* container = vertical ? fTabSidebar : fTabBar;
    AdwTabPage* page = tab->interfaceData ? adw_tab_view_get_page(ADW_TAB_VIEW(fTabView), GTK_WIDGET(tab->interfaceData)) : nullptr;
    GtkWidget* widget = page ? TabWidgetOf(container, page) : nullptr;
    if (!widget)
        widget = pinWidgetOf(*tab);
    // The next tab's card is this one, moved, unless its size changes: a
    // popover on the screen does not get smaller, and may close when it grows.
    const TabCard next = browser().tabCards().card(*tab);
    const bool resized = fCards->popover
        && (bool(gtk_widget_get_visible(fCards->picture)) != (next.pictured && !fModel->onScreen(*tab))
            || bool(gtk_widget_get_visible(fCards->media)) != next.media);
    if (!fCards->popover || gtk_widget_get_parent(fCards->popover) != container || focus || resized) {
        closeTabCard(true);
        auto* popover = gtk_popover_new();
        fCards->popover = popover;
        gtk_widget_add_css_class(popover, "summit-tab-card");
        gtk_popover_set_autohide(GTK_POPOVER(popover), focus);
        gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
        gtk_popover_set_position(GTK_POPOVER(popover), !vertical ? GTK_POS_BOTTOM : browser().sidebarOnRight() ? GTK_POS_LEFT : GTK_POS_RIGHT);
        gtk_popover_set_offset(GTK_POPOVER(popover), !vertical ? 0 : browser().sidebarOnRight() ? -4 : 4, vertical ? 0 : 4);
        auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_set_size_request(box, kCardWidth, -1);
        fCards->picture = gtk_picture_new();
        gtk_picture_set_content_fit(GTK_PICTURE(fCards->picture), GTK_CONTENT_FIT_COVER);
        gtk_widget_set_size_request(fCards->picture, -1, kCardHeight);
        gtk_widget_set_overflow(fCards->picture, GTK_OVERFLOW_HIDDEN);
        gtk_widget_add_css_class(fCards->picture, "summit-card-picture");
        gtk_accessible_update_state(GTK_ACCESSIBLE(fCards->picture), GTK_ACCESSIBLE_STATE_HIDDEN, TRUE, -1);
        fCards->title = CardLabel("heading", PANGO_ELLIPSIZE_END);
        gtk_label_set_wrap(GTK_LABEL(fCards->title), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(fCards->title), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_lines(GTK_LABEL(fCards->title), 2);
        fCards->address = CardLabel("dim-label", PANGO_ELLIPSIZE_MIDDLE);
        fCards->state = CardLabel("caption", PANGO_ELLIPSIZE_END);
        gtk_label_set_wrap(GTK_LABEL(fCards->state), TRUE);
        gtk_label_set_lines(GTK_LABEL(fCards->state), 2);
        auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_set_homogeneous(GTK_BOX(buttons), TRUE);
        gtk_widget_set_margin_top(buttons, 4);
        fCards->pin = gtk_button_new();
        fCards->mute = gtk_button_new();
        g_signal_connect(fCards->pin, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
            if (Tab* tab = self->fModel ? self->fModel->find(self->fCards->shown) : nullptr) {
                browser().setPinned(*tab, !tab->pinned());
                // The tab is elsewhere in the strip now.
                self->closeTabCard(false);
            }
        }), this);
        g_signal_connect(fCards->mute, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
            if (Tab* tab = self->fModel ? self->fModel->find(self->fCards->shown) : nullptr) {
                browser().setMuted(*tab, !tab->muted());
                self->updateTabCard();
            }
        }), this);
        for (auto* button : { fCards->pin, fCards->mute })
            gtk_box_append(GTK_BOX(buttons), button);
        // What the page plays (#1367).
        fCards->media = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        fCards->play = gtk_button_new();
        gtk_widget_add_css_class(fCards->play, "flat");
        gtk_widget_add_css_class(fCards->play, "circular");
        g_signal_connect(fCards->play, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
            if (Tab* tab = self->fModel ? self->fModel->find(self->fCards->shown) : nullptr) {
                browser().look().mediaCommand(*tab, "toggle");
                self->updateTabCard();
            }
        }), this);
        fCards->position = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 5);
        gtk_scale_set_draw_value(GTK_SCALE(fCards->position), FALSE);
        gtk_widget_set_hexpand(fCards->position, TRUE);
        gtk_accessible_update_property(GTK_ACCESSIBLE(fCards->position), GTK_ACCESSIBLE_PROPERTY_LABEL, "Position", -1);
        g_signal_connect(fCards->position, "change-value", G_CALLBACK(+[](GtkRange*, GtkScrollType, double value, BrowserWindow* self) -> gboolean {
            if (Tab* tab = self->fModel ? self->fModel->find(self->fCards->shown) : nullptr) {
                self->fCards->moved = g_get_monotonic_time();
                browser().look().seek(*tab, value);
                self->updateTabCard();
            }
            return FALSE;
        }), this);
        fCards->played = CardLabel("caption", PANGO_ELLIPSIZE_NONE);
        gtk_widget_add_css_class(fCards->played, "numeric");
        gtk_widget_set_halign(fCards->played, GTK_ALIGN_END);
        for (auto* part : { fCards->play, fCards->position, fCards->played })
            gtk_box_append(GTK_BOX(fCards->media), part);
        for (auto* part : { fCards->picture, fCards->title, fCards->address, fCards->state, fCards->media, buttons })
            gtk_box_append(GTK_BOX(box), part);
        gtk_popover_set_child(GTK_POPOVER(popover), box);
        auto* motion = gtk_event_controller_motion_new();
        g_signal_connect(motion, "enter", G_CALLBACK(+[](GtkEventControllerMotion*, double, double, BrowserWindow* self) {
            if (self->fCards->leave)
                g_source_remove(std::exchange(self->fCards->leave, 0));
        }), this);
        g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion*, BrowserWindow* self) { self->tabCardLeft(); }), this);
        gtk_widget_add_controller(popover, motion);
        // Tab and the arrows stay in the card: the strip's and the sidebar's
        // own focus chains leave it.
        auto* keys = gtk_event_controller_key_new();
        gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
        g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, BrowserWindow* self) -> gboolean {
            if (key != GDK_KEY_Tab && key != GDK_KEY_ISO_Left_Tab && key != GDK_KEY_Left && key != GDK_KEY_Right)
                return FALSE;
            // Left and Right move the position.
            if (key != GDK_KEY_Tab && key != GDK_KEY_ISO_Left_Tab && gtk_widget_has_focus(self->fCards->position))
                return FALSE;
            std::vector<GtkWidget*> parts;
            for (auto* part : { self->fCards->play, self->fCards->position, self->fCards->pin, self->fCards->mute })
                if (gtk_widget_get_mapped(part) && gtk_widget_get_sensitive(part))
                    parts.push_back(part);
            if (parts.empty())
                return TRUE;
            const size_t at = std::find_if(parts.begin(), parts.end(), [](auto* part) { return gtk_widget_has_focus(part); }) - parts.begin();
            const bool rightToLeft = gtk_widget_get_direction(self->fCards->media) == GTK_TEXT_DIR_RTL;
            const bool back = key == GDK_KEY_ISO_Left_Tab || key == (rightToLeft ? GDK_KEY_Right : GDK_KEY_Left);
            gtk_widget_grab_focus(parts[at == parts.size() ? 0 : (at + (back ? parts.size() - 1 : 1)) % parts.size()]);
            gtk_window_set_focus_visible(GTK_WINDOW(self->fWindow), TRUE);
            return TRUE;
        }), this);
        gtk_widget_add_controller(popover, keys);
        g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover* popover, BrowserWindow* self) {
            if (GTK_WIDGET(popover) != self->fCards->popover)
                return;
            const bool focused = self->fCards->focused;
            self->closeTabCard(false);
            if (focused && self->fModel)
                self->focusPage();
        }), this);
        gtk_widget_set_parent(popover, container);
    }
    fCards->shown = id;
    fCards->hovered = hovered;
    fCards->focused = focus;
    // Clear of the whole strip: the card covers no other tab either.
    graphene_rect_t bounds;
    if (!widget || !gtk_widget_compute_bounds(widget, container, &bounds))
        bounds = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(gtk_widget_get_width(container)), static_cast<float>(gtk_widget_get_height(container)));
    GdkRectangle at { static_cast<int>(bounds.origin.x), static_cast<int>(bounds.origin.y), std::max(1, static_cast<int>(bounds.size.width)),
        std::max(1, static_cast<int>(bounds.size.height)) };
    if (vertical) {
        at.x = 0;
        at.width = std::max(1, gtk_widget_get_width(container));
    } else {
        at.y = 0;
        at.height = std::max(1, gtk_widget_get_height(container));
    }
    gtk_popover_set_pointing_to(GTK_POPOVER(fCards->popover), &at);
    updateTabCard();
    // A page on the screen needs no picture.
    browser().tabCards().refresh(*tab, !fModel->onScreen(*tab), true);
    browser().tabCards().watch(id);
    gtk_popover_popup(GTK_POPOVER(fCards->popover));
    if (focus) {
        // Once a card that showed before is gone, which gives the focus back.
        g_idle_add_once([](gpointer id) {
            auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(id));
            if (self && self->fCards->popover && self->fCards->focused)
                gtk_widget_grab_focus(gtk_widget_get_sensitive(self->fCards->pin) ? self->fCards->pin : self->fCards->mute);
        }, GSIZE_TO_POINTER(fModel->id()));
    }
}

void BrowserWindow::updateTabCard()
{
    Tab* tab = fModel && fCards->popover ? fModel->find(fCards->shown) : nullptr;
    if (!tab)
        return;
    const TabCard card = browser().tabCards().card(*tab);
    gtk_label_set_text(GTK_LABEL(fCards->title), card.title.c_str());
    gtk_label_set_text(GTK_LABEL(fCards->address), card.address.c_str());
    gtk_widget_set_visible(fCards->address, !card.address.empty() && card.address != card.title);
    gtk_label_set_text(GTK_LABEL(fCards->state), card.state.c_str());
    gtk_widget_set_visible(fCards->state, !card.state.empty());
    gtk_button_set_label(GTK_BUTTON(fCards->pin), card.pinned ? "Unpin Tab" : "Pin Tab");
    gtk_widget_set_sensitive(fCards->pin, card.canPin);
    gtk_button_set_label(GTK_BUTTON(fCards->mute), card.muted ? "Unmute Tab" : "Mute Tab");
    gtk_widget_set_visible(fCards->media, card.media);
    gtk_button_set_icon_name(GTK_BUTTON(fCards->play), card.paused ? "media-playback-start-symbolic" : "media-playback-pause-symbolic");
    gtk_widget_set_tooltip_text(fCards->play, card.paused ? "Play" : "Pause");
    gtk_accessible_update_property(GTK_ACCESSIBLE(fCards->play), GTK_ACCESSIBLE_PROPERTY_LABEL, card.paused ? "Play" : "Pause", -1);
    gtk_widget_set_sensitive(fCards->position, card.seekable);
    gtk_label_set_text(GTK_LABEL(fCards->played), card.played.c_str());
    // Not while it is being moved.
    if (g_get_monotonic_time() - fCards->moved > G_USEC_PER_SEC) {
        gtk_range_set_range(GTK_RANGE(fCards->position), 0, std::max(1.0, card.duration));
        gtk_range_set_value(GTK_RANGE(fCards->position), card.time);
    }
    gtk_accessible_update_property(GTK_ACCESSIBLE(fCards->position), GTK_ACCESSIBLE_PROPERTY_VALUE_TEXT, card.played.c_str(), -1);
    g_autoptr(GdkPaintable) picture = card.picture && !fModel->onScreen(*tab) ? CardPicture(*card.picture, kCardWidth, kCardHeight) : nullptr;
    gtk_picture_set_paintable(GTK_PICTURE(fCards->picture), picture);
    gtk_widget_set_visible(fCards->picture, card.pictured && !fModel->onScreen(*tab));
    gtk_accessible_update_property(GTK_ACCESSIBLE(fCards->popover), GTK_ACCESSIBLE_PROPERTY_LABEL, card.title.c_str(),
        GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, card.state.c_str(), -1);
}

void BrowserWindow::tabCardRemoved(const Tab& tab)
{
    if (fCards && tab.id() == fCards->shown)
        closeTabCard(false);
}

void BrowserWindow::tabCardChanged(Tab& tab)
{
    if (!fCards)
        return;
    if (tab.id() == fCards->shown)
        updateTabCard();
    if (fCards->switcher)
        tabSwitcherChanged();
}

void BrowserWindow::tabSwitcherChanged()
{
    if (!fCards || !fModel)
        return;
    closeTabCard(false);
    if (auto* old = std::exchange(fCards->switcher, nullptr))
        gtk_overlay_remove_overlay(GTK_OVERLAY(fActionOverlay), old);
    constexpr int kCard = 208, kRow = 186, kMargin = 72;
    const int columns = std::max(1, (gtk_widget_get_width(fActionOverlay) - kMargin) / kCard);
    const int rows = std::clamp((gtk_widget_get_height(fActionOverlay) - kMargin) / kRow, 1, 3);
    fSwitcherColumns = columns;
    size_t current = 0, first = 0, total = 0;
    const auto cards = fModel->switcherCards(static_cast<size_t>(columns) * rows, current, first, total);
    if (cards.empty())
        return;
    auto* panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(panel, "summit-switcher");
    gtk_widget_set_halign(panel, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(panel, GTK_ALIGN_CENTER);
    gtk_accessible_update_property(GTK_ACCESSIBLE(panel), GTK_ACCESSIBLE_PROPERTY_LABEL, "Tabs", -1);
    auto* grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    for (size_t i = 0; i < cards.size(); ++i) {
        const auto& card = cards[i];
        auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        gtk_widget_add_css_class(box, "summit-switcher-card");
        if (i == current)
            gtk_widget_add_css_class(box, "summit-current");
        const Tab* tab = fModel->find(card.tab);
        constexpr int width = kCard - 24, height = width * TabCards::kPictureHeight / TabCards::kPictureWidth;
        g_autoptr(GdkPaintable) page = card.picture ? CardPicture(*card.picture, width, height) : nullptr;
        g_autoptr(GdkTexture) icon = tab && !tab->icon().empty() ? PictureTexture(tab->icon()) : nullptr;
        GtkWidget* picture;
        if (page) {
            picture = gtk_picture_new_for_paintable(page);
            gtk_picture_set_content_fit(GTK_PICTURE(picture), GTK_CONTENT_FIT_COVER);
            gtk_widget_set_overflow(picture, GTK_OVERFLOW_HIDDEN);
        } else {
            picture = icon ? gtk_image_new_from_paintable(GDK_PAINTABLE(icon)) : gtk_image_new_from_gicon(adw_tab_view_get_default_icon(ADW_TAB_VIEW(fTabView)));
            gtk_image_set_pixel_size(GTK_IMAGE(picture), 32);
        }
        gtk_widget_add_css_class(picture, "summit-card-picture");
        gtk_widget_set_size_request(picture, width, height);
        gtk_box_append(GTK_BOX(box), picture);
        auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_halign(line, GTK_ALIGN_CENTER);
        if (icon) {
            auto* small = gtk_image_new_from_paintable(GDK_PAINTABLE(icon));
            gtk_image_set_pixel_size(GTK_IMAGE(small), 16);
            gtk_box_append(GTK_BOX(line), small);
        }
        auto* title = CardLabel(nullptr, PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(title), 18);
        gtk_label_set_text(GTK_LABEL(title), card.title.c_str());
        gtk_box_append(GTK_BOX(line), title);
        gtk_box_append(GTK_BOX(box), line);
        g_object_set_data(G_OBJECT(box), "tab", GSIZE_TO_POINTER(card.tab));
        auto* click = gtk_gesture_click_new();
        g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double, double, BrowserWindow* self) {
            const auto id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture))), "tab"));
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
            // Not while the card's own gesture runs.
            struct Pick {
                uint64_t window;
                uint64_t tab;
            };
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<Pick> pick(static_cast<Pick*>(data));
                if (auto* self = BrowserWindow::fromWindowId(pick->window))
                    self->fModel->pickInSwitcher(pick->tab);
            }, new Pick { self->fModel->id(), id });
        }), this);
        gtk_widget_add_controller(box, GTK_EVENT_CONTROLLER(click));
        gtk_grid_attach(GTK_GRID(grid), box, static_cast<int>(i) % columns, static_cast<int>(i) / columns, 1, 1);
    }
    gtk_box_append(GTK_BOX(panel), grid);
    if (total > cards.size()) {
        auto* count = gtk_label_new((std::to_string(first + current + 1) + " of " + std::to_string(total)).c_str());
        gtk_widget_add_css_class(count, "dim-label");
        gtk_box_append(GTK_BOX(panel), count);
    }
    fCards->switcher = panel;
    gtk_overlay_add_overlay(GTK_OVERLAY(fActionOverlay), panel);
#if GTK_CHECK_VERSION(4, 14, 0)
    if (current < cards.size() && std::exchange(fSwitcherSaid, cards[current].tab) != cards[current].tab)
        Announce(GTK_ACCESSIBLE(fWindow), cards[current].title.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
#endif
}

// The arrow keys move through the cards too while Ctrl is held.
bool BrowserWindow::switcherKey(guint keyval)
{
    if (!fCards || !fCards->switcher)
        return false;
    int steps = 0;
    switch (keyval) {
    case GDK_KEY_Left: steps = -1; break;
    case GDK_KEY_Right: steps = 1; break;
    case GDK_KEY_Up: steps = -fSwitcherColumns; break;
    case GDK_KEY_Down: steps = fSwitcherColumns; break;
    default: return false;
    }
    for (int i = 0; i < std::abs(steps); ++i)
        fModel->cycleTab(steps < 0);
    return true;
}

} // namespace summit::gnome
