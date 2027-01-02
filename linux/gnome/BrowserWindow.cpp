// Summit for GNOME: a browser window (BrowserWindow.h).
#include "BrowserWindow.h"
#include "SpaceThemes.h"
#include "KeepAbove.h"
#include "Announce.h"
#include "Closer.h"
#include "AddressEntry.h"
#include "SlidePane.h"
#include "ui/RemoteControlIcon.h"
#include "Preferences.h"
#include "PrivateDialogs.h"
#include "core/BookmarkQueries.h"
#include "core/LogText.h"
#include "core/WebAppManifest.h"
#include "common/PageWatches.h"
#include "common/PageKeys.h"
#include "common/Secrets.h"
#include "common/UploadFolders.h"

#include "TaskManagerWindow.h"
#include "TileArea.h"
#include "WebViewWidget.h"
#include "core/Address.h"
#include "core/CrashReport.h"
#include "common/AddressList.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"
#include "core/SettingsIndex.h"
#include "core/PageLinks.h"
#include "core/ReadingList.h"
#include "core/Suggest.h"
#include "core/Tor.h"
#include "core/Zoom.h"

#include <glib/gstdio.h>
#include <gtk/gtkunixprint.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Capture;
using summit::desktop::ContextMenuInfo;
using summit::desktop::PermissionAnswer;
using summit::desktop::PermissionPrompt;
using summit::desktop::Tab;

namespace summit::gnome {

namespace {

constexpr const char* kTabIdKey = "summit-tab-id";
// A tab's container that another window's tab bar has moved here: the model
// moves the tab after it (Browser::transferTab), and neither window moves the
// page again (tabRemoving, tabInserted).
GtkWidget* gAdoptedContainer = nullptr;
// The window whose page another window's tab was dropped on: the source's tab
// bar gives the page to it (create-window), which puts the tab at its end.
uint64_t gPageDropWindow = 0;

Browser& browser()
{
    return Browser::shared();
}

// The bookmark a bookmarks bar button drag carries (0: none), so a drop on a
// bar moves it rather than adding its page again.
int64_t sDraggedBookmark = 0;

} // namespace

GdkTexture* IconTexture(const summit::desktop::Icon& icon)
{
    if (icon.empty())
        return nullptr;
    GBytes* bytes = g_bytes_new(icon.pixels.data(), icon.pixels.size());
    GdkTexture* texture = gdk_memory_texture_new(icon.width, icon.height, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, icon.stride);
    g_bytes_unref(bytes);
    return texture;
}

// A tab's icon (#632): faded (grey, half opacity) while the tab has no page,
// with a red dot at its top right while a pinned tab has unread items. Null
// for no icon (the tab view's default).
GdkTexture* TabIconTexture(const summit::desktop::Icon& given, bool faded, bool unread)
{
    // A site without an icon still shows its unread mark: the dot alone.
    summit::desktop::Icon blank;
    if (given.empty() && unread) {
        blank.width = blank.height = 32;
        blank.stride = 32 * 4;
        blank.pixels.assign(32 * 32 * 4, 0);
    }
    const auto& icon = given.empty() ? blank : given;
    if (icon.empty())
        return nullptr;
    if (!faded && !unread)
        return IconTexture(icon);
    std::vector<uint8_t> pixels(static_cast<size_t>(icon.width) * icon.height * 4);
    for (int y = 0; y < icon.height; ++y) {
        for (int x = 0; x < icon.width; ++x) {
            const uint8_t* from = &icon.pixels[static_cast<size_t>(y) * icon.stride + x * 4];
            uint8_t* to = &pixels[(static_cast<size_t>(y) * icon.width + x) * 4];
            double b = from[0], g = from[1], r = from[2], a = from[3];
            if (faded) {
                const double grey = (0.11 * b + 0.59 * g + 0.3 * r) * 0.45;
                b = g = r = grey;
                a *= 0.45;
            }
            if (unread) {
                // Premultiplied red over the pixel, smoothed over a pixel.
                const double radius = std::max(icon.width, icon.height) * 0.22;
                const double dx = x + 0.5 - (icon.width - radius - 0.5), dy = y + 0.5 - (radius + 0.5);
                const double cover = std::clamp(radius + 0.5 - std::sqrt(dx * dx + dy * dy), 0.0, 1.0);
                b = 0x24 * cover + b * (1 - cover);
                g = 0x1b * cover + g * (1 - cover);
                r = 0xe0 * cover + r * (1 - cover);
                a = 255 * cover + a * (1 - cover);
            }
            to[0] = static_cast<uint8_t>(b);
            to[1] = static_cast<uint8_t>(g);
            to[2] = static_cast<uint8_t>(r);
            to[3] = static_cast<uint8_t>(a);
        }
    }
    GBytes* bytes = g_bytes_new(pixels.data(), pixels.size());
    GdkTexture* texture = gdk_memory_texture_new(icon.width, icon.height, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, icon.width * 4);
    g_bytes_unref(bytes);
    return texture;
}

// A container's mark (#528): a dot of its colour ("#rrggbb"), the tab's
// indicator, as Firefox marks a container's tabs with its colour; a
// temporary container's (#634) is a ring.
GdkTexture* ContainerDot(const std::string& code, bool ring)
{
    constexpr int size = 32;
    unsigned value = code.size() == 7 ? static_cast<unsigned>(std::strtoul(code.c_str() + 1, nullptr, 16)) : 0x37adff;
    const uint8_t red = value >> 16, green = (value >> 8) & 0xff, blue = value & 0xff;
    std::vector<uint8_t> pixels(size * size * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            // Coverage of a circle of radius 9 around the middle, smoothed over a pixel.
            const double dx = x + 0.5 - size / 2.0, dy = y + 0.5 - size / 2.0;
            const double distance = std::sqrt(dx * dx + dy * dy);
            double alpha = std::clamp(9.5 - distance, 0.0, 1.0);
            if (ring)
                alpha *= std::clamp(distance - 5.5, 0.0, 1.0);
            uint8_t* pixel = &pixels[(y * size + x) * 4];
            pixel[0] = static_cast<uint8_t>(red * alpha);
            pixel[1] = static_cast<uint8_t>(green * alpha);
            pixel[2] = static_cast<uint8_t>(blue * alpha);
            pixel[3] = static_cast<uint8_t>(255 * alpha);
        }
    }
    GBytes* bytes = g_bytes_new(pixels.data(), pixels.size());
    GdkTexture* texture = gdk_memory_texture_new(size, size, GDK_MEMORY_R8G8B8A8_PREMULTIPLIED, bytes, size * 4);
    g_bytes_unref(bytes);
    return texture;
}

namespace {

std::string PermissionQuestion(const PermissionPrompt& prompt)
{
    if (!prompt.question.empty())
        return prompt.question;
    std::string what;
    for (size_t i = 0; i < prompt.permissions.size(); ++i) {
        const std::string& permission = prompt.permissions[i];
        std::string words = permission == "geolocation" ? "know your location"
            : permission == "notifications" ? "show notifications"
            : permission == "camera" ? "use your camera"
            : permission == "microphone" ? "use your microphone"
            : permission == "screen" ? "share your screen"
            : permission == "clipboard" ? "read your clipboard"
            : permission == "local-network" ? "connect to devices on your local network"
            : permission == "loopback-network" ? "connect to servers on this computer"
            : permission;
        if (i)
            what += i + 1 == prompt.permissions.size() ? " and " : ", ";
        what += words;
    }
    return "Allow " + prompt.site + " to " + what + "?";
}

// A menu item that runs an action of the window with a string (a URL).
void AppendItem(GMenu* menu, const char* label, const char* action, const std::string& target = {})
{
    GMenuItem* item = g_menu_item_new(label, nullptr);
    if (target.empty())
        g_menu_item_set_detailed_action(item, action);
    else
        g_menu_item_set_action_and_target_value(item, action, g_variant_new_string(target.c_str()));
    g_menu_append_item(menu, item);
    g_object_unref(item);
}

// The accessibility aid of a window action (aid-...).
summit::desktop::Browser::Aid AidForAction(const char* name)
{
    using Aid = summit::desktop::Browser::Aid;
    if (!strcmp(name, "aid-zoom-text-only"))
        return Aid::ZoomTextOnly;
    if (!strcmp(name, "aid-reduce-motion"))
        return Aid::ReduceMotion;
    if (!strcmp(name, "aid-increase-contrast"))
        return Aid::IncreaseContrast;
    if (!strcmp(name, "aid-override-colors"))
        return Aid::OverrideColors;
    return Aid::CaretBrowsing;
}

} // namespace

BrowserWindow* BrowserWindow::create(AdwApplication* application, bool isPrivate, bool tor)
{
    auto* window = new BrowserWindow;
    window->build(application, isPrivate, tor);
    window->setExtensionTheme(browser().extensions().defaultTheme());
    return window;
}

void BrowserWindow::present()
{
    gtk_window_present(GTK_WINDOW(fWindow));
}

Tab* BrowserWindow::selectedTab() const
{
    return fModel ? fModel->selected() : nullptr;
}

Tab* BrowserWindow::tabForPage(AdwTabPage* page) const
{
    if (!page || !fModel)
        return nullptr;
    auto id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(adw_tab_page_get_child(page)), kTabIdKey));
    return fModel->find(id);
}

GtkWidget* BrowserWindow::tabContainer(const Tab& tab) const
{
    return static_cast<GtkWidget*>(tab.interfaceData);
}

GtkWidget* BrowserWindow::webWidget(const Tab& tab) const
{
    auto* container = tabContainer(tab);
    return container ? static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(container), "summit-web-widget")) : nullptr;
}

AdwTabPage* BrowserWindow::pageForTab(const Tab& tab) const
{
    // Not while a drag holds the page (out of every window's tab view).
    auto* container = tabContainer(tab);
    for (auto* view : { fTabView, fParkedView })
        if (container && view && gtk_widget_is_ancestor(container, view))
            return adw_tab_view_get_page(ADW_TAB_VIEW(view), container);
    return nullptr;
}

// ---------------------------------------------------------------- building

// A key press as an extension command's keys (Ctrl is Command, Alt is
// Control, as Linux browsers read the commands API's "Ctrl" and "Alt").
std::optional<summit::ExtensionShortcutKeys> ExtensionKeys(guint keyval, guint keycode, GdkModifierType state)
{
    using Keys = summit::ExtensionShortcutKeys;
    unsigned modifiers = 0;
    if (state & GDK_CONTROL_MASK)
        modifiers |= Keys::Command;
    if (state & GDK_ALT_MASK)
        modifiers |= Keys::Control;
    if (state & GDK_SHIFT_MASK)
        modifiers |= Keys::Shift;
    guint lower = gdk_keyval_to_lower(keyval);
    unsigned key = 0;
    if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') || lower == ',' || lower == '.' || lower == ' ')
        key = lower;
    else if (keyval >= GDK_KEY_F1 && keyval <= GDK_KEY_F19)
        key = Keys::F1 + (keyval - GDK_KEY_F1);
    else {
        static const std::pair<guint, unsigned> special[] = {
            { GDK_KEY_Insert, Keys::Insert }, { GDK_KEY_Delete, Keys::Delete }, { GDK_KEY_Home, Keys::Home },
            { GDK_KEY_End, Keys::End }, { GDK_KEY_Page_Up, Keys::PageUp }, { GDK_KEY_Page_Down, Keys::PageDown },
            { GDK_KEY_Up, Keys::Up }, { GDK_KEY_Down, Keys::Down }, { GDK_KEY_Left, Keys::Left }, { GDK_KEY_Right, Keys::Right },
            { GDK_KEY_AudioNext, Keys::MediaNextTrack }, { GDK_KEY_AudioPlay, Keys::MediaPlayPause },
            { GDK_KEY_AudioPause, Keys::MediaPlayPause }, { GDK_KEY_AudioPrev, Keys::MediaPrevTrack }, { GDK_KEY_AudioStop, Keys::MediaStop },
        };
        for (auto [gdk, ours] : special) {
            if (keyval == gdk)
                key = ours;
        }
        if (!key)
            key = summit::ShortcutKeyByPlace(keycode, gdk_keyval_to_unicode(keyval), modifiers);
    }
    // Media keys work alone; the others need Ctrl or Alt.
    if (!key || (key < Keys::MediaNextTrack && !(modifiers & (Keys::Command | Keys::Control))))
        return std::nullopt;
    return Keys { key, modifiers };
}

namespace {

// Menu › Keyboard Shortcuts (win.show-help-overlay): the shortcuts window.
// Each entry names its action, whose keys GTK reads from the application.
GtkWidget* ShortcutsWindow()
{
    struct Entry {
        const char* title;
        const char* action;
        const char* keys = nullptr; // for one that is no action
    };
    struct Group {
        const char* title;
        std::initializer_list<Entry> entries;
    };
    static const Group groups[] = {
        { "Windows and Tabs", {
            { "New Window", "app.new-window" }, { "New Private Window", "app.new-private-window" },
            { "New Private Window with Tor", "app.new-tor-window" }, { "New Small Window", "win.new-small-window" }, { "New Tor Connection for This Site", "win.new-tor-connection" },
            { "New Tab", "win.new-tab" }, { "Close Tab", "win.close-tab" }, { "Close Window", "win.close-window" },
            { "Reopen Closed Tab", "win.reopen-tab" }, { "Open File", "win.open-file" },
            { "Next Tab", "win.next-tab" }, { "Previous Tab", "win.previous-tab" }, { "Next Space", "win.next-space" },
            { "Previous Space", "win.previous-space" }, { "Full Screen", "win.fullscreen" },
            { "Compact Mode", "win.compact-mode" }, { "Focus Mode", "win.focus-mode" },
            { "Quit", "app.quit" } } },
        { "Navigation", {
            { "Back", "win.back" }, { "Forward", "win.forward" }, { "Home", "win.home" }, { "Reload", "win.reload" },
            { "Reload Without the Cache", "win.reload-bypass-cache" }, { "Stop", "win.stop" },
            { "Go to the Address Field", "win.focus-address" },
            { "In the Address Field: Open in a New Tab", nullptr, "<Alt>Return" },
            { "In the Address Field: Add www. and .com to a Word", nullptr, "<Control>Return" } } },
        { "Page", {
            { "Find", "win.find" }, { "Find Next", "win.find-next" }, { "Find Previous", "win.find-previous" },
            { "Zoom In", "win.zoom-in" }, { "Zoom Out", "win.zoom-out" }, { "Actual Size", "win.zoom-reset" },
            { "Reader View", "win.reader" }, { "Save Page", "win.save-page" }, { "Print", "win.print" }, { "Save as PDF", "win.save-pdf" },
            { "View Page Source", "win.view-source" }, { "Web Inspector", "win.inspector" },
            { "Responsive Design Mode", "win.responsive-design" },
            { "Copy Clean Link", "win.copy-clean-link" }, { "Copy Address", "win.copy-address" },
            { "Copy as Markdown", "win.copy-markdown" }, { "Caret Browsing", "win.aid-caret-browsing" } } },
        { "Bookmarks, History and More", {
            { "Bookmark This Page", "win.bookmark" }, { "Show Bookmarks", "win.show-bookmarks" },
            { "Show History", "win.history" }, { "Add to Reading List", "win.add-reading-list" }, { "Feeds", "win.feeds" },
            { "Downloads", "win.downloads" }, { "Extensions", "win.extensions" }, { "Task Manager", "win.task-manager" },
            { "Clear History and Website Data", "app.clear-data" }, { "Preferences", "app.preferences" } } },
    };
    std::string xml = "<interface><object class=\"GtkShortcutsWindow\" id=\"window\"><property name=\"modal\">1</property>"
        "<child><object class=\"GtkShortcutsSection\"><property name=\"section-name\">shortcuts</property>";
    for (const auto& group : groups) {
        xml += "<child><object class=\"GtkShortcutsGroup\"><property name=\"title\">" + summit::EscapeHTML(group.title) + "</property>";
        for (const auto& entry : group.entries) {
            xml += "<child><object class=\"GtkShortcutsShortcut\"><property name=\"title\">" + summit::EscapeHTML(entry.title)
                + "</property><property name=\"" + (entry.action ? "action-name" : "accelerator") + "\">"
                + (entry.action ? std::string(entry.action) : summit::EscapeHTML(entry.keys)) + "</property></object></child>";
        }
        xml += "</object></child>";
    }
    xml += "</object></child></object></interface>";
    auto* builder = gtk_builder_new_from_string(xml.c_str(), -1);
    auto* window = GTK_WIDGET(g_object_ref(gtk_builder_get_object(builder, "window")));
    g_object_unref(builder);
    return window;
}

// The vertical tabs' sidebar's widths (logical pixels): collapsed, the
// expanded one's range and default, and the edge drag that collapses or
// expands it.
constexpr int kCollapsedTabWidth = 64;
constexpr guint kListWidgets = 200; // GTK_LIST_VIEW_MAX_LIST_ITEMS
constexpr int kListTries = 5; // to have rows where the list is looked at
constexpr int kMinimumTabWidth = 150;
constexpr int kMaximumTabWidth = 480;
constexpr int kDefaultTabWidth = 220;
constexpr int kCollapseTabWidth = 120;
// The suggestions' width at least, with the address field in the sidebar.
constexpr int kSideSuggestions = 440;

} // namespace

// The strip's menu for a tab, at a place of the widget that shows it.
void PopUpTabMenu(GtkWidget* row, AdwTabView* view, AdwTabPage* page, double x, double y)
{
    g_signal_emit_by_name(view, "setup-menu", page);
    auto* menu = gtk_popover_menu_new_from_model(adw_tab_view_get_menu_model(view));
    gtk_widget_set_parent(menu, row);
    GdkRectangle point { int(x), int(y), 1, 1 };
    gtk_popover_set_pointing_to(GTK_POPOVER(menu), &point);
    g_signal_connect_object(menu, "closed", G_CALLBACK(+[](GtkWidget* menu, AdwTabView* view) {
        g_signal_emit_by_name(view, "setup-menu", nullptr);
        // After its item (if one was chosen) has run, which may have
        // closed or moved the tab: the row stays until then.
        g_object_ref(gtk_widget_get_parent(menu));
        g_idle_add_once([](gpointer data) {
            auto* menu = GTK_WIDGET(data);
            auto* row = gtk_widget_get_parent(menu);
            gtk_widget_unparent(menu);
            g_object_unref(row);
        }, menu);
    }), view, G_CONNECT_DEFAULT);
    gtk_popover_popup(GTK_POPOVER(menu));
}

// The secondary-button menu, middle click, drag and drop of a vertical tab
// row or a pinned tab's tile (its "page" data), as the tab bar has them.
void AttachTabControls(GtkWidget* widget, AdwTabView* view)
{
    // Reuse the strip's menu, including the target tab and group actions.
    auto* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 0);
    g_signal_connect(click, "pressed", G_CALLBACK((+[](GtkGestureClick* gesture, int, double x, double y, AdwTabView* view) {
        auto* row = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        auto* page = ADW_TAB_PAGE(g_object_get_data(G_OBJECT(row), "page"));
        const auto button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
        // The tab view's close-page applies Preferences to a pinned tab (#632).
        if (button == GDK_BUTTON_MIDDLE)
            adw_tab_view_close_page(view, page);
        if (button != GDK_BUTTON_SECONDARY)
            return;
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        PopUpTabMenu(row, view, page, x, y);
    })), view);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(click));

    auto* drag = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag, GDK_ACTION_MOVE);
    auto* content = gdk_content_provider_new_typed(ADW_TYPE_TAB_PAGE, g_object_get_data(G_OBJECT(widget), "page"));
    gtk_drag_source_set_content(drag, content);
    g_object_unref(content);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkDragSource* source, GdkDrag*, gpointer) {
        auto* page = ADW_TAB_PAGE(g_object_get_data(G_OBJECT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source))), "page"));
        const uint64_t id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(adw_tab_page_get_child(page)), kTabIdKey));
        BrowserWindow::tabDragged(id);
        if (Tab* tab = browser().findTab(id))
            tab->window().beginTabDrag(tab);
    }), nullptr);
    g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkDragSource*, GdkDrag*, gboolean, gpointer) { BrowserWindow::tabDragged(0); }), nullptr);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));
    auto* drop = gtk_drop_target_new(ADW_TYPE_TAB_PAGE, GDK_ACTION_MOVE);
    g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget* target, const GValue* value, double, double, AdwTabView* view) -> gboolean {
        auto* row = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(target));
        auto* dest = ADW_TAB_PAGE(g_object_get_data(G_OBJECT(row), "page"));
        auto* source = ADW_TAB_PAGE(g_value_get_object(value));
        const auto tabOf = [](AdwTabPage* page) {
            return browser().findTab(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(adw_tab_page_get_child(page)), kTabIdKey)));
        };
        if (gtk_widget_get_ancestor(adw_tab_page_get_child(source), ADW_TYPE_TAB_VIEW) != GTK_WIDGET(view)) {
            // From another space, whose mark showed this one (#1360).
            Tab* moving = tabOf(source);
            Tab* at = tabOf(dest);
            if (!moving || !at || &moving->window() != &at->window() || at->pinned())
                return FALSE;
            struct Drop {
                uint64_t moving;
                uint64_t at;
            };
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<Drop> drop(static_cast<Drop*>(data));
                Tab* moving = browser().findTab(drop->moving);
                Tab* at = browser().findTab(drop->at);
                if (moving && at && &moving->window() == &at->window())
                    moving->window().dropOnSpace({}, moving, at->window().spaceOf(*at).id, at);
            }, (new Drop { moving->id(), at->id() }));
            return TRUE;
        }
        if (adw_tab_page_get_pinned(source) != adw_tab_page_get_pinned(dest))
            return FALSE;
        return adw_tab_view_reorder_page(view, source, adw_tab_view_get_page_position(view, dest));
    }), view);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drop));
}

namespace {

// The page's icon, or the view's default one.
void BindPageIcon(AdwTabView* view, AdwTabPage* page, GtkWidget* image)
{
    g_object_bind_property_full(page, "icon", image, "gicon", G_BINDING_SYNC_CREATE,
        [](GBinding*, const GValue* value, GValue* result, gpointer view) -> gboolean {
            auto* icon = g_value_get_object(value);
            g_value_set_object(result, icon ? icon : adw_tab_view_get_default_icon(ADW_TAB_VIEW(view)));
            return TRUE;
        }, nullptr, view, nullptr);
    // A page's own icon is grey and faded while the tab is not loaded
    // (TabIconTexture); the one that stands for it fades here.
    auto faded = +[](AdwTabPage* page, GParamSpec*, GtkWidget* image) {
        gtk_widget_set_opacity(image, g_object_get_data(G_OBJECT(page), "summit-faded") && !adw_tab_page_get_icon(page) ? 0.6 : 1);
    };
    faded(page, nullptr, image);
    g_signal_connect_object(page, "notify::icon", G_CALLBACK(faded), image, G_CONNECT_DEFAULT);
}

// The page's indicator (audio, muted, group, container), a button while it
// is activatable (mute), as the tab bar shows it.
GtkWidget* PageIndicator(AdwTabView* view, AdwTabPage* page)
{
    auto* indicator = gtk_button_new();
    auto* image = gtk_image_new();
    gtk_button_set_child(GTK_BUTTON(indicator), image);
    gtk_widget_add_css_class(indicator, "flat");
    gtk_widget_add_css_class(indicator, "circular");
    g_object_set_data_full(G_OBJECT(indicator), "page", g_object_ref(page), g_object_unref);
    g_object_bind_property(page, "indicator-icon", image, "gicon", G_BINDING_SYNC_CREATE);
    g_object_bind_property(page, "indicator-tooltip", indicator, "tooltip-text", G_BINDING_SYNC_CREATE);
    g_object_bind_property(page, "indicator-activatable", indicator, "can-target", G_BINDING_SYNC_CREATE);
    g_object_bind_property_full(page, "indicator-icon", indicator, "visible", G_BINDING_SYNC_CREATE,
        [](GBinding*, const GValue* value, GValue* visible, gpointer) -> gboolean {
            g_value_set_boolean(visible, g_value_get_object(value) != nullptr);
            return TRUE;
        }, nullptr, nullptr, nullptr);
    g_signal_connect(indicator, "clicked", G_CALLBACK(+[](GtkWidget* button, AdwTabView* view) {
        auto* page = ADW_TAB_PAGE(g_object_get_data(G_OBJECT(button), "page"));
        if (adw_tab_page_get_indicator_activatable(page))
            g_signal_emit_by_name(view, "indicator-activated", page);
    }), view);
    return indicator;
}

// Visible while the sidebar is expanded: bound to win.collapse-tabs' state.
void BindExpanded(GObject* collapsed, GtkWidget* widget)
{
    if (!collapsed)
        return;
    g_object_bind_property_full(collapsed, "state", widget, "visible", G_BINDING_SYNC_CREATE,
        [](GBinding*, const GValue* value, GValue* visible, gpointer) -> gboolean {
            GVariant* state = g_value_get_variant(value);
            g_value_set_boolean(visible, !(state && g_variant_get_boolean(state)));
            return TRUE;
        }, nullptr, nullptr, nullptr);
}

GtkWidget* VerticalTab(AdwTabView* view, AdwTabPage* page, GtkListItem* item, GObject* collapsed)
{
    auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    auto* icon = gtk_image_new();
    auto* title = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(title, TRUE);
    BindPageIcon(view, page, icon);
    // GtkListView recycles its items. Bind the accessible name through this
    // row's label so a recycled row never receives its previous page's title.
    g_signal_connect_object(title, "notify::label", G_CALLBACK(+[](GtkLabel* label, GParamSpec*, GtkListItem* item) {
        gtk_list_item_set_accessible_label(item, gtk_label_get_text(label));
    }), item, G_CONNECT_DEFAULT);
    BindExpanded(collapsed, title);
    // Without its title the icon is in the middle of the row.
    g_object_bind_property(title, "visible", icon, "hexpand",
        static_cast<GBindingFlags>(G_BINDING_SYNC_CREATE | G_BINDING_INVERT_BOOLEAN));
    g_object_bind_property(page, "title", title, "label", G_BINDING_SYNC_CREATE);
    g_object_bind_property(page, "tooltip", row, "tooltip-markup", G_BINDING_SYNC_CREATE);
    // An unloaded tab's title is dimmed, as its icon (updateTabPage).
    auto faded = +[](AdwTabPage* page, GParamSpec*, GtkWidget* title) {
        if (g_object_get_data(G_OBJECT(page), "summit-faded"))
            gtk_widget_add_css_class(title, "dim-label");
        else
            gtk_widget_remove_css_class(title, "dim-label");
    };
    faded(page, nullptr, title);
    g_signal_connect_object(page, "notify::icon", G_CALLBACK(faded), title, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(row), icon);
    gtk_box_append(GTK_BOX(row), title);

    auto* indicator = PageIndicator(view, page);
    auto* close = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_add_css_class(close, "flat");
    gtk_widget_add_css_class(close, "circular");
    gtk_widget_set_tooltip_text(close, "Close Tab");
    // Pinned tabs are the grid's; collapsed, the row is the icon (and its
    // indicator): middle click and the menu close it.
    BindExpanded(collapsed, close);
    gtk_box_append(GTK_BOX(row), indicator);
    gtk_box_append(GTK_BOX(row), close);
    g_object_set_data_full(G_OBJECT(row), "page", g_object_ref(page), g_object_unref);
    g_object_set_data(G_OBJECT(row), "title", title);
    g_signal_connect(close, "clicked", G_CALLBACK(+[](GtkWidget* button, AdwTabView* view) {
        auto* page = ADW_TAB_PAGE(g_object_get_data(G_OBJECT(gtk_widget_get_parent(button)), "page"));
        adw_tab_view_close_page(view, page);
    }), view);
    AttachTabControls(row, view);
    return row;
}

// A pinned tab in the sidebar's grid: its site's icon on
// a rounded tile, highlighted while selected, its indicator as a badge.
GtkWidget* PinnedTile(AdwTabView* view, AdwTabPage* page)
{
    auto* tile = gtk_button_new();
    gtk_widget_add_css_class(tile, "flat");
    gtk_widget_add_css_class(tile, "summit-pinned-tile");
    g_object_set_data_full(G_OBJECT(tile), "page", g_object_ref(page), g_object_unref);
    auto* overlay = gtk_overlay_new();
    auto* icon = gtk_image_new();
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 16);
    gtk_widget_set_halign(icon, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
    BindPageIcon(view, page, icon);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), icon);
    auto* badge = PageIndicator(view, page);
    gtk_widget_add_css_class(badge, "summit-pinned-badge");
    gtk_widget_set_halign(badge, GTK_ALIGN_END);
    gtk_widget_set_valign(badge, GTK_ALIGN_START);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), badge);
    // Its unread count (#632, updateTabPage's "summit-unread"): a number, or
    // a dot for unread items without one; at the top left (the indicator
    // has the top right).
    auto* unread = gtk_label_new(nullptr);
    gtk_widget_add_css_class(unread, "summit-unread-badge");
    gtk_widget_set_halign(unread, GTK_ALIGN_START);
    gtk_widget_set_valign(unread, GTK_ALIGN_START);
    gtk_widget_set_can_target(unread, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), unread);
    auto showUnread = +[](AdwTabPage* page, GParamSpec*, GtkWidget* unread) {
        const auto* text = static_cast<const char*>(g_object_get_data(G_OBJECT(page), "summit-unread"));
        gtk_widget_set_visible(unread, text != nullptr);
        gtk_label_set_text(GTK_LABEL(unread), text ? text : "");
        if (text && !*text)
            gtk_widget_add_css_class(unread, "summit-unread-dot");
        else
            gtk_widget_remove_css_class(unread, "summit-unread-dot");
    };
    showUnread(page, nullptr, unread);
    g_signal_connect_object(page, "notify::icon", G_CALLBACK(showUnread), unread, G_CONNECT_DEFAULT);
    gtk_button_set_child(GTK_BUTTON(tile), overlay);
    g_object_bind_property(page, "tooltip", tile, "tooltip-markup", G_BINDING_SYNC_CREATE);
    auto update = +[](AdwTabPage* page, GParamSpec*, GtkWidget* tile) {
        gtk_accessible_update_property(GTK_ACCESSIBLE(tile), GTK_ACCESSIBLE_PROPERTY_LABEL, adw_tab_page_get_title(page), -1);
        if (adw_tab_page_get_selected(page))
            gtk_widget_add_css_class(tile, "summit-selected");
        else
            gtk_widget_remove_css_class(tile, "summit-selected");
    };
    update(page, nullptr, tile);
    g_signal_connect_object(page, "notify::title", G_CALLBACK(update), tile, G_CONNECT_DEFAULT);
    g_signal_connect_object(page, "notify::selected", G_CALLBACK(update), tile, G_CONNECT_DEFAULT);
    g_signal_connect(tile, "clicked", G_CALLBACK(+[](GtkWidget* tile, AdwTabView* view) {
        adw_tab_view_set_selected_page(view, ADW_TAB_PAGE(g_object_get_data(G_OBJECT(tile), "page")));
    }), view);
    AttachTabControls(tile, view);
    return tile;
}

} // namespace

void BrowserWindow::build(AdwApplication* application, bool isPrivate, bool tor)
{
    fModel = &browser().newWindow(isPrivate, this, tor);
    isPrivate = fModel->isPrivate();
    fWindow = adw_application_window_new(GTK_APPLICATION(application));
    setFrame(fModel->frame());
    addBreakpoints();
    gtk_window_set_title(GTK_WINDOW(fWindow), "Summit");
    gtk_window_set_icon_name(GTK_WINDOW(fWindow), "works.airos.Summit");
    {
        // Input in the window: private windows lock after minutes without
        // any (#430).
        auto* input = gtk_event_controller_legacy_new();
        gtk_event_controller_set_propagation_phase(input, GTK_PHASE_CAPTURE);
        g_signal_connect(input, "event", G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* event, BrowserWindow* self) -> gboolean {
            switch (gdk_event_get_event_type(event)) {
            case GDK_KEY_PRESS:
            case GDK_BUTTON_PRESS:
            case GDK_MOTION_NOTIFY:
            case GDK_SCROLL:
            case GDK_TOUCH_BEGIN:
                browser().noteInput();
                break;
            default:
                break;
            }
            return gdk_event_get_event_type(event) == GDK_KEY_PRESS && self->plusKey(event);
        }), this);
        gtk_widget_add_controller(fWindow, input);
    }
    if (isPrivate)
        gtk_widget_add_css_class(fWindow, "devel"); // the striped header of a different kind of window
    if (tor) {
        // Tor windows' purple header (#556), as air/OS's slate and purple.
        gtk_widget_add_css_class(fWindow, "summit-tor");
        static bool styled = false;
        if (!styled) {
            styled = true;
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider,
                "toolbarview.summit-window-bars.summit-tor > .top-bar { background-image: linear-gradient(160deg, #3b2d5c, #2a2f45); color: #f2ecfb; }"
                // The strip's selected tab has the window's colour, which is light under that text.
                "window.summit-tor .summit-tab-strip tabbar tab:selected { background-color: alpha(white, 0.16); }"
                ".summit-tor-badge { background: #7d4698; color: white; border-radius: 6px; padding: 1px 8px; font-weight: bold; }");
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
    }
    g_object_set_data(G_OBJECT(fWindow), "summit-browser-window", this);
    if (tor) {
        // Its page rounded to Tor Browser's steps once it is shown (#556).
        g_signal_connect(fWindow, "map", G_CALLBACK(+[](GtkWidget* window, gpointer) {
            g_timeout_add_full(G_PRIORITY_DEFAULT, 300, [](gpointer data) -> gboolean {
                if (auto* self = static_cast<BrowserWindow*>(g_object_get_data(G_OBJECT(data), "summit-browser-window")))
                    self->roundTorSize();
                return G_SOURCE_REMOVE;
            }, g_object_ref(window), g_object_unref);
        }), nullptr);
    }
    // Its own shortcuts window: GTK adds win.show-help-overlay for it.
    {
        auto* overlay = ShortcutsWindow();
        gtk_application_window_set_help_overlay(GTK_APPLICATION_WINDOW(fWindow), GTK_SHORTCUTS_WINDOW(overlay));
        g_object_unref(overlay);
    }
    // Extensions' keyboard commands (commands API), before the page or a
    // field takes the keys. They never have Summit's own shortcuts.
    auto* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey* keys, guint keyval, guint keycode, GdkModifierType state, BrowserWindow* self) -> gboolean {
        // While an input method composes in the page, every key is its own:
        // Escape gives the text up, Up, Down and Enter choose in its list.
        if (auto* focus = gtk_root_get_focus(GTK_ROOT(self->fWindow)); focus && SUMMIT_IS_WEB_VIEW_WIDGET(focus)
            && !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) && summit_web_view_widget_is_composing(SUMMIT_WEB_VIEW_WIDGET(focus)))
            return FALSE;
        // Slash is text in the address bar and in Preferences (including
        // storage URLs and passwords), and the page's own key: its text
        // fields need it.
        if (keyval == GDK_KEY_slash && !(state & gtk_accelerator_get_default_mod_mask())) {
            auto* focus = gtk_root_get_focus(GTK_ROOT(self->fWindow));
            if (focus && gtk_widget_is_ancestor(focus, self->fTabView) && !GTK_IS_EDITABLE(focus) && !SUMMIT_IS_WEB_VIEW_WIDGET(focus)) {
                self->showFindBar(true);
                return TRUE;
            }
        }
        if (self->fModel && keyval == GDK_KEY_Escape && self->fModel->endCycle(true)) return TRUE;
        // A link preview (#645) closes with Escape wherever the focus is.
        if (self->fModel && keyval == GDK_KEY_Escape && self->fPreview && self->fModel->preview()) {
            self->fModel->closePreview();
            return TRUE;
        }
        if (keyval == GDK_KEY_Escape && self->fFullscreenPage) {
            // Let the WPE toplevel report the transition even when the web
            // view does not receive Escape (e.g. focus in a sidebar).
            gtk_window_unfullscreen(GTK_WINDOW(self->fWindow));
            return TRUE;
        }
        if (self->fModel && (keyval == GDK_KEY_Tab || keyval == GDK_KEY_ISO_Left_Tab) && (state & GDK_CONTROL_MASK)
            && !(state & (GDK_ALT_MASK | GDK_SUPER_MASK)) && self->fModel->cycleTab(state & GDK_SHIFT_MASK)) return TRUE;
        if (self->fModel && self->switcherKey(keyval)) return TRUE;
        // AutoFill's list, while it shows, has Up, Down, Enter and Escape.
        if (self->autoFillKey(keyval))
            return TRUE;
        if (self->chromeKey(keyval, state))
            return TRUE;
        // Stops the page, which gets the key all the same: it may close a
        // dialog of its own with it. (An accelerator would keep it.)
        if (keyval == GDK_KEY_Escape && !(state & gtk_accelerator_get_default_mod_mask())) {
            if (self->escapeAddress())
                return TRUE;
            if (auto* tab = self->selectedTab(); tab && tab->loading())
                browser().stop(*tab);
        }
        const auto shortcut = ExtensionKeys(keyval, keycode, state);
        if (shortcut && self->fModel && browser().extensions().handleShortcut(*shortcut, *self->fModel))
            return TRUE;
        // Find, Save, Print and the like: the page first (#1224).
        if (auto* focus = gtk_root_get_focus(GTK_ROOT(self->fWindow)); focus && SUMMIT_IS_WEB_VIEW_WIDGET(focus)
            && self->offerKey(focus, gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(keys)), keyval, state)) {
            gtk_event_controller_key_forward(keys, focus);
            return TRUE;
        }
        if (!shortcut || !self->fModel)
            return FALSE;
        const auto tab = keyval < '0' || keyval > '9' ? summit::TabOfShortcut(*shortcut) : 0;
        if (tab)
            self->fModel->selectNumber(int(tab));
        return tab != 0;
    }), this);
    g_signal_connect(keys, "key-released", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, BrowserWindow* self) {
        if (self->fModel && (key == GDK_KEY_Control_L || key == GDK_KEY_Control_R)) self->fModel->endCycle(false);
    }), this);
    gtk_widget_add_controller(fWindow, keys);

    // The toolbar: back, forward, reload | address | bookmark, menu. The
    // tab strip above it has the window's buttons (fTitleBar).
    auto* header = adw_header_bar_new();
    fToolbar = header;
    gtk_widget_add_css_class(header, "summit-toolbar");
    {
        // Let the desktop supply the foreground, background and accent
        // colours, including its dark and high-contrast variants.
        static bool styled = false;
        if (!styled) {
            styled = true;
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider,
                ".summit-tab-strip { background-color: alpha(currentColor, 0.055); }"
                ".summit-tab-strip tabbar tab { border-radius: 9px; }"
                ".summit-tab-strip tabbar tab:selected { background-color: @window_bg_color;"
                " box-shadow: 0 1px 3px alpha(black, 0.15), inset 0 -2px @accent_bg_color; }"
                ".summit-tab-strip windowcontrols.start { margin-left: 6px; margin-right: 2px; }"
                ".summit-tab-strip windowcontrols.end { margin-left: 2px; margin-right: 6px; }"
                ".summit-tab-strip windowcontrols > button { min-height: 22px; min-width: 22px; padding: 3px; }"
                ".summit-tab-strip tabbar .box { padding: 0; }"
                ".summit-tab-strip tabbar tabbox { min-height: 30px; padding-top: 5px; padding-bottom: 5px; }"
                ".summit-tab-strip tabbar tab { min-height: 26px; padding: 2px 7px; }"
                ".summit-tab-strip tabbar .start-action,"
                " .summit-tab-strip tabbar .end-action { padding-top: 4px; padding-bottom: 4px; }"
                ".summit-tab-strip tabbar .end-action button { min-height: 24px; min-width: 24px; padding: 2px; }"
                "headerbar.summit-toolbar { min-height: 0; }"
                "headerbar.summit-toolbar > windowhandle > box { padding: 4px 8px; }"
                "entry.summit-address { border-radius: 16px; padding: 0 12px; min-height: 32px;"
                " box-shadow: inset 0 0 0 1px alpha(currentColor, 0.12); }"
                "entry.summit-address:focus-within { box-shadow: inset 0 0 0 2px @accent_bg_color; }"
                ".summit-address.remote-control { padding-left: 38px; }"
                ".summit-address.remote-control:dir(rtl) { padding: 0 38px 0 12px; }"
                ".summit-address.remote-control { background-image: repeating-linear-gradient(135deg,"
                " transparent 0px, transparent 8px, rgba(255, 159, 10, 0.20) 8px, rgba(255, 159, 10, 0.20) 16px); }"
                ".summit-bookmark:checked { color: @accent_color; }"
                ".summit-zoom-row { padding: 0 4px 0 12px; }"
                ".summit-zoom-row button { min-height: 28px; min-width: 28px; padding: 0; }"
                ".summit-zoom-row button.numeric { min-width: 52px; font-weight: normal; }"
                ".summit-zoom-row separator { margin: 6px; }"
                ".summit-bookmarks-bar button { min-height: 20px; padding: 2px 8px; }"
                ".summit-bookmarks-bar separator { margin-top: 4px; margin-bottom: 4px; }");
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
    }
    fBack = gtk_button_new_from_icon_name("go-previous-symbolic");
    gtk_widget_set_tooltip_text(fBack, "Back");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fBack), "win.back");
    fForward = gtk_button_new_from_icon_name("go-next-symbolic");
    gtk_widget_set_tooltip_text(fForward, "Forward");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fForward), "win.forward");
    fReload = gtk_button_new_from_icon_name("view-refresh-symbolic");
    gtk_widget_set_tooltip_text(fReload, "Reload");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fReload), "win.reload-or-stop");
    // A middle click, or one with Ctrl: in a tab beside this one (#1370).
    for (auto* button : { fBack, fForward, fReload }) {
        auto* beside = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(beside), 0);
        gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(beside), GTK_PHASE_CAPTURE);
        static const auto wanted = +[](GtkGestureClick* gesture, BrowserWindow* self) {
            const auto which = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
            const bool stop = self->selectedTab() && self->selectedTab()->loading()
                && gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture)) == self->fReload;
            return which == GDK_BUTTON_MIDDLE || (which == GDK_BUTTON_PRIMARY && !stop
                && (gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture)) & GDK_CONTROL_MASK));
        };
        g_signal_connect(beside, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double, double, BrowserWindow* self) {
            gtk_gesture_set_state(GTK_GESTURE(gesture), wanted(gesture, self) ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
        }), this);
        g_signal_connect(beside, "released", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, BrowserWindow* self) {
            using Step = summit::desktop::Window::Step;
            auto* button = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
            if (Tab* tab = self->selectedTab(); tab && gtk_widget_contains(button, x, y))
                self->fModel->openBeside(*tab, button == self->fBack ? Step::Back : button == self->fForward ? Step::Forward : Step::Copy,
                    gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture)) & GDK_SHIFT_MASK);
        }), this);
        gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(beside));
    }
    // Their lists of pages (as air/OS's): a right click or a long press.
    for (auto* button : { fBack, fForward }) {
        auto* secondary = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(secondary), GDK_BUTTON_SECONDARY);
        g_signal_connect(secondary, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double, double, BrowserWindow* self) {
            self->showHistoryList(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture)));
        }), this);
        gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(secondary));
        auto* hold = gtk_gesture_long_press_new();
        gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(hold), GTK_PHASE_CAPTURE);
        g_signal_connect(hold, "pressed", G_CALLBACK(+[](GtkGestureLongPress* gesture, double, double, BrowserWindow* self) {
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
            self->showHistoryList(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture)));
        }), this);
        gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(hold));
    }
    // The parts that go to the sidebar with the address field (#1036,
    // placeAddress), else in the toolbar.
    fNavigation = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(fNavigation), fBack);
    gtk_box_append(GTK_BOX(fNavigation), headerSlot(fForward, 2));
    gtk_box_append(GTK_BOX(fNavigation), fReload);
    fToolbarEnd = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), fNavigation);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), buildShieldButton());
    fAddress = NewAddressEntry();
    gtk_widget_add_css_class(fAddress, "summit-address");
    auto* pasteMenu = g_menu_new();
    g_menu_append(pasteMenu, "Paste and Go", "win.paste-and-go");
    g_menu_append(pasteMenu, "Add Search Engine…", "win.add-search-engine");
    gtk_entry_set_extra_menu(GTK_ENTRY(fAddress), G_MENU_MODEL(pasteMenu));
    g_object_unref(pasteMenu);
    gtk_widget_set_hexpand(fAddress, TRUE);
    // A generous natural width lets the title widget use the space left
    // by the buttons even when one side has more of them than the other.
    gtk_editable_set_width_chars(GTK_EDITABLE(fAddress), 8);
    gtk_editable_set_max_width_chars(GTK_EDITABLE(fAddress), 120);
    gtk_entry_set_placeholder_text(GTK_ENTRY(fAddress), "Search or enter an address");
    NameField(fAddress, "Address and search");
    gtk_entry_set_input_purpose(GTK_ENTRY(fAddress), GTK_INPUT_PURPOSE_URL);
    // An input method is not to learn from a private window.
    if (fModel->isPrivate())
        gtk_entry_set_input_hints(GTK_ENTRY(fAddress), GTK_INPUT_HINT_PRIVATE);
    // The selected tab's container (#528), before the address as Firefox
    // shows it in the address bar.
    fContainerChip = gtk_label_new(nullptr);
    gtk_widget_add_css_class(fContainerChip, "summit-container");
    gtk_widget_set_valign(fContainerChip, GTK_ALIGN_CENTER);
    gtk_widget_set_visible(fContainerChip, FALSE);
    {
        static bool styled = false;
        if (!styled) {
            styled = true;
            std::string css = ".summit-container { font-weight: bold; padding: 2px 8px; border-radius: 6px; }";
            for (const char* color : { "blue", "turquoise", "green", "yellow", "orange", "red", "pink", "purple", "toolbar" }) {
                const auto code = Browser::containerColorCode(color);
                css += std::string(" .summit-container-") + color + " { color: " + code + "; box-shadow: inset 0 -2px " + code + "; }";
            }
            // GTK 4.22 repaints a pixel row less than some fonts draw (DejaVu Sans at 100 %): bits of the last address or title stayed
            // above the new one. A shadow above the text, too faint to see, makes it repaint that row (#769).
            css += " .summit-address > text, .summit-tab-strip tabbar tab label, .summit-tab-sidebar row label"
                " { text-shadow: 0 -1px alpha(currentColor, 0.006); }";
            // A temporary container's (#634): dashed.
            css += " .summit-container.summit-container-temporary { box-shadow: none; border-bottom: 2px dashed; border-radius: 0; }";
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider, css.c_str());
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
    }
    auto* addressBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(addressBox), fContainerChip);
    gtk_box_append(GTK_BOX(addressBox), buildSiteChip());
    // Keep both entry icon slots available for site security and AutoFill.
    auto* field = gtk_overlay_new();
    auto* fieldContent = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_append(GTK_BOX(fieldContent), fAddress);
    gtk_overlay_set_child(GTK_OVERLAY(field), fieldContent);
    using namespace summit::ui;
    auto* bytes = g_bytes_new_static(robotPixels.data(), sizeof(robotPixels));
    auto* robot = gdk_memory_texture_new(robotSize, robotSize, GDK_MEMORY_DEFAULT, bytes, robotSize * 4);
    g_bytes_unref(bytes);
    fRemoteControl = gtk_image_new_from_paintable(GDK_PAINTABLE(robot));
    g_object_unref(robot);
    gtk_image_set_pixel_size(GTK_IMAGE(fRemoteControl), robotSize);
    gtk_widget_set_halign(fRemoteControl, GTK_ALIGN_START);
    gtk_widget_set_valign(fRemoteControl, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(fRemoteControl, 11);
    gtk_widget_set_visible(fRemoteControl, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(field), fRemoteControl);
    gtk_box_append(GTK_BOX(addressBox), field);
    auto* clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 1100);
    adw_clamp_set_tightening_threshold(ADW_CLAMP(clamp), 900);
    adw_clamp_set_child(ADW_CLAMP(clamp), addressBox);
    gtk_widget_set_hexpand(clamp, TRUE);
    fAddressArea = clamp;
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), clamp);

    fMenuButton = buildMainMenu();
    fillMainMenus();
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), fMenuButton);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), fToolbarEnd);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), buildDownloadsButton());
    fBookmark = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(fBookmark), "non-starred-symbolic");
    gtk_widget_set_tooltip_text(fBookmark, "Bookmark This Page");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fBookmark), "win.bookmark");
    gtk_widget_add_css_class(fBookmark, "summit-bookmark");
    // Page Tweaks (#637) and what other tabs play (#646).
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(buildTweaksButton(), 1));
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(buildMediaButton(), 1));
    // The VPN button (#333), left of the shield.
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(buildVpnButton(), 2));
    // Reader view, shown for pages with an article.
    fReader = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(fReader), "view-paged-symbolic");
    gtk_widget_set_tooltip_text(fReader, "Show Reader View");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fReader), "win.reader");
    gtk_widget_set_visible(fReader, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(fReader, 2));
    // How its articles look (#1366), also in the View menu.
    auto* readerMenu = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(readerMenu), GDK_BUTTON_SECONDARY);
    g_signal_connect(readerMenu, "pressed", G_CALLBACK(+[](GtkGestureClick*, int, double, double, BrowserWindow* self) {
        self->updateReaderActions();
        auto* menu = self->readerMenu();
        auto* popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
        g_object_unref(menu);
        gtk_widget_set_parent(popover, self->fReader);
        g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, gpointer) {
            g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); }, popover);
        }), nullptr);
        gtk_popover_popup(GTK_POPOVER(popover));
    }), this);
    gtk_widget_add_controller(fReader, GTK_EVENT_CONTROLLER(readerMenu));
    // The capture button (#439): shown while the page uses the camera,
    // microphone or screen; its menu pauses or stops each.
    // The page's feeds (#335): one opens its preview, more a menu of them.
    fFeed = gtk_button_new_from_icon_name("application-rss+xml-symbolic");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fFeed), "win.feed");
    gtk_widget_set_visible(fFeed, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(fFeed, 2));
    // A site's .onion address (Onion-Location, #556): opens it with Tor.
    fOnion = gtk_button_new_with_label(".onion");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fOnion), "win.onion-location");
    gtk_widget_set_visible(fOnion, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(fOnion, 1));
    // An off-the-record tab (#345): the mask, whose menu names the site and
    // ends the visit (as air/OS's address-field indicator).
    fOffTheRecord = gtk_menu_button_new();
    gtk_menu_button_set_label(GTK_MENU_BUTTON(fOffTheRecord), "Off the Record");
    gtk_menu_button_set_always_show_arrow(GTK_MENU_BUTTON(fOffTheRecord), FALSE);
    gtk_widget_add_css_class(fOffTheRecord, "accent");
    gtk_widget_set_visible(fOffTheRecord, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), fOffTheRecord);
    // Translation (#334): shown for a page in another language; its menu
    // translates, restores and sets the rules.
    // The window's profile, once there is more than one (#157).
    fProfileLabel = gtk_label_new(nullptr);
    gtk_widget_set_margin_start(fProfileLabel, 6);
    gtk_widget_set_visible(fProfileLabel, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(fProfileLabel, 1));
    if (fModel->isTor()) {
        auto* badge = gtk_label_new("Tor");
        gtk_widget_add_css_class(badge, "summit-tor-badge");
        gtk_widget_set_valign(badge, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(badge, "A private window with Tor: its pages go through the Tor network");
        gtk_box_prepend(GTK_BOX(fToolbarEnd), badge);
    }
    profilesChanged();
    // An MCP client in control of the tab (#648): Stop ends its session.
    fStopAgent = gtk_button_new_with_label("Stop");
    gtk_widget_add_css_class(fStopAgent, "destructive-action");
    gtk_widget_set_valign(fStopAgent, GTK_ALIGN_CENTER);
    gtk_widget_set_visible(fStopAgent, FALSE);
    g_signal_connect(fStopAgent, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
        auto* self = static_cast<BrowserWindow*>(data);
        if (!self->fAgentSession.empty())
            browser().mcp().stop(self->fAgentSession);
    }), this);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), fStopAgent);
    fTranslate = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(fTranslate),
        gtk_icon_theme_has_icon(gtk_icon_theme_get_for_display(gdk_display_get_default()), "translate-symbolic")
            ? "translate-symbolic" : "preferences-desktop-locale-symbolic");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fTranslate), "win.translate-menu");
    gtk_widget_set_visible(fTranslate, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(fTranslate, 2));
    fCapture = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fCapture), "camera-web-symbolic");
    gtk_widget_set_visible(fCapture, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), fCapture);
    // Extension actions.
    fActionButtons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), fActionButtons);
    fActionMenuButton = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fActionMenuButton), "view-more-symbolic");
    gtk_widget_set_tooltip_text(fActionMenuButton, "Extension Actions");
    auto* actionPanel = gtk_popover_new();
    fMenuActions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    // It scrolls where it is too long: a popover with no room does not open.
    auto* actionScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(actionScroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(actionScroll), TRUE);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(actionScroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(actionScroll), fMenuActions);
    gtk_popover_set_child(GTK_POPOVER(actionPanel), actionScroll);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(fActionMenuButton), actionPanel);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), fActionMenuButton);
    gtk_widget_set_visible(fActionMenuButton, FALSE);
    gtk_box_prepend(GTK_BOX(fToolbarEnd), headerSlot(fBookmark, 2));

    fTabView = GTK_WIDGET(adw_tab_view_new());
    fTabBar = GTK_WIDGET(adw_tab_bar_new());
    adw_tab_bar_set_view(ADW_TAB_BAR(fTabBar), ADW_TAB_VIEW(fTabView));
    adw_tab_bar_set_autohide(ADW_TAB_BAR(fTabBar), FALSE);
    // Tabs as wide as their titles need (to 220 pixels), not the whole
    // strip: what is left of it moves the window, as a title bar's room.
    adw_tab_bar_set_expand_tabs(ADW_TAB_BAR(fTabBar), FALSE);
    gtk_widget_set_hexpand(fTabBar, TRUE);
    fTabActions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    // New Tab, at the strip's end (or under a vertical list), then the
    // extensions' tab-strip actions.
    fNewTabButton = gtk_button_new_from_icon_name("list-add-symbolic");
    gtk_widget_add_css_class(fNewTabButton, "flat");
    gtk_widget_set_tooltip_text(fNewTabButton, "New Tab");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fNewTabButton), "win.new-tab");
    // Its secondary click: a tab without the default container, in a new
    // temporary one or in a container, and Manage Containers… (#634).
    {
        auto* click = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
        g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, BrowserWindow* self) {
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
            self->showNewTabMenu(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture)), x, y);
        }), this);
        gtk_widget_add_controller(fNewTabButton, GTK_EVENT_CONTROLLER(click));
    }
    gtk_box_append(GTK_BOX(fTabActions), fNewTabButton);
    adw_tab_bar_set_end_action_widget(ADW_TAB_BAR(fTabBar), fTabActions);
    // The strip: the window's buttons at the sides the desktop puts them
    // (its decoration layout), the tabs between, and a handle that moves,
    // maximizes and offers the window's menu from the strip's free room.
    fTitleBar = gtk_window_handle_new();
    gtk_widget_add_css_class(fTitleBar, "summit-tab-strip");
    {
        auto* strip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        auto* startControls = gtk_window_controls_new(GTK_PACK_START);
        auto* endControls = gtk_window_controls_new(GTK_PACK_END);
        gtk_box_append(GTK_BOX(strip), startControls);
        gtk_box_append(GTK_BOX(strip), fTabBar);
        gtk_box_append(GTK_BOX(strip), endControls);
        for (auto* controls : { startControls, endControls }) {
            gtk_widget_set_valign(controls, GTK_ALIGN_CENTER);
            g_object_bind_property(controls, "empty", controls, "visible", static_cast<GBindingFlags>(G_BINDING_SYNC_CREATE | G_BINDING_INVERT_BOOLEAN));
        }
        gtk_window_handle_set_child(GTK_WINDOW_HANDLE(fTitleBar), strip);
    }
    fBookmarkActions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

    // Find bar, under the page.
    fFindBar = gtk_search_bar_new();
    auto* findBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    fFindEntry = gtk_search_entry_new();
    NameField(fFindEntry, "Find in page");
    gtk_widget_set_size_request(fFindEntry, 280, -1);
    auto* previous = gtk_button_new_from_icon_name("go-up-symbolic");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(previous), "win.find-previous");
    auto* next = gtk_button_new_from_icon_name("go-down-symbolic");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(next), "win.find-next");
    fFindCount = gtk_label_new("");
    gtk_widget_add_css_class(fFindCount, "dim-label");
    gtk_box_append(GTK_BOX(findBox), fFindEntry);
    gtk_box_append(GTK_BOX(findBox), previous);
    gtk_box_append(GTK_BOX(findBox), next);
    gtk_box_append(GTK_BOX(findBox), fFindCount);
    gtk_search_bar_set_child(GTK_SEARCH_BAR(fFindBar), findBox);
    gtk_search_bar_connect_entry(GTK_SEARCH_BAR(fFindBar), GTK_EDITABLE(fFindEntry));
    gtk_search_bar_set_show_close_button(GTK_SEARCH_BAR(fFindBar), TRUE);

    // The link under the pointer, over the page's bottom left corner.
    fStatus = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(fStatus), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(fStatus), 80);
    gtk_widget_set_halign(fStatus, GTK_ALIGN_START);
    gtk_widget_set_valign(fStatus, GTK_ALIGN_END);
    gtk_widget_add_css_class(fStatus, "osd");
    gtk_widget_add_css_class(fStatus, "caption");
    gtk_widget_set_margin_start(fStatus, 4);
    gtk_widget_set_margin_bottom(fStatus, 4);
    gtk_widget_set_can_target(fStatus, FALSE);
    gtk_widget_set_visible(fStatus, FALSE);

    auto* overlay = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(overlay), fTabView);
    // The link preview (#645) goes over it all (showLinkPreview).
    fPageOverlay = overlay;
    // Tab tiling (#336): over the tab view while the selected tab is tiled.
    {
        const uint64_t windowId = fModel->id();
        summit::gnome::TileAreaCallbacks callbacks;
        callbacks.focus = [windowId](int64_t id) {
            if (auto* self = BrowserWindow::fromWindowId(windowId))
                if (auto* tab = self->fModel->find(static_cast<uint64_t>(id)))
                    self->fModel->select(*tab);
        };
        callbacks.splitter = [windowId](size_t index, float position, const summit::TileRect& area) {
            if (auto* self = BrowserWindow::fromWindowId(windowId))
                if (auto* tab = self->selectedTab())
                    self->fModel->moveTileSplitter(*tab, index, position, area);
        };
        callbacks.equalize = [windowId](size_t index, const summit::TileRect& area) {
            if (auto* self = BrowserWindow::fromWindowId(windowId))
                if (auto* tab = self->selectedTab())
                    self->fModel->equalizeTiles(*tab, index, area);
        };
        fTileArea = summit::gnome::NewTileArea(std::move(callbacks));
        gtk_widget_set_visible(fTileArea, FALSE);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), fTileArea);
    }
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), fStatus);
    // A tab dragged from the strip onto the page tiles it (as air/OS). The
    // target captures, ahead of the drop target the tab bar puts on the tab
    // view (which moves a tab to the strip's end); other windows' tabs are
    // left to that one.
    fTileDropPanel = gtk_label_new("Drop to tile");
    gtk_widget_add_css_class(fTileDropPanel, "summit-tile-drop");
    gtk_widget_set_halign(fTileDropPanel, GTK_ALIGN_START);
    gtk_widget_set_valign(fTileDropPanel, GTK_ALIGN_START);
    gtk_widget_set_can_target(fTileDropPanel, FALSE);
    gtk_widget_set_visible(fTileDropPanel, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), fTileDropPanel);
    {
        static bool styled = false;
        if (!styled) {
            styled = true;
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider,
                ".summit-tile-drop { background: alpha(@accent_bg_color, 0.3); border: 2px solid @accent_bg_color;"
                " border-radius: 8px; color: @accent_fg_color; font-weight: bold; }");
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
        auto* drop = gtk_drop_target_new(G_TYPE_INVALID, GDK_ACTION_MOVE);
        GType types[] = { ADW_TYPE_TAB_PAGE, pinDragType() };
        gtk_drop_target_set_gtypes(drop, types, 2);
        gtk_drop_target_set_preload(drop, TRUE);
        gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(drop), GTK_PHASE_CAPTURE);
        auto motion = +[](GtkDropTarget* target, double x, double y, BrowserWindow* self) -> GdkDragAction {
            // Another window's tab moves here when dropped on the page.
            if (self->showTileDrop(target, x, y) || self->foreignDraggedTab(gtk_drop_target_get_value(target)))
                return GDK_ACTION_MOVE;
            return static_cast<GdkDragAction>(0);
        };
        g_signal_connect(drop, "enter", G_CALLBACK(motion), this);
        g_signal_connect(drop, "motion", G_CALLBACK(motion), this);
        g_signal_connect(drop, "leave", G_CALLBACK(+[](GtkDropTarget*, BrowserWindow* self) {
            gtk_widget_set_visible(self->fTileDropPanel, FALSE);
        }), this);
        g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget*, const GValue* value, double x, double y, BrowserWindow* self) -> gboolean {
            gtk_widget_set_visible(self->fTileDropPanel, FALSE);
            if (self->foreignDraggedTab(value))
                return self->dropForeignTab(value);
            Tab* tab = self->draggedToPage(value);
            if (!tab)
                return FALSE;
            // The tab bar's drag ends here: no new window.
            if (G_VALUE_HOLDS(value, ADW_TYPE_TAB_PAGE))
                self->fPageAreaDrop = true;
            // Dropped where it cannot tile: the page goes back to its place.
            if (auto drop = self->fModel->tileDropAt(*tab, static_cast<float>(x), static_cast<float>(y))) {
                self->fTileDropTab = tab->id();
                self->fTileDropAnchor = drop->anchor;
                self->fTileDropSide = drop->side;
                // The tab bar attaches the page again when the drag ends
                // (create-window, below); page-attached applies it then.
                g_idle_add_once([](gpointer data) {
                    if (auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(data)))
                        self->applyTileDrop();
                }, GSIZE_TO_POINTER(self->fModel->id()));
            }
            return TRUE;
        }), this);
        gtk_widget_add_controller(overlay, GTK_EVENT_CONTROLLER(drop));
    }
    auto* toasts = adw_toast_overlay_new();
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(toasts), overlay);
    g_object_set_data(G_OBJECT(fWindow), "summit-toasts", toasts);

    // The line over the page (translation's offer and progress).
    fNotice = gtk_action_bar_new();
    fNoticeLabel = gtk_label_new(nullptr);
    gtk_label_set_wrap(GTK_LABEL(fNoticeLabel), TRUE);
    gtk_label_set_xalign(GTK_LABEL(fNoticeLabel), 0);
    gtk_widget_set_hexpand(fNoticeLabel, TRUE);
    gtk_widget_set_margin_start(fNoticeLabel, 6);
    gtk_action_bar_pack_start(GTK_ACTION_BAR(fNotice), fNoticeLabel);
    fNoticeButtons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_action_bar_pack_end(GTK_ACTION_BAR(fNotice), fNoticeButtons);
    gtk_action_bar_set_revealed(GTK_ACTION_BAR(fNotice), FALSE);
    // A message with buttons (actionNotice: Safe Mode's, a form a website
    // rule did not move), until a button or its close button.
    fActionNotice = gtk_action_bar_new();
    fActionNoticeLabel = gtk_label_new(nullptr);
    gtk_label_set_wrap(GTK_LABEL(fActionNoticeLabel), TRUE);
    gtk_label_set_xalign(GTK_LABEL(fActionNoticeLabel), 0);
    gtk_widget_set_hexpand(fActionNoticeLabel, TRUE);
    gtk_widget_set_margin_start(fActionNoticeLabel, 6);
    gtk_action_bar_pack_start(GTK_ACTION_BAR(fActionNotice), fActionNoticeLabel);
    fActionNoticeButtons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    auto* noticeClose = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_add_css_class(noticeClose, "flat");
    gtk_widget_set_tooltip_text(noticeClose, "Close");
    g_signal_connect(noticeClose, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
        std::function<void()> closed;
        for (auto& action : self->fNoticeActions)
            if (action.label.empty())
                closed = std::move(action.run);
        self->closeActionNotice();
        if (closed)
            closed();
    }), this);
    gtk_action_bar_pack_end(GTK_ACTION_BAR(fActionNotice), noticeClose);
    gtk_action_bar_pack_end(GTK_ACTION_BAR(fActionNotice), fActionNoticeButtons);
    gtk_action_bar_set_revealed(GTK_ACTION_BAR(fActionNotice), FALSE);

    auto* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(toasts, TRUE);
    gtk_box_append(GTK_BOX(content), fActionNotice);
    gtk_box_append(GTK_BOX(content), fNotice);
    gtk_box_append(GTK_BOX(content), toasts);
    gtk_box_append(GTK_BOX(content), fFindBar);
    gtk_box_append(GTK_BOX(content), buildReplaceBar());

    fToolbarView = adw_toolbar_view_new();
    gtk_widget_add_css_class(fToolbarView, "summit-window-bars");
    if (tor)
        gtk_widget_add_css_class(fToolbarView, "summit-tor");
    // The bookmarks bar's row, under the toolbar as Safari's favourites
    // and air/OS's bar: the bar (clipped; » has the rest) and extensions'
    // bookmark-bar actions at its end.
    fBookmarksRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(fBookmarksRow, "summit-bookmarks-bar");
    fBookmarksBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_margin_start(fBookmarksBox, 6);
    fBookmarksScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fBookmarksScroll), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(fBookmarksScroll), fBookmarksBox);
    gtk_widget_set_hexpand(fBookmarksScroll, TRUE);
    {
        // Pages, links, tabs and the bar's own buttons dropped on the bar
        // (as air/OS's): before a button, or into a folder's middle half.
        static bool styled = false;
        if (!styled) {
            styled = true;
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider,
                ".summit-drop-before { box-shadow: inset 2px 0 @accent_color; }"
                ".summit-drop-after { box-shadow: inset -2px 0 @accent_color; }"
                ".summit-drop-into { background: alpha(@accent_color, 0.25); }");
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
        auto* drop = gtk_drop_target_new(G_TYPE_INVALID, static_cast<GdkDragAction>(GDK_ACTION_COPY | GDK_ACTION_MOVE));
        GType types[] = { ADW_TYPE_TAB_PAGE, G_TYPE_STRING };
        gtk_drop_target_set_gtypes(drop, types, G_N_ELEMENTS(types));
        auto motion = +[](GtkDropTarget* target, double x, double, BrowserWindow* self) -> GdkDragAction {
            auto where = self->barDropAt(x);
            self->markBarDrop(&where);
            GdkDrop* drop = gtk_drop_target_get_current_drop(target);
            // A tab's drag only offers to move it (the tab goes back to its place).
            return drop && (gdk_drop_get_actions(drop) & GDK_ACTION_COPY) ? GDK_ACTION_COPY : GDK_ACTION_MOVE;
        };
        g_signal_connect(drop, "enter", G_CALLBACK(motion), this);
        g_signal_connect(drop, "motion", G_CALLBACK(motion), this);
        g_signal_connect(drop, "leave", G_CALLBACK(+[](GtkDropTarget*, BrowserWindow* self) { self->markBarDrop(nullptr); }), this);
        g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget*, const GValue* value, double x, double, BrowserWindow* self) -> gboolean {
            const auto where = self->barDropAt(x);
            self->markBarDrop(nullptr);
            int64_t id = 0;
            std::string url;
            std::string title;
            if (G_VALUE_HOLDS(value, ADW_TYPE_TAB_PAGE)) {
                Tab* tab = self->tabForPage(ADW_TAB_PAGE(g_value_get_object(value)));
                if (!tab || tab->isPrivate())
                    return FALSE;
                url = tab->url();
                title = tab->title();
            } else if (G_VALUE_HOLDS(value, G_TYPE_STRING) && g_value_get_string(value)) {
                id = sDraggedBookmark;
                if (!id) {
                    // A link or an address: its first line.
                    url = g_value_get_string(value);
                    url = url.substr(0, url.find_first_of("\r\n"));
                    url.erase(0, url.find_first_not_of(" \t"));
                    url.erase(url.find_last_not_of(" \t") + 1);
                }
            } else
                return FALSE;
            if (const auto message = browser().dropOnBookmarksBar(id, url, title, where.folder, where.index); !message.empty())
                self->toast(message);
            return TRUE;
        }), this);
        gtk_widget_add_controller(fBookmarksScroll, GTK_EVENT_CONTROLLER(drop));
    }
    {
        // The secondary button on a separator or the bar's empty space (a
        // button's own gesture takes its clicks): their menus, as air/OS's.
        auto* clicks = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(clicks), GDK_BUTTON_SECONDARY);
        g_signal_connect(clicks, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, BrowserWindow* self) {
            auto* bar = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
            GtkWidget* box = self->fBookmarksBox;
            GtkWidget* picked = gtk_widget_pick(bar, x, y, GTK_PICK_DEFAULT);
            while (picked && picked != bar && picked != box && gtk_widget_get_parent(picked) != box)
                picked = gtk_widget_get_parent(picked);
            summit::BookmarkNode empty; // id 0: the empty space
            const summit::BookmarkNode* node = &empty;
            if (picked && picked != bar && picked != box) {
                const char* id = static_cast<const char*>(g_object_get_data(G_OBJECT(picked), "summit-bookmark-id"));
                const auto* found = id ? browser().profile().bookmarks.Find(std::strtoll(id, nullptr, 10)) : nullptr;
                if (found && !found->separator)
                    return; // a button: its own menu
                if (found)
                    node = found;
            }
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
            self->showBookmarkMenu(bar, *node, x, y);
        }), this);
        gtk_widget_add_controller(fBookmarksScroll, GTK_EVENT_CONTROLLER(clicks));
    }
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(fBookmarksScroll), TRUE);
    fBookmarksOverflow = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fBookmarksOverflow), "go-next-symbolic");
    gtk_widget_add_css_class(fBookmarksOverflow, "flat");
    gtk_widget_set_tooltip_text(fBookmarksOverflow, "More bookmarks");
    gtk_widget_set_visible(fBookmarksOverflow, FALSE);
    // » when the bar's buttons are wider than the room for them.
    g_signal_connect(gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(fBookmarksScroll)), "changed",
        G_CALLBACK(+[](GtkAdjustment* adjustment, GtkWidget* overflow) {
            gtk_widget_set_visible(overflow, gtk_adjustment_get_upper(adjustment) > gtk_adjustment_get_page_size(adjustment) + 1);
        }), fBookmarksOverflow);
    gtk_box_append(GTK_BOX(fBookmarksRow), fBookmarksScroll);
    gtk_box_append(GTK_BOX(fBookmarksRow), fBookmarksOverflow);
    gtk_box_append(GTK_BOX(fBookmarksRow), fBookmarkActions);

    // Tabs, toolbar, bookmarks bar: Firefox's and Chrome's order.
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(fToolbarView), fTitleBar);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(fToolbarView), header);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(fToolbarView), fBookmarksRow);
    fBlockingBanner = adw_banner_new("");
    adw_banner_set_use_markup(ADW_BANNER(fBlockingBanner), FALSE);
    gtk_widget_set_visible(fBlockingBanner, FALSE);
    g_signal_connect(fBlockingBanner, "button-clicked", G_CALLBACK(+[](AdwBanner*, BrowserWindow* self) {
        desktop::Browser::shared().extensions().dismissBlockingFaults();
    }), this);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(fToolbarView), fBlockingBanner);
    // The extension sidebar's place, left of the pages (#389, as air/OS's).
    fSidebarBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_size_request(fSidebarBox, 180, -1);
    gtk_widget_set_visible(fSidebarBox, FALSE);
    {
        auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_widget_set_margin_start(row, 8);
        gtk_widget_set_margin_end(row, 2);
        gtk_widget_set_margin_top(row, 2);
        gtk_widget_set_margin_bottom(row, 2);
        fSidebarTitle = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(fSidebarTitle), 0);
        gtk_label_set_ellipsize(GTK_LABEL(fSidebarTitle), PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(fSidebarTitle, TRUE);
        gtk_widget_add_css_class(fSidebarTitle, "heading");
        auto* close = gtk_button_new_from_icon_name("window-close-symbolic");
        gtk_widget_add_css_class(close, "flat");
        gtk_widget_set_tooltip_text(close, "Close the sidebar");
        gtk_actionable_set_action_name(GTK_ACTIONABLE(close), "win.close-sidebar");
        gtk_box_append(GTK_BOX(row), fSidebarTitle);
        gtk_box_append(GTK_BOX(row), close);
        gtk_box_append(GTK_BOX(fSidebarBox), row);
    }
    fSidebarPaned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(fSidebarPaned), fSidebarBox);
    gtk_paned_set_end_child(GTK_PANED(fSidebarPaned), content);
    gtk_paned_set_resize_start_child(GTK_PANED(fSidebarPaned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(fSidebarPaned), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(fSidebarPaned), FALSE);
    gtk_paned_set_position(GTK_PANED(fSidebarPaned), 300);
    // The vertical tabs' sidebar, from top to bottom: a fixed
    // header (the sidebar toggle; New Tab, the extensions' tab-strip actions
    // and List All Tabs at its end), then, scrolling together, the pinned
    // tabs' tiles, the bookmarks bar's items, a divider and the other tabs.
    {
        static bool styled = false;
        if (!styled) {
            styled = true;
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider,
                ".summit-tab-sidebar-header { padding: 4px 6px; }"
                ".summit-tab-sidebar-header button { min-width: 28px; min-height: 28px; padding: 2px; }"
                ".summit-side-toolbar { padding: 4px 6px 0 6px; border-spacing: 2px; }"
                ".summit-side-toolbar button { min-width: 28px; min-height: 28px; padding: 2px; }"
                ".summit-side-toolbar windowcontrols > button { min-width: 22px; min-height: 22px; padding: 3px; }"
                ".summit-pinned-grid { padding: 4px 8px 2px 8px; }"
                ".summit-pinned-grid > flowboxchild { padding: 2px; background: none; }"
                "button.summit-pinned-tile { min-width: 36px; min-height: 32px; padding: 0; border-radius: 8px;"
                " background-color: alpha(currentColor, 0.07); }"
                "button.summit-pinned-tile:hover { background-color: alpha(currentColor, 0.12); }"
                "button.summit-pinned-tile:active { background-color: alpha(currentColor, 0.18); }"
                "button.summit-pinned-tile.summit-selected { background-color: alpha(@accent_bg_color, 0.28);"
                " box-shadow: inset 0 0 0 1px alpha(@accent_bg_color, 0.6); }"
                "button.summit-pinned-badge { min-width: 14px; min-height: 14px; padding: 0; margin: 1px; }"
                "button.summit-pinned-badge image { -gtk-icon-size: 10px; }"
                ".summit-unread-badge { background-color: @error_bg_color; color: @error_fg_color; border-radius: 7px;"
                " font-size: 8pt; font-weight: bold; min-width: 14px; min-height: 14px; padding: 0 3px; margin: 1px; }"
                ".summit-unread-badge.summit-unread-dot { min-width: 8px; min-height: 8px; padding: 0; border-radius: 4px; margin: 3px; }"
                ".summit-sidebar-bookmarks { padding: 2px 6px; }"
                ".summit-sidebar-bookmarks > button { padding: 4px 8px; min-height: 24px; font-weight: normal; }"
                ".summit-sidebar-bookmarks > separator { margin: 3px 8px; }"
                ".summit-sidebar-divider { margin: 4px 12px; }"
                ".summit-tab-sidebar.collapsed .navigation-sidebar > row { padding-left: 4px; padding-right: 4px; }"
                ".summit-tab-sidebar.collapsed .navigation-sidebar button.circular { min-width: 20px; min-height: 20px; padding: 0; }");
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
    }
    fTabHeader = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_add_css_class(fTabHeader, "summit-tab-sidebar-header");
    fCollapseTabs = gtk_button_new_from_icon_name("sidebar-show-symbolic");
    gtk_widget_add_css_class(fCollapseTabs, "flat");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fCollapseTabs), "win.collapse-tabs");
    fTabHeaderSpace = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(fTabHeaderSpace, TRUE);
    fAllTabsButton = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fAllTabsButton), "pan-down-symbolic");
    gtk_widget_add_css_class(fAllTabsButton, "flat");
    gtk_widget_set_tooltip_text(fAllTabsButton, "List All Tabs");
    gtk_accessible_update_property(GTK_ACCESSIBLE(fAllTabsButton), GTK_ACCESSIBLE_PROPERTY_LABEL, "List All Tabs", -1);
    // Made when it opens: the tabs as they are then.
    gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(fAllTabsButton), +[](GtkMenuButton*, gpointer data) {
        static_cast<BrowserWindow*>(data)->fillAllTabsMenu();
    }, this, nullptr);
    gtk_box_append(GTK_BOX(fTabHeader), fCollapseTabs);
    gtk_box_append(GTK_BOX(fTabHeader), fTabHeaderSpace);
    gtk_box_append(GTK_BOX(fTabHeader), fAllTabsButton);
    // Above it, with the address field in the sidebar: the window's buttons,
    // Back, Forward, Reload and the main menu; then the field.
    fSideBar = gtk_window_handle_new();
    {
        auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(row, "toolbar");
        gtk_widget_add_css_class(row, "summit-side-toolbar");
        auto* space = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_hexpand(space, TRUE);
        auto* start = gtk_window_controls_new(GTK_PACK_START);
        auto* end = gtk_window_controls_new(GTK_PACK_END);
        for (auto* controls : { start, end })
            g_object_bind_property(controls, "empty", controls, "visible", static_cast<GBindingFlags>(G_BINDING_SYNC_CREATE | G_BINDING_INVERT_BOOLEAN));
        gtk_box_append(GTK_BOX(row), start);
        gtk_box_append(GTK_BOX(row), space);
        gtk_box_append(GTK_BOX(row), end);
        gtk_window_handle_set_child(GTK_WINDOW_HANDLE(fSideBar), row);
    }
    fSideAddress = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(fSideAddress, "toolbar");
    gtk_widget_add_css_class(fSideAddress, "summit-side-toolbar");
    gtk_widget_set_visible(fSideBar, FALSE);
    gtk_widget_set_visible(fSideAddress, FALSE);

    // Not a pin inside a folder, nor a tab of a closed group (#736).
    fPinnedFilter = GTK_FILTER(gtk_custom_filter_new(+[](gpointer page, gpointer self) -> gboolean {
        return static_cast<BrowserWindow*>(self)->pinGridHas(ADW_TAB_PAGE(page));
    }, this, nullptr));
    fUnpinnedFilter = GTK_FILTER(gtk_custom_filter_new(+[](gpointer page, gpointer self) -> gboolean {
        return static_cast<BrowserWindow*>(self)->sidebarHas(ADW_TAB_PAGE(page));
    }, this, nullptr));
    // The window keeps them (and the list's selection, below).
    g_object_set_data_full(G_OBJECT(fWindow), "summit-pinned-filter", fPinnedFilter, g_object_unref);
    g_object_set_data_full(G_OBJECT(fWindow), "summit-unpinned-filter", fUnpinnedFilter, g_object_unref);
    fPinnedGrid = gtk_flow_box_new();
    gtk_widget_add_css_class(fPinnedGrid, "summit-pinned-grid");
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(fPinnedGrid), GTK_SELECTION_NONE);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(fPinnedGrid), TRUE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(fPinnedGrid), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fPinnedGrid), 12);
    gtk_widget_set_visible(fPinnedGrid, FALSE);
    fSidebarBookmarks = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(fSidebarBookmarks, "summit-sidebar-bookmarks");
    gtk_widget_set_visible(fSidebarBookmarks, FALSE);
    fSidebarDivider = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_add_css_class(fSidebarDivider, "summit-sidebar-divider");
    // Both presentations use AdwTabView's own pages (the list, those not
    // pinned, in a selection kept in step with the view's).
    auto* factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "bind", G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* item, gpointer data) {
        auto* self = static_cast<BrowserWindow*>(data);
        if (self->bindPin(item))
            return;
        auto* page = ADW_TAB_PAGE(gtk_list_item_get_item(item));
        auto* row = self->sidebarRow(page, VerticalTab(ADW_TAB_VIEW(self->fTabView), page, item,
            G_OBJECT(g_action_map_lookup_action(G_ACTION_MAP(self->fWindow), "collapse-tabs"))));
        gtk_list_item_set_child(item, row);
        self->fillSidebarRow(row);
    }), this);
    g_signal_connect(factory, "unbind", G_CALLBACK(+[](GtkListItemFactory*, GtkListItem* item, BrowserWindow* self) {
        self->unbindPin(item);
        gtk_list_item_set_child(item, nullptr);
    }), this);
    fTabList = gtk_list_view_new(nullptr, factory);
    gtk_widget_add_css_class(fTabList, "navigation-sidebar");
    auto* sections = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(sections), fPinnedGrid);
    gtk_box_append(GTK_BOX(sections), fSidebarBookmarks);
    gtk_box_append(GTK_BOX(sections), fSidebarDivider);
    gtk_box_append(GTK_BOX(sections), fTabList);
    gtk_box_append(GTK_BOX(sections), buildLiveFolders());
    fTabSections = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fTabSections), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(fTabSections), sections);
    gtk_widget_set_vexpand(fTabSections, TRUE);
    auto* sectionsScroll = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(fTabSections));
    g_signal_connect_swapped(sectionsScroll, "value-changed", G_CALLBACK(+[](BrowserWindow* self) {
        self->fTabListTries = 0;
        self->followTabListSoon();
    }), this);
    g_signal_connect_swapped(sectionsScroll, "changed", G_CALLBACK(+[](BrowserWindow* self) { self->followTabListSoon(); }), this);
    fTabColumn = NewThemeColumn();
    gtk_widget_add_css_class(fTabColumn, "summit-tab-sidebar");
    gtk_box_append(GTK_BOX(fTabColumn), fSideBar);
    gtk_box_append(GTK_BOX(fTabColumn), fSideAddress);
    gtk_box_append(GTK_BOX(fTabColumn), fTabHeader);
    gtk_box_append(GTK_BOX(fTabColumn), fTabSections);
    // The secondary button where nothing is: the sidebar's own menu.
    {
        auto* click = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
        g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, BrowserWindow* self) {
            self->showSidebarMenu(x, y);
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        }), this);
        gtk_widget_add_controller(fTabColumn, GTK_EVENT_CONTROLLER(click));
    }
    // The media and call cards (#646) at the sidebar's foot.
    fMediaCards = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_visible(fMediaCards, FALSE);
    gtk_box_append(GTK_BOX(fTabColumn), fMediaCards);
    // The paned's start child may be narrower than what it holds while its
    // edge is dragged (to collapse it), so it holds them in a scroller with
    // no horizontal minimum.
    fTabSidebar = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fTabSidebar), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(fTabSidebar), fTabColumn);
    gtk_widget_set_size_request(fTabSidebar, kCollapsedTabWidth, -1);
    installSpaces();
    const int savedWidth = browser().profile().verticalTabsWidth;
    fExpandedTabWidth = savedWidth ? std::clamp(savedWidth, kMinimumTabWidth, kMaximumTabWidth) : kDefaultTabWidth;
    auto* panes = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    fTabPanes = panes;
    gtk_paned_set_start_child(GTK_PANED(panes), fTabSidebar);
    gtk_paned_set_end_child(GTK_PANED(panes), fSidebarPaned);
    gtk_paned_set_resize_start_child(GTK_PANED(panes), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(panes), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(panes), FALSE);
    gtk_paned_set_position(GTK_PANED(panes), fExpandedTabWidth);
    // The inner edge's drag: collapses, expands and sizes the sidebar.
    // Right-to-left, its first child is on the right (#1378); the page and the
    // tabs in it keep their own direction.
    gtk_widget_set_direction(panes, browser().sidebarOnRight() ? GTK_TEXT_DIR_RTL : GTK_TEXT_DIR_LTR);
    g_signal_connect(panes, "notify::position", G_CALLBACK(+[](GtkPaned*, GParamSpec*, BrowserWindow* self) {
        self->tabPanePositionChanged();
    }), this);
    {
        auto* release = gtk_event_controller_legacy_new();
        gtk_event_controller_set_propagation_phase(release, GTK_PHASE_CAPTURE);
        g_signal_connect(release, "event", G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* event, BrowserWindow* self) -> gboolean {
            const auto type = gdk_event_get_event_type(event);
            if (type == GDK_BUTTON_PRESS || type == GDK_TOUCH_BEGIN) {
                self->fTabPanePressed = true;
                self->limitTabPane();
            } else if (type == GDK_BUTTON_RELEASE || type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL) {
                self->fTabPanePressed = false;
                self->limitTabPane();
                self->tabPaneDragEnded();
            }
            return FALSE;
        }), this);
        gtk_widget_add_controller(panes, release);
    }
    fSlidePane = NewSlidePane(panes);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(fToolbarView), fSlidePane);
    updateTabLayout();
    adw_toolbar_view_set_top_bar_style(ADW_TOOLBAR_VIEW(fToolbarView), ADW_TOOLBAR_RAISED);
    fActionOverlay = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(fActionOverlay), fToolbarView);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(fWindow), fActionOverlay);

    // Suggestions under the address field.
    fSuggestions = gtk_popover_new();
    gtk_popover_set_has_arrow(GTK_POPOVER(fSuggestions), FALSE);
    gtk_popover_set_autohide(GTK_POPOVER(fSuggestions), FALSE);
    gtk_popover_set_position(GTK_POPOVER(fSuggestions), GTK_POS_BOTTOM);
    gtk_widget_set_halign(fSuggestions, GTK_ALIGN_FILL);
    fSuggestionList = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(fSuggestionList), GTK_SELECTION_SINGLE);
    gtk_widget_add_css_class(fSuggestionList, "navigation-sidebar");
    gtk_popover_set_child(GTK_POPOVER(fSuggestions), fSuggestionList);
    gtk_widget_set_parent(fSuggestions, fAddress);
    g_signal_connect(fSuggestionList, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, BrowserWindow* self) {
        gtk_list_box_select_row(GTK_LIST_BOX(self->fSuggestionList), row);
        self->activateAddress();
    }), this);
    auto* suggestionMenu = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(suggestionMenu), GDK_BUTTON_SECONDARY);
    g_signal_connect(suggestionMenu, "pressed", G_CALLBACK(+[](GtkGestureClick*, int, double, double y, BrowserWindow* self) {
        if (auto* row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(self->fSuggestionList), int(y)))
            self->showSuggestionMenu(row);
    }), this);
    gtk_widget_add_controller(fSuggestionList, GTK_EVENT_CONTROLLER(suggestionMenu));

    // The address field.
    g_signal_connect(fAddress, "activate", G_CALLBACK(+[](GtkEntry*, BrowserWindow* self) { self->activateAddress(); }), this);
    g_signal_connect(fAddress, "icon-release", G_CALLBACK(+[](GtkEntry*, GtkEntryIconPosition position, BrowserWindow* self) {
        if (position == GTK_ENTRY_ICON_SECONDARY)
            self->showPasswordMenu();
    }), this);
    g_signal_connect(fAddress, "changed", G_CALLBACK(+[](GtkEditable* editable, BrowserWindow* self) {
        if (self->fSettingAddress)
            return;
        self->fEditingAddress = true;
        // Inline completion when typing forward at the end, a character at a
        // time: not when deleting, nor for a paste or a drop, which is taken
        // as it is (#664).
        std::string text = gtk_editable_get_text(editable);
        bool forward = g_utf8_strlen(text.c_str(), -1) == g_utf8_strlen(self->fTypedAddress.c_str(), -1) + 1 && text.compare(0, self->fTypedAddress.size(), self->fTypedAddress) == 0
            && gtk_editable_get_position(editable) == static_cast<int>(g_utf8_strlen(text.c_str(), -1));
        self->fTypedAddress = text;
        auto completed = self->updateSuggestions(forward);
        if (completed.size() <= text.size())
            return;
        // Idle: GtkText is still inside its insertion.
        struct Fill { BrowserWindow* self; std::string text; long typed; };
        g_idle_add_once([](gpointer data) {
            auto* fill = static_cast<Fill*>(data);
            auto* self = fill->self;
            if (self->fEditingAddress && self->addressHasFocus() && self->fTypedAddress.size() <= fill->text.size() && fill->text.compare(0, self->fTypedAddress.size(), self->fTypedAddress) == 0
                && static_cast<long>(g_utf8_strlen(self->fTypedAddress.c_str(), -1)) == fill->typed) {
                self->fSettingAddress = true;
                gtk_editable_set_text(GTK_EDITABLE(self->fAddress), fill->text.c_str());
                self->selectAddressFrom(int(fill->typed));
                self->fSettingAddress = false;
            }
            delete fill;
        }, new Fill { self, std::move(completed), g_utf8_strlen(text.c_str(), -1) });
    }), this);
    auto* addressKeys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(addressKeys, GTK_PHASE_CAPTURE);
    g_signal_connect(addressKeys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
        if (keyval == GDK_KEY_Escape)
            return self->escapeAddress();
        if (self->siteSearchKey(keyval, state))
            return TRUE;
        // Ctrl+Enter: www. and .com around one word; Alt+Enter: in a new tab
        // (#824). The two go together.
        if ((state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter || keyval == GDK_KEY_ISO_Enter)) {
            self->fModel->setGoInNewTab(state & GDK_ALT_MASK);
            const bool chosen = gtk_widget_get_visible(self->fSuggestions) && gtk_list_box_get_selected_row(GTK_LIST_BOX(self->fSuggestionList));
            // Not what was filled in after the typed letters (selected).
            int start = 0;
            int end = 0;
            const bool filled = gtk_editable_get_selection_bounds(GTK_EDITABLE(self->fAddress), &start, &end) && start > 0
                && end == static_cast<int>(gtk_entry_get_text_length(GTK_ENTRY(self->fAddress)));
            g_autofree char* typed = gtk_editable_get_chars(GTK_EDITABLE(self->fAddress), 0, filled ? start : -1);
            const auto word = (state & GDK_CONTROL_MASK) && !chosen && !self->fModel->siteSearch().Active()
                ? summit::WordAddress(typed) : std::string();
            if (word.empty())
                self->activateAddress();
            else {
                self->hideSuggestions();
                self->fEditingAddress = false;
                self->fModel->goTyped(word);
                self->focusPage();
            }
            self->fModel->setGoInNewTab(false);
            return TRUE;
        }
        if (gtk_widget_get_visible(self->fSuggestions))
            if (auto* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(self->fSuggestionList))) {
                if (keyval == GDK_KEY_Delete && (state & GDK_SHIFT_MASK) && !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK)))
                    return self->removeSuggestionRow(row);
                if (keyval == GDK_KEY_Menu || (keyval == GDK_KEY_F10 && (state & GDK_SHIFT_MASK)))
                    return self->showSuggestionMenu(row);
            }
        if ((keyval == GDK_KEY_Down || keyval == GDK_KEY_Up) && gtk_widget_get_visible(self->fSuggestions)) {
            auto* list = GTK_LIST_BOX(self->fSuggestionList);
            auto* row = gtk_list_box_get_selected_row(list);
            int index = row ? gtk_list_box_row_get_index(row) + (keyval == GDK_KEY_Down ? 1 : -1) : (keyval == GDK_KEY_Down ? 0 : -1);
            auto* target = index >= 0 ? gtk_list_box_get_row_at_index(list, index) : nullptr;
            if (target) {
                gtk_list_box_select_row(list, target);
                const char* url = static_cast<const char*>(g_object_get_data(G_OBJECT(target), "summit-url"));
                self->fSettingAddress = true;
                gtk_editable_set_text(GTK_EDITABLE(self->fAddress), url ? url : "");
                gtk_editable_set_position(GTK_EDITABLE(self->fAddress), -1);
                self->fSettingAddress = false;
                // The focus stays in the field, so nothing else tells a screen reader the row.
                Announce(GTK_ACCESSIBLE(self->fAddress), static_cast<const char*>(g_object_get_data(G_OBJECT(target), "summit-said")),
                    GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
            } else {
                gtk_list_box_unselect_all(list);
                self->fSettingAddress = true;
                gtk_editable_set_text(GTK_EDITABLE(self->fAddress), self->fTypedAddress.c_str());
                gtk_editable_set_position(GTK_EDITABLE(self->fAddress), -1);
                self->fSettingAddress = false;
            }
            return TRUE;
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(fAddress, addressKeys);
    auto* addressFocus = gtk_event_controller_focus_new();
    g_signal_connect(addressFocus, "leave", G_CALLBACK(+[](GtkEventControllerFocus*, BrowserWindow* self) {
        if (self->fMovingAddress || self->downloadsClosing())
            return;
        self->hideSuggestions();
        self->fEditingAddress = false;
        self->updateAddress(true);
    }), this);
    g_signal_connect(addressFocus, "enter", G_CALLBACK(+[](GtkEventControllerFocus*, BrowserWindow* self) {
        if (self->fMovingAddress || self->downloadsClosing())
            return;
        // Select it all, as other browsers do, once GTK has placed the cursor.
        // Not what was typed since: on a busy computer letters come before
        // the idle callback, and the next key would replace them all.
        g_clear_handle_id(&self->fSelectAddress, g_source_remove);
        self->fSelectAddress = g_idle_add_once([](gpointer data) {
            auto* self = static_cast<BrowserWindow*>(data);
            self->fSelectAddress = 0;
            if (self->fEditingAddress)
                return;
            gtk_editable_select_region(GTK_EDITABLE(self->fAddress), 0, -1);
        }, self);
    }), this);
    gtk_widget_add_controller(fAddress, addressFocus);
    // A double click selects the word at the text cursor (GtkText), which the
    // selection above has put at the end: under the pointer with it, first.
    // Nor does that selection come after the word's, on a busy computer.
    if (auto* text = gtk_editable_get_delegate(GTK_EDITABLE(fAddress)); GTK_IS_TEXT(text)) {
        auto* wordClick = gtk_gesture_click_new();
        gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(wordClick), GTK_PHASE_CAPTURE);
        g_signal_connect(wordClick, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int presses, double x, double, BrowserWindow* self) {
            if (presses != 2)
                return;
            g_clear_handle_id(&self->fSelectAddress, g_source_remove);
            auto* text = GTK_TEXT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture)));
            // The last place that is not right of the pointer.
            int from = 0;
            for (int to = gtk_entry_buffer_get_length(gtk_text_get_buffer(text)); from < to;) {
                const int middle = (from + to + 1) / 2;
                graphene_rect_t place;
                gtk_text_compute_cursor_extents(text, middle, &place, nullptr);
                if (place.origin.x <= x)
                    from = middle;
                else
                    to = middle - 1;
            }
            // In front of a word's first letter GTK takes the sign before it
            // too: behind that letter then.
            const char* address = gtk_editable_get_text(GTK_EDITABLE(text));
            const char* letter = g_utf8_offset_to_pointer(address, from);
            if (from > 0 && *letter && g_unichar_isalnum(g_utf8_get_char(letter)) && !g_unichar_isalnum(g_utf8_get_char(g_utf8_prev_char(letter))))
                ++from;
            gtk_editable_set_position(GTK_EDITABLE(text), from);
        }), this);
        gtk_widget_add_controller(GTK_WIDGET(text), GTK_EVENT_CONTROLLER(wordClick));
    }

    // Tabs.
    g_signal_connect(fTabView, "notify::selected-page", G_CALLBACK(+[](AdwTabView* view, GParamSpec*, BrowserWindow* self) {
        if (self->fRemovingTabPage || self->fSyncingStrip)
            return;
        self->syncTabSelection();
        self->revealSelectedTab();
        auto* tab = self->tabForPage(adw_tab_view_get_selected_page(view));
        if (tab && tab != self->fModel->selected())
            self->fModel->select(*tab);
    }), this);
    g_signal_connect(fTabView, "close-page", G_CALLBACK(+[](AdwTabView* view, AdwTabPage* page, BrowserWindow* self) -> gboolean {
        // A person's close (the close button, a middle click): a pinned tab
        // may unload instead (#632), its page staying.
        Tab* tab = self->tabForPage(page);
        const bool closed = !tab || self->fModel->closeByUser(*tab);
        // The model's close asked to close this page again, which the view
        // ignores while it closes it: finish it here.
        if (adw_tab_view_get_page(view, adw_tab_page_get_child(page)) == page)
            adw_tab_view_close_page_finish(view, page, closed);
        return GDK_EVENT_STOP;
    }), this);
    g_signal_connect(fTabView, "page-reordered", G_CALLBACK(+[](AdwTabView*, AdwTabPage* page, int position, BrowserWindow* self) {
        // The strip's places are those of its tabs alone (#685).
        if (auto* tab = self->fSyncingStrip ? nullptr : self->tabForPage(page); tab && self->stripPosition(*tab) != position)
            self->fModel->moveByUser(*tab, self->fModel->indexForStrip(position, tab));
    }), this);
    g_signal_connect(fTabView, "indicator-activated", G_CALLBACK(+[](AdwTabView*, AdwTabPage* page, BrowserWindow* self) {
        if (auto* tab = self->tabForPage(page))
            browser().setMuted(*tab, !tab->muted());
    }), this);
    // The tab menu (a right click on a tab): for the tab it opened on.
    auto* tabMenu = buildTabMenu();
    adw_tab_view_set_menu_model(ADW_TAB_VIEW(fTabView), G_MENU_MODEL(tabMenu));
    g_object_unref(tabMenu);
    g_signal_connect(fTabView, "setup-menu", G_CALLBACK(+[](AdwTabView*, AdwTabPage* page, BrowserWindow* self) {
        if (!page) {
            // Closed: forgotten after its item (if one was chosen) has run.
            g_idle_add_once([](gpointer data) {
                if (auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(data)))
                    self->fMenuTab = 0;
            }, GSIZE_TO_POINTER(self->fModel->id()));
            return;
        }
        auto* tab = self->tabForPage(page);
        self->fMenuTab = tab ? tab->id() : 0;
        if (!tab)
            return;
        auto state = [self](const char* name, bool on) {
            if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(self->fWindow), name))
                g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(on));
        };
        state("tab-pinned", tab->pinned());
        self->fillTabChangeMenus();
        g_menu_remove_all(self->fPinMenu);
        if (tab->pinned() && !tab->offTheRecord() && tab->url() != tab->pinTarget()) {
            if (!tab->pinTarget().empty())
                g_menu_append(self->fPinMenu, ("Back to Pinned Page · " + summit::AddressHost(tab->pinTarget())).c_str(), "win.back-to-pin");
            if (!summit::WebActionURL(tab->url()).empty())
                g_menu_append(self->fPinMenu, "Use Current Page as Pin", "win.update-pin");
            // #632: the page to a tab of its own, the pin back to its page.
            if (!tab->url().empty())
                g_menu_append(self->fPinMenu, "Separate from Pin", "win.tab-separate-pin");
        }
        if (tab->pinned() && !tab->offTheRecord()) {
            g_menu_append(self->fPinMenu, "Edit Pin…", "win.tab-edit-pin");
            if (browser().profile().tabPreferences.unreadBadges) {
                g_menu_append(self->fPinMenu, "Show Unread Count", "win.tab-unread");
                state("tab-unread", !browser().profile().tabPreferences.unreadBadgesOff.count(tab->unreadSite()));
            }
        }
        g_menu_remove_all(self->fCopyAddressMenu);
        {
            const bool several = tab->highlighted() || (tab == self->selectedTab()
                && std::any_of(self->fModel->tabs().begin(), self->fModel->tabs().end(), [](auto& other) { return other->highlighted(); }));
            g_menu_append(self->fCopyAddressMenu, several ? "Copy Addresses" : "Copy Address", "win.tab-copy-address");
        }
        g_menu_remove_all(self->fSendTabMenu);
        if (!tab->unrecorded())
            self->appendSendToDevice(self->fSendTabMenu, tab->url(), tab->title());
        state("tab-muted", tab->muted());
        g_menu_remove_all(self->fTileWithSection);
        auto* others = g_menu_new();
        for (const Tab* other : self->fModel->stripTabs()) {
            if (other == tab)
                continue;
            std::string label = other->displayTitle();
            if (label.size() > 60)
                label = label.substr(0, 57) + "…";
            AppendItem(others, label.c_str(), "win.tab-tile-with", std::to_string(other->id()));
        }
        if (g_menu_model_get_n_items(G_MENU_MODEL(others)))
            g_menu_append_submenu(self->fTileWithSection, "Tile with", G_MENU_MODEL(others));
        g_object_unref(others);
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(self->fWindow), "tab-untile"))
            g_simple_action_set_enabled(G_SIMPLE_ACTION(action), self->fModel->tilingOf(*tab) != nullptr);
        self->fillTabContainerMenus(*tab);
        self->fillTabSpaceMenu(*tab);
        // Off the record (#345), as air/OS's tab menu.
        g_menu_remove_all(self->fOtrSection);
        if (tab->offTheRecord())
            g_menu_append(self->fOtrSection, "End Off-the-Record Visit", "win.tab-end-otr");
        else if (browser().canGoOffTheRecord(*tab))
            g_menu_append(self->fOtrSection, "Reload Off the Record", "win.tab-reload-otr");
        // Tab groups, and a pinned tab's folder (#736).
        self->fillTabGroupMenu(*tab);
        auto enable = [self](const char* name, bool on) {
            if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(self->fWindow), name))
                g_simple_action_set_enabled(G_SIMPLE_ACTION(action), on);
        };
        enable("tab-move-window", self->fModel->tabs().size() > 1);
        enable("tab-group-remove", tab->group() != 0);
        enable("tab-close-others", !self->fModel->tabsBeside(*tab, summit::desktop::Window::Beside::Both).empty());
        enable("tab-close-right", !self->fModel->tabsBeside(*tab, summit::desktop::Window::Beside::Right).empty());
        enable("tab-close-left", !self->fModel->tabsBeside(*tab, summit::desktop::Window::Beside::Left).empty());
        enable("tab-copy-address", !tab->url().empty());
        enable("tab-unload", tab->view() && !self->fModel->onScreen(*tab));
        enable("tab-forget-site", !Browser::siteToForget(*tab).empty());
    }), this);
    g_signal_connect(fTabView, "page-attached", G_CALLBACK(+[](AdwTabView*, AdwTabPage* page, int position, BrowserWindow* self) {
        if (!self->fSyncingStrip)
            self->pageAttached(page, position);
    }), this);
    g_signal_connect(fTabView, "create-window", G_CALLBACK(+[](AdwTabView*, BrowserWindow* self) -> AdwTabView* {
        // Dropped on another window's page: that window takes it (at its end).
        // Dropped on this window's page (to tile it): the page comes back.
        if (std::exchange(self->fPageAreaDrop, false)) {
            if (auto* target = BrowserWindow::fromWindowId(std::exchange(gPageDropWindow, 0)))
                return ADW_TAB_VIEW(target->fTabView);
            return ADW_TAB_VIEW(self->fTabView);
        }
        if (self->fModel->tabs().size() < 2 || !self->fModel->webApp().empty())
            return ADW_TAB_VIEW(self->fTabView);
        // A tab dragged out of the window, as on air/OS: a new window of the
        // same kind takes it (page-attached there moves the tab).
        auto* application = ADW_APPLICATION(gtk_window_get_application(GTK_WINDOW(self->fWindow)));
        auto* window = BrowserWindow::create(application, self->fModel->isPrivate(), self->fModel->isTor());
        window->present();
        return ADW_TAB_VIEW(window->fTabView);
    }), this);

    // Find.
    g_signal_connect(fFindEntry, "search-changed", G_CALLBACK(+[](GtkSearchEntry*, BrowserWindow* self) { self->find(true, false); }), this);
    g_signal_connect(fFindEntry, "activate", G_CALLBACK(+[](GtkSearchEntry*, BrowserWindow* self) { self->find(true, true); }), this);
    g_signal_connect(fFindEntry, "next-match", G_CALLBACK(+[](GtkSearchEntry*, BrowserWindow* self) { self->find(true, true); }), this);
    g_signal_connect(fFindEntry, "previous-match", G_CALLBACK(+[](GtkSearchEntry*, BrowserWindow* self) { self->find(false, true); }), this);
    g_signal_connect(fFindBar, "notify::search-mode-enabled", G_CALLBACK(+[](GtkSearchBar* bar, GParamSpec*, BrowserWindow* self) {
        if (!gtk_search_bar_get_search_mode(bar)) {
            if (auto* tab = self->selectedTab(); tab && tab->view())
                webkit_find_controller_search_finish(webkit_web_view_get_find_controller(tab->view()));
        }
    }), this);

    // windows.Window.state, as the desktop changes it.
    auto stateChanged = +[](GObject*, GParamSpec*, BrowserWindow* self) { self->reportWindowState(); };
    g_signal_connect(fWindow, "notify::maximized", G_CALLBACK(stateChanged), this);
    g_signal_connect(fWindow, "notify::fullscreened", G_CALLBACK(stateChanged), this);
    // Its normal size (#916): GTK leaves this one alone while the window is
    // maximized, full screen or tiled.
    auto sizeChanged = +[](GObject*, GParamSpec*, BrowserWindow* self) {
        int width = 0, height = 0;
        gtk_window_get_default_size(GTK_WINDOW(self->fWindow), &width, &height);
        if (self->fModel && !self->fSettingFrame)
            self->fModel->frameChanged(0, 0, width, height);
    };
    g_signal_connect(fWindow, "notify::default-width", G_CALLBACK(sizeChanged), this);
    g_signal_connect(fWindow, "notify::default-height", G_CALLBACK(sizeChanged), this);
    g_signal_connect(fWindow, "realize", G_CALLBACK(+[](GtkWidget* widget, BrowserWindow* self) {
        if (GdkSurface* surface = gtk_native_get_surface(GTK_NATIVE(widget)))
            g_signal_connect(surface, "notify::state", G_CALLBACK(+[](GObject*, GParamSpec*, BrowserWindow* self) { self->reportWindowState(); }), self);
    }), this);
    g_signal_connect(fWindow, "close-request", G_CALLBACK(+[](GtkWindow*, BrowserWindow* self) -> gboolean {
        if (self->fModel && browser().askBeforeClosing(*self->fModel, [self] { self->requestClose(); }))
            return TRUE;
        self->closed();
        return FALSE;
    }), this);

    installActions();
    installSpaceActions();
    spacesChanged();
    installChrome();
    installTabActions();
    installTabCards();
    installDrops();
    installDeviceActions();
    installGroupActions();
    installLinkActions();
    installPageTools();
    installExtensionActions();
    updateToolbar();
    updateBookmarksBar();
    extensionActionsChanged();
    // Extensions act in the window last used.
    g_signal_connect(fWindow, "notify::is-active", G_CALLBACK(+[](GtkWindow* window, GParamSpec*, BrowserWindow* self) {
        if (gtk_window_is_active(window) && self->fModel)
            browser().windowFocused(*self->fModel);
        else if (self->fModel) {
            self->fModel->endCycle(true);
            browser().windowLeft(*self->fModel);
        }
        if (!gtk_window_is_active(window))
            self->selectionSearch(nullptr);
    }), this);
}

// Drops every handler of WIDGET, its event controllers and its descendants
// (popovers included) that was connected with DATA.
static void disconnectHandlers(GtkWidget* widget, gpointer data)
{
    g_signal_handlers_disconnect_by_data(widget, data);
    GListModel* controllers = gtk_widget_observe_controllers(widget);
    for (guint i = 0, count = g_list_model_get_n_items(controllers); i < count; ++i) {
        GObject* controller = G_OBJECT(g_list_model_get_item(controllers, i));
        g_signal_handlers_disconnect_by_data(controller, data);
        g_object_unref(controller);
    }
    g_object_unref(controllers);
    for (GtkWidget* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child))
        disconnectHandlers(child, data);
}

void BrowserWindow::setExtensionTheme(const desktop::ExtensionTheme& given)
{
    // With the selected tab's website colour (#643), when Preferences use them.
    if (&given != &fExtensionTheme)
        fExtensionTheme = given;
    const auto theme = fModel ? desktop::Look::withWebsiteColor(fExtensionTheme, browser().look().websiteColor(*fModel)) : fExtensionTheme;
    GdkDisplay* display = gtk_widget_get_display(fWindow);
    if (fThemeProvider) {
        gtk_style_context_remove_provider_for_display(display, GTK_STYLE_PROVIDER(fThemeProvider));
        g_clear_object(&fThemeProvider);
    }
    if (theme.colors.empty() && theme.frameImage.empty())
        return;
    std::string name = "summit-window-" + std::to_string(fModel->id());
    gtk_widget_add_css_class(fWindow, name.c_str());
    auto rule = [&](const char* selector, const char* background, const char* foreground) {
        return theme.rule(desktop::ExtensionTheme::Syntax::Gtk, "." + name + selector, background, foreground);
    };
    std::string css = rule(" headerbar", "toolbar", "toolbar_text")
        + rule(" headerbar button image", nullptr, "icons")
        + rule(" headerbar entry", "toolbar_field", "toolbar_field_text")
        + rule(" headerbar entry:focus-within", "toolbar_field_focus", "toolbar_field_text_focus")
        + rule(" tabbar", "frame", "tab_background_text")
        + rule(":backdrop tabbar", "frame_inactive", nullptr)
        + rule(" tabbar tab:selected", "tab_selected", "tab_text")
        + rule(" .summit-tab-sidebar row:selected", "tab_selected", "tab_text");
    if (!theme.frameImage.empty()) {
        auto* bytes = g_bytes_new_static(theme.frameImage.data(), theme.frameImage.size());
        auto* texture = gdk_texture_new_from_bytes(bytes, nullptr);
        g_bytes_unref(bytes);
        if (texture) {
            GBytes* png = gdk_texture_save_to_png_bytes(texture);
            gsize size;
            auto* data = static_cast<const guchar*>(g_bytes_get_data(png, &size));
            gchar* encoded = g_base64_encode(data, size);
            css += "." + name + " tabbar { background-image: url(\"data:image/png;base64," + encoded
                + "\"); background-repeat: no-repeat; background-position: right top; }\n";
            g_free(encoded);
            g_bytes_unref(png);
            g_object_unref(texture);
        }
    }
    if (css.empty())
        return;
    fThemeProvider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(fThemeProvider, css.c_str());
    gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(fThemeProvider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
}

void BrowserWindow::closed()
{
    if (!fModel)
        return;
    auto* model = fModel;
    fModel = nullptr;
    g_clear_weak_pointer(&fUndoToast);
    closeTabCard(false);
    if (fTabList)
        endGroups();
    setExtensionTheme({ });
    // The model's tabs go now; the window's widgets with the window.
    browser().closeWindow(*model);
    // The messages can go after this object.
    g_clear_weak_pointer(&fZoomToast);
    g_clear_weak_pointer(&fCrashToast);
    g_object_set_data(G_OBJECT(fWindow), "summit-browser-window", nullptr);
    // GTK destroys the window after this returns, and that fires signals
    // connected with this object: the surface's state, focus leaving the
    // address field, the tab view's selected page. This object is gone by
    // then (quitting on SIGTERM crashed in reportWindowState).
    if (GdkSurface* surface = gtk_native_get_surface(GTK_NATIVE(fWindow)))
        g_signal_handlers_disconnect_by_data(surface, this);
    disconnectHandlers(fWindow, this);
    if (fBarsBack)
        g_source_remove(std::exchange(fBarsBack, 0));
    if (fSelectAddressAgain)
        g_source_remove(std::exchange(fSelectAddressAgain, 0));
    if (fSelectAddress)
        g_source_remove(std::exchange(fSelectAddress, 0));
    if (GdkFrameClock* clock = gtk_widget_get_frame_clock(fWindow))
        g_signal_handlers_disconnect_by_data(clock, this);
    // And the window's actions (a shortcut while it goes).
    if (gchar** names = g_action_group_list_actions(G_ACTION_GROUP(fWindow))) {
        for (gchar** name = names; *name; ++name) {
            if (GAction* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), *name))
                g_signal_handlers_disconnect_by_data(action, this);
        }
        g_strfreev(names);
    }
    delete this;
}

// ---------------------------------------------------------------- actions

void BrowserWindow::installActions()
{
    struct Action {
        const char* name;
        void (*run)(BrowserWindow*, GVariant*);
        const char* type = nullptr;
    };
    static const Action actions[] = {
        // In the container Preferences › Containers chose (#634).
        { "new-tab", [](BrowserWindow* self, GVariant*) { browser().openNewTab(*self->fModel); } },
        { "manage-containers", [](BrowserWindow*, GVariant*) {
            if (browser().preferencesOpener)
                browser().preferencesOpener("containers");
        } },
        // The tab menu's Reopen in ▸ (#634): "t" a new temporary container,
        // "0" none, else a container's id.
        { "tab-reopen-in", [](BrowserWindow* self, GVariant* parameter) {
            const std::string choice = g_variant_get_string(parameter, nullptr);
            if (auto* tab = self->menuTab())
                browser().reopenInContainer(*tab, choice == "t" ? summit::kNewTabsTemporary : std::strtoll(choice.c_str(), nullptr, 10));
        }, "s" },
        { "close-tab", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                self->fModel->closeByUser(*tab);
        } },
        { "back", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().goBack(*tab);
        } },
        { "forward", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().goForward(*tab);
        } },
        { "reload", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().reload(*tab);
        } },
        { "reload-bypass-cache", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().reload(*tab, true);
        } },
        { "reload-or-stop", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab()) {
                if (tab->loading())
                    browser().stop(*tab);
                else
                    browser().reload(*tab);
            }
        } },
        { "stop", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().stop(*tab);
        } },
        { "focus-address", [](BrowserWindow* self, GVariant*) { self->focusAddressField(); } },
        { "find", [](BrowserWindow* self, GVariant*) {
            if (!SearchInPreferences(GTK_WINDOW(self->fWindow))) self->showFindBar(true);
        } },
        { "find-replace", [](BrowserWindow* self, GVariant*) { self->showReplaceBar(true); } },
        { "find-next", [](BrowserWindow* self, GVariant*) { self->findAgain(true); } },
        { "find-previous", [](BrowserWindow* self, GVariant*) { self->findAgain(false); } },
        { "zoom-in", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().zoom(*tab, 1);
        } },
        { "zoom-out", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().zoom(*tab, -1);
        } },
        { "zoom-reset", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().zoom(*tab, 0);
        } },
        { "bookmark", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().toggleBookmark(*tab);
            self->updateToolbar();
        } },
        { "next-tab", [](BrowserWindow* self, GVariant*) {
            self->fModel->selectBeside(1);
        } },
        { "previous-tab", [](BrowserWindow* self, GVariant*) {
            self->fModel->selectBeside(-1);
        } },
        { "select-tab", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->selectNumber(g_variant_get_int32(parameter));
        }, "i" },
        { "open-new-tab", [](BrowserWindow* self, GVariant* parameter) {
            // In the page's container (#528).
            Tab* source = self->selectedTab();
            self->fModel->newTab(g_variant_get_string(parameter, nullptr), false, source, 0, source ? source->container() : 0);
        }, "s" },
        { "picture-in-picture", [](BrowserWindow* self, GVariant* parameter) {
            // A token: that video; "exit": leave it; "largest": the page's largest video.
            const std::string token = g_variant_get_string(parameter, nullptr);
            auto& pip = Browser::shared().pictureInPicture();
            Tab* tab = self->selectedTab();
            if (token == "exit")
                pip.stop();
            else if (tab && token == "largest")
                pip.startLargest(*tab);
            else if (tab)
                pip.start(*tab, token);
        }, "s" },
        { "open-container-tab", [](BrowserWindow* self, GVariant* parameter) {
            // "ID URL": a new tab in that container (#528), with the link if
            // there is one, else the home page.
            // "t": a new temporary container (#634); "0": none.
            std::string text = g_variant_get_string(parameter, nullptr);
            const auto space = text.find(' ');
            const std::string which = text.substr(0, space);
            const int64_t id = which == "t" ? summit::kNewTabsTemporary : std::strtoll(which.c_str(), nullptr, 10);
            const std::string url = space == std::string::npos ? std::string() : text.substr(space + 1);
            if (url.empty())
                browser().openInContainer(*self->fModel, id);
            else
                browser().openInContainer(*self->fModel, id, url, self->selectedTab(), false);
        }, "s" },
        { "feeds", [](BrowserWindow* self, GVariant*) { browser().feeds().show(*self->fModel); } },
        { "translate-page", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().translation().translatePage(*tab);
        } },
        { "translate-menu", [](BrowserWindow* self, GVariant*) { self->showTranslateMenu(); } },
        { "start-speaking", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().speak(*tab, true);
        } },
        { "stop-speaking", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().speak(*tab, false);
        } },
        { "translate-text", [](BrowserWindow* self, GVariant* parameter) {
            self->showTranslateText(parameter ? g_variant_get_string(parameter, nullptr) : "");
        } },
        { "translate-selection", [](BrowserWindow* self, GVariant* parameter) {
            self->showTranslateText(g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "block-element", [](BrowserWindow* self, GVariant* parameter) {
            double x = 0, y = 0;
            if (auto* tab = self->selectedTab(); tab && sscanf(g_variant_get_string(parameter, nullptr), "%lf,%lf", &x, &y) == 2)
                browser().elementPicker().start(*tab, x, y);
        }, "s" },
        { "translate-command", [](BrowserWindow* self, GVariant* parameter) {
            // "command" or "command|code".
            std::string target = g_variant_get_string(parameter, nullptr);
            auto bar = target.find('|');
            if (auto* tab = self->selectedTab())
                browser().translation().command(*tab, target.substr(0, bar), bar == std::string::npos ? std::string() : target.substr(bar + 1));
        }, "s" },
        { "history-go", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab())
                browser().goToHistoryOffset(*tab, static_cast<int>(g_ascii_strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10)));
        }, "s" },
        { "tab-tile-with", [](BrowserWindow* self, GVariant* parameter) {
            auto* anchor = self->menuTab();
            auto* other = self->fModel->find(g_ascii_strtoull(g_variant_get_string(parameter, nullptr), nullptr, 10));
            if (!anchor || !other)
                return;
            if (auto error = self->fModel->tile(*other, *anchor); !error.empty())
                self->toast(error);
        }, "s" },
        { "open-reading-item", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab())
                browser().pages().openReadingListItem(*tab, g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "tab-group-new", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                if (int64_t group = self->fModel->groupTabs({ tab }))
                    self->nameGroup(group);
        } },
        { "tab-group-add", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->menuTab())
                self->fModel->groupTabs({ tab }, std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "tab-reload-otr", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                browser().reloadOffTheRecord(*tab);
        } },
        { "tab-end-otr", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                browser().endOffTheRecord(*tab);
        } },
        { "tab-group-remove", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->ungroupTabs({ tab });
        } },
        { "group-name", [](BrowserWindow* self, GVariant* parameter) {
            self->nameGroup(std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "group-color", [](BrowserWindow* self, GVariant* parameter) {
            // "id:colour".
            std::string value = g_variant_get_string(parameter, nullptr);
            auto colon = value.find(':');
            if (colon != std::string::npos)
                self->fModel->updateGroup(std::strtoll(value.c_str(), nullptr, 10), std::nullopt, value.substr(colon + 1), std::nullopt);
        }, "s" },
        { "group-new-tab", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->newTabInGroup(std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "group-tile", [](BrowserWindow* self, GVariant* parameter) {
            if (auto message = self->fModel->tileGroup(std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10)); !message.empty())
                self->toast(message);
        }, "s" },
        { "group-ungroup", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->ungroupAll(std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "group-links", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->copyGroupLinks(g_ascii_strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "group-unload", [](BrowserWindow* self, GVariant* parameter) {
            browser().unloadGroup(*self->fModel, std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "group-close", [](BrowserWindow* self, GVariant* parameter) {
            browser().closeGroupAsking(*self->fModel, std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "tab-untile", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->untile(*tab);
        } },
        { "tile-previous-tab", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->selectedTab();
            const auto strip = self->fModel->stripTabs();
            const auto at = std::find(strip.begin(), strip.end(), tab);
            if (at == strip.end() || at == strip.begin()) {
                self->toast("There is no tab before this one.");
                return;
            }
            if (auto error = self->fModel->tile(*tab, **(at - 1)); !error.empty())
                self->toast(error);
        } },
        { "untile", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                self->fModel->endTiling(*tab);
        } },
        { "open-link-tiled", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab())
                if (auto error = self->fModel->openTiled(*tab, g_variant_get_string(parameter, nullptr), false); !error.empty())
                    self->toast(error);
        }, "s" },
        { "open-link-follower", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab())
                if (auto error = self->fModel->openTiled(*tab, g_variant_get_string(parameter, nullptr), true); !error.empty())
                    self->toast(error);
        }, "s" },
        { "tile-follower", [](BrowserWindow* self, GVariant*) {
            // Links clicked in this tile load in the next one; again: off.
            auto* tab = self->selectedTab();
            const auto* tiling = tab ? self->fModel->tilingOf(*tab) : nullptr;
            if (!tiling) {
                self->toast("Follower mode is for a tiled tab.");
                return;
            }
            const bool on = tiling->leader != static_cast<int64_t>(tab->id());
            self->fModel->setFollower(*tab, on);
            if (on && !self->fModel->tilingOf(*tab)->leader)
                self->toast("Follower mode is for two tiles.");
        } },
        { "tile-arrange", [](BrowserWindow* self, GVariant* parameter) {
            auto arrangement = summit::ParseTileArrangement(g_variant_get_string(parameter, nullptr));
            if (auto* tab = self->selectedTab(); tab && arrangement)
                self->fModel->arrangeTiling(*tab, *arrangement);
        }, "s" },
        { "next-tile", [](BrowserWindow* self, GVariant*) { self->fModel->stepTile(1); } },
        { "previous-tile", [](BrowserWindow* self, GVariant*) { self->fModel->stepTile(-1); } },
        { "split-view", [](BrowserWindow* self, GVariant*) {
            if (auto error = self->fModel->toggleSplit(); !error.empty())
                self->toast(error);
        } },
        { "duplicate-tab", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab(); tab && !tab->url().empty())
                self->fModel->newTab(tab->url(), true, tab, 0, tab->container());
        } },
        { "media-controls", [](BrowserWindow* self, GVariant*) { self->showMediaControls(); } },
        { "open-profile", [](BrowserWindow* self, GVariant* parameter) {
            if (auto error = browser().openProfile(g_variant_get_string(parameter, nullptr)); !error.empty())
                self->toast(error);
        }, "s" },
        { "new-profile", [](BrowserWindow* self, GVariant*) { self->showNewProfile(); } },
        { "install-app", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().webApps().install(*tab);
        } },
        { "open-in-browser", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab(); tab && !tab->url().empty())
                browser().openInBrowser(tab->url());
        } },
        { "vpn", [](BrowserWindow* self, GVariant*) {
            if (gtk_widget_get_visible(self->fVpn))
                self->withChrome([self] {
                    self->revealSlot(self->fVpn, [self] { gtk_menu_button_popup(GTK_MENU_BUTTON(self->fVpn)); });
                });
        } },
        { "onion-location", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().openOnionLocation(*tab);
        } },
        { "feed", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->selectedTab();
            if (!tab)
                return;
            auto links = browser().feeds().links(*tab);
            if (links.size() == 1) {
                browser().feeds().openPreview(*tab, links.front().url);
                return;
            }
            if (links.empty())
                return;
            GMenu* menu = g_menu_new();
            GMenu* heading = g_menu_new();
            for (const auto& link : links) {
                std::string label = link.title.empty() ? link.url : link.title;
                if (g_utf8_strlen(label.c_str(), -1) > 80) {
                    g_autofree char* shortened = g_utf8_substring(label.c_str(), 0, 77);
                    label = std::string(shortened) + "…";
                }
                if (browser().feeds().follows(link.url))
                    label = "✓ " + label;
                g_autoptr(GMenuItem) item = g_menu_item_new(label.c_str(), nullptr);
                g_menu_item_set_action_and_target_value(item, "win.feed-open", g_variant_new_string(link.url.c_str()));
                g_menu_append_item(heading, item);
            }
            g_menu_append_section(menu, "Feeds of This Page", G_MENU_MODEL(heading));
            g_object_unref(heading);
            GtkWidget* popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
            g_object_unref(menu);
            gtk_widget_set_parent(popover, self->fFeed);
            g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, BrowserWindow* self) {
                self->hideRevealed(self->fFeed);
                // After the item's action ran.
                g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
                    gtk_widget_unparent(GTK_WIDGET(data));
                    return G_SOURCE_REMOVE;
                }, g_object_ref(popover), g_object_unref);
            }), self);
            self->revealSlot(self->fFeed, [popover] { gtk_popover_popup(GTK_POPOVER(popover)); });
        } },
        { "feed-open", [](BrowserWindow* self, GVariant* parameter) {
            std::string url = g_variant_get_string(parameter, nullptr);
            if (auto* tab = self->selectedTab(); tab && (g_str_has_prefix(url.c_str(), "https://") || g_str_has_prefix(url.c_str(), "http://")))
                browser().feeds().openPreview(*tab, url);
        }, "s" },
        { "capture", [](BrowserWindow* self, GVariant* parameter) {
            // "camera:pause", "microphone:resume", "screen:stop"...
            std::string target = g_variant_get_string(parameter, nullptr);
            auto colon = target.find(':');
            auto* tab = self->selectedTab();
            if (!tab || colon == std::string::npos)
                return;
            auto name = target.substr(0, colon), verb = target.substr(colon + 1);
            if (name == "site") {
                browser().forgetCaptureAnswers(*tab);
                self->updateCapture();
                return;
            }
            Capture kind = name == "camera" ? Capture::Camera : name == "microphone" ? Capture::Microphone : Capture::Display;
            browser().setCapture(*tab, kind, verb == "pause" ? WEBKIT_MEDIA_CAPTURE_STATE_MUTED
                : verb == "resume" ? WEBKIT_MEDIA_CAPTURE_STATE_ACTIVE : WEBKIT_MEDIA_CAPTURE_STATE_NONE);
        }, "s" },
        { "open-private-window", [](BrowserWindow*, GVariant* parameter) {
            browser().openInPrivateWindow(g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "bookmark-link", [](BrowserWindow* self, GVariant* parameter) {
            const char *url, *title;
            g_variant_get(parameter, "(&s&s)", &url, &title);
            self->toast(browser().bookmarkLink(url, title));
            self->updateToolbar();
        }, "(ss)" },
        { "add-link-reading-list", [](BrowserWindow* self, GVariant* parameter) {
            const char *url, *title;
            g_variant_get(parameter, "(&s&s)", &url, &title);
            if (auto* tab = self->selectedTab())
                if (auto message = browser().pages().addLinkToReadingList(*tab, url, title); !message.empty())
                    self->toast(message);
        }, "(ss)" },
        { "open-tor-window", [](BrowserWindow* self, GVariant* parameter) {
            browser().openInTorWindow(g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "new-tor-connection", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab(); tab && tab->isTor())
                browser().newTorConnection(*tab);
        } },
        { "open-new-window", [](BrowserWindow* self, GVariant* parameter) {
            if (!self->fModel->isPrivate())
                browser().openWaitingSession(); // (from an app's window, #978)
            auto* application = ADW_APPLICATION(gtk_window_get_application(GTK_WINDOW(self->fWindow)));
            auto* window = BrowserWindow::create(application, self->fModel->isPrivate(), self->fModel->isTor());
            window->window().newTab(g_variant_get_string(parameter, nullptr));
            window->present();
        }, "s" },
        { "copy-text", [](BrowserWindow* self, GVariant* parameter) {
            gdk_clipboard_set_text(gtk_widget_get_clipboard(self->fWindow), g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "download", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab())
                browser().downloadAddress(*tab, g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "lock-private-windows", [](BrowserWindow*, GVariant*) { browser().lockPrivateWindows(); } },
        { "save-link-as", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab())
                browser().saveLinkAs(*tab, g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "search", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab())
                browser().searchFor(*tab, g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "editing", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab(); tab && tab->view())
                webkit_web_view_execute_editing_command(tab->view(), g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "force-paste", [](BrowserWindow* self, GVariant*) {
            // As air/OS's Force Paste (#638): typed into the field, so a
            // page that cancels pasting cannot refuse it.
            auto* tab = self->selectedTab();
            if (!tab || !tab->view()) return;
            struct Request { uint64_t window, tab; };
            auto* request = new Request{self->fModel->id(), tab->id()};
            gdk_clipboard_read_text_async(gtk_widget_get_clipboard(self->fWindow), nullptr,
                [](GObject* object, GAsyncResult* result, gpointer data) {
                    std::unique_ptr<Request> request(static_cast<Request*>(data));
                    g_autofree char* text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(object), result, nullptr);
                    auto* window = BrowserWindow::fromWindowId(request->window);
                    if (text && window && window->selectedTab() && window->selectedTab()->id() == request->tab)
                        Browser::shared().forcePaste(*window->selectedTab(), text);
                }, request);
        } },
        { "context-item", [](BrowserWindow* self, GVariant* parameter) {
            // An item of the engine's own context menu (Inspect Element, spelling guesses, ...).
            auto* items = static_cast<GPtrArray*>(g_object_get_data(G_OBJECT(self->fWindow), "summit-context-items"));
            const int index = g_variant_get_int32(parameter);
            if (!items || index < 0 || static_cast<guint>(index) >= items->len)
                return;
            auto* item = WEBKIT_CONTEXT_MENU_ITEM(g_ptr_array_index(items, index));
            if (auto* action = item ? webkit_context_menu_item_get_gaction(item) : nullptr)
                g_action_activate(action, webkit_context_menu_item_get_gaction_target(item));
        }, "i" },
        { "inspector", [](BrowserWindow* self, GVariant*) {
            // The Web Inspector's own window (main.cpp, InspectorWindow).
            if (auto* tab = self->selectedTab())
                browser().showInspector(*tab);
        } },
        { "print", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().printTab(*tab, 0);
        } },
        { "sidebar", [](BrowserWindow* self, GVariant* parameter) {
            browser().extensions().toggleSidebar(*self->fModel, g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "close-sidebar", [](BrowserWindow* self, GVariant*) { browser().extensions().closeSidebar(*self->fModel); } },
        { "responsive-design", [](BrowserWindow* self, GVariant*) {
            // Develop › Responsive Design Mode (#155): on with the window's
            // last choices, or off.
            auto* tab = self->selectedTab();
            if (!tab)
                return;
            auto state = tab->responsive().active ? tab->responsive() : self->fModel->lastResponsive;
            state.active = !tab->responsive().active;
            browser().setResponsive(*tab, state);
        } },
        { "save-pdf", [](BrowserWindow* self, GVariant*) { browser().savePageAsPDF(*self->fModel); } },
        { "view-certificate", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                self->showCertificate(*tab);
        } },
        { "copy-clean-link", [](BrowserWindow* self, GVariant*) {
            // The page's address without its tracking parameters (#324).
            if (auto* tab = self->selectedTab(); tab && !tab->url().empty()) {
                gdk_clipboard_set_text(gtk_widget_get_clipboard(self->fWindow), browser().protections().cleanForSharing(tab->url()).c_str());
                self->toast("Copied a clean link to the page");
            }
        } },
        // Copy Address, Copy as Markdown and Copy Link with Highlight (#644).
        { "copy-address", [](BrowserWindow* self, GVariant*) {
            const auto address = self->selectedTab() ? browser().sharingAddress(*self->selectedTab(), false) : std::string();
            if (address.empty())
                return;
            gdk_clipboard_set_text(gtk_widget_get_clipboard(self->fWindow), address.c_str());
            self->toast("Copied the page’s address");
        } },
        { "copy-markdown", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->selectedTab();
            const auto address = tab ? browser().sharingAddress(*tab, false) : std::string();
            if (address.empty())
                return;
            gdk_clipboard_set_text(gtk_widget_get_clipboard(self->fWindow), summit::MarkdownLink(tab->title(), address, tab->url()).c_str());
            self->toast("Copied the page as a Markdown link");
        } },
        { "copy-highlight-link", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->selectedTab();
            if (!tab)
                return;
            browser().copyLinkWithHighlight(*tab, [id = self->fModel->id()](const std::string& link, const std::string& message) {
                // The window may have closed meanwhile.
                auto* self = BrowserWindow::fromWindowId(id);
                if (!self)
                    return;
                if (!link.empty())
                    gdk_clipboard_set_text(gtk_widget_get_clipboard(self->fWindow), link.c_str());
                self->toast(message);
            });
        } },
        { "save-page", [](BrowserWindow* self, GVariant*) { browser().savePageIn(*self->fModel); } },
        { "downloads", [](BrowserWindow* self, GVariant*) { self->showDownloads(); } },
        // As air/OS's File menu.
        { "open-file", [](BrowserWindow* self, GVariant*) { browser().openFileIn(*self->fModel); } },
        { "home", [](BrowserWindow* self, GVariant*) { self->fModel->go(browser().homeUrl()); } },
        // The bookmarks bar's and its menus' items.
        { "open-bookmark", [](BrowserWindow* self, GVariant* parameter) { self->fModel->go(g_variant_get_string(parameter, nullptr)); }, "s" },
        { "open-bookmark-folder", [](BrowserWindow* self, GVariant* parameter) {
            browser().openFolderInTabs(*self->fModel, std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "delete-bookmark", [](BrowserWindow* self, GVariant* parameter) {
            browser().askDeleteBookmark(std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10), self);
        }, "s" },
        { "remove-from-bar", [](BrowserWindow* self, GVariant* parameter) {
            const auto message = browser().removeFromBookmarksBar(std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
            if (!message.empty())
                self->toast(message);
        }, "s" },
        { "new-bookmark-folder", [](BrowserWindow* self, GVariant* parameter) {
            self->showNewBookmarkFolder(std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "edit-bookmark", [](BrowserWindow* self, GVariant* parameter) {
            // A bookmark's id, or "" for the page's own.
            int64_t id = std::strtoll(g_variant_get_string(parameter, nullptr), nullptr, 10);
            if (!id)
                if (auto* tab = self->selectedTab())
                    id = browser().bookmarkOf(*tab);
            self->editBookmark(id);
        }, "s" },
        { "add-to-folder", [](BrowserWindow* self, GVariant*) { self->addToFolder(); } },
        { "check-updates", [](BrowserWindow* self, GVariant*) { browser().checkForUpdates(true, self->fModel); } },
        { "run-setup", [](BrowserWindow* self, GVariant*) { self->showFirstRun(false); } },
        { "email-page", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().emailPage(*tab);
        } },
        { "find-selection", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().selectionForFind(*tab, [window = self->fModel->id()](const std::string& text) {
                    for (auto& each : browser().windows())
                        if (each->id() == window && each->delegate())
                            static_cast<BrowserWindow*>(each->delegate())->useForFind(text);
                });
        } },
        { "jump-to-selection", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().jumpToSelection(*tab);
        } },
        { "share", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().sharePage(*tab);
        } },
        { "share-choice", [](BrowserWindow* self, GVariant* parameter) {
            auto share = self->fShare;
            if (!share)
                return;
            const std::string action = g_variant_get_string(parameter, nullptr);
            auto* clipboard = gtk_widget_get_clipboard(self->fWindow);
            if (action == "link" || action == "text") {
                gdk_clipboard_set_text(clipboard, (action == "link" ? share->url : share->text).c_str());
                browser().answerShare(*share, true);
            } else
                browser().shareChosen(share, action);
        }, "s" },
        { "add-to-bookmarks-bar", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                self->notice(browser().addToBookmarksBar(*tab));
        } },
        { "close-window", [](BrowserWindow* self, GVariant*) { gtk_window_close(GTK_WINDOW(self->fWindow)); } },
        { "import-browser", [](BrowserWindow* self, GVariant*) { self->showImport(); } },
        { "import-bookmarks", [](BrowserWindow* self, GVariant*) { browser().importBookmarksIn(*self->fModel); } },
        { "export-spaces", [](BrowserWindow* self, GVariant*) { browser().exportSpacesIn(*self->fModel); } },
        { "export-bookmarks", [](BrowserWindow* self, GVariant*) { browser().exportBookmarksIn(*self->fModel); } },
        { "history", [](BrowserWindow* self, GVariant*) { browser().pages().show(*self->fModel, summit::kHistoryPage); } },
        { "show-bookmarks", [](BrowserWindow* self, GVariant*) { browser().pages().show(*self->fModel, summit::kBookmarksPage); } },
        { "reading-list", [](BrowserWindow* self, GVariant*) { browser().pages().show(*self->fModel, summit::kReadingListPage); } },
        // Since Last Visit: the page menu's Track Changes and Stop Tracking Changes.
        { "track-changes", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().sinceLastVisit().track(*tab);
        } },
        { "untrack-changes", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab())
                browser().sinceLastVisit().untrack(*tab);
        } },
        { "add-reading-list", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab()) {
                auto message = browser().pages().addToReadingList(*tab);
                if (!message.empty())
                    self->toast(message);
            }
        } },
        { "view-source", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->selectedTab()) {
                auto message = browser().pages().viewSource(*tab);
                if (!message.empty())
                    self->toast(message);
            }
        } },
        { "reopen-tab", [](BrowserWindow* self, GVariant*) {
            // The newest closed tab or window (#: Ctrl+Shift+T).
            if (auto closed = browser().lastClosed())
                browser().reopen(*closed, self->fModel->isPrivate() ? nullptr : self->fModel);
        } },
        { "reader", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->selectedTab();
            if (!tab)
                return;
            const uint64_t window = self->fModel->id();
            browser().extensions().toggleReader(*tab, [window](const std::string& error) {
                if (auto* self = BrowserWindow::fromWindowId(window); self && !error.empty())
                    self->toast(error);
            });
        } },
        { "tab-reload", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                browser().reload(*tab);
        } },
        { "back-to-pin", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab()) self->fModel->backToPin(*tab);
        } },
        { "update-pin", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab()) self->fModel->updatePin(*tab);
        } },
        { "new-live-folder", [](BrowserWindow* self, GVariant*) { self->editLiveFolder({}); } },
        { "add-search-engine", [](BrowserWindow* self, GVariant*) { self->addSearchEngine(); } },
        { "paste-and-go", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->selectedTab();
            if (!tab) return;
            struct Request { uint64_t window, tab; };
            auto* request = new Request{self->fModel->id(), tab->id()};
            gdk_clipboard_read_text_async(gtk_widget_get_clipboard(self->fAddress), nullptr,
                [](GObject* object, GAsyncResult* result, gpointer data) {
                    std::unique_ptr<Request> request(static_cast<Request*>(data));
                    g_autofree char* raw = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(object), result, nullptr);
                    auto* window = BrowserWindow::fromWindowId(request->window);
                    if (!raw || !window || !window->selectedTab() || window->selectedTab()->id() != request->tab) return;
                    const auto text = summit::Trim(raw);
                    if (text.empty() || text.find_first_of("\r\n") != std::string::npos) return;
                    window->hideSuggestions();
                    if (auto url = summit::WebActionURL(text); !url.empty()) {
                        window->fEditingAddress = false;
                        window->fModel->goResolved(url);
                        window->focusPage();
                    } else {
                        window->fEditingAddress = true;
                        window->fSettingAddress = true;
                        window->fTypedAddress = text;
                        gtk_widget_grab_focus(window->fAddress);
                        gtk_editable_set_text(GTK_EDITABLE(window->fAddress), text.c_str());
                        gtk_editable_set_position(GTK_EDITABLE(window->fAddress), -1);
                        window->fSettingAddress = false;
                    }
                }, request);
        } },
        { "tab-duplicate", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab(); tab && !tab->url().empty())
                self->fModel->newTab(tab->url(), true, tab, 0, tab->container());
        } },
        { "tab-close", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->closeByUser(*tab);
        } },
        { "tab-close-left", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->closeTabsToLeft(*tab);
        } },
        { "tab-close-duplicates", [](BrowserWindow* self, GVariant*) {
            if (!self->fModel->closeDuplicateTabs())
                self->toast("No tab shows the same page as another");
        } },
        { "tab-sort", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->sortTabs(g_strcmp0(g_variant_get_string(parameter, nullptr), "title") ? summit::TabSort::Site : summit::TabSort::Title);
        }, "s" },
        { "tab-unload-others", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->unloadOtherTabs(*tab);
        } },
        { "tab-copy-address", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab()) {
                const auto text = self->fModel->addresses(*tab);
                if (!text.empty())
                    gdk_clipboard_set_text(gtk_widget_get_clipboard(self->fWindow), text.c_str());
            }
        } },
        { "tab-edit-pin", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->editPin(tab->id());
        } },
        { "tab-separate-pin", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->separateFromPin(*tab);
        } },
        { "undo-close", [](BrowserWindow* self, GVariant*) { self->fModel->undoClose(); } },
        { "reopen-cleaned", [](BrowserWindow* self, GVariant* parameter) {
            browser().reopenCleaned(*self->fModel, g_variant_get_string(parameter, nullptr));
        }, "s" },
        { "suggestion-remove", [](BrowserWindow* self, GVariant* url) {
            if (const auto said = self->fModel->removeSuggestion(g_variant_get_string(url, nullptr)); !said.empty())
                self->suggestionGone(said);
        }, "s" },
        { "suggestion-never", [](BrowserWindow* self, GVariant* host) {
            if (const auto said = self->fModel->neverSuggest(g_variant_get_string(host, nullptr)); !said.empty())
                self->suggestionGone(said);
        }, "s" },
        { "show-archive", [](BrowserWindow* self, GVariant*) { browser().pages().show(*self->fModel, summit::kArchivePage); } },
        { "preview-link", [](BrowserWindow* self, GVariant* parameter) {
            if (auto* tab = self->selectedTab(); tab && !self->fModel->previewLink(*tab, g_variant_get_string(parameter, nullptr)))
                self->toast("This link cannot be previewed here");
        }, "s" },
        { "preview-open", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->keepPreview(g_ascii_strtoull(g_variant_get_string(parameter, nullptr), nullptr, 10), false);
        }, "s" },
        { "preview-split", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->keepPreview(g_ascii_strtoull(g_variant_get_string(parameter, nullptr), nullptr, 10), true);
        }, "s" },
        { "preview-close", [](BrowserWindow* self, GVariant* parameter) {
            self->fModel->closePreview(g_ascii_strtoull(g_variant_get_string(parameter, nullptr), nullptr, 10));
        }, "s" },
        { "tab-close-others", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->closeOtherTabs(*tab);
        } },
        { "tab-close-right", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                self->fModel->closeTabsToRight(*tab);
        } },
        { "tab-unload", [](BrowserWindow* self, GVariant*) {
            if (auto* tab = self->menuTab())
                browser().unloadByUser({ tab->id() });
        } },
        { "tab-forget-site", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->menuTab();
            const std::string site = tab ? Browser::siteToForget(*tab) : std::string();
            if (site.empty() || self->fModel->isPrivate())
                return;
            self->confirm("Forget " + site + "?",
                browser().forgetSiteText(site), "Forget", [site](bool forget) {
                    if (forget)
                        browser().forgetSite(site);
                });
        } },
        { "bookmark-all-tabs", [](BrowserWindow* self, GVariant*) {
            const auto [added, folder] = browser().bookmarkTabs(*self->fModel);
            self->toast(added ? std::to_string(added) + " tabs bookmarked in Other Bookmarks › " + folder
                              : std::string("None of these tabs can be bookmarked."));
        } },
        { "tab-move-window", [](BrowserWindow* self, GVariant*) {
            auto* tab = self->menuTab();
            if (!tab || self->fModel->tabs().size() < 2)
                return;
            auto* application = ADW_APPLICATION(gtk_window_get_application(GTK_WINDOW(self->fWindow)));
            auto* window = BrowserWindow::create(application, self->fModel->isPrivate(), self->fModel->isTor());
            if (browser().transferTab(*tab, window->window(), 0))
                window->present();
            else
                gtk_window_destroy(window->gtkWindow());
        } },
        { "task-manager", [](BrowserWindow* self, GVariant*) {
            // Summit's processes, their CPU and memory (#640).
            summit::gnome::ShowTaskManager(self->gtkWindow());
        } },
        { "privacy-report", [](BrowserWindow* self, GVariant*) {
            // What the protections did in the last 30 days (#342, #483).
            self->fModel->newTab(summit::desktop::Browser::kPrivacyReportURL, true, self->selectedTab());
        } },
        { "fullscreen", [](BrowserWindow* self, GVariant*) {
            if (gtk_window_is_fullscreen(GTK_WINDOW(self->fWindow)))
                gtk_window_unfullscreen(GTK_WINDOW(self->fWindow));
            else
                gtk_window_fullscreen(GTK_WINDOW(self->fWindow));
        } },
    };
    for (const auto& action : actions) {
        GSimpleAction* simple = g_simple_action_new(action.name, action.type ? G_VARIANT_TYPE(action.type) : nullptr);
        g_object_set_data(G_OBJECT(simple), "summit-run", reinterpret_cast<gpointer>(action.run));
        g_signal_connect(simple, "activate", G_CALLBACK(+[](GSimpleAction* simple, GVariant* parameter, BrowserWindow* self) {
            if (!self->fModel)
                return;
            auto run = reinterpret_cast<void (*)(BrowserWindow*, GVariant*)>(g_object_get_data(G_OBJECT(simple), "summit-run"));
            run(self, parameter);
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(simple));
        g_object_unref(simple);
    }
    // Hardened mode for the selected page's site (#456): a check item, its
    // state the profile's (updateToolbar).
    GSimpleAction* hardened = g_simple_action_new_stateful("hardened", nullptr, g_variant_new_boolean(FALSE));
    g_signal_connect(hardened, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, BrowserWindow* self) {
        if (!self->fModel)
            return;
        if (auto* tab = self->selectedTab()) {
            GVariant* state = g_action_get_state(G_ACTION(action));
            bool on = !g_variant_get_boolean(state);
            g_variant_unref(state);
            browser().setSiteHardened(*tab, on);
            self->updateToolbar();
        }
    }), this);
    g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(hardened));
    g_object_unref(hardened);
    // Check Spelling While Typing: the profile's (its state as the menu opens).
    {
        GSimpleAction* toggle = g_simple_action_new_stateful("spell-checking", nullptr, g_variant_new_boolean(browser().profile().spellChecking));
        g_signal_connect(toggle, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, gpointer) {
            auto& profile = browser().profile();
            profile.spellChecking = !profile.spellChecking;
            g_simple_action_set_state(action, g_variant_new_boolean(profile.spellChecking));
            browser().applySettings();
            browser().saveSoon();
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(toggle));
        g_object_unref(toggle);
    }
    for (const char* name : { "vertical-tabs", "collapse-tabs" }) {
        const bool vertical = !strcmp(name, "vertical-tabs");
        const auto& profile = browser().profile();
        auto* toggle = g_simple_action_new_stateful(name, nullptr, g_variant_new_boolean(
            vertical ? profile.verticalTabs : profile.verticalTabsCollapsed));
        g_simple_action_set_enabled(toggle, vertical || profile.verticalTabs);
        g_signal_connect(toggle, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, gpointer) {
            if (!strcmp(g_action_get_name(G_ACTION(action)), "vertical-tabs"))
                browser().setVerticalTabs(!browser().profile().verticalTabs);
            else
                browser().setVerticalTabsCollapsed(!browser().profile().verticalTabsCollapsed);
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(toggle));
        g_object_unref(toggle);
    }
    for (const auto& part : desktop::ReaderParts()) {
        auto* look = g_simple_action_new_stateful(("reader-" + std::string(part.id)).c_str(), G_VARIANT_TYPE_STRING,
            g_variant_new_string(browser().readerChoice(part.id).c_str()));
        g_signal_connect(look, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant* choice, gpointer id) {
            browser().setReaderChoice(static_cast<const char*>(id), g_variant_get_string(choice, nullptr));
            g_simple_action_set_state(action, choice);
        }), const_cast<char*>(part.id));
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(look));
        g_object_unref(look);
    }
    {
        auto* side = g_simple_action_new_stateful("sidebar-place", G_VARIANT_TYPE_STRING, g_variant_new_string(browser().sidebarOnRight() ? "right" : "left"));
        g_simple_action_set_enabled(side, browser().profile().verticalTabs);
        g_signal_connect(side, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* side, gpointer) {
            browser().setSidebarOnRight(!g_strcmp0(g_variant_get_string(side, nullptr), "right"));
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(side));
        g_object_unref(side);
    }
    // List All Tabs' items: a tab's id; its state, the selected tab's (the
    // menu marks it).
    {
        auto* show = g_simple_action_new_stateful("show-tab", G_VARIANT_TYPE_STRING, g_variant_new_string(""));
        g_signal_connect(show, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, BrowserWindow* self) {
            const auto id = std::strtoull(g_variant_get_string(parameter, nullptr), nullptr, 10);
            if (Tab* tab = self->fModel->listedTab(id))
                self->fModel->select(*tab);
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(show));
        g_object_unref(show);
    }
    // View › Bookmarks Bar (Ctrl+Shift+B), the profile's for every window.
    {
        GSimpleAction* toggle = g_simple_action_new_stateful("bookmarks-bar", nullptr, g_variant_new_boolean(browser().bookmarksBarShown()));
        g_signal_connect(toggle, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant*, BrowserWindow*) {
            browser().setBookmarksBarShown(!browser().bookmarksBarShown());
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(toggle));
        g_object_unref(toggle);
    }
    // Accessibility aids: the profile's, for every window (aidsChanged).
    for (const char* name : { "aid-caret-browsing", "aid-zoom-text-only", "aid-reduce-motion", "aid-increase-contrast", "aid-override-colors" }) {
        GSimpleAction* toggle = g_simple_action_new_stateful(name, nullptr, g_variant_new_boolean(browser().aid(AidForAction(name))));
        g_signal_connect(toggle, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, BrowserWindow*) {
            const auto which = AidForAction(g_action_get_name(G_ACTION(action)));
            browser().setAid(which, !browser().aid(which));
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(toggle));
        g_object_unref(toggle);
    }
    // The tab menu's Always Open This Site in ▸ (#635): the container its
    // site's rule names ("0": any), marked; choosing one sets the rule.
    {
        GSimpleAction* rule = g_simple_action_new_stateful("tab-always-open", G_VARIANT_TYPE_STRING, g_variant_new_string("0"));
        g_signal_connect(rule, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, BrowserWindow* self) {
            auto* tab = self->fModel ? self->menuTab() : nullptr;
            if (tab)
                browser().alwaysOpenSiteIn(*tab, static_cast<uint32_t>(std::strtoul(g_variant_get_string(parameter, nullptr), nullptr, 10)));
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(rule));
        g_object_unref(rule);
    }
    // The tab menu's check items: the state setup-menu gave them.
    for (const char* name : { "tab-pinned", "tab-muted", "tab-unread" }) {
        GSimpleAction* toggle = g_simple_action_new_stateful(name, nullptr, g_variant_new_boolean(FALSE));
        g_signal_connect(toggle, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, BrowserWindow* self) {
            auto* tab = self->fModel ? self->menuTab() : nullptr;
            if (!tab)
                return;
            if (!strcmp(g_action_get_name(G_ACTION(action)), "tab-pinned"))
                browser().setPinned(*tab, !tab->pinned());
            else if (!strcmp(g_action_get_name(G_ACTION(action)), "tab-unread")) {
                // Show Unread Count (#632): on or off for the pinned site.
                auto& off = browser().profile().tabPreferences.unreadBadgesOff;
                if (!off.erase(tab->unreadSite()))
                    off.insert(tab->unreadSite());
                browser().tabPreferencesChanged();
            } else
                browser().setMuted(*tab, !tab->muted());
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(toggle));
        g_object_unref(toggle);
    }
}

BrowserWindow* BrowserWindow::fromWindowId(uint64_t id)
{
    for (auto& window : browser().windows()) {
        if (window->id() == id)
            return dynamic_cast<BrowserWindow*>(window->delegate());
    }
    return nullptr;
}

Tab* BrowserWindow::menuTab() const
{
    // The tab whose menu is open, else the selected one.
    if (fMenuTab) {
        if (auto* tab = fModel->find(fMenuTab))
            return tab;
    }
    return selectedTab();
}

void BrowserWindow::notice(const std::string& text)
{
    if (!text.empty())
        toast(text);
}

// Ctrl++ when a command has Ctrl+Shift+= (#1373; ApplyShortcuts takes it from
// Zoom In then): that command where + is on the key of =, else Zoom In.
bool BrowserWindow::plusKey(GdkEvent* event)
{
    const auto modifiers = gdk_event_get_modifier_state(event) & gtk_accelerator_get_default_mod_mask();
    if (gdk_key_event_get_keyval(event) != GDK_KEY_plus || (modifiers & ~GDK_SHIFT_MASK) != GDK_CONTROL_MASK)
        return false;
    const auto command = summit::shortcuts::CommandWith(browser().profile().shortcuts, "Mod+Shift+=");
    if (command.empty())
        return false;
    guint key = 0;
    const bool onEqual = (modifiers & GDK_SHIFT_MASK)
        && gdk_display_translate_key(gtk_widget_get_display(fWindow), gdk_key_event_get_keycode(event), GdkModifierType(0),
            static_cast<int>(gdk_key_event_get_layout(event)), &key, nullptr, nullptr, nullptr)
        && key == GDK_KEY_equal;
    runCommand(onEqual ? command : "zoom-in", {});
    return true;
}

bool BrowserWindow::offerKey(GtkWidget* focus, GdkEvent* event, guint keyval, GdkModifierType state)
{
    auto* tab = selectedTab();
    auto* view = summit_web_view_widget_get_web_view(SUMMIT_WEB_VIEW_WIDGET(focus));
    if (!event || !(state & GDK_CONTROL_MASK) || !tab || !view || tab->view() != view)
        return false;
    // The actions, and the command whose choice in Preferences counts.
    static constexpr std::pair<const char*, const char*> actions[] = {
        { "win.find", "find" }, { "win.find-next", "find" }, { "win.find-previous", "find" }, { "win.reload", "reload" },
        { "win.zoom-in", "zoom-in" }, { "win.zoom-out", "zoom-out" }, { "win.zoom-reset", "actual-size" },
        { "win.save-page", "save-page" }, { "win.save-pdf", "save-page" }, { "win.print", "print" },
    };
    auto* application = gtk_window_get_application(GTK_WINDOW(fWindow));
    for (const auto& [action, command] : actions) {
        g_auto(GStrv) accels = application ? gtk_application_get_accels_for_action(application, action) : nullptr;
        for (char** accel = accels; accel && *accel; ++accel) {
            guint key = 0;
            GdkModifierType modifiers {};
            if (!gtk_accelerator_parse(*accel, &key, &modifiers) || gdk_key_event_matches(event, key, modifiers) == GDK_KEY_MATCH_NONE)
                continue;
            summit::desktop::PageKey offer;
            offer.keyval = keyval;
            offer.command = command;
            g_autofree char* label = gtk_accelerator_get_label(key, modifiers);
            offer.keysLabel = label ? label : "";
            const auto* entry = summit::commands::Find(command);
            offer.label = entry ? std::string(entry->label) : std::string();
            // Only while the page is still the one that is shown.
            auto window = std::shared_ptr<GWeakRef>(new GWeakRef, [](GWeakRef* ref) { g_weak_ref_clear(ref); delete ref; });
            g_weak_ref_init(window.get(), fWindow);
            offer.run = [window, action, view] {
                auto* widget = static_cast<GtkWidget*>(g_weak_ref_get(window.get()));
                if (!widget)
                    return;
                auto* self = static_cast<BrowserWindow*>(g_object_get_data(G_OBJECT(widget), "summit-browser-window"));
                if (auto* tab = self ? self->selectedTab() : nullptr; tab && tab->view() == view)
                    gtk_widget_activate_action(widget, action, nullptr);
                g_object_unref(widget);
            };
            offer.notice = [window](const std::string& text) {
                auto* widget = static_cast<GtkWidget*>(g_weak_ref_get(window.get()));
                if (!widget)
                    return;
                if (auto* self = static_cast<BrowserWindow*>(g_object_get_data(G_OBJECT(widget), "summit-browser-window")))
                    self->notice(text);
                g_object_unref(widget);
            };
            return summit::desktop::OfferKey(view, std::move(offer));
        }
    }
    return false;
}

void BrowserWindow::offerUndoClose(const std::string& text)
{
    auto* toast = adw_toast_new(text.c_str());
    adw_toast_set_button_label(toast, "Undo");
    adw_toast_set_action_name(toast, "win.undo-close");
    adw_toast_set_timeout(toast, 8);
    g_set_weak_pointer(&fUndoToast, toast);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(g_object_get_data(G_OBJECT(fWindow), "summit-toasts")), toast);
}

void BrowserWindow::offerUndo(const std::string& text, std::function<void()> undo)
{
    auto* toast = adw_toast_new(text.c_str());
    adw_toast_set_button_label(toast, "Undo");
    adw_toast_set_timeout(toast, 8);
    adw_toast_set_use_markup(toast, FALSE);
    g_signal_connect_data(toast, "button-clicked", G_CALLBACK(+[](AdwToast*, std::function<void()>* undo) { (*undo)(); }),
        new std::function<void()>(std::move(undo)), +[](gpointer undo, GClosure*) { delete static_cast<std::function<void()>*>(undo); }, G_CONNECT_DEFAULT);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(g_object_get_data(G_OBJECT(fWindow), "summit-toasts")), toast);
}

void BrowserWindow::showLinkPreview(Tab& preview)
{
    // Over the page area: a dimmed scrim (a click on it closes the preview)
    // and a card with the site, Open as Tab, Split and Close over the page.
    closeLinkPreview(preview);
    if (!fPageOverlay || !preview.view())
        return;
    const std::string id = std::to_string(preview.id());
    fPreview = gtk_overlay_new();
    gtk_widget_add_css_class(fPreview, "summit-preview-scrim");
    auto* scrim = gtk_label_new(nullptr);
    gtk_widget_set_hexpand(scrim, TRUE);
    gtk_widget_set_vexpand(scrim, TRUE);
    gtk_overlay_set_child(GTK_OVERLAY(fPreview), scrim);
    auto* scrimClick = gtk_gesture_click_new();
    g_signal_connect(scrimClick, "released", G_CALLBACK(+[](GtkGestureClick*, int, double, double, BrowserWindow* self) {
        self->fModel->closePreview();
    }), this);
    gtk_widget_add_controller(scrim, GTK_EVENT_CONTROLLER(scrimClick));
    auto* card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(card, "card");
    gtk_widget_add_css_class(card, "summit-preview");
    gtk_widget_set_overflow(card, GTK_OVERFLOW_HIDDEN);
    gtk_widget_set_margin_start(card, 48);
    gtk_widget_set_margin_end(card, 48);
    gtk_widget_set_margin_top(card, 24);
    gtk_widget_set_margin_bottom(card, 24);
    auto* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(bar, "toolbar");
    fPreviewSite = gtk_label_new(nullptr);
    gtk_label_set_ellipsize(GTK_LABEL(fPreviewSite), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_xalign(GTK_LABEL(fPreviewSite), 0);
    gtk_widget_set_hexpand(fPreviewSite, TRUE);
    gtk_widget_set_margin_start(fPreviewSite, 6);
    gtk_box_append(GTK_BOX(bar), fPreviewSite);
    static const std::pair<const char*, const char*> buttons[] = {
        { "Open as Tab", "win.preview-open" }, { "Split", "win.preview-split" }, { "Close", "win.preview-close" } };
    for (const auto& [label, action] : buttons) {
        auto* button = gtk_button_new_with_label(label);
        gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
        gtk_actionable_set_action_target_value(GTK_ACTIONABLE(button), g_variant_new_string(id.c_str()));
        if (!strcmp(action, "win.preview-open"))
            gtk_widget_add_css_class(button, "suggested-action");
        gtk_box_append(GTK_BOX(bar), button);
    }
    gtk_box_append(GTK_BOX(card), bar);
    auto* page = summit_web_view_widget_new(preview.view());
    installPageDrops(page);
    gtk_widget_set_vexpand(page, TRUE);
    gtk_box_append(GTK_BOX(card), page);
    // Escape closes it: the window's key controller.
    gtk_overlay_add_overlay(GTK_OVERLAY(fPreview), card);
    {
        static bool styled = false;
        if (!styled) {
            styled = true;
            auto* provider = gtk_css_provider_new();
            gtk_css_provider_load_from_string(provider,
                ".summit-preview-scrim { background-color: alpha(black, 0.35); }"
                ".summit-preview { box-shadow: 0 4px 24px alpha(black, 0.4); }");
            gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            g_object_unref(provider);
        }
    }
    gtk_overlay_add_overlay(GTK_OVERLAY(fPageOverlay), fPreview);
    updatePreviewBar();
    gtk_widget_grab_focus(page);
}

void BrowserWindow::closeLinkPreview(Tab&)
{
    // Its page widget goes with it (the page may live on in a tab).
    if (!fPreview)
        return;
    gtk_overlay_remove_overlay(GTK_OVERLAY(fPageOverlay), fPreview);
    fPreview = nullptr;
    fPreviewSite = nullptr;
    if (auto* tab = selectedTab())
        if (auto* widget = webWidget(*tab))
            gtk_widget_grab_focus(widget);
}

void BrowserWindow::updatePreviewBar()
{
    auto* preview = fModel ? fModel->preview() : nullptr;
    if (!fPreviewSite || !preview)
        return;
    const std::string site = summit::AddressHost(preview->url());
    gtk_label_set_text(GTK_LABEL(fPreviewSite), (site.empty() ? preview->displayTitle() : site).c_str());
    gtk_widget_set_tooltip_text(fPreviewSite, preview->url().c_str());
}

void BrowserWindow::editPin(uint64_t id)
{
    // Edit Pin… (#632): the pin's name (empty: its page's title) and its
    // address, which must be a web address.
    Tab* tab = fModel->find(id);
    if (!tab || !tab->pinned())
        return;
    auto* dialog = adw_alert_dialog_new("Edit Pin", nullptr);
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* title = gtk_entry_new();
    // The page's title as the strip shows it, without an unread count.
    const std::string pageTitle = summit::ParseUnreadTitle(tab->title()).title;
    gtk_entry_set_placeholder_text(GTK_ENTRY(title), pageTitle.empty() ? "Title" : pageTitle.c_str());
    NameField(title, "Title");
    gtk_editable_set_text(GTK_EDITABLE(title), tab->pinTitle().c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(title), TRUE);
    auto* address = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(address), "Address");
    NameField(address, "Address");
    gtk_editable_set_text(GTK_EDITABLE(address), tab->pinTarget().c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(address), TRUE);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Title"));
    gtk_box_append(GTK_BOX(box), title);
    gtk_box_append(GTK_BOX(box), gtk_label_new("Address"));
    gtk_box_append(GTK_BOX(box), address);
    for (auto* child = gtk_widget_get_first_child(box); child; child = gtk_widget_get_next_sibling(child))
        if (GTK_IS_LABEL(child))
            gtk_label_set_xalign(GTK_LABEL(child), 0);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "save", "_Save", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-title", title);
    g_object_set_data(G_OBJECT(dialog), "summit-address", address);
    g_object_set_data(G_OBJECT(dialog), "summit-tab", GSIZE_TO_POINTER(static_cast<gsize>(id)));
    // Save only with a web address.
    auto check = +[](GtkEditable* address, AdwAlertDialog* dialog) {
        adw_alert_dialog_set_response_enabled(dialog, "save", !summit::WebActionURL(gtk_editable_get_text(address)).empty());
    };
    check(GTK_EDITABLE(address), ADW_ALERT_DIALOG(dialog));
    g_signal_connect_object(address, "changed", G_CALLBACK(check), dialog, G_CONNECT_DEFAULT);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (g_strcmp0(response, "save"))
            return;
        auto* title = GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), "summit-title"));
        auto* address = GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), "summit-address"));
        const auto url = summit::WebActionURL(gtk_editable_get_text(address));
        if (Tab* tab = self->fModel->find(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(dialog), "summit-tab"))); tab && !url.empty())
            self->fModel->editPin(*tab, gtk_editable_get_text(title), url);
    }), this);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), title);
}

void BrowserWindow::chooseFile(const std::string& title, bool save, const std::string& suggestedName,
    std::function<void(const std::string&)> answer, bool unrecorded)
{
    auto* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, title.c_str());
    gtk_file_dialog_set_modal(dialog, TRUE);
    // A suggested path: that folder and name; else the name in the home
    // folder (not the process's working folder, GTK's default).
    if (suggestedName.find('/') != std::string::npos) {
        g_autoptr(GFile) file = g_file_new_for_path(suggestedName.c_str());
        g_autoptr(GFile) folder = g_file_get_parent(file);
        g_autofree char* name = g_file_get_basename(file);
        if (folder)
            gtk_file_dialog_set_initial_folder(dialog, folder);
        if (name)
            gtk_file_dialog_set_initial_name(dialog, name);
    } else {
        g_autoptr(GFile) home = g_file_new_for_path(g_get_home_dir());
        gtk_file_dialog_set_initial_folder(dialog, home);
        if (!suggestedName.empty())
            gtk_file_dialog_set_initial_name(dialog, suggestedName.c_str());
    }
    auto* callback = new std::function<void(const std::string&)>(std::move(answer));
    if (auto quiet = PrivateDialogs::For(fModel->isPrivate() || unrecorded))
        *callback = [quiet, answer = std::move(*callback)](const std::string& path) {
            g_autoptr(GFile) file = path.empty() ? nullptr : g_file_new_for_path(path.c_str());
            quiet->chose(file);
            answer(path);
        };
    GAsyncReadyCallback done = [](GObject* source, GAsyncResult* result, gpointer data) {
        std::unique_ptr<std::function<void(const std::string&)>> answer(static_cast<std::function<void(const std::string&)>*>(data));
        auto* dialog = GTK_FILE_DIALOG(source);
        // The dialog remembers which it was asked for.
        bool saving = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(dialog), "summit-save"));
        g_autoptr(GFile) file = saving ? gtk_file_dialog_save_finish(dialog, result, nullptr) : gtk_file_dialog_open_finish(dialog, result, nullptr);
        g_autofree char* path = file ? g_file_get_path(file) : nullptr;
        (*answer)(path ? path : "");
    };
    g_object_set_data(G_OBJECT(dialog), "summit-save", GINT_TO_POINTER(save));
    if (save)
        gtk_file_dialog_save(dialog, GTK_WINDOW(fWindow), nullptr, done, callback);
    else
        gtk_file_dialog_open(dialog, GTK_WINDOW(fWindow), nullptr, done, callback);
    g_object_unref(dialog);
}

void BrowserWindow::updateCapture()
{
    struct Kind {
        Capture kind;
        const char* name;
        const char* label;
        const char* icon;
    };
    static const Kind kinds[] = {
        { Capture::Camera, "camera", "Camera", "camera-web-symbolic" },
        { Capture::Microphone, "microphone", "Microphone", "audio-input-microphone-symbolic" },
        { Capture::Display, "screen", "Screen", "video-display-symbolic" },
    };
    Tab* tab = selectedTab();
    auto* menu = g_menu_new();
    const char* icon = nullptr;
    bool active = false;
    std::string tip;
    for (const auto& kind : kinds) {
        auto state = tab ? tab->capture(kind.kind) : WEBKIT_MEDIA_CAPTURE_STATE_NONE;
        if (state == WEBKIT_MEDIA_CAPTURE_STATE_NONE)
            continue;
        const bool paused = state == WEBKIT_MEDIA_CAPTURE_STATE_MUTED;
        if (!icon)
            icon = kind.icon;
        active = active || !paused;
        std::string lower = kind.name == std::string("screen") ? "screen" : kind.name;
        tip += std::string(tip.empty() ? "This page is using your " : ", ") + lower + (paused ? " (paused)" : "");
        auto* part = g_menu_new();
        std::string label = std::string(paused ? "Resume " : "Pause ") + kind.label;
        std::string target = std::string(kind.name) + (paused ? ":resume" : ":pause");
        GMenuItem* item = g_menu_item_new(label.c_str(), nullptr);
        g_menu_item_set_action_and_target_value(item, "win.capture", g_variant_new_string(target.c_str()));
        g_menu_append_item(part, item);
        g_object_unref(item);
        label = std::string("Stop ") + kind.label;
        target = std::string(kind.name) + ":stop";
        item = g_menu_item_new(label.c_str(), nullptr);
        g_menu_item_set_action_and_target_value(item, "win.capture", g_variant_new_string(target.c_str()));
        g_menu_append_item(part, item);
        g_object_unref(item);
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
        g_object_unref(part);
    }
    if (icon && tab && browser().hasCaptureAnswers(*tab)) {
        auto* part = g_menu_new();
        GMenuItem* item = g_menu_item_new("Always Ask on This Site", nullptr);
        g_menu_item_set_action_and_target_value(item, "win.capture", g_variant_new_string("site:forget"));
        g_menu_append_item(part, item);
        g_object_unref(item);
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
        g_object_unref(part);
    }
    gtk_widget_set_visible(fCapture, icon != nullptr);
    if (icon) {
        gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fCapture), icon);
        gtk_widget_set_tooltip_text(fCapture, tip.c_str());
        // Red while something is captured; plain when all of it is paused.
        if (active)
            gtk_widget_add_css_class(fCapture, "error");
        else
            gtk_widget_remove_css_class(fCapture, "error");
    }
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(fCapture), G_MENU_MODEL(menu));
    g_object_unref(menu);
}

void BrowserWindow::becomeWebApp()
{
    if (!fModel || fModel->webApp().empty() || fAppTitle)
        return;
    updateTabLayout();
    gtk_widget_set_visible(fBookmark, FALSE);
    // The page's title (and its site, when it is not the app's) where the
    // address field was.
    fAppTitle = adw_window_title_new(fModel->webAppName().c_str(), "");
    // Keep the remote-control indicator over the title in app windows.
    gtk_widget_set_visible(fAddress, FALSE);
    gtk_widget_add_css_class(fAppTitle, "summit-address");
    gtk_widget_set_hexpand(fAppTitle, TRUE);
    gtk_box_append(GTK_BOX(gtk_widget_get_parent(fAddress)), fAppTitle);
    // Browser-only items: in a browser window.
    for (const char* name : { "install-app", "new-tab", "feeds" })
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), name))
            g_simple_action_set_enabled(G_SIMPLE_ACTION(action), FALSE);
    updateToolbar();
}

void BrowserWindow::updateOnion()
{
    Tab* tab = selectedTab();
    const bool shown = tab && !tab->onionLocation().empty();
    gtk_widget_set_visible(fOnion, shown);
    if (shown)
        gtk_widget_set_tooltip_text(fOnion, tab->isTor() ? "This site has a .onion address: open it"
            : "This site has a .onion address: open it in a Tor window");
    // The off-the-record mask (#345).
    const auto* visit = tab ? tab->offTheRecord() : nullptr;
    gtk_widget_set_visible(fOffTheRecord, visit != nullptr);
    if (visit) {
        gtk_widget_set_tooltip_text(fOffTheRecord, "This tab is off the record: it keeps no history, and its cookies and site data "
            "are forgotten when it leaves the site");
        auto* menu = g_menu_new();
        auto* about = g_menu_new();
        g_menu_append(about, ("Off the record: " + visit->site).c_str(), nullptr);
        g_menu_append(about, "No history; cookies and site data are forgotten when the tab leaves the site", nullptr);
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(about));
        g_object_unref(about);
        auto* end = g_menu_new();
        g_menu_append(end, "End Off-the-Record Visit", "win.tab-end-otr");
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(end));
        g_object_unref(end);
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(fOffTheRecord), G_MENU_MODEL(menu));
        g_object_unref(menu);
    }
}

void BrowserWindow::updateFeed()
{
    Tab* tab = selectedTab();
    const std::string title = tab ? browser().feeds().buttonTitle(*tab) : std::string();
    gtk_widget_set_visible(fFeed, !title.empty());
    if (!title.empty())
        gtk_widget_set_tooltip_text(fFeed, title.c_str());
}

void BrowserWindow::updateTranslation()
{
    Tab* tab = selectedTab();
    const auto button = tab ? browser().translation().button(*tab) : summit::desktop::Translation::Button {};
    gtk_widget_set_visible(fTranslate, button.visible);
    gtk_widget_set_tooltip_text(fTranslate, button.tip.c_str());
    // The toggle shows whether the page is translated; clicking it opens the
    // menu (the action), not the state.
    g_signal_handlers_block_matched(fTranslate, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(fTranslate), button.active);
    g_signal_handlers_unblock_matched(fTranslate, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, this);
    const auto notice = tab ? browser().translation().notice(*tab) : std::nullopt;
    // A translated page says every second whether it has new text. Buttons
    // that stay the same stay in place: a new one would lose the click that is
    // under way, and the keyboard's focus.
    const auto buttons = notice ? notice->buttons : decltype(notice->buttons) {};
    const bool same = buttons == fNoticeShown;
    if (!same) {
        fNoticeShown = buttons;
        while (auto* child = gtk_widget_get_first_child(fNoticeButtons))
            gtk_box_remove(GTK_BOX(fNoticeButtons), child);
    }
    if (notice)
        gtk_label_set_text(GTK_LABEL(fNoticeLabel), notice->text.c_str());
    if (notice && !same) {
        bool first = true;
        for (const auto& [label, command] : notice->buttons) {
            auto* button = gtk_button_new_with_label(label.c_str());
            gtk_actionable_set_action_name(GTK_ACTIONABLE(button), "win.translate-command");
            gtk_actionable_set_action_target_value(GTK_ACTIONABLE(button), g_variant_new_string(command.c_str()));
            if (first && command == "translate")
                gtk_widget_add_css_class(button, "suggested-action");
            first = false;
            gtk_box_append(GTK_BOX(fNoticeButtons), button);
        }
    }
    gtk_action_bar_set_revealed(GTK_ACTION_BAR(fNotice), notice.has_value());
}

void BrowserWindow::showBlockElement(const summit::desktop::ElementPicker::Request& request)
{
    using summit::desktop::ElementPicker;
    closeBlockElement(fBlockSession);
    fBlockSession = request.session;
    GtkWidget* dialog = GTK_WIDGET(adw_alert_dialog_new("Block Element",
        "Choose a rule for what you picked, or edit it. It goes to My filters (Preferences › Privacy)."));
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "create", "_Create Rule", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "create", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "create");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    auto* list = gtk_list_box_new();
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_SINGLE);
    auto* rules = new std::vector<std::string>;
    for (const auto& [selector, count] : request.candidates) {
        auto* row = adw_action_row_new();
        g_autofree char* title = g_markup_escape_text(selector.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        adw_action_row_set_title_lines(ADW_ACTION_ROW(row), 2);
        const std::string subtitle = count == 1 ? "1 element" : std::to_string(count) + " elements";
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle.c_str());
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        rules->push_back(request.host + "##" + selector);
    }
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), 220);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list);
    gtk_box_append(GTK_BOX(box), scroller);
    auto* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), rules->empty() ? (request.host + "##").c_str() : rules->front().c_str());
    NameField(entry, "Rule");
    gtk_box_append(GTK_BOX(box), entry);
    auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    auto* note = gtk_label_new(ElementPicker::idleNote().c_str());
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0);
    gtk_widget_set_hexpand(note, TRUE);
    gtk_widget_add_css_class(note, "dim-label");
    auto* preview = gtk_toggle_button_new_with_label("Preview");
    gtk_widget_set_valign(preview, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(row), note);
    gtk_box_append(GTK_BOX(row), preview);
    gtk_box_append(GTK_BOX(box), row);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    if (!rules->empty())
        gtk_list_box_select_row(GTK_LIST_BOX(list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0));

    struct State {
        uint64_t session;
        std::vector<std::string>* rules;
        GtkWidget *dialog, *entry, *note, *preview;
        std::shared_ptr<bool> alive = std::make_shared<bool>(true);
        bool finished = false;
    };
    auto* state = new State { request.session, rules, dialog, entry, note, preview };
    g_object_set_data_full(G_OBJECT(dialog), "summit-block", state, [](gpointer data) {
        auto* state = static_cast<State*>(data);
        *state->alive = false;
        delete state->rules;
        delete state;
    });
    // The preview hides what the rule matches; its count is the note.
    auto showPreview = [](State* state) {
        const bool on = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state->preview));
        const std::string selector = on ? ElementPicker::selector(gtk_editable_get_text(GTK_EDITABLE(state->entry))) : std::string();
        std::weak_ptr<bool> alive = state->alive;
        browser().elementPicker().preview(state->session, selector, [alive, state, on](int count) {
            if (auto live = alive.lock(); !live || !*live || !on)
                return;
            const std::string text = count < 0 ? "That is not a selector the page understands."
                : count == 0                   ? "The rule matches nothing on this page."
                                               : "Hides " + std::to_string(count) + (count == 1 ? " element" : " elements") + " on this page.";
            gtk_label_set_text(GTK_LABEL(state->note), text.c_str());
        });
        if (!on)
            gtk_label_set_text(GTK_LABEL(state->note), ElementPicker::idleNote().c_str());
    };
    static void (*const previewFunction)(State*) = showPreview;
    g_signal_connect(list, "row-selected", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, State* state) {
        if (!row)
            return;
        const int index = gtk_list_box_row_get_index(row);
        if (index >= 0 && static_cast<size_t>(index) < state->rules->size())
            gtk_editable_set_text(GTK_EDITABLE(state->entry), (*state->rules)[index].c_str());
    }), state);
    g_signal_connect(entry, "changed", G_CALLBACK(+[](GtkEditable* editable, State* state) {
        const std::string problem = ElementPicker::problem(gtk_editable_get_text(editable));
        adw_alert_dialog_set_response_enabled(ADW_ALERT_DIALOG(state->dialog), "create", problem.empty());
        if (!problem.empty())
            gtk_label_set_text(GTK_LABEL(state->note), problem.c_str());
        else if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(state->preview)))
            previewFunction(state);
        else
            gtk_label_set_text(GTK_LABEL(state->note), ElementPicker::idleNote().c_str());
    }), state);
    g_signal_connect(preview, "toggled", G_CALLBACK(+[](GtkToggleButton* button, State* state) {
        gtk_button_set_label(GTK_BUTTON(button), gtk_toggle_button_get_active(button) ? "Show Again" : "Preview");
        previewFunction(state);
    }), state);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, State* state) {
        if (state->finished)
            return;
        state->finished = true;
        const std::string rule = !g_strcmp0(response, "create") ? gtk_editable_get_text(GTK_EDITABLE(state->entry)) : "";
        browser().elementPicker().finish(state->session, rule);
    }), state);
    g_signal_connect(dialog, "closed", G_CALLBACK(+[](AdwDialog* dialog, BrowserWindow* self) {
        if (self->fBlockElement == GTK_WIDGET(dialog)) {
            self->fBlockElement = nullptr;
            self->fBlockSession = 0;
        }
    }), this);
    fBlockElement = dialog;
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void BrowserWindow::tilingChanged()
{
    applyTiling();
}

summit::TileRect BrowserWindow::tileAreaRect() const
{
    // The tile area covers the tab view; while hidden, the tab view's size.
    GtkWidget* area = gtk_widget_get_visible(fTileArea) ? fTileArea : fTabView;
    return summit::gnome::TileAreaRect(gtk_widget_get_width(area), gtk_widget_get_height(area));
}

void BrowserWindow::applyTiling()
{
    if (!fTileArea)
        return;
    auto release = [this](int64_t id, GtkWidget* widget) {
        // Back to its tab page, when the tab is still this window's.
        if (auto* tab = fModel->find(static_cast<uint64_t>(id)); tab && webWidget(*tab) == widget)
            gtk_box_append(GTK_BOX(tabContainer(*tab)), widget);
    };
    const auto* tiling = fModel->shownTiling();
    Tab* selected = selectedTab();
    if (!tiling || !selected) {
        summit::gnome::ClearTiles(SUMMIT_TILE_AREA(fTileArea), release);
        gtk_widget_set_visible(fTileArea, FALSE);
        return;
    }
    std::vector<GtkWidget*> widgets;
    for (int64_t id : tiling->Tabs()) {
        auto* tab = fModel->find(static_cast<uint64_t>(id));
        widgets.push_back(tab ? webWidget(*tab) : nullptr);
    }
    summit::gnome::SetTiles(SUMMIT_TILE_AREA(fTileArea), *tiling, widgets, static_cast<int64_t>(selected->id()), release);
    gtk_widget_set_visible(fTileArea, TRUE);
}

Tab* BrowserWindow::foreignDraggedTab(const GValue* value) const
{
    if (!value || !G_VALUE_HOLDS(value, ADW_TYPE_TAB_PAGE) || !g_value_get_object(value))
        return nullptr;
    auto* child = adw_tab_page_get_child(ADW_TAB_PAGE(g_value_get_object(value)));
    auto id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(child), kTabIdKey));
    if (!id || fModel->find(id))
        return nullptr;
    for (auto& window : browser().windows()) {
        if (auto* tab = window->find(id))
            return window->isPrivate() == fModel->isPrivate() && window->isTor() == fModel->isTor() && fModel->webApp().empty() ? tab : nullptr;
    }
    return nullptr;
}

// Another window's tab, dropped on this window's page: its tab bar puts it
// back (no new window), then it moves here, at the end.
bool BrowserWindow::dropForeignTab(const GValue* value)
{
    Tab* foreign = foreignDraggedTab(value);
    auto* source = foreign ? BrowserWindow::fromWindowId(foreign->window().id()) : nullptr;
    if (!source)
        return false;
    source->fPageAreaDrop = true;
    gPageDropWindow = fModel->id();
    fPageDropTarget = true;
    // The source's tab bar gives the page here when the drag ends; else this.
    struct Move {
        uint64_t tab;
        uint64_t window;
    };
    g_idle_add_once([](gpointer data) {
        std::unique_ptr<Move> move(static_cast<Move*>(data));
        auto* target = BrowserWindow::fromWindowId(move->window);
        Tab* tab = nullptr;
        for (auto& window : browser().windows()) {
            if (auto* found = window->find(move->tab))
                tab = found;
        }
        if (target && tab && &tab->window() != target->fModel && browser().transferTab(*tab, *target->fModel, target->fModel->tabs().size())) {
            target->fModel->select(*tab);
            target->present();
        }
    }, new Move { foreign->id(), fModel->id() });
    return true;
}

void BrowserWindow::pageAttached(AdwTabPage* page, int position)
{
    if (fTileDropTab) {
        g_idle_add_once([](gpointer data) {
            if (auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(data)))
                self->applyTileDrop();
        }, GSIZE_TO_POINTER(fModel->id()));
    }
    // A page from another window's tab bar (a tab dragged onto this one's,
    // or out of its window into this new one): the model moves the tab and
    // its page, as Move Tab to New Window does.
    auto* container = adw_tab_page_get_child(page);
    auto id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(container), kTabIdKey));
    if (!id)
        return;
    if (Tab* own = fModel->find(id)) {
        // One of this window's own, back after a drag: at its place.
        fPageAreaDrop = false;
        if (!fModel->inStrip(*own))
            syncStrip();
        else if (const int place = stripPosition(*own); place != position)
            adw_tab_view_reorder_page(ADW_TAB_VIEW(fTabView), page, place);
        return;
    }
    Tab* tab = nullptr;
    for (auto& window : browser().windows()) {
        if (auto* found = window->find(id))
            tab = found;
    }
    if (!tab)
        return;
    auto* source = BrowserWindow::fromWindowId(tab->window().id());
    gAdoptedContainer = container;
    // Dropped on this window's page: at the end.
    const size_t at = fPageDropTarget ? fModel->tabs().size() : fModel->indexForStrip(static_cast<size_t>(std::max(position, 0)), nullptr);
    fPageDropTarget = false;
    const bool moved = browser().transferTab(*tab, *fModel, at);
    gAdoptedContainer = nullptr;
    if (moved) {
        fModel->select(*tab);
        return;
    }
    // Not a window of its kind (private and normal windows keep their tabs
    // apart): the page goes back.
    if (!source)
        return;
    struct Back { AdwTabPage* page; uint64_t from, to; int position; };
    auto index = tab->window().indexOf(*tab);
    g_idle_add_once([](gpointer data) {
        std::unique_ptr<Back> back(static_cast<Back*>(data));
        auto* from = BrowserWindow::fromWindowId(back->from);
        auto* to = BrowserWindow::fromWindowId(back->to);
        bool here = false;
        for (int i = 0; from && i < adw_tab_view_get_n_pages(ADW_TAB_VIEW(from->fTabView)); ++i)
            here = here || adw_tab_view_get_nth_page(ADW_TAB_VIEW(from->fTabView), i) == back->page;
        if (here && to)
            adw_tab_view_transfer_page(ADW_TAB_VIEW(from->fTabView), back->page, ADW_TAB_VIEW(to->fTabView), back->position);
        g_object_unref(back->page);
    }, new Back { ADW_TAB_PAGE(g_object_ref(page)), fModel->id(), source->fModel->id(), static_cast<int>(index.value_or(0)) });
}

// What is dragged over the page: a tab of this window, or a pin's, which has
// one from then on.
Tab* BrowserWindow::draggedToPage(const GValue* value)
{
    if (value && G_VALUE_HOLDS(value, ADW_TYPE_TAB_PAGE))
        return tabForPage(ADW_TAB_PAGE(g_value_get_object(value)));
    return value && G_VALUE_HOLDS(value, pinDragType()) ? draggedPinTab() : nullptr;
}

bool BrowserWindow::showTileDrop(GtkDropTarget* target, double x, double y)
{
    const GValue* value = gtk_drop_target_get_value(target);
    Tab* tab = draggedToPage(value);
    auto drop = tab ? fModel->tileDropAt(*tab, static_cast<float>(x), static_cast<float>(y)) : std::nullopt;
    if (!drop) {
        gtk_widget_set_visible(fTileDropPanel, FALSE);
        return tab;
    }
    gtk_widget_set_margin_start(fTileDropPanel, static_cast<int>(drop->panel.left));
    gtk_widget_set_margin_top(fTileDropPanel, static_cast<int>(drop->panel.top));
    gtk_widget_set_size_request(fTileDropPanel, std::max(1, static_cast<int>(drop->panel.Width())), std::max(1, static_cast<int>(drop->panel.Height())));
    gtk_widget_set_visible(fTileDropPanel, TRUE);
    return true;
}

void BrowserWindow::applyTileDrop()
{
    // Until the tab view has every tab's page again (the dragged one comes
    // back when the drag ends).
    if (!fTileDropTab || adw_tab_view_get_n_pages(ADW_TAB_VIEW(fTabView)) < static_cast<int>(fModel->stripTabs().size()))
        return;
    Tab* tab = fModel->find(std::exchange(fTileDropTab, 0));
    Tab* anchor = fModel->find(fTileDropAnchor);
    if (!tab || !anchor)
        return;
    if (fModel->tile(*tab, *anchor, fTileDropSide).empty())
        fModel->select(*tab);
}

void BrowserWindow::roundTorSize()
{
    // As air/OS's Tor windows and Tor Browser's letterboxing: the page's
    // size, which sites can read, is rounded down to steps of 200 x 100, so
    // that it tells less about the screen and the window. A window that fills
    // the screen (maximized, full screen, tiled) keeps its size; Wayland does
    // not let it be moved, so only its size changes.
    Tab* tab = selectedTab();
    GtkWidget* page = tab ? webWidget(*tab) : nullptr;
    GdkSurface* surface = gtk_native_get_surface(GTK_NATIVE(fWindow));
    if (!page || !surface || gtk_window_is_maximized(GTK_WINDOW(fWindow)) || gtk_window_is_fullscreen(GTK_WINDOW(fWindow)))
        return;
    if (GDK_IS_TOPLEVEL(surface) && (gdk_toplevel_get_state(GDK_TOPLEVEL(surface)) & (GDK_TOPLEVEL_STATE_TILED | GDK_TOPLEVEL_STATE_MAXIMIZED)))
        return;
    const int pageWidth = gtk_widget_get_width(page), pageHeight = gtk_widget_get_height(page);
    const int windowWidth = gtk_widget_get_width(fWindow), windowHeight = gtk_widget_get_height(fWindow);
    if (pageWidth <= 0 || pageHeight <= 0)
        return;
    const int chromeWidth = windowWidth - pageWidth, chromeHeight = windowHeight - pageHeight;
    int screenWidth = 1 << 14, screenHeight = 1 << 14;
    if (GdkMonitor* monitor = gdk_display_get_monitor_at_surface(gtk_widget_get_display(fWindow), surface)) {
        GdkRectangle area;
        gdk_monitor_get_geometry(monitor, &area);
        screenWidth = area.width;
        screenHeight = area.height;
    }
    const auto size = summit::tor::RoundedContentSize({ pageWidth, pageHeight },
        { screenWidth - chromeWidth - 10, screenHeight - chromeHeight - 40 });
    if (size.width == pageWidth && size.height == pageHeight)
        return;
    if (log::Names())
        g_message("Summit: Tor: window page %dx%d rounded to %dx%d", pageWidth, pageHeight, size.width, size.height);
    gtk_window_set_default_size(GTK_WINDOW(fWindow), size.width + chromeWidth, size.height + chromeHeight);
}

void BrowserWindow::showTorSettings()
{
    g_action_group_activate_action(G_ACTION_GROUP(gtk_window_get_application(GTK_WINDOW(fWindow))), "preferences", nullptr);
}

void BrowserWindow::showClearData()
{
    ShowClearDataDialog(fWindow);
}

void BrowserWindow::profilesChanged()
{
    const auto label = browser().profileLabel();
    if (fProfileLabel) {
        gtk_widget_set_visible(fProfileLabel, label.shown);
        char color[8];
        snprintf(color, sizeof(color), "#%02x%02x%02x", label.red, label.green, label.blue);
        // Light text on a dark colour, dark on a light one.
        const bool dark = label.red * 299 + label.green * 587 + label.blue * 114 < 140000;
        g_autofree char* name = g_markup_escape_text(label.name.c_str(), -1);
        g_autofree char* markup = g_strdup_printf("<span background=\"%s\" foreground=\"%s\" weight=\"bold\">  %s  </span>", color,
            dark ? "#ffffff" : "#1e1e1e", name);
        gtk_label_set_markup(GTK_LABEL(fProfileLabel), markup);
        gtk_widget_set_tooltip_text(fProfileLabel, ("This window is the profile " + label.name + "'s (main menu › More Tools › Profiles)").c_str());
    }
    if (!fProfilesMenu)
        return;
    g_menu_remove_all(fProfilesMenu);
    auto* list = g_menu_new();
    for (const auto& entry : browser().profiles().entries) {
        const std::string text = entry.id == summit::desktop::CurrentProfileID() ? entry.name + " (this window's)" : entry.name;
        AppendItem(list, text.c_str(), "win.open-profile", entry.id);
    }
    g_menu_append_section(fProfilesMenu, nullptr, G_MENU_MODEL(list));
    g_object_unref(list);
    auto* more = g_menu_new();
    g_menu_append(more, "New Profile…", "win.new-profile");
    // As air/OS's: Preferences, whose General page has the profiles.
    g_menu_append(more, "Manage Profiles…", "app.preferences");
    g_menu_append_section(fProfilesMenu, nullptr, G_MENU_MODEL(more));
    g_object_unref(more);
}

void BrowserWindow::showNewBookmarkFolder(int64_t parent)
{
    // As air/OS's New Folder…: its name, then the folder at the end of
    // where it was asked for.
    auto* dialog = adw_alert_dialog_new("New Folder", nullptr);
    auto* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), "New Folder");
    NameField(entry, "Name");
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), entry);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "create", "C_reate", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "create", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "create");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    g_object_set_data_full(G_OBJECT(dialog), "summit-parent", g_strdup(std::to_string(parent).c_str()), g_free);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (g_strcmp0(response, "create"))
            return;
        auto* entry = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-entry"));
        const auto* parent = static_cast<const char*>(g_object_get_data(G_OBJECT(dialog), "summit-parent"));
        const auto error = browser().newBookmarkFolder(std::strtoll(parent, nullptr, 10), gtk_editable_get_text(GTK_EDITABLE(entry)));
        if (!error.empty())
            self->toast(error);
    }), this);
    adw_dialog_set_focus(ADW_DIALOG(dialog), entry);
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
}

void BrowserWindow::showNewProfile()
{
    auto* dialog = adw_alert_dialog_new("New Profile",
        "A profile has its own history, bookmarks, settings, extensions, cookies and website data, in windows of its own.");
    auto* entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Name, such as Work");
    NameField(entry, "Name");
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), entry);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "create", "C_reate and Open", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "create", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "create");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (g_strcmp0(response, "create"))
            return;
        auto* entry = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-entry"));
        std::string id;
        auto error = browser().createProfile(gtk_editable_get_text(GTK_EDITABLE(entry)), id);
        if (error.empty())
            error = browser().openProfile(id);
        if (!error.empty())
            self->toast(error);
    }), this);
    adw_dialog_set_focus(ADW_DIALOG(dialog), entry);
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void BrowserWindow::closeBlockElement(uint64_t session)
{
    if (!fBlockElement || session != fBlockSession)
        return;
    auto* dialog = fBlockElement;
    fBlockElement = nullptr;
    fBlockSession = 0;
    // No answer goes back: the picker has stopped.
    g_signal_handlers_disconnect_matched(dialog, G_SIGNAL_MATCH_ID, g_signal_lookup("response", ADW_TYPE_ALERT_DIALOG), 0, nullptr, nullptr, nullptr);
    adw_dialog_force_close(ADW_DIALOG(dialog));
}

void BrowserWindow::showTranslateMenu()
{
    Tab* tab = selectedTab();
    auto items = tab ? browser().translation().menu(*tab) : std::vector<summit::desktop::Translation::MenuItem> {};
    // The toggle keeps showing whether the page is translated.
    updateTranslation();
    if (items.empty())
        return;
    GMenu* menu = g_menu_new();
    GMenu* section = g_menu_new();
    std::function<void(GMenu*, const std::vector<summit::desktop::Translation::MenuItem>&)> fill;
    fill = [&](GMenu* into, const std::vector<summit::desktop::Translation::MenuItem>& list) {
        for (const auto& item : list) {
            if (item.label.empty()) {
                g_menu_append_section(menu, nullptr, G_MENU_MODEL(into));
                g_object_unref(into);
                into = section = g_menu_new();
                continue;
            }
            const std::string label = (item.checkable && item.checked ? "✓ " : "") + item.label;
            if (!item.children.empty()) {
                GMenu* submenu = g_menu_new();
                for (const auto& child : item.children) {
                    const std::string childLabel = (child.checked ? "✓ " : "") + child.label;
                    g_autoptr(GMenuItem) entry = g_menu_item_new(childLabel.c_str(), nullptr);
                    g_menu_item_set_action_and_target_value(entry, "win.translate-command",
                        g_variant_new_string((child.command + "|" + child.code).c_str()));
                    g_menu_append_item(submenu, entry);
                }
                g_menu_append_submenu(into, label.c_str(), G_MENU_MODEL(submenu));
                g_object_unref(submenu);
                continue;
            }
            g_autoptr(GMenuItem) entry = g_menu_item_new(label.c_str(), nullptr);
            // A heading: no action, shown dimmed.
            if (item.enabled)
                g_menu_item_set_action_and_target_value(entry, "win.translate-command",
                    g_variant_new_string((item.command + (item.code.empty() ? "" : "|" + item.code)).c_str()));
            else
                g_menu_item_set_attribute(entry, "action", "s", "win.translate-heading");
            g_menu_append_item(into, entry);
        }
    };
    fill(section, items);
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(section));
    g_object_unref(section);
    GtkWidget* popover = gtk_popover_menu_new_from_model_full(G_MENU_MODEL(menu), GTK_POPOVER_MENU_NESTED);
    g_object_unref(menu);
    gtk_widget_set_parent(popover, fTranslate);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, BrowserWindow* self) {
        self->hideRevealed(self->fTranslate);
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
            gtk_widget_unparent(GTK_WIDGET(data));
            return G_SOURCE_REMOVE;
        }, g_object_ref(popover), g_object_unref);
    }), this);
    revealSlot(fTranslate, [popover] { gtk_popover_popup(GTK_POPOVER(popover)); });
}

void BrowserWindow::updateToolbar()
{
    Tab* tab = selectedTab();
    // The container's name before the address (#528).
    if (fContainerChip) {
        const auto* container = tab ? browser().findContainer(tab->container()) : nullptr;
        gtk_widget_set_visible(fContainerChip, container != nullptr);
        if (container) {
            gtk_label_set_text(GTK_LABEL(fContainerChip), container->name.c_str());
            for (const char* color : { "blue", "turquoise", "green", "yellow", "orange", "red", "pink", "purple", "toolbar" })
                gtk_widget_remove_css_class(fContainerChip, (std::string("summit-container-") + color).c_str());
            gtk_widget_add_css_class(fContainerChip, ("summit-container-" + container->color).c_str());
            const bool temporary = browser().isTemporaryContainer(container->id);
            if (temporary)
                gtk_widget_add_css_class(fContainerChip, "summit-container-temporary");
            else
                gtk_widget_remove_css_class(fContainerChip, "summit-container-temporary");
            gtk_widget_set_tooltip_text(fContainerChip, (temporary
                ? "This tab is in the temporary container " + container->name + ": its cookies and site data are deleted once its last tab closes"
                : "This tab is in the " + container->name + " container: its cookies and site data are its own").c_str());
        }
    }
    auto enable = [this](const char* name, bool enabled) {
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), name))
            g_simple_action_set_enabled(G_SIMPLE_ACTION(action), enabled);
    };
    enable("back", tab && tab->canGoBack());
    enable("forward", tab && tab->canGoForward());
    enable("add-reading-list", tab && !tab->isPrivate() && summit::IsReadingListURL(tab->url()));
    enable("reopen-tab", browser().canReopenClosed());
    enable("open-in-browser", fAppTitle && tab && !tab->url().empty());
    // Reader view's button: pages with an article, and the article shown.
    bool reader = tab && (tab->readerAvailable() || tab->readerActive());
    enable("reader", reader);
    gtk_widget_set_visible(fReader, reader);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(fReader), tab && tab->readerActive());
    gtk_widget_set_tooltip_text(fReader, tab && tab->readerActive() ? "Leave Reader View" : "Show Reader View");
    updateOnion();
    updateCapture();
    updateFeed();
    updateTranslation();
    remoteControlChanged();
    // Hardened mode's check item: web pages of normal windows (a private
    // window's choice would be written to the profile).
    if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "hardened")) {
        bool web = tab && (g_str_has_prefix(tab->url().c_str(), "https:") || g_str_has_prefix(tab->url().c_str(), "http:"));
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), web && !tab->unrecorded());
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(web && browser().hardeningFor(*tab).enabled));
    }
    updatePageTools();
    bool loading = tab && tab->loading();
    gtk_button_set_icon_name(GTK_BUTTON(fReload), loading ? "process-stop-symbolic" : "view-refresh-symbolic");
    gtk_widget_set_tooltip_text(fReload, loading ? "Stop" : "Reload");
    bool bookmarked = tab && browser().isBookmarked(tab->url());
    gtk_button_set_icon_name(GTK_BUTTON(fBookmark), bookmarked ? "starred-symbolic" : "non-starred-symbolic");
    gtk_widget_set_tooltip_text(fBookmark, bookmarked ? "Remove Bookmark" : "Bookmark This Page");
    gtk_entry_set_progress_fraction(GTK_ENTRY(fAddress), loading ? std::max(0.1, tab->progress()) : 0);
    const char* security = nullptr;
    const char* securityTip = nullptr;
    // Beside an address the person entered, nothing about the page before it.
    if (tab && tab->entering())
        ;
    // An onion site in a Tor window: end to end encrypted by tor, http or not.
    else if (tab && tab->isTor() && summit::tor::IsOnionURL(tab->url())) {
        security = "channel-secure-symbolic";
        securityTip = "Onion site: the connection is encrypted by Tor end to end";
    } else if (tab && g_str_has_prefix(tab->url().c_str(), "https:"))
        security = tab->secure() ? "channel-secure-symbolic" : "channel-insecure-symbolic";
    else if (tab && g_str_has_prefix(tab->url().c_str(), "http:"))
        security = "channel-insecure-symbolic";
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(fAddress), GTK_ENTRY_ICON_PRIMARY, security);
    gtk_entry_set_icon_tooltip_text(GTK_ENTRY(fAddress), GTK_ENTRY_ICON_PRIMARY, securityTip);
    updateShield();
    std::string title = tab ? tab->displayTitle() : std::string("Summit");
    if (fModel && fModel->isTor())
        title += " — Private with Tor";
    else if (fModel && fModel->isPrivate())
        title += " — Private";
    if (Browser::shared().automation())
        title += " (Automated)";
    if (fModel)
        title = fModel->windowTitlePrefix() + title;
    gtk_window_set_title(GTK_WINDOW(fWindow), title.c_str());
    if (fAppTitle) {
        // A web app: its page's title, and the site of a page outside it.
        const std::string url = tab ? tab->url() : std::string();
        const bool outside = (g_str_has_prefix(url.c_str(), "https://") || g_str_has_prefix(url.c_str(), "http://"))
            && !summit::InWebAppScope(fModel->webAppScope(), url);
        adw_window_title_set_title(ADW_WINDOW_TITLE(fAppTitle), tab ? tab->displayTitle().c_str() : fModel->webAppName().c_str());
        g_autoptr(GUri) parsed = outside ? g_uri_parse(url.c_str(), G_URI_FLAGS_NONE, nullptr) : nullptr;
        adw_window_title_set_subtitle(ADW_WINDOW_TITLE(fAppTitle), parsed && g_uri_get_host(parsed) ? g_uri_get_host(parsed) : "");
    }
}

bool BrowserWindow::windowIsActive() const
{
    return gtk_window_is_active(GTK_WINDOW(fWindow));
}

void BrowserWindow::updateAddress(bool force)
{
    Tab* tab = selectedTab();
    std::string url = tab ? tab->addressShown() : std::string();
    if (url == "about:blank")
        url.clear();
    const auto step = force ? summit::AddressFieldStep::Show
        : summit::NextAddressFieldStep(url, gtk_editable_get_text(GTK_EDITABLE(fAddress)), addressHasFocus(), fEditingAddress);
    if (step == summit::AddressFieldStep::Keep)
        return;
    leaveSiteSearch();
    fSettingAddress = true;
    gtk_editable_set_text(GTK_EDITABLE(fAddress), url.c_str());
    if (step == summit::AddressFieldStep::ShowSelected)
        selectAddressFrom(0);
    else
        gtk_editable_set_position(GTK_EDITABLE(fAddress), 0);
    fSettingAddress = false;
    fTypedAddress = url;
}

// Selects the end of a text that was just set. A new text gives up the X11
// selection the old one had, and the server's word on that comes after the
// new text has taken it: GtkText then drops the new selection, and the next
// letter goes before the address instead of replacing it. So look again once
// that word is in.
void BrowserWindow::selectAddressFrom(int start)
{
    auto* field = GTK_EDITABLE(fAddress);
    gtk_editable_select_region(field, start, -1);
    if (!CanKeepAbove()) // not X11
        return;
    gdk_display_sync(gtk_widget_get_display(fAddress));
    fSelectedAddress = gtk_editable_get_text(field);
    fSelectedAddressFrom = start;
    if (fSelectAddressAgain)
        return;
    fSelectAddressAgain = g_idle_add_once([](gpointer data) {
        auto* self = static_cast<BrowserWindow*>(data);
        auto* field = GTK_EDITABLE(self->fAddress);
        self->fSelectAddressAgain = 0;
        if (self->addressHasFocus() && self->fSelectedAddress == gtk_editable_get_text(field) && !gtk_editable_get_selection_bounds(field, nullptr, nullptr))
            gtk_editable_select_region(field, self->fSelectedAddressFrom, -1);
    }, this);
}

void BrowserWindow::updatePasswords()
{
    Tab* tab = selectedTab();
    const bool saved = tab && !browser().passwords().accounts(*tab).empty();
    const bool show = saved || (tab && !browser().passwords().suggestion(*tab).empty());
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(fAddress), GTK_ENTRY_ICON_SECONDARY, show ? "dialog-password-symbolic" : nullptr);
    if (show) {
        gtk_entry_set_icon_tooltip_text(GTK_ENTRY(fAddress), GTK_ENTRY_ICON_SECONDARY, saved ? "Fill a Saved Password" : "Use a Strong Password");
        gtk_entry_set_icon_activatable(GTK_ENTRY(fAddress), GTK_ENTRY_ICON_SECONDARY, TRUE);
    }
}

// The accounts saved for the page's focused login form: the one picked fills
// it (only that form's frame gets it: Passwords::fill).
void BrowserWindow::showPasswordMenu()
{
    Tab* tab = selectedTab();
    if (!tab)
        return;
    const auto& accounts = browser().passwords().accounts(*tab);
    const std::string suggestion = browser().passwords().suggestion(*tab);
    if (accounts.empty() && suggestion.empty())
        return;
    auto* popover = gtk_popover_new();
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    if (!suggestion.empty()) {
        // It goes to the field and its repetition, and is saved when the
        // form is sent (#953).
        auto* text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_box_append(GTK_BOX(text), gtk_label_new("Use a Strong Password"));
        auto* value = gtk_label_new(suggestion.c_str());
        gtk_widget_add_css_class(value, "monospace");
        gtk_widget_add_css_class(value, "dim-label");
        gtk_box_append(GTK_BOX(text), value);
        auto* button = gtk_button_new();
        gtk_button_set_child(GTK_BUTTON(button), text);
        gtk_button_set_has_frame(GTK_BUTTON(button), FALSE);
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, "Use a Strong Password", -1);
        g_object_set_data(G_OBJECT(button), "summit-popover", popover);
        g_object_set_data(G_OBJECT(button), kTabIdKey, GSIZE_TO_POINTER(tab->id()));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            if (Tab* tab = self->window().find(static_cast<uint64_t>(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), kTabIdKey)))))
                browser().passwords().fillSuggestion(*tab);
            gtk_popover_popdown(GTK_POPOVER(g_object_get_data(G_OBJECT(button), "summit-popover")));
        }), this);
        gtk_box_append(GTK_BOX(box), button);
    }
    auto* title = gtk_label_new(("Saved passwords for " + browser().passwords().site(*tab)).c_str());
    gtk_widget_add_css_class(title, "dim-label");
    gtk_widget_set_margin_bottom(title, 4);
    gtk_widget_set_visible(title, !accounts.empty());
    gtk_box_append(GTK_BOX(box), title);
    for (const auto& user : accounts) {
        auto* button = gtk_button_new_with_label(user.empty() ? "(no user name)" : user.c_str());
        gtk_button_set_has_frame(GTK_BUTTON(button), FALSE);
        g_object_set_data_full(G_OBJECT(button), "summit-user", g_strdup(user.c_str()), g_free);
        g_object_set_data(G_OBJECT(button), "summit-popover", popover);
        g_object_set_data(G_OBJECT(button), kTabIdKey, GSIZE_TO_POINTER(tab->id()));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            const auto id = static_cast<uint64_t>(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), kTabIdKey)));
            const char* user = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-user"));
            if (Tab* tab = self->window().find(id))
                browser().passwords().fill(*tab, user ? user : "");
            gtk_popover_popdown(GTK_POPOVER(g_object_get_data(G_OBJECT(button), "summit-popover")));
        }), this);
        gtk_box_append(GTK_BOX(box), button);
    }
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_widget_set_parent(popover, fAddress);
    GdkRectangle area;
    gtk_entry_get_icon_area(GTK_ENTRY(fAddress), GTK_ENTRY_ICON_SECONDARY, &area);
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &area);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover* popover, gpointer) {
        g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); g_object_unref(data); }, g_object_ref(popover)); // its parent may go first
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(popover));
}

void BrowserWindow::updateTabPage(Tab& tab)
{
    auto* page = pageForTab(tab);
    if (!page)
        return;
    std::string title = tab.displayTitle();
    const auto* container = browser().findContainer(tab.container());
    // A tab group's first tab carries its title (GNOME's tab bar has no
    // group headers); its tabs, its colour.
    const auto* group = fModel->group(tab.group());
    bool firstOfGroup = false;
    if (group)
        for (auto& other : fModel->tabs())
            if (other->group() == group->id) {
                firstOfGroup = other.get() == &tab;
                break;
            }
    // "Outer / Inner" for one inside another; the vertical tabs have headers
    // instead (#736).
    const std::string groupName = group ? fModel->groupTitle(group->id) : std::string();
    const bool named = firstOfGroup && !fTabSelection && groupName != "Unnamed group";
    adw_tab_page_set_title(page, named ? (groupName + " · " + title).c_str() : title.c_str());
    // A pinned tab's unread count (#632): a badge, and in its tooltip.
    const auto unread = tab.unread();
    std::string tooltip = container ? title + " — " + container->name : title;
    if (unread.count > 0)
        tooltip += " (" + std::to_string(unread.count) + " unread)";
    if (group)
        tooltip += "\nGroup: " + groupName;
    g_autofree char* escaped = g_markup_escape_text(tooltip.c_str(), -1);
    adw_tab_page_set_tooltip(page, escaped);
    adw_tab_page_set_loading(page, tab.loading());
    // An unloaded tab is drawn faded (#632). The sidebar's rows and tiles
    // read these when the icon changes.
    const bool faded = tab.unloaded() && &tab != selectedTab();
    g_object_set_data(G_OBJECT(page), "summit-faded", GINT_TO_POINTER(faded));
    g_object_set_data_full(G_OBJECT(page), "summit-unread",
        unread.count ? g_strdup(summit::UnreadBadgeText(unread.count).c_str()) : nullptr, g_free);
    if (GdkTexture* icon = TabIconTexture(tab.icon(), faded, unread.count != 0)) {
        adw_tab_page_set_icon(page, G_ICON(icon));
        g_object_unref(icon);
    } else {
        adw_tab_page_set_icon(page, nullptr);
        g_object_notify(G_OBJECT(page), "icon");
    }
    if (const auto control = browser().mcp().control(*fModel, tab)) {
        // An MCP client is in control of it (#648): an orange dot.
        GdkTexture* dot = ContainerDot("#e66100");
        adw_tab_page_set_indicator_icon(page, G_ICON(dot));
        adw_tab_page_set_indicator_tooltip(page, (control->client + " is in control" + (control->agentTab ? " (its own tab)" : "")
            + (control->lean ? ", without images" : "")).c_str());
        adw_tab_page_set_indicator_activatable(page, FALSE);
        g_object_unref(dot);
    } else if (tab.playingAudio() || tab.muted()) {
        GIcon* indicator = g_themed_icon_new(tab.muted() ? "audio-volume-muted-symbolic" : "audio-volume-high-symbolic");
        adw_tab_page_set_indicator_icon(page, indicator);
        adw_tab_page_set_indicator_tooltip(page, tab.muted() ? "Unmute Tab" : "Mute Tab");
        adw_tab_page_set_indicator_activatable(page, TRUE);
        g_object_unref(indicator);
    } else if (tab.highlighted()) {
        GIcon* indicator = g_themed_icon_new("object-select-symbolic");
        adw_tab_page_set_indicator_icon(page, indicator);
        adw_tab_page_set_indicator_tooltip(page, "Highlighted tab");
        adw_tab_page_set_indicator_activatable(page, FALSE);
        g_object_unref(indicator);
    } else if (group && !fTabSelection) {
        char code[8];
        std::snprintf(code, sizeof(code), "#%06x", summit::desktop::TabGroupRGB(group->color));
        GdkTexture* dot = ContainerDot(code);
        adw_tab_page_set_indicator_icon(page, G_ICON(dot));
        adw_tab_page_set_indicator_tooltip(page, ("Group: " + groupName).c_str());
        adw_tab_page_set_indicator_activatable(page, FALSE);
        g_object_unref(dot);
    } else if (container) {
        // A container's tab: its colour (#528), a ring for a temporary one (#634).
        const bool temporary = browser().isTemporaryContainer(container->id);
        GdkTexture* dot = ContainerDot(Browser::containerColorCode(container->color), temporary);
        adw_tab_page_set_indicator_icon(page, G_ICON(dot));
        adw_tab_page_set_indicator_tooltip(page, (temporary ? container->name + " (temporary container)" : container->name).c_str());
        adw_tab_page_set_indicator_activatable(page, FALSE);
        g_object_unref(dot);
    } else
        adw_tab_page_set_indicator_icon(page, nullptr);
    updatePin(tab);
}

// ---------------------------------------------------------------- address field

void BrowserWindow::activateAddress()
{
    std::string text = gtk_editable_get_text(GTK_EDITABLE(fAddress));
    auto* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(fSuggestionList));
    if (!row && gtk_widget_get_visible(fSuggestions)) {
        auto* first = gtk_list_box_get_row_at_index(GTK_LIST_BOX(fSuggestionList), 0);
        const auto* typed = first ? static_cast<const char*>(g_object_get_data(G_OBJECT(first), "summit-enter")) : nullptr;
        const auto* fill = first ? static_cast<const char*>(g_object_get_data(G_OBJECT(first), "summit-completion")) : nullptr;
        // Enter can beat the idle callback that inserts the completion.
        if (typed && (text == typed || (fill && text == fill)))
            row = first;
        else if (fill && (text == fTypedAddress || text == fill))
            text = static_cast<const char*>(g_object_get_data(G_OBJECT(first), "summit-url"));
    }
    if (row && gtk_widget_get_visible(fSuggestions)) {
        if (auto* result = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-result"))) {
            gdk_clipboard_set_text(gtk_widget_get_clipboard(fWindow), result);
            hideSuggestions();
            toast(std::string("Copied ") + result);
            return;
        }
        if (auto* command = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-command"))) {
            if (const std::string place = command; fModel->showPlace(place)) {
                hideSuggestions();
                fEditingAddress = false;
                updateAddress(true);
                focusPage();
                return;
            }
            runCommand(command, fTypedAddress);
            return;
        }
    }
    if (row && gtk_widget_get_visible(fSuggestions) && g_object_get_data(G_OBJECT(row), "summit-site")
        && enterSiteSearch(static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-site"))))
        return;
    if (!row || !gtk_widget_get_visible(fSuggestions)) {
        // What was typed itself.
        hideSuggestions();
        fEditingAddress = false;
        if (fModel->siteSearch().Active()) {
            fModel->goSiteSearch(text);
            showSiteSearch();
        } else
            fModel->goTyped(text);
        focusPage();
        return;
    }
    uint64_t tabID = 0;
    std::string engine;
    if (row && gtk_widget_get_visible(fSuggestions)) {
        tabID = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(row), "summit-tab"));
        if (auto* id = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-engine"))) engine = id;
        if (const char* url = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-url")))
            text = url;
    }
    hideSuggestions();
    fEditingAddress = false;
    fModel->acceptSuggestion(text, tabID, engine);
    focusPage();
}

static GtkWidget* AddSuggestionRow(GtkListBox* list, const std::string& title, const std::string& detail, const std::string& url, const char* icon,
    int position)
{
    auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_append(GTK_BOX(box), gtk_image_new_from_icon_name(icon));
    auto* label = gtk_label_new(title.c_str());
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_box_append(GTK_BOX(box), label);
    if (!detail.empty()) {
        auto* address = gtk_label_new(detail.c_str());
        gtk_label_set_ellipsize(GTK_LABEL(address), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_max_width_chars(GTK_LABEL(address), 50);
        gtk_widget_add_css_class(address, "dim-label");
        gtk_box_append(GTK_BOX(box), address);
    }
    auto* row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
    g_object_set_data_full(G_OBJECT(row), "summit-url", g_strdup(url.c_str()), g_free);
    g_object_set_data_full(G_OBJECT(row), "summit-said", g_strdup((detail.empty() ? title : title + ", " + detail).c_str()), g_free);
    gtk_list_box_insert(list, row, position);
    return row;
}

// Shift+Delete on a row (#1365): its page goes from the history, and the next
// row is chosen.
bool BrowserWindow::removeSuggestionRow(GtkListBoxRow* row)
{
    const char* url = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-recorded"));
    const std::string said = url ? fModel->removeSuggestion(url) : std::string();
    if (said.empty()) {
        notice("Only pages of the history can be removed here");
        return true;
    }
    const int index = gtk_list_box_row_get_index(row);
    fSettingAddress = true;
    gtk_editable_set_text(GTK_EDITABLE(fAddress), fTypedAddress.c_str());
    gtk_editable_set_position(GTK_EDITABLE(fAddress), -1);
    fSettingAddress = false;
    updateSuggestions(false);
    if (auto* next = gtk_list_box_get_row_at_index(GTK_LIST_BOX(fSuggestionList), index))
        gtk_list_box_select_row(GTK_LIST_BOX(fSuggestionList), next);
    notice(said);
    return true;
}

// After the menu of a row: the list, where it still shows, goes without it.
void BrowserWindow::suggestionGone(const std::string& said)
{
    if (gtk_widget_get_visible(fSuggestions))
        updateSuggestions(false);
    notice(said);
}

bool BrowserWindow::showSuggestionMenu(GtkListBoxRow* row)
{
    const char* host = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-host"));
    const char* url = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-recorded"));
    if (!host)
        return false;
    auto* menu = g_menu_new();
    if (url)
        AppendItem(menu, "Remove from History", "win.suggestion-remove", url);
    AppendItem(menu, ("Never Suggest " + std::string(host)).c_str(), "win.suggestion-never", host);
    auto* popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    // (The list closes when the menu takes the keyboard.)
    gtk_widget_set_parent(popover, fAddress);
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    graphene_rect_t bounds;
    GdkRectangle place { 0, 0, 1, gtk_widget_get_height(fAddress) };
    if (gtk_widget_compute_bounds(GTK_WIDGET(row), fSuggestionList, &bounds))
        place.y += int(bounds.origin.y + bounds.size.height);
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &place);
    gtk_widget_set_halign(popover, GTK_ALIGN_START);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, gpointer) {
        g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); }, popover);
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(popover));
    return true;
}

std::string BrowserWindow::updateSuggestions(bool complete)
{
    auto* list = GTK_LIST_BOX(fSuggestionList);
    gtk_list_box_remove_all(list);
    std::string text = fTypedAddress;
    if (summit::Trim(text).empty() || !addressHasFocus()) {
        hideSuggestions();
        if (summit::Trim(text).empty())
            return {};
    }
    auto matches = fModel->addressMatches(text, complete);
    if (addressHasFocus())
        fModel->askSearchSuggestions(text, matches);
    auto options = desktop::MakeAddressList(*fModel, browser().profile(), text, std::move(matches),
        [this](std::string_view id) { return hasCommand(id); },
        [this](std::string_view id) { return commandShortcut(id); });
    fLateSearchPlace = static_cast<int>(options.lateSearchPlace);
    for (const auto& choice : options.choices) {
        auto* row = G_OBJECT(AddSuggestionRow(list, choice.title, choice.detail, choice.target, choice.gnomeIcon, -1));
        auto set = [row](const char* key, const std::string& value) {
            if (!value.empty())
                g_object_set_data_full(row, key, g_strdup(value.c_str()), g_free);
        };
        set("summit-site", choice.site);
        set("summit-engine", choice.engine);
        set("summit-result", choice.calculation);
        set("summit-command", choice.command);
        set("summit-host", choice.host);
        if (choice.recorded)
            set("summit-recorded", choice.target);
        if (choice.tabID)
            g_object_set_data(row, "summit-tab", GSIZE_TO_POINTER(choice.tabID));
        if (choice.enter)
            set("summit-enter", text);
        if (&choice == &options.choices.front())
            set("summit-completion", options.completion);
    }
    // Under a field in the sidebar they go on over the page.
    gtk_widget_set_size_request(fSuggestions, std::max(gtk_widget_get_width(fAddress), fAddressAside ? kSideSuggestions : 0), -1);
    if (addressHasFocus())
        gtk_popover_popup(GTK_POPOVER(fSuggestions));
    // Shown already, it keeps the height of a longer list until it is placed again.
    if (gtk_widget_get_mapped(fSuggestions))
        gtk_popover_present(GTK_POPOVER(fSuggestions));
    return std::move(options.completion);
}

std::string BrowserWindow::commandAction(std::string_view id) const
{
    return std::string(CommandAction(id));
}

std::string_view CommandAction(std::string_view id)
{
    // The registry's ids (core/Commands.h) and this front end's actions.
    static const std::pair<std::string_view, const char*> actions[] = {
        {"focus-address", "win.focus-address"},
        {"new-tab", "win.new-tab"}, {"new-window", "app.new-window"}, {"new-private-window", "app.new-private-window"},
        {"new-tor-window", "app.new-tor-window"}, {"new-tor-circuit", "win.new-tor-connection"},
        {"reopen-closed-tab", "win.reopen-tab"}, {"close-tab", "win.close-tab"}, {"reload", "win.reload"},
        {"reader", "win.reader"}, {"picture-in-picture", "win.picture-in-picture"}, {"translate-page", "win.translate-page"},
        {"find", "win.find"}, {"find-replace", "win.find-replace"}, {"print", "win.print"}, {"save-page", "win.save-page"}, {"save-pdf", "win.save-pdf"},
        {"capture-visible", "win.capture-visible"}, {"capture-page", "win.capture-page"}, {"capture-area", "win.capture-area"},
        {"view-source", "win.view-source"}, {"developer-tools", "win.inspector"}, {"responsive-design", "win.responsive-design"},
        {"zoom-in", "win.zoom-in"}, {"zoom-out", "win.zoom-out"}, {"actual-size", "win.zoom-reset"}, {"bookmark", "win.bookmark"},
        {"show-bookmarks", "win.show-bookmarks"}, {"show-history", "win.history"}, {"clear-history", "app.clear-data"},
        {"downloads", "win.downloads"}, {"extensions", "win.extensions"}, {"add-reading-list", "win.add-reading-list"},
        {"show-reading-list", "win.reading-list"}, {"feeds", "win.feeds"}, {"privacy-report", "win.privacy-report"},
        {"copy-clean-link", "win.copy-clean-link"}, {"copy-address", "win.copy-address"}, {"copy-markdown", "win.copy-markdown"},
        {"copy-highlight-link", "win.copy-highlight-link"}, {"start-speaking", "win.start-speaking"}, {"share", "win.share"}, {"email-page", "win.email-page"},
        {"find-selection", "win.find-selection"}, {"jump-to-selection", "win.jump-to-selection"},
        {"install-app", "win.install-app"}, {"vertical-tabs", "win.vertical-tabs"}, {"bookmarks-bar", "win.bookmarks-bar"},
        {"compact-mode", "win.compact-mode"}, {"focus-mode", "win.focus-mode"}, {"task-manager", "win.task-manager"},
        {"lock-private-windows", "win.lock-private-windows"}, {"preferences", "app.preferences"},
        {"next-tab", "win.next-tab"}, {"previous-tab", "win.previous-tab"},
        {"next-space", "win.next-space"}, {"previous-space", "win.previous-space"}, {"back", "win.back"}, {"forward", "win.forward"},
        {"rename-tab", "win.rename-tab"}, {"tab-icon", "win.tab-icon"}, {"tidy-tabs", "win.tidy-tabs"},
        {"new-small-window", "win.new-small-window"}, {"small-window", "win.small-window"},
        {"scroll-top", "win.scroll-top"}, {"scroll-bottom", "win.scroll-bottom"},
        {"mute-site", "win.mute-site"}, {"merge-windows", "win.merge-windows"}, {"undo-tabs", "win.undo-tabs"}, {"redo-tabs", "win.redo-tabs"},
        {"add-search-engine", "win.add-search-engine"},
        {"device-tabs", "win.device-tabs"}, {"import-browser", "win.import-browser"},
        {"new-live-folder", "win.new-live-folder"},
        {"duplicate-tab", "win.duplicate-tab"}, {"split-view", "win.split-view"},
        {"next-pane", "win.next-tile"}, {"previous-pane", "win.previous-tile"}, {"media-controls", "win.media-controls"},
    };
    for (const auto& [command, action] : actions)
        if (command == id) return action;
    // Those of common/WindowCommands.cpp.
    static const auto shared = [] {
        std::map<std::string, std::string, std::less<>> names { { "new-space", "win.new-space" }, { "move-to-space", "win.command-move-to-space" },
            { "new-pin-folder", "win.command-new-pin-folder" } };
        for (const auto command : desktop::WindowCommands())
            names[std::string(command)] = "win.command-" + std::string(command);
        return names;
    }();
    if (const auto found = shared.find(id); found != shared.end())
        return found->second;
    return {};
}

bool BrowserWindow::hasCommand(std::string_view id) const
{
    if (id.starts_with("settings:")) return true;
    if (id.starts_with("setting:")) {
        const auto* setting = summit::settings::Find(id.substr(8));
        return setting && (setting->platforms & summit::settings::kGNOME);
    }
    const auto action = commandAction(id);
    if (action.empty()) return false;
    // Only actions that take no parameter, and are enabled now.
    GActionGroup* group = action.starts_with("app.") ? G_ACTION_GROUP(gtk_window_get_application(GTK_WINDOW(fWindow)))
                                                     : G_ACTION_GROUP(fWindow);
    const auto name = action.substr(4);
    return group && g_action_group_has_action(group, name.c_str()) && !g_action_group_get_action_parameter_type(group, name.c_str())
        && g_action_group_get_action_enabled(group, name.c_str());
}

std::string BrowserWindow::commandShortcut(std::string_view id) const
{
    const auto action = commandAction(id);
    auto* application = gtk_window_get_application(GTK_WINDOW(fWindow));
    if (action.empty() || !application) return {};
    char** accels = gtk_application_get_accels_for_action(application, action.c_str());
    std::string label;
    guint key = 0;
    GdkModifierType modifiers {};
    if (accels && accels[0] && gtk_accelerator_parse(accels[0], &key, &modifiers))
        if (char* text = gtk_accelerator_get_label(key, modifiers)) {
            label = text;
            g_free(text);
        }
    g_strfreev(accels);
    return label;
}

void BrowserWindow::runCommand(const std::string& id, const std::string& typed)
{
    const auto* command = summit::commands::Find(id);
    if (!command) return;
    fModel->commandChosen(summit::Trim(typed), id);
    hideSuggestions();
    fEditingAddress = false;
    updateAddress(true);
    focusPage();
    if (summit::commands::IsSettings(*command) || summit::commands::IsSetting(*command)) {
        if (browser().preferencesOpener)
            browser().preferencesOpener(summit::commands::IsSetting(*command) ? id : std::string(summit::commands::Section(*command)));
        return;
    }
    if (const auto action = commandAction(id); !action.empty())
        gtk_widget_activate_action(fWindow, action.c_str(), nullptr);
}

// Escape in the address field: first the suggestions go, then the typed text
// and the focus goes to the page.
bool BrowserWindow::escapeAddress()
{
    if (!addressHasFocus())
        return false;
    if (gtk_widget_get_visible(fSuggestions)) {
        hideSuggestions();
        return true;
    }
    fEditingAddress = false;
    updateAddress(true);
    focusPage();
    return true;
}

// GTK 4 gives the focus to the entry's text widget, not to the entry.
bool BrowserWindow::addressHasFocus() const
{
    auto* root = gtk_widget_get_root(fAddress);
    auto* focus = root ? gtk_root_get_focus(root) : nullptr;
    return focus && (focus == fAddress || gtk_widget_is_ancestor(focus, fAddress));
}

void BrowserWindow::showCrashReport(const char* title, const std::string& report, const std::string& form)
{
    auto* dialog = adw_alert_dialog_new(title, summit::crash::kQuestion);
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    auto* text = gtk_text_view_new();
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), report.c_str(), -1);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(text), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(text), TRUE);
    gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(text), FALSE);
    NameField(text, "Report");
    auto* scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), text);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scrolled), 180);
    gtk_widget_set_size_request(scrolled, 420, -1);
    gtk_widget_add_css_class(scrolled, "card");
    gtk_box_append(GTK_BOX(box), scrolled);
    auto* never = gtk_check_button_new_with_label(summit::crash::kNeverAsk);
    gtk_box_append(GTK_BOX(box), never);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "no", summit::crash::kDontSend, "form", summit::crash::kSend, nullptr);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "no");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "no");
    g_object_set_data(G_OBJECT(dialog), "summit-never", never);
    g_object_set_data_full(G_OBJECT(dialog), "summit-form", g_strdup(form.c_str()), g_free);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, gpointer window) {
        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(g_object_get_data(G_OBJECT(dialog), "summit-never"))))
            browser().neverAskAfterCrash();
        auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(window));
        if (self && !strcmp(response, "form"))
            self->fModel->newTab(static_cast<const char*>(g_object_get_data(G_OBJECT(dialog), "summit-form")));
    }), GSIZE_TO_POINTER(static_cast<gsize>(fModel->id())));
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(fWindow));
}

void BrowserWindow::searchSuggestionsArrived(const std::vector<summit::Suggestion>& rows)
{
    if (!addressHasFocus() || !gtk_widget_get_visible(fSuggestions))
        return;
    auto* list = GTK_LIST_BOX(fSuggestionList);
    auto* selected = gtk_list_box_get_selected_row(list);
    bool append = selected && gtk_list_box_row_get_index(selected) >= fLateSearchPlace;
    for (auto* child = gtk_widget_get_first_child(fSuggestionList); child && !append; child = gtk_widget_get_next_sibling(child)) {
        if (GTK_IS_LIST_BOX_ROW(child) && gtk_widget_get_state_flags(child) & GTK_STATE_FLAG_PRELIGHT)
            append = gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(child)) >= fLateSearchPlace;
    }
    for (const auto& row : rows)
        AddSuggestionRow(list, row.title, row.label, row.url, "system-search-symbolic", append ? -1 : fLateSearchPlace++);
    gtk_popover_present(GTK_POPOVER(fSuggestions));
}

void BrowserWindow::hideSuggestions()
{
    if (fModel)
        fModel->stopSearchSuggestions();
    if (gtk_widget_get_visible(fSuggestions))
        gtk_popover_popdown(GTK_POPOVER(fSuggestions));
}

void BrowserWindow::focusAddressField()
{
    // Compact Mode's hidden toolbar comes back first (#686).
    if (fModel)
        fModel->revealChrome(true);
    gtk_widget_grab_focus(fAddress);
    gtk_editable_select_region(GTK_EDITABLE(fAddress), 0, -1);
}

// ---------------------------------------------------------------- find

void BrowserWindow::showFindBar(bool show)
{
    selectionSearch(nullptr);
    if (show)
        showReplaceBar(false);
    gtk_search_bar_set_search_mode(GTK_SEARCH_BAR(fFindBar), show);
    if (show)
        gtk_widget_grab_focus(fFindEntry);
}

// Use Selection for Find (#740): Find Next looks for it, and an open bar
// shows it; nothing moves in the page yet.
void BrowserWindow::useForFind(const std::string& text)
{
    fFindQuietly = text;
    gtk_editable_set_text(GTK_EDITABLE(fFindEntry), text.c_str());
}

// Find Next and Previous with nothing to look for yet: the bar, as in Chrome.
void BrowserWindow::findAgain(bool forward)
{
    if (*gtk_editable_get_text(GTK_EDITABLE(fFindEntry)))
        find(forward, true);
    else
        showFindBar(true);
}

void BrowserWindow::find(bool forward, bool again)
{
    Tab* tab = selectedTab();
    if (!tab || !tab->view())
        return;
    if (!again && !fFindQuietly.empty() && fFindQuietly == gtk_editable_get_text(GTK_EDITABLE(fFindEntry))
        && !gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(fFindBar)))
        return;
    fFindQuietly.clear();
    auto* controller = webkit_web_view_get_find_controller(tab->view());
    std::string text = gtk_editable_get_text(GTK_EDITABLE(fFindEntry));
    if (text.empty()) {
        webkit_find_controller_search_finish(controller);
        gtk_label_set_text(GTK_LABEL(fFindCount), "");
        return;
    }
    if (again && text == (webkit_find_controller_get_search_text(controller) ?: "")) {
        if (forward)
            webkit_find_controller_search_next(controller);
        else
            webkit_find_controller_search_previous(controller);
        return;
    }
    if (!g_object_get_data(G_OBJECT(controller), "summit-find")) {
        g_object_set_data(G_OBJECT(controller), "summit-find", GINT_TO_POINTER(1));
        g_signal_connect(controller, "counted-matches", G_CALLBACK(+[](WebKitFindController*, guint count, GtkLabel* label) {
            std::string text = count == 1 ? "1 match" : std::to_string(count) + " matches";
            gtk_label_set_text(label, text.c_str());
        }), fFindCount);
        g_signal_connect(controller, "failed-to-find-text", G_CALLBACK(+[](WebKitFindController*, GtkLabel* label) {
            gtk_label_set_text(label, "Not found");
        }), fFindCount);
    }
    unsigned options = WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND;
    if (!forward)
        options |= WEBKIT_FIND_OPTIONS_BACKWARDS;
    webkit_find_controller_count_matches(controller, text.c_str(), options, 1000);
    webkit_find_controller_search(controller, text.c_str(), options, 1000);
}

// ---------------------------------------------------------------- the model's changes

void BrowserWindow::tabInserted(Tab& tab, size_t index)
{
    // Its page is here already (another window's tab bar moved it).
    if (gAdoptedContainer && GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(gAdoptedContainer), kTabIdKey)) == tab.id()) {
        tab.interfaceData = gAdoptedContainer;
        if (auto* page = pageForTab(tab); page && adw_tab_view_get_page_position(ADW_TAB_VIEW(fTabView), page) != stripPosition(tab))
            adw_tab_view_reorder_page(ADW_TAB_VIEW(fTabView), page, stripPosition(tab));
        updateTabPage(tab);
        return;
    }
    auto* container = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(container, TRUE);
    gtk_widget_set_vexpand(container, TRUE);
    gtk_widget_set_focusable(container, FALSE);
    g_object_set_data(G_OBJECT(container), kTabIdKey, GSIZE_TO_POINTER(tab.id()));
    tab.interfaceData = container;
    // A tab opened in another space waits with that space's (#685). One that
    // is pinned already (a pin's, or from another window by Merge All
    // Windows) goes in as such: the tab bar would make it twice.
    auto* view = ADW_TAB_VIEW(fTabView);
    if (!fModel->inStrip(tab))
        (tab.pinned() ? adw_tab_view_append_pinned : adw_tab_view_append)(ADW_TAB_VIEW(fParkedView), container);
    else if (tab.pinned())
        adw_tab_view_insert_pinned(view, container, std::clamp(stripPosition(tab), 0, adw_tab_view_get_n_pinned_pages(view)));
    else
        adw_tab_view_insert(view, container, std::clamp(stripPosition(tab), adw_tab_view_get_n_pinned_pages(view), adw_tab_view_get_n_pages(view)));
    updateTabPage(tab);
    if (tab.pinned()) {
        if (!fModel->restoring())
            syncTabSelection();
        tabMoved(tab, index);
    }
}

void BrowserWindow::tabRemoving(Tab& tab)
{
    tabCardRemoved(tab);
    updateSidebarRowsSoon();
    if (tab.pinned())
        updatePinsSoon();
    // Moved to another window by its tab bar: the page is gone from here.
    if (gAdoptedContainer && tabContainer(tab) == gAdoptedContainer) {
        tab.interfaceData = nullptr;
        return;
    }
    // A closing AdwTabPage can outlive its window, keeping the focused
    // widget's WebKitWebView alive and WebDriver waiting for the page to
    // close. Unparent the widget while we still have its container, as we
    // do for a discarded tab. A transfer already did this in the model.
    if (webWidget(tab))
        pageDestroying(tab);
    if (auto* page = pageForTab(tab)) {
        // Adwaita selects a neighbour during removal. The model chooses the
        // successor once it has removed the tab from the selection.
        fRemovingTabPage = true;
        adw_tab_view_close_page(viewOfPage(page), page);
        fRemovingTabPage = false;
    }
    // A page the view is closing already finishes in its close-page handler;
    // otherwise the handler above finished it now.
    tab.interfaceData = nullptr;
}

void BrowserWindow::tabSelected(Tab& tab)
{
    if (fAutoFill)
        browser().autoFill().dismiss();
    updateCrashNote(tab);
    if (auto* page = pageForTab(tab); page && adw_tab_view_get_selected_page(ADW_TAB_VIEW(fTabView)) != page)
        adw_tab_view_set_selected_page(ADW_TAB_VIEW(fTabView), page);
    fEditingAddress = false;
    updateAddress(true);
    updatePasswords();
    updateToolbar();
    gtk_widget_set_visible(fStatus, FALSE);
    if (gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(fFindBar)))
        gtk_search_bar_set_search_mode(GTK_SEARCH_BAR(fFindBar), FALSE);
    showReplaceBar(false);
    selectionSearch(nullptr);
    // The new tab's website colour (#643) and the cards of the others (#646).
    if (browser().profile().useWebsiteColors)
        websiteColorChanged();
    mediaCardsChanged();
    updateSidebarRowsSoon();
    markPins();
    // The page takes the keyboard, unless the address field should.
    if (!fKeepFocus && tab.view() && !tab.url().empty() && tab.url() != "about:blank") {
        if (auto* widget = webWidget(tab))
            gtk_widget_grab_focus(widget);
    }
}

void BrowserWindow::tabChanged(Tab& tab, unsigned changes)
{
    using namespace summit::desktop;
    if (&tab == fModel->preview()) {
        if (changes & (AddressChanged | TitleChanged))
            updatePreviewBar();
        return;
    }
    if (changes & (TitleChanged | LoadingChanged | IconChanged | AudioChanged | AddressChanged | HighlightChanged | UnloadedChanged))
        updateTabPage(tab);
    if (&tab != selectedTab())
        return;
    if (changes & AddressChanged)
        updateAddress();
    // Another page: its fields.
    if ((changes & LoadingChanged) && !tab.loading() && fReplace.active())
        fReplace.start(tab);
    if (changes & (TitleChanged | LoadingChanged | ProgressChanged | HistoryChanged | AddressChanged | SecurityChanged | ReaderChanged))
        updateToolbar();
    else if (changes & CaptureChanged)
        updateCapture();
    if (changes & FeedsChanged)
        updateFeed();
    if (changes & (OnionChanged | OffTheRecordChanged))
        updateOnion();
    if (changes & (TranslationChanged | LoadingChanged | CrashedChanged | ReaderChanged))
        updateTranslation();
    if (changes & ProtectionsChanged)
        updateShield();
    if (changes & PasswordsChanged)
        updatePasswords();
    if (changes & HoverChanged) {
        const auto& status = tab.swipeLabel().empty() ? tab.hoveredLink() : tab.swipeLabel();
        gtk_label_set_text(GTK_LABEL(fStatus), status.c_str());
        gtk_widget_set_visible(fStatus, !tab.swipeLabel().empty() || (!status.empty() && fModel->chromeShown().status));
    }
    if (changes & ZoomChanged) {
        updateZoomRow();
        // The menu's row says it, or one message for all steps: messages that
        // wait for each other would lag behind the page.
        const auto text = "Zoom " + summit::ZoomLabel(tab.zoom());
        if (fMenuButton && gtk_menu_button_get_active(GTK_MENU_BUTTON(fMenuButton))) {
        } else if (fZoomToast)
            adw_toast_set_title(fZoomToast, text.c_str());
        else if (!summit::IsDefaultZoom(tab.zoom())) {
            auto* toast = adw_toast_new(text.c_str());
            fZoomToast = toast;
            g_object_add_weak_pointer(G_OBJECT(toast), reinterpret_cast<gpointer*>(&fZoomToast));
            adw_toast_set_timeout(toast, 1);
            adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(g_object_get_data(G_OBJECT(fWindow), "summit-toasts")), toast);
        }
    }
    if (changes & CrashedChanged)
        updateCrashNote(tab);
}

// The note stays until the page works again, and its button reloads the selected tab: it goes with another tab.
void BrowserWindow::updateCrashNote(Tab& tab)
{
    if (tab.crashed() == !!fCrashToast)
        return;
    if (fCrashToast) {
        auto* toast = fCrashToast;
        g_clear_weak_pointer(&fCrashToast);
        adw_toast_dismiss(toast);
        return;
    }
    auto* toast = adw_toast_new("This page stopped working");
    fCrashToast = toast;
    g_object_add_weak_pointer(G_OBJECT(toast), reinterpret_cast<gpointer*>(&fCrashToast));
    adw_toast_set_button_label(toast, "Reload");
    adw_toast_set_action_name(toast, "win.reload");
    adw_toast_set_timeout(toast, 0);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(g_object_get_data(G_OBJECT(fWindow), "summit-toasts")), toast);
}

void BrowserWindow::pagePicture(Tab& tab, const summit::desktop::Icon* icon)
{
    auto* box = tabContainer(tab);
    if (!box || !tab.mirror()) return;
    auto* old = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(box), "summit-shared-picture"));
    if (old) {
        g_object_set_data(G_OBJECT(box), "summit-shared-picture", nullptr);
        gtk_box_remove(GTK_BOX(box), old);
    }
    if (!icon || icon->empty()) return;
    g_autoptr(GdkTexture) texture = IconTexture(*icon);
    auto* picture = gtk_picture_new_for_paintable(GDK_PAINTABLE(texture));
    gtk_widget_set_vexpand(picture, TRUE);
    gtk_widget_set_hexpand(picture, TRUE);
    gtk_box_append(GTK_BOX(box), picture);
    g_object_set_data(G_OBJECT(box), "summit-shared-picture", picture);
}

void BrowserWindow::pageCreated(Tab& tab)
{
    auto* container = tabContainer(tab);
    if (!container)
        return;
    auto* widget = summit_web_view_widget_new(tab.view());
    installPageDrops(widget);
    gtk_box_append(GTK_BOX(container), widget);
    g_object_set_data(G_OBJECT(container), "summit-web-widget", widget);
    if (tab.responsive().active)
        responsiveChanged(tab);
    if (fModel->tilingOf(tab))
        applyTiling();
    if (!fKeepFocus && &tab == selectedTab() && !tab.url().empty() && tab.url() != "about:blank" && !addressHasFocus())
        gtk_widget_grab_focus(widget);
}

void BrowserWindow::pageDestroying(Tab& tab)
{
    auto* container = tabContainer(tab);
    if (!container)
        return;
    if (auto* widget = webWidget(tab))
        summit::gnome::RemoveTile(SUMMIT_TILE_AREA(fTileArea), widget);
    g_object_set_data(G_OBJECT(container), "summit-web-widget", nullptr);
    // The page goes; Responsive Design Mode's bar stays with the tab.
    auto* bar = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(container), "summit-responsive-bar"));
    for (auto* child = gtk_widget_get_first_child(container); child;) {
        auto* next = gtk_widget_get_next_sibling(child);
        if (child != bar)
            gtk_box_remove(GTK_BOX(container), child);
        child = next;
    }
}

void BrowserWindow::tabMoved(Tab& tab, size_t)
{
    // At its place among the strip's tabs (the others' pages wait in no
    // order).
    auto* view = ADW_TAB_VIEW(fTabView);
    auto* page = fModel->inStrip(tab) ? pageForTab(tab) : nullptr;
    if (page && viewOfPage(page) == view && adw_tab_view_get_page_position(view, page) != stripPosition(tab))
        adw_tab_view_reorder_page(view, page, stripPosition(tab));
    updateSidebarRowsSoon();
}

void BrowserWindow::tabPinnedChanged(Tab& tab)
{
    if (auto* page = pageForTab(tab); page && adw_tab_page_get_pinned(page) != tab.pinned())
        adw_tab_view_set_page_pinned(viewOfPage(page), page, tab.pinned());
    // Only a pinned tab has an unread badge and a title without its count.
    updateTabPage(tab);
    // The sidebar's grid and list sort the pages by it.
    gtk_filter_changed(fPinnedFilter, GTK_FILTER_CHANGE_DIFFERENT);
    gtk_filter_changed(fUnpinnedFilter, GTK_FILTER_CHANGE_DIFFERENT);
    syncTabSelection();
}

// The view's pinned pages as the grid's tiles, a folder of them as one.
void BrowserWindow::bindPinnedTiles()
{
    if (bindFavorites())
        return;
    auto* pages = adw_tab_view_get_pages(ADW_TAB_VIEW(fTabView));
    auto* pinned = gtk_filter_list_model_new(G_LIST_MODEL(pages), GTK_FILTER(g_object_ref(fPinnedFilter)));
    gtk_flow_box_bind_model(GTK_FLOW_BOX(fPinnedGrid), G_LIST_MODEL(pinned), +[](gpointer page, gpointer data) -> GtkWidget* {
        auto* self = static_cast<BrowserWindow*>(data);
        auto* folder = self->folderTile(ADW_TAB_PAGE(page));
        return folder ? folder : PinnedTile(ADW_TAB_VIEW(self->fTabView), ADW_TAB_PAGE(page));
    }, this, nullptr);
    // The grid shows only with pinned tabs.
    g_signal_connect_object(pinned, "items-changed", G_CALLBACK(+[](GListModel* model, guint, guint, guint, GtkWidget* grid) {
        gtk_widget_set_visible(grid, g_list_model_get_n_items(model) > 0);
    }), fPinnedGrid, G_CONNECT_DEFAULT);
    gtk_widget_set_visible(fPinnedGrid, g_list_model_get_n_items(G_LIST_MODEL(pinned)) > 0);
    g_object_unref(pinned);
}

// GTK's list has widgets for 200 rows only, around its anchor, which its own
// scrolling moves. The sections scroll here instead: the anchor follows, in the
// next frame, when the list has its place.
void BrowserWindow::followTabListSoon()
{
    if (fTabListSoon || !fTabSelection || g_list_model_get_n_items(G_LIST_MODEL(fTabSelection)) <= kListWidgets)
        return;
    fTabListSoon = true;
    gtk_widget_add_tick_callback(fTabList, +[](GtkWidget*, GdkFrameClock*, gpointer data) -> gboolean {
        auto* self = static_cast<BrowserWindow*>(data);
        self->fTabListSoon = false;
        self->followTabList();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void BrowserWindow::followTabList()
{
    // In the sections, not in their view: that has the new value of the scroll
    // bar only after the next layout.
    graphene_rect_t bounds;
    if (!fTabSelection || g_list_model_get_n_items(G_LIST_MODEL(fTabSelection)) <= kListWidgets
        || !gtk_widget_compute_bounds(fTabList, gtk_widget_get_parent(fTabList), &bounds) || bounds.size.height < 1)
        return;
    // Rows are needed for the view and half of its height around it.
    auto* adjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(fTabSections));
    const double page = gtk_adjustment_get_page_size(adjustment);
    const double height = bounds.size.height, middle = std::clamp(gtk_adjustment_get_value(adjustment) + page / 2 - bounds.origin.y, 0.0, height);
    const double last = std::min(middle + page, height);
    double covered = std::max(middle - page, 0.0);
    constexpr double kGap = 24; // between two rows, the pins' line among them
    for (GtkWidget* row = gtk_widget_get_first_child(fTabList); row; row = gtk_widget_get_next_sibling(row))
        if (graphene_rect_t place; gtk_widget_compute_bounds(row, fTabList, &place) && place.origin.y <= covered + kGap)
            covered = std::max<double>(covered, place.origin.y + place.size.height);
    if (covered + kGap >= last) {
        fTabListTries = 0;
        // The rows have their real heights now.
        if (fRevealAgain)
            revealSelectedTab();
        return;
    }
    if (++fTabListTries > kListTries)
        return;
    const auto ends = tabListHeights();
    showTabListAround(std::lower_bound(ends.begin(), ends.end(), middle / height * ends.back()) - ends.begin(), ends);
    followTabListSoon();
}

// Where each row of the list ends, in rows: those of closed groups have no
// height.
std::vector<double> BrowserWindow::tabListHeights() const
{
    std::vector<double> ends;
    double height = 0;
    const guint count = g_list_model_get_n_items(G_LIST_MODEL(fTabSelection));
    for (guint i = 0; i < count; ++i) {
        auto* item = g_list_model_get_item(G_LIST_MODEL(fTabSelection), i);
        const Tab* tab = ADW_IS_TAB_PAGE(item) ? tabForPage(ADW_TAB_PAGE(item)) : nullptr;
        g_object_unref(item);
        const auto row = tab ? fSidebarRows.find(tab->id()) : fSidebarRows.end();
        ends.push_back(height += row == fSidebarRows.end() ? 1 : row->second.headers.size() + row->second.shown);
    }
    return ends;
}

void BrowserWindow::showTabListAround(guint row, const std::vector<double>& ends)
{
    const guint count = ends.size();
    if (count <= kListWidgets)
        return;
    const guint first = std::min(row < kListWidgets / 2 ? 0 : row - kListWidgets / 2, count - kListWidgets);
    // Of the 200, as many are before the anchor as its place in the list says.
    guint anchor = first;
    while (anchor + 1 < count && anchor - std::min<double>(anchor, kListWidgets * ends[anchor] / ends.back()) < first)
        ++anchor;
    gtk_widget_activate_action(fTabList, "list.scroll-to-item", "u", anchor);
}

void BrowserWindow::revealSelectedTab()
{
    // The selected tab's row, scrolled into the sidebar's view (the list
    // does not scroll itself: the sections scroll together).
    auto* page = adw_tab_view_get_selected_page(ADW_TAB_VIEW(fTabView));
    if (!page || !gtk_widget_get_visible(fTabSidebar) || (adw_tab_page_get_pinned(page) && !fPinItems))
        return;
    const bool again = std::exchange(fRevealAgain, false);
    auto* pin = pinOfPage(page);
    for (GtkWidget* item = gtk_widget_get_first_child(fTabList); item; item = gtk_widget_get_next_sibling(item)) {
        GtkWidget* row = gtk_widget_get_first_child(item);
        if (row && !(pin && row == pin))
            row = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(row), "summit-tab-part"));
        if (!row || (row != pin && g_object_get_data(G_OBJECT(row), "page") != page))
            continue;
        graphene_rect_t bounds;
        if (!gtk_widget_compute_bounds(item, gtk_widget_get_parent(fTabList), &bounds))
            return;
        if (!gtk_widget_get_height(item) && ++fRevealTries <= kListTries) {
            // It has no place yet: after the next layout.
            gtk_widget_add_tick_callback(fTabList, +[](GtkWidget*, GdkFrameClock*, gpointer self) -> gboolean {
                static_cast<BrowserWindow*>(self)->revealSelectedTab();
                return G_SOURCE_REMOVE;
            }, this, nullptr);
            return;
        }
        auto* adjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(fTabSections));
        const double value = gtk_adjustment_get_value(adjustment), size = gtk_adjustment_get_page_size(adjustment);
        const double top = bounds.origin.y, bottom = top + bounds.size.height;
        if (top < value)
            gtk_adjustment_set_value(adjustment, top);
        else if (bottom > value + size)
            gtk_adjustment_set_value(adjustment, bottom - size);
        fRevealTries = 0;
        // Once more when the rows around it have their real heights.
        fRevealAgain = !again && g_list_model_get_n_items(G_LIST_MODEL(fTabSelection)) > kListWidgets;
        followTabListSoon();
        return;
    }
    // It has no widget yet: to where it should be, and followTabList() makes
    // the rows there.
    const guint at = fTabSelection ? gtk_single_selection_get_selected(GTK_SINGLE_SELECTION(fTabSelection)) : GTK_INVALID_LIST_POSITION;
    if (at == GTK_INVALID_LIST_POSITION || g_list_model_get_n_items(G_LIST_MODEL(fTabSelection)) <= kListWidgets || ++fRevealTries > kListTries) {
        fRevealTries = 0;
        return;
    }
    fRevealAgain = true;
    graphene_rect_t bounds;
    if (const auto ends = tabListHeights(); at < ends.size() && ends.back() > 0
        && gtk_widget_compute_bounds(fTabList, gtk_widget_get_parent(fTabList), &bounds)) {
        auto* adjustment = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(fTabSections));
        gtk_adjustment_set_value(adjustment, bounds.origin.y + bounds.size.height * ends[at] / ends.back() - gtk_adjustment_get_page_size(adjustment) / 2);
    }
    followTabListSoon();
}

void BrowserWindow::syncTabSelection()
{
    // The list's selection follows the view's selected page (none while a
    // pinned tab, in the grid, is selected).
    if (!fTabSelection || fSyncingTabSelection)
        return;
    auto* page = adw_tab_view_get_selected_page(ADW_TAB_VIEW(fTabView));
    guint position = GTK_INVALID_LIST_POSITION;
    const guint count = g_list_model_get_n_items(G_LIST_MODEL(fTabSelection));
    for (guint i = 0; page && i < count; ++i) {
        auto* item = g_list_model_get_item(G_LIST_MODEL(fTabSelection), i);
        const bool found = item == page || isPinOfPage(item, page);
        g_object_unref(item);
        if (found) {
            position = i;
            break;
        }
    }
    if (gtk_single_selection_get_selected(GTK_SINGLE_SELECTION(fTabSelection)) == position)
        return;
    fSyncingTabSelection = true;
    gtk_single_selection_set_selected(GTK_SINGLE_SELECTION(fTabSelection), position);
    fSyncingTabSelection = false;
}

GMenu* BrowserWindow::readerMenu()
{
    auto* menu = g_menu_new();
    for (const auto& part : desktop::ReaderParts()) {
        auto* choices = g_menu_new();
        for (const auto& [id, label] : part.choices)
            AppendItem(choices, label.c_str(), ("win.reader-" + std::string(part.id)).c_str(), id);
        g_menu_append_submenu(menu, part.label, G_MENU_MODEL(choices));
        g_object_unref(choices);
    }
    return menu;
}

// Another window or Preferences may have changed them.
void BrowserWindow::updateReaderActions()
{
    for (const auto& part : desktop::ReaderParts())
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), ("reader-" + std::string(part.id)).c_str()))
            g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_string(browser().readerChoice(part.id).c_str()));
}

void BrowserWindow::showSidebarMenu(double x, double y)
{
    // A tab, a button or a field there has its own.
    for (auto* at = gtk_widget_pick(fTabColumn, x, y, GTK_PICK_DEFAULT); at && at != fTabColumn; at = gtk_widget_get_parent(at))
        if (const std::string_view name = gtk_widget_get_css_name(at); name == "row" || name == "button" || name == "text" || name == "entry" || name == "flowboxchild")
            return;
    auto* menu = g_menu_new();
    auto* part = g_menu_new();
    g_menu_append(part, "New Tab", "win.new-tab");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
    g_object_unref(part);
    part = g_menu_new();
    g_menu_append(part, "Left", "win.sidebar-place::left");
    g_menu_append(part, "Right", "win.sidebar-place::right");
    g_menu_append_section(menu, "Sidebar", G_MENU_MODEL(part));
    g_object_unref(part);
    part = g_menu_new();
    g_menu_append(part, "Collapse Sidebar", "win.collapse-tabs");
    g_menu_append(part, "Vertical Tabs", "win.vertical-tabs");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
    g_object_unref(part);
    auto* popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    gtk_widget_set_parent(popover, fTabColumn);
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    const GdkRectangle place { int(x), int(y), 1, 1 };
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &place);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, gpointer) {
        g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); }, popover);
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(popover));
}

void BrowserWindow::tabPanePositionChanged()
{
    // Only the person's drags (a button held: not the paned keeping the
    // page's room in a narrow window), the sidebar shown, and not set here.
    if (fSettingTabWidth || !fTabPanePressed || !gtk_widget_get_visible(fTabSidebar) || !browser().profile().verticalTabs)
        return;
    auto* panes = GTK_PANED(fTabPanes);
    const int position = gtk_paned_get_position(panes);
    auto set = [&](int width) {
        if (width == position)
            return;
        fSettingTabWidth = true;
        gtk_paned_set_position(panes, width);
        fSettingTabWidth = false;
    };
    fTabWidthDragged = true;
    if (sidebarCollapsed()) {
        if (position > kCollapseTabWidth && fNarrow < 2) {
            // Wider than the threshold: expanded, following the pointer.
            fExpandedTabWidth = std::clamp(position, kMinimumTabWidth, kMaximumTabWidth);
            browser().setVerticalTabsCollapsed(false);
        } else
            set(kCollapsedTabWidth);
        return;
    }
    if (position < kCollapseTabWidth) {
        browser().setVerticalTabsCollapsed(true);
        return;
    }
    fExpandedTabWidth = std::clamp(position, kMinimumTabWidth, kMaximumTabWidth);
    set(fExpandedTabWidth);
}

void BrowserWindow::tabPaneDragEnded()
{
    if (!fTabWidthDragged)
        return;
    fTabWidthDragged = false;
    // The expanded width is remembered when the drag ends.
    if (!sidebarCollapsed())
        browser().setVerticalTabsWidth(fExpandedTabWidth);
}

void BrowserWindow::fillAllTabsMenu()
{
    // List All Tabs: every tab of the window, the selected one marked
    // (win.show-tab's state).
    auto* menu = g_menu_new();
    auto* pinned = g_menu_new();
    auto* others = g_menu_new();
    for (const auto& tab : fModel->listedTabs(false)) {
        g_autofree char* label = g_utf8_substring(tab.title.c_str(), 0, 60);
        AppendItem(tab.pinned ? pinned : others, label, "win.show-tab", std::to_string(tab.id));
    }
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(pinned));
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(others));
    g_object_unref(pinned);
    g_object_unref(others);
    if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "show-tab")) {
        const Tab* selected = selectedTab();
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_string(selected ? std::to_string(selected->id()).c_str() : ""));
    }
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(fAllTabsButton), G_MENU_MODEL(menu));
    g_object_unref(menu);
}

void BrowserWindow::updateTabLayout()
{
    if (!fTabSidebar)
        return;
    const bool shown = fModel && fModel->type() != "popup" && fModel->webApp().empty() && !fFullscreenPage;
    const bool vertical = browser().profile().verticalTabs;
    const bool collapsed = sidebarCollapsed();
    if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "vertical-tabs"))
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(vertical));
    if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "collapse-tabs")) {
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), vertical && fNarrow < 2);
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(collapsed));
    }
    const bool right = browser().sidebarOnRight();
    if (const auto side = right ? GTK_TEXT_DIR_RTL : GTK_TEXT_DIR_LTR; fTabPanes && gtk_widget_get_direction(fTabPanes) != side) {
        closeTabCard(true);
        closeGroupPanel();
        gtk_widget_set_direction(fTabPanes, side);
    }
    if (fAddressAside)
        gtk_widget_set_halign(fSuggestions, right == (gtk_widget_get_default_direction() == GTK_TEXT_DIR_RTL) ? GTK_ALIGN_START : GTK_ALIGN_END);
    gtk_button_set_icon_name(GTK_BUTTON(fCollapseTabs), right == (gtk_widget_get_default_direction() == GTK_TEXT_DIR_RTL)
            ? "sidebar-show-symbolic" : "sidebar-show-right-symbolic"); // (right-to-left turns them around)
    if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "sidebar-place")) {
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), vertical);
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_string(right ? "right" : "left"));
    }
    // A window too narrow for the expanded sidebar has nothing to expand.
    gtk_widget_set_visible(fCollapseTabs, fNarrow < 2);
    const char* description = collapsed ? "Expand Sidebar" : "Collapse Sidebar";
    gtk_accessible_update_property(GTK_ACCESSIBLE(fCollapseTabs), GTK_ACCESSIBLE_PROPERTY_LABEL, description, -1);
    gtk_widget_set_tooltip_text(fCollapseTabs, description);
    placeAddress();
    // Collapsed: the header's icons stacked, one column of tiles, icons only.
    if (collapsed)
        gtk_widget_add_css_class(fTabColumn, "collapsed");
    else
        gtk_widget_remove_css_class(fTabColumn, "collapsed");
    gtk_orientable_set_orientation(GTK_ORIENTABLE(fTabHeader), collapsed ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_visible(fTabHeaderSpace, !collapsed);
    gtk_widget_set_halign(fCollapseTabs, collapsed ? GTK_ALIGN_CENTER : GTK_ALIGN_FILL);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fPinnedGrid), collapsed ? 1 : 12);
    if (!fTabWidthDragged && !collapsed) {
        // Expanding restores the width last dragged (in any window).
        if (const int width = browser().profile().verticalTabsWidth)
            fExpandedTabWidth = std::clamp(width, kMinimumTabWidth, kMaximumTabWidth);
    }
    fSettingTabWidth = true;
    gtk_paned_set_position(GTK_PANED(fTabPanes), collapsed ? kCollapsedTabWidth : fExpandedTabWidth);
    fSettingTabWidth = false;
    gtk_orientable_set_orientation(GTK_ORIENTABLE(fTabActions),
        vertical && collapsed ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);
    // The strip has the window's buttons; without it, the toolbar has them.
    gtk_widget_set_visible(fTitleBar, shown && !vertical);
    gtk_widget_set_visible(fToolbar, !fAddressAside);
    adw_header_bar_set_show_start_title_buttons(ADW_HEADER_BAR(fToolbar), !shown || vertical);
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(fToolbar), !shown || vertical);
    gtk_widget_set_visible(fTabSidebar, shown && vertical && fModel->chromeShown().side);
    refocusAddress();
    if (std::exchange(fPinsNarrow, collapsed) != collapsed && vertical && fTabSelection)
        pinsChanged();
    if (vertical != !!fTabSelection) {
        if (vertical) {
            // The view's pages: the pinned ones as the grid's tiles, the
            // others as the list's rows.
            bindPinnedTiles();
            auto* pages = adw_tab_view_get_pages(ADW_TAB_VIEW(fTabView));
            auto* unpinned = gtk_filter_list_model_new(G_LIST_MODEL(pages), GTK_FILTER(g_object_ref(fUnpinnedFilter)));
            auto* selection = gtk_single_selection_new(sidebarModel(G_LIST_MODEL(unpinned)));
            gtk_single_selection_set_autoselect(selection, FALSE);
            gtk_single_selection_set_can_unselect(selection, TRUE);
            fTabSelection = GTK_SELECTION_MODEL(selection);
            g_signal_connect(selection, "notify::selected-item", G_CALLBACK(+[](GtkSingleSelection* selection, GParamSpec*, BrowserWindow* self) {
                if (self->fSyncingTabSelection)
                    return;
                auto* item = gtk_single_selection_get_selected_item(selection);
                if (self->selectPin(item))
                    return;
                auto* page = ADW_TAB_PAGE(item);
                if (page && page != adw_tab_view_get_selected_page(ADW_TAB_VIEW(self->fTabView)))
                    adw_tab_view_set_selected_page(ADW_TAB_VIEW(self->fTabView), page);
                else if (!page)
                    self->syncTabSelection();
            }), this);
            g_signal_connect_after(selection, "items-changed", G_CALLBACK(+[](GListModel*, guint, guint, guint, BrowserWindow* self) {
                self->fTabListTries = 0;
                self->followTabListSoon();
                self->syncTabSelection();
                self->updateSidebarRowsSoon();
            }), this);
            g_object_set_data_full(G_OBJECT(fWindow), "summit-tab-selection", fTabSelection, g_object_unref);
            syncTabSelection();
            gtk_list_view_set_model(GTK_LIST_VIEW(fTabList), fTabSelection);
            followTabListSoon();
            pinsChanged();
        } else {
            closeGroupPanel();
            fSidebarRows.clear();
            fPinTiles.clear();
            gtk_list_view_set_model(GTK_LIST_VIEW(fTabList), nullptr);
            gtk_flow_box_bind_model(GTK_FLOW_BOX(fPinnedGrid), nullptr, nullptr, nullptr, nullptr);
            fTabSelection = nullptr;
            g_object_set_data(G_OBJECT(fWindow), "summit-tab-selection", nullptr);
        }
        g_object_ref(fTabActions);
        if (vertical) {
            adw_tab_bar_set_end_action_widget(ADW_TAB_BAR(fTabBar), nullptr);
            gtk_box_insert_child_after(GTK_BOX(fTabHeader), fTabActions, fTabHeaderSpace);
        } else {
            gtk_box_remove(GTK_BOX(fTabHeader), fTabActions);
            adw_tab_bar_set_end_action_widget(ADW_TAB_BAR(fTabBar), fTabActions);
        }
        g_object_unref(fTabActions);
    }
    // A newly visible list receives its viewport after the model is attached.
    // Scrolling before allocation can leave the first row at the top instead.
    if (vertical && shown && !g_object_get_data(G_OBJECT(fTabList), "summit-reveal")) {
        g_object_set_data(G_OBJECT(fTabList), "summit-reveal", GINT_TO_POINTER(1));
        gtk_widget_add_tick_callback(fTabList, +[](GtkWidget* list, GdkFrameClock*, gpointer data) -> gboolean {
            if (!gtk_widget_get_height(list))
                return G_SOURCE_CONTINUE;
            g_object_set_data(G_OBJECT(list), "summit-reveal", nullptr);
            static_cast<BrowserWindow*>(data)->revealSelectedTab();
            return G_SOURCE_REMOVE;
        }, this, nullptr);
    }
    // The groups' headers and indents (#736), or their names in the titles.
    if (fModel && !(fModel->groups().empty() && fModel->pinFolders().empty()))
        tabGroupsChanged();
    // Cards in the expanded sidebar, else the toolbar's button (#646).
    mediaCardsChanged();
    // The marks of the spaces: all, or the window's when collapsed (#685).
    if (shown)
        fillSpaceFoot();
    // Live folders, and what is due now that they show (#737).
    liveFoldersChanged();
    browser().liveFoldersShown();
}

void BrowserWindow::windowChromeChanged()
{
    updateSmallWindow();
    updateTabLayout();
    extensionActionsChanged();
    updateToolbar();
    // Vertical tabs take the bookmarks bar's items into their sidebar.
    updateBookmarksBar();
}

void BrowserWindow::reportWindowState()
{
    if (!fModel)
        return;
    auto* window = GTK_WINDOW(fWindow);
    std::string state = "normal";
    GdkSurface* surface = gtk_native_get_surface(GTK_NATIVE(fWindow));
    if (gtk_window_is_fullscreen(window))
        state = "fullscreen";
    else if (surface && GDK_IS_TOPLEVEL(surface) && (gdk_toplevel_get_state(GDK_TOPLEVEL(surface)) & GDK_TOPLEVEL_STATE_MINIMIZED))
        state = "minimized";
    else if (gtk_window_is_maximized(window))
        state = "maximized";
    fModel->setState(state);
    // Out of view (#619): suspended by the compositor (as it decides: covered,
    // minimised, another workspace) or minimised.
    browser().setWindowCovered(*fModel, summit_web_view_widget_window_hidden_from_view(window));
}

void BrowserWindow::setPagesOccluded(bool occluded)
{
    summit_web_view_widget_set_window_occluded(GTK_WINDOW(fWindow), occluded);
}

void BrowserWindow::requestClose()
{
    // Not the person's doing, or already asked (#729).
    if (fModel)
        fModel->closeWithoutAsking();
    // A tab removal can request this from inside a GTK signal.
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
        // An open question would take the close for itself, and a window
        // without tabs would stay.
        while (auto* dialog = adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(data))) {
            adw_dialog_force_close(dialog);
            if (adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(data)) == dialog)
                break;
        }
        gtk_window_close(GTK_WINDOW(data));
        return G_SOURCE_REMOVE;
    }, g_object_ref(fWindow), g_object_unref);
}

void BrowserWindow::fullscreenChanged(Tab&, bool fullscreen)
{
    fFullscreenPage = fullscreen;
    gtk_widget_set_visible(fSidebarBox, !fullscreen && fSidebarView);
    chromeChanged(); // the bars and the tabs hide too
    if (fullscreen)
        gtk_window_fullscreen(GTK_WINDOW(fWindow));
    else
        gtk_window_unfullscreen(GTK_WINDOW(fWindow));
}

// ---------------------------------------------------------------- the page's questions

void BrowserWindow::showPermissionPrompt(PermissionPrompt& prompt)
{
    auto* dialog = adw_alert_dialog_new(PermissionQuestion(prompt).c_str(), prompt.detail.empty() ? nullptr : prompt.detail.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "deny", "_Don't Allow", "allow", "_Allow", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "allow", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "allow");
    // Esc and closing are no answer (#1278).
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "not-now");
    GtkWidget* remember = nullptr;
    if (prompt.rememberable) {
        // Unticked (#485): one click must not grant a site a device for ever.
        remember = gtk_check_button_new_with_label(prompt.question.empty() ? "Remember for this site" : "Remember for these sites");
        gtk_check_button_set_active(GTK_CHECK_BUTTON(remember), FALSE);
        gtk_widget_set_halign(remember, GTK_ALIGN_CENTER);
        adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), remember);
    }
    using Answer = std::function<void(PermissionAnswer, bool)>;
    auto answer = new Answer(prompt.answer);
    g_object_set_data(G_OBJECT(dialog), "summit-remember", remember);
    g_object_set_data_full(G_OBJECT(dialog), "summit-answer", answer, [](gpointer data) { delete static_cast<Answer*>(data); });
    g_object_set_data(G_OBJECT(dialog), "summit-prompt", &prompt);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        auto* remember = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-remember"));
        auto* answer = static_cast<Answer*>(g_object_get_data(G_OBJECT(dialog), "summit-answer"));
        if (self->fPrompt == g_object_get_data(G_OBJECT(dialog), "summit-prompt"))
            self->fPrompt = nullptr;
        if (answer && *answer)
            (*answer)(!g_strcmp0(response, "allow") ? PermissionAnswer::Allow
                    : !g_strcmp0(response, "deny") ? PermissionAnswer::DontAllow
                                                   : PermissionAnswer::NotNow,
                remember && gtk_check_button_get_active(GTK_CHECK_BUTTON(remember)));
    }), this);
    fPrompt = &prompt;
    g_object_set_data(G_OBJECT(fWindow), "summit-prompt-dialog", dialog);
    // A click, Enter or Esc meant for the page answers nothing.
    for (const char* response : { "allow", "deny" })
        adw_alert_dialog_set_response_enabled(ADW_ALERT_DIALOG(dialog), response, FALSE);
    adw_dialog_set_can_close(ADW_DIALOG(dialog), FALSE);
    if (remember)
        gtk_widget_set_sensitive(remember, FALSE);
    g_timeout_add_full(G_PRIORITY_DEFAULT, summit::desktop::kPromptSettles, [](gpointer dialog) -> gboolean {
        if (!gtk_widget_get_root(GTK_WIDGET(dialog)))
            return G_SOURCE_REMOVE; // hidden meanwhile, with all that is in it
        for (const char* response : { "allow", "deny" })
            adw_alert_dialog_set_response_enabled(ADW_ALERT_DIALOG(dialog), response, TRUE);
        adw_dialog_set_can_close(ADW_DIALOG(dialog), TRUE);
        if (auto* remember = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-remember")))
            gtk_widget_set_sensitive(remember, TRUE);
        // Allow could not take the focus before: Enter answers from here on.
        if (auto* allow = adw_dialog_get_default_widget(ADW_DIALOG(dialog)))
            gtk_widget_grab_focus(allow);
        return G_SOURCE_REMOVE;
    }, g_object_ref(dialog), g_object_unref);
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

// Asked after a sign-in (#487); never in private windows (Passwords).
void BrowserWindow::offerToSavePassword(const summit::desktop::PasswordSaveOffer& offer)
{
    const std::string heading = (offer.update ? "Update the password for " : "Save the password for ") + offer.site + "?";
    const std::string body = (offer.user.empty() ? std::string() : "Account: " + offer.user + "\n")
        + "Summit keeps it in your keyring, encrypted, and fills it when you choose the key in the address field.";
    auto* dialog = adw_alert_dialog_new(heading.c_str(), body.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "never", "N_ever for This Site", "not-now", "_Not Now", "save",
        offer.update ? "_Update" : "_Save", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "not-now");
    using Answer = std::function<void(summit::desktop::PasswordAnswer)>;
    auto* callback = new Answer(offer.answer);
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        auto& answer = *static_cast<Answer*>(data);
        if (answer) {
            auto once = std::move(answer);
            answer = nullptr;
            once(!g_strcmp0(response, "save") ? summit::desktop::PasswordAnswer::Save
                    : !g_strcmp0(response, "never") ? summit::desktop::PasswordAnswer::Never
                                                    : summit::desktop::PasswordAnswer::NotNow);
        }
    }), callback, [](gpointer data, GClosure*) { delete static_cast<Answer*>(data); }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

// The VPN button (#333), as air/OS's: its icon says whether pages' traffic
// goes through a VPN; its menu connects, disconnects, opens Proton's app or
// offers it. Hidden while this computer has no Proton VPN.
GtkWidget* BrowserWindow::buildVpnButton()
{
    fVpn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fVpn), "network-vpn-disconnected-symbolic");
    gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(fVpn), [](GtkMenuButton* button, gpointer data) {
        auto* self = static_cast<BrowserWindow*>(data);
        gtk_menu_button_set_popover(button, self->buildVpnMenu());
    }, this, nullptr);
    vpnChanged(browser().vpn().state());
    return fVpn;
}

void BrowserWindow::vpnChanged(const summit::desktop::VpnState& state)
{
    if (!fVpn)
        return;
    gtk_widget_set_visible(fVpn, browser().profile().showVpnButton && state.hasProton());
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fVpn), state.up() ? "network-vpn-symbolic"
            : state.busy() ? "network-vpn-acquiring-symbolic" : "network-vpn-disconnected-symbolic");
    gtk_widget_set_tooltip_text(fVpn, summit::desktop::VpnSummary(state).c_str());
    if (state.up())
        gtk_widget_add_css_class(fVpn, "accent");
    else
        gtk_widget_remove_css_class(fVpn, "accent");
}

GtkWidget* BrowserWindow::buildVpnMenu()
{
    using summit::desktop::Vpn;
    const auto state = browser().vpn().state();
    auto* popover = gtk_popover_new();
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_widget_set_size_request(box, 260, -1);
    auto note = [&](const std::string& text, const char* style = nullptr) {
        auto* label = gtk_label_new(text.c_str());
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 36);
        gtk_widget_set_margin_start(label, 10);
        gtk_widget_set_margin_end(label, 10);
        gtk_widget_set_margin_top(label, 4);
        gtk_widget_set_margin_bottom(label, 4);
        if (style)
            gtk_widget_add_css_class(label, style);
        gtk_box_append(GTK_BOX(box), label);
    };
    auto item = [&](const char* text, std::function<void()> action) {
        auto* button = gtk_button_new_with_label(text);
        gtk_widget_add_css_class(button, "flat");
        if (auto* label = gtk_button_get_child(GTK_BUTTON(button)); GTK_IS_LABEL(label))
            gtk_label_set_xalign(GTK_LABEL(label), 0);
        auto* callback = new std::function<void()>(std::move(action));
        g_object_set_data(G_OBJECT(button), "summit-popover", popover);
        g_signal_connect_data(button, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
            gtk_popover_popdown(GTK_POPOVER(g_object_get_data(G_OBJECT(button), "summit-popover")));
            (*static_cast<std::function<void()>*>(data))();
        }), callback, [](gpointer data, GClosure*) { delete static_cast<std::function<void()>*>(data); }, GConnectFlags(0));
        gtk_box_append(GTK_BOX(box), button);
    };
    auto separator = [&] { gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL)); };
    note(summit::desktop::VpnSummary(state), "heading");
    if (state.up() && !state.address.empty())
        note("Address: " + state.address, "dim-label");
    separator();
    if (state.up() || state.busy())
        item("Disconnect", [] { browser().vpn().disconnect(); });
    else if (state.installed || !state.saved.empty())
        item("Connect", [] { browser().vpn().connect(); });
    if (state.installed) {
        item("Open Proton VPN", [] { browser().vpn().showApp(); });
        if (state.up())
            note("All of this computer's traffic goes through the VPN.", "dim-label");
    } else {
        item("Get the Proton VPN App…", [this] { fModel->newTab(Vpn::kDownloadPage); });
        item("Get the Proton VPN Extension…", [this] { fModel->newTab(Vpn::kExtensionPage); });
    }
    separator();
    item("Hide VPN Button", [] {
        // Hidden in every window; Preferences › General shows it again.
        browser().profile().showVpnButton = false;
        browser().saveSoon();
        browser().vpnSettingsChanged();
    });
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    return popover;
}

// The passkey prompt (#111), as air/OS's PasskeyPrompt: one at a time, over
// the page. A security key's next question replaces it.
void BrowserWindow::showPasskeyPrompt(const summit::desktop::PasskeyPromptFields& fields)
{
    using Kind = summit::desktop::PasskeyPromptFields::Kind;
    if (fPasskeyDialog) {
        g_object_set_data(G_OBJECT(fPasskeyDialog), "summit-passkey-replaced", GINT_TO_POINTER(1));
        adw_dialog_force_close(ADW_DIALOG(fPasskeyDialog));
        fPasskeyDialog = nullptr;
        fPasskeyNote = nullptr;
    }
    fPasskeyFields = fields;
    auto* dialog = adw_alert_dialog_new(fields.heading.c_str(), nullptr);
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    if (fields.fingerprint) {
        // A finger confirms: the glyph above what to do.
        auto* glyph = gtk_image_new_from_icon_name("auth-fingerprint-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(glyph), 48);
        gtk_accessible_update_property(GTK_ACCESSIBLE(glyph), GTK_ACCESSIBLE_PROPERTY_LABEL, "Fingerprint reader", -1);
        gtk_box_append(GTK_BOX(box), glyph);
    }
    for (const auto& line : fields.lines) {
        auto* label = gtk_label_new(line.c_str());
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 48);
        gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
        gtk_box_append(GTK_BOX(box), label);
    }
    GtkWidget* glyph = fields.fingerprint ? gtk_widget_get_first_child(box) : nullptr;
    GtkWidget* accounts = nullptr;
    if (fields.accounts.size() > 1) {
        std::vector<const char*> names;
        for (const auto& account : fields.accounts)
            names.push_back(account.c_str());
        names.push_back(nullptr);
        auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_halign(row, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(row), gtk_label_new("Account:"));
        accounts = gtk_drop_down_new_from_strings(names.data());
        gtk_box_append(GTK_BOX(row), accounts);
        gtk_box_append(GTK_BOX(box), row);
    }
    GtkWidget* pin = nullptr;
    GtkWidget* again = nullptr;
    if (fields.pinFields > 0) {
        pin = gtk_password_entry_new();
        g_object_set(pin, "activates-default", TRUE, nullptr);
        gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(pin), TRUE);
        gtk_accessible_update_property(GTK_ACCESSIBLE(pin), GTK_ACCESSIBLE_PROPERTY_LABEL, "PIN", -1);
        gtk_box_append(GTK_BOX(box), pin);
        if (fields.pinFields > 1) {
            auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_box_append(GTK_BOX(row), gtk_label_new("Again:"));
            again = gtk_password_entry_new();
            NameField(again, "PIN again");
            g_object_set(again, "activates-default", TRUE, nullptr);
            gtk_widget_set_hexpand(again, TRUE);
            gtk_box_append(GTK_BOX(row), again);
            gtk_box_append(GTK_BOX(box), row);
        }
    }
    if (!fields.problem.empty()) {
        auto* problem = gtk_label_new(fields.problem.c_str());
        gtk_label_set_wrap(GTK_LABEL(problem), TRUE);
        gtk_widget_add_css_class(problem, "error");
        gtk_box_append(GTK_BOX(box), problem);
    }
    fPasskeyNote = gtk_label_new(fields.note.c_str());
    gtk_label_set_wrap(GTK_LABEL(fPasskeyNote), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(fPasskeyNote), 48);
    gtk_widget_add_css_class(fPasskeyNote, "dim-label");
    gtk_widget_set_visible(fPasskeyNote, !fields.note.empty());
    gtk_box_append(GTK_BOX(box), fPasskeyNote);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    if (!fields.cancel.empty())
        adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "cancel", fields.cancel.c_str());
    if (!fields.confirm.empty()) {
        adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "confirm", fields.confirm.c_str());
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "confirm", ADW_RESPONSE_SUGGESTED);
        adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "confirm");
    }
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), fields.cancel.empty() ? "confirm" : "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-passkey-accounts", accounts);
    g_object_set_data(G_OBJECT(dialog), "summit-passkey-pin", pin);
    g_object_set_data(G_OBJECT(dialog), "summit-passkey-again", again);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (g_object_get_data(G_OBJECT(dialog), "summit-passkey-replaced"))
            return;
        if (self->fPasskeyDialog == GTK_WIDGET(dialog)) {
            self->fPasskeyDialog = nullptr;
            self->fPasskeyNote = nullptr;
        }
        g_object_set_data(G_OBJECT(dialog), "summit-passkey-replaced", GINT_TO_POINTER(1));
        auto fields = self->fPasskeyFields;
        auto& passkeys = browser().passkeys();
        const bool confirmed = !g_strcmp0(response, "confirm");
        // OK of a prompt that only tells: the request ends as declined.
        if (!confirmed || fields.kind == Kind::AlreadySaved || fields.kind == Kind::NoPasskey) {
            passkeys.decline(fields.identifier);
            return;
        }
        auto* accounts = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-passkey-accounts"));
        const int account = accounts ? static_cast<int>(gtk_drop_down_get_selected(GTK_DROP_DOWN(accounts))) : 0;
        if (fields.kind == Kind::SecurityKeyPin || fields.kind == Kind::SecurityKeyNewPin) {
            auto* pin = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-passkey-pin"));
            auto* again = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-passkey-again"));
            const std::string first = pin ? gtk_editable_get_text(GTK_EDITABLE(pin)) : "";
            const std::string second = again ? gtk_editable_get_text(GTK_EDITABLE(again)) : "";
            const std::string problem = passkeys.answerPin(fields.identifier, first, second);
            if (!problem.empty()) {
                fields.problem = problem;
                self->showPasskeyPrompt(fields);
            }
            return;
        }
        if (fields.kind == Kind::SecurityKeyAccount) {
            passkeys.chooseKeyAccount(fields.identifier, account);
            return;
        }
        passkeys.confirm(fields.identifier, account);
    }), this);
    fPasskeyDialog = GTK_WIDGET(dialog);
    if (pin)
        adw_dialog_set_focus(ADW_DIALOG(dialog), pin);
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
    if (!pin && glyph && fields.confirm.empty()) {
        // While the reader waits, Return must not reach Cancel.
        gtk_widget_set_focusable(glyph, TRUE);
        gtk_widget_grab_focus(glyph);
    }
}

void BrowserWindow::passkeyNoteChanged(uint64_t identifier, const std::string& note)
{
    if (!fPasskeyDialog || fPasskeyFields.identifier != identifier || !fPasskeyNote)
        return;
    fPasskeyFields.note = note;
    gtk_label_set_text(GTK_LABEL(fPasskeyNote), note.c_str());
    gtk_widget_set_visible(fPasskeyNote, !note.empty());
}

int BrowserWindow::passkeyPromptAccount(uint64_t identifier)
{
    if (!fPasskeyDialog || fPasskeyFields.identifier != identifier)
        return 0;
    auto* accounts = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(fPasskeyDialog), "summit-passkey-accounts"));
    return accounts ? static_cast<int>(gtk_drop_down_get_selected(GTK_DROP_DOWN(accounts))) : 0;
}

void BrowserWindow::closePasskeyPrompt(uint64_t identifier)
{
    if (!fPasskeyDialog || fPasskeyFields.identifier != identifier)
        return;
    g_object_set_data(G_OBJECT(fPasskeyDialog), "summit-passkey-replaced", GINT_TO_POINTER(1));
    adw_dialog_force_close(ADW_DIALOG(fPasskeyDialog));
    fPasskeyDialog = nullptr;
    fPasskeyNote = nullptr;
}

void BrowserWindow::showAutoFill(const summit::desktop::AutoFillList& list)
{
    Tab* tab = selectedTab();
    GtkWidget* container = tab ? tabContainer(*tab) : nullptr;
    if (!container)
        return;
    // A tile's page is in the tile area (#336), at its frame.
    int offsetX = 0, offsetY = 0;
    if (fModel->shownTiling()) {
        container = fTileArea;
        for (const auto& [id, frame] : summit::gnome::TileFrames(SUMMIT_TILE_AREA(fTileArea))) {
            if (static_cast<uint64_t>(id) == tab->id()) {
                offsetX = static_cast<int>(frame.left);
                offsetY = static_cast<int>(frame.top);
            }
        }
    }
    if (fAutoFill && gtk_widget_get_parent(fAutoFill) != container)
        hideAutoFill();
    if (!fAutoFill) {
        // Not modal and never focused: typing goes on in the page, which
        // filters the list.
        fAutoFill = gtk_popover_new();
        gtk_popover_set_autohide(GTK_POPOVER(fAutoFill), FALSE);
        gtk_popover_set_has_arrow(GTK_POPOVER(fAutoFill), FALSE);
        gtk_popover_set_position(GTK_POPOVER(fAutoFill), GTK_POS_BOTTOM);
        gtk_widget_set_focusable(fAutoFill, FALSE);
        gtk_widget_set_halign(fAutoFill, GTK_ALIGN_START);
        fAutoFillRows = gtk_list_box_new();
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(fAutoFillRows), GTK_SELECTION_SINGLE);
        gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(fAutoFillRows), TRUE);
        gtk_widget_set_focusable(fAutoFillRows, FALSE);
        gtk_widget_add_css_class(fAutoFillRows, "navigation-sidebar");
        g_signal_connect(fAutoFillRows, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, BrowserWindow* self) {
            const uint64_t serial = self->fAutoFillSerial;
            const size_t index = gtk_list_box_row_get_index(row);
            browser().autoFill().choose(serial, index);
        }), this);
        auto* scroller = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), 280);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), fAutoFillRows);
        gtk_popover_set_child(GTK_POPOVER(fAutoFill), scroller);
        gtk_widget_set_parent(fAutoFill, container);
    }
    fAutoFillSerial = list.serial;
    while (auto* child = gtk_widget_get_first_child(fAutoFillRows))
        gtk_list_box_remove(GTK_LIST_BOX(fAutoFillRows), child);
    for (const auto& row : list.rows) {
        auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_margin_top(box, 4);
        gtk_widget_set_margin_bottom(box, 4);
        auto* label = gtk_label_new(row.label.c_str());
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 48);
        gtk_box_append(GTK_BOX(box), label);
        if (!row.detail.empty()) {
            auto* detail = gtk_label_new(row.detail.c_str());
            gtk_label_set_xalign(GTK_LABEL(detail), 0);
            gtk_label_set_ellipsize(GTK_LABEL(detail), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(detail), 48);
            gtk_widget_add_css_class(detail, "dim-label");
            gtk_widget_add_css_class(detail, "caption");
            gtk_box_append(GTK_BOX(box), detail);
        }
        auto* item = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item), box);
        gtk_widget_set_focusable(item, FALSE);
        g_object_set_data_full(G_OBJECT(item), "summit-said", g_strdup((row.detail.empty() ? row.label : row.label + ", " + row.detail).c_str()), g_free);
        gtk_list_box_append(GTK_LIST_BOX(fAutoFillRows), item);
    }
    gtk_widget_set_size_request(fAutoFill, std::max(220, static_cast<int>(list.right - list.left)), -1);
    const GdkRectangle field { static_cast<int>(list.left) + offsetX, static_cast<int>(list.top) + offsetY, std::max(1, static_cast<int>(list.right - list.left)),
        std::max(1, static_cast<int>(list.bottom - list.top)) };
    gtk_popover_set_pointing_to(GTK_POPOVER(fAutoFill), &field);
    gtk_popover_popup(GTK_POPOVER(fAutoFill));
}

void BrowserWindow::hideAutoFill()
{
    if (!fAutoFill)
        return;
    gtk_popover_popdown(GTK_POPOVER(fAutoFill));
    gtk_widget_unparent(fAutoFill);
    fAutoFill = nullptr;
    fAutoFillRows = nullptr;
}

bool BrowserWindow::autoFillKey(guint keyval)
{
    if (!fAutoFill || !gtk_widget_get_visible(fAutoFill))
        return false;
    auto* selected = gtk_list_box_get_selected_row(GTK_LIST_BOX(fAutoFillRows));
    const int index = selected ? gtk_list_box_row_get_index(selected) : -1;
    switch (keyval) {
    case GDK_KEY_Down:
    case GDK_KEY_Up: {
        int count = 0;
        for (auto* child = gtk_widget_get_first_child(fAutoFillRows); child; child = gtk_widget_get_next_sibling(child))
            ++count;
        if (!count)
            return false;
        const int next = keyval == GDK_KEY_Down ? (index + 1) % count : (index <= 0 ? count - 1 : index - 1);
        auto* row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(fAutoFillRows), next);
        gtk_list_box_select_row(GTK_LIST_BOX(fAutoFillRows), row);
        // In view in a long list.
        if (auto* adjustment = gtk_list_box_get_adjustment(GTK_LIST_BOX(fAutoFillRows))) {
            graphene_rect_t bounds;
            if (gtk_widget_compute_bounds(GTK_WIDGET(row), fAutoFillRows, &bounds))
                gtk_adjustment_clamp_page(adjustment, bounds.origin.y, bounds.origin.y + bounds.size.height);
        }
        // The focus stays in the page's field.
        Announce(GTK_ACCESSIBLE(fWindow), static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-said")),
            GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
        return true;
    }
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
    case GDK_KEY_ISO_Enter:
        // Enter without a row chosen is the page's (it sends the form).
        if (index < 0)
            return false;
        browser().autoFill().choose(fAutoFillSerial, index);
        return true;
    case GDK_KEY_Escape:
        browser().autoFill().dismiss();
        return true;
    default:
        return false;
    }
}

void BrowserWindow::offerToSaveAddress(const summit::desktop::AddressSaveOffer& offer)
{
    const std::string explanation = offer.explanation.empty()
        ? "Summit fills it into forms when you choose it in the list under a field. Preferences › Passwords and AutoFill lists what is saved."
        : offer.explanation;
    auto* dialog = adw_alert_dialog_new(offer.heading.empty() ? "Save this address for AutoFill?" : offer.heading.c_str(),
        (offer.summary + (offer.summary.empty() ? "" : "\n\n") + explanation).c_str());
    const std::string save = "_" + (offer.save.empty() ? std::string("Save") : offer.save);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "not-now", "_Not Now", "save", save.c_str(), nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "not-now");
    auto* callback = new std::function<void(bool)>(offer.answer);
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        auto& answer = *static_cast<std::function<void(bool)>*>(data);
        if (answer) {
            auto once = std::move(answer);
            answer = nullptr;
            once(!g_strcmp0(response, "save"));
        }
    }), callback, [](gpointer data, GClosure*) { delete static_cast<std::function<void(bool)>*>(data); }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void BrowserWindow::confirmUser(const std::string& what, std::function<void(bool)> done)
{
    RunWhenAllowed(fWindow, what, std::move(done));
}

void BrowserWindow::permissionPromptCancelled(PermissionPrompt& prompt)
{
    if (fPrompt != &prompt)
        return;
    fPrompt = nullptr;
    if (auto* dialog = static_cast<AdwDialog*>(g_object_get_data(G_OBJECT(fWindow), "summit-prompt-dialog"))) {
        // The answer goes nowhere now.
        g_object_set_data(G_OBJECT(dialog), "summit-answer", nullptr);
        adw_dialog_force_close(dialog);
    }
}

bool BrowserWindow::showScriptDialog(Tab& tab, WebKitScriptDialog* scriptDialog)
{
    auto type = webkit_script_dialog_get_dialog_type(scriptDialog);
    std::string heading = summit::ShortAddress(tab.url());
    const char* message = webkit_script_dialog_get_message(scriptDialog);
    if (type == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM) {
        heading = "Leave this page?";
        message = "Changes you made may not be saved.";
    }
    auto* dialog = adw_alert_dialog_new(heading.c_str(), message);
    switch (type) {
    case WEBKIT_SCRIPT_DIALOG_ALERT:
        adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "ok", "_OK");
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "ok");
        break;
    case WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM:
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Stay", "ok", "_Leave", nullptr);
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "ok", ADW_RESPONSE_DESTRUCTIVE);
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
        break;
    default:
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "ok", "_OK", nullptr);
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "ok", ADW_RESPONSE_SUGGESTED);
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
        break;
    }
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "ok");
    if (type == WEBKIT_SCRIPT_DIALOG_PROMPT) {
        auto* entry = gtk_entry_new();
        gtk_editable_set_text(GTK_EDITABLE(entry), webkit_script_dialog_prompt_get_default_text(scriptDialog));
        NameField(entry, "Answer");
        gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
        adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), entry);
        g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    }
    g_object_set_data_full(G_OBJECT(dialog), "summit-script-dialog", webkit_script_dialog_ref(scriptDialog),
        reinterpret_cast<GDestroyNotify>(webkit_script_dialog_unref));
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, gpointer) {
        auto* scriptDialog = static_cast<WebKitScriptDialog*>(g_object_get_data(G_OBJECT(dialog), "summit-script-dialog"));
        bool ok = !g_strcmp0(response, "ok");
        auto type = webkit_script_dialog_get_dialog_type(scriptDialog);
        if (type == WEBKIT_SCRIPT_DIALOG_CONFIRM || type == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM)
            webkit_script_dialog_confirm_set_confirmed(scriptDialog, ok);
        else if (type == WEBKIT_SCRIPT_DIALOG_PROMPT && ok) {
            auto* entry = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-entry"));
            webkit_script_dialog_prompt_set_text(scriptDialog, gtk_editable_get_text(GTK_EDITABLE(entry)));
        }
        webkit_script_dialog_close(scriptDialog);
    }), nullptr);
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
    return true;
}

void BrowserWindow::askQuestion(const summit::UploadFolderQuestion& words, std::function<void(bool)> answer)
{
    auto* dialog = adw_alert_dialog_new(words.title.c_str(), words.text.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", words.cancel.c_str(), "confirm", words.confirm.c_str(), nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "confirm", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        (*static_cast<std::function<void(bool)>*>(data))(!g_strcmp0(response, "confirm"));
    }), new std::function<void(bool)>(std::move(answer)), [](gpointer data, GClosure*) {
        delete static_cast<std::function<void(bool)>*>(data);
    }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

std::function<void()> BrowserWindow::askToSendFormAgain(const summit::FormResendQuestion& words, std::function<void(bool)> answer)
{
    auto* dialog = adw_alert_dialog_new(words.title.c_str(), words.text.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", words.cancel.c_str(), "send", words.confirm.c_str(), nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "send", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        (*static_cast<std::function<void(bool)>*>(data))(!g_strcmp0(response, "send"));
    }), new std::function<void(bool)>(std::move(answer)), [](gpointer data, GClosure*) {
        delete static_cast<std::function<void(bool)>*>(data);
    }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
    return CloserOf(ADW_DIALOG(dialog));
}

bool BrowserWindow::showFileChooser(Tab& tab, WebKitFileChooserRequest* request)
{
    auto* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_modal(dialog, TRUE);
    if (const char* const* types = webkit_file_chooser_request_get_mime_types(request); types && *types) {
        auto* filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, "Accepted Files");
        for (size_t i = 0; types[i]; ++i) {
            if (types[i][0] == '.') {
                std::string pattern = std::string("*") + types[i];
                gtk_file_filter_add_pattern(filter, pattern.c_str());
            } else
                gtk_file_filter_add_mime_type(filter, types[i]);
        }
        auto* filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
        g_list_store_append(filters, filter);
        auto* all = gtk_file_filter_new();
        gtk_file_filter_set_name(all, "All Files");
        gtk_file_filter_add_pattern(all, "*");
        g_list_store_append(filters, all);
        gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
        gtk_file_dialog_set_default_filter(dialog, filter);
        g_object_unref(all);
        g_object_unref(filters);
        g_object_unref(filter);
    }
    g_object_ref(request);
    if (auto quiet = PrivateDialogs::For(tab.unrecorded()))
        g_object_set_data_full(G_OBJECT(dialog), "summit-private", new std::shared_ptr<PrivateDialogs>(quiet),
            [](gpointer data) { delete static_cast<std::shared_ptr<PrivateDialogs>*>(data); });
    static const auto chose = [](GObject* dialog, GFile* file) {
        if (auto* quiet = static_cast<std::shared_ptr<PrivateDialogs>*>(g_object_get_data(dialog, "summit-private")))
            (*quiet)->chose(file);
    };
    if (desktop::WantsFolder(request)) {
        gtk_file_dialog_set_filters(dialog, nullptr);
        g_object_set_data_full(G_OBJECT(dialog), "summit-tab", new uint64_t(tab.id()), [](gpointer data) { delete static_cast<uint64_t*>(data); });
        gtk_file_dialog_select_folder(dialog, GTK_WINDOW(fWindow), nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* request = WEBKIT_FILE_CHOOSER_REQUEST(data);
            g_autoptr(GFile) folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source), result, nullptr);
            g_autofree char* path = folder ? g_file_get_path(folder) : nullptr;
            chose(source, folder);
            if (path)
                desktop::GiveFolder(*static_cast<uint64_t*>(g_object_get_data(source, "summit-tab")), request, path);
            else
                webkit_file_chooser_request_cancel(request);
            g_object_unref(request);
        }, request);
    } else if (webkit_file_chooser_request_get_select_multiple(request)) {
        gtk_file_dialog_open_multiple(dialog, GTK_WINDOW(fWindow), nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* request = WEBKIT_FILE_CHOOSER_REQUEST(data);
            GListModel* files = gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source), result, nullptr);
            if (files) {
                GPtrArray* paths = g_ptr_array_new_with_free_func(g_free);
                for (guint i = 0; i < g_list_model_get_n_items(files); ++i) {
                    GFile* file = G_FILE(g_list_model_get_item(files, i));
                    chose(source, file);
                    if (char* path = g_file_get_path(file))
                        g_ptr_array_add(paths, path);
                    g_object_unref(file);
                }
                g_ptr_array_add(paths, nullptr);
                webkit_file_chooser_request_select_files(request, reinterpret_cast<const char* const*>(paths->pdata));
                g_ptr_array_unref(paths);
                g_object_unref(files);
            } else
                webkit_file_chooser_request_cancel(request);
            g_object_unref(request);
        }, request);
    } else {
        gtk_file_dialog_open(dialog, GTK_WINDOW(fWindow), nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* request = WEBKIT_FILE_CHOOSER_REQUEST(data);
            GFile* file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, nullptr);
            char* path = file ? g_file_get_path(file) : nullptr;
            chose(source, file);
            if (path) {
                const char* paths[] = { path, nullptr };
                webkit_file_chooser_request_select_files(request, paths);
            } else
                webkit_file_chooser_request_cancel(request);
            g_free(path);
            g_clear_object(&file);
            g_object_unref(request);
        }, request);
    }
    g_object_unref(dialog);
    return true;
}

bool BrowserWindow::showOptionMenu(Tab& tab, WebKitOptionMenu* menu, const WebKitRectangle& rectangle)
{
    auto* widget = webWidget(tab);
    if (!widget)
        return false;
    auto* popover = gtk_popover_new();
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroller), 420);
    auto* list = gtk_list_box_new();
    gtk_widget_add_css_class(list, "navigation-sidebar");
    GtkListBoxRow* selected = nullptr;
    for (guint i = 0; i < webkit_option_menu_get_n_items(menu); ++i) {
        auto* item = webkit_option_menu_get_item(menu, i);
        auto* label = gtk_label_new(webkit_option_menu_item_get_label(item));
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        auto* row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
        if (webkit_option_menu_item_is_group_label(item)) {
            gtk_widget_add_css_class(label, "heading");
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
            gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
        } else if (webkit_option_menu_item_is_group_child(item))
            gtk_widget_set_margin_start(label, 12);
        gtk_widget_set_sensitive(row, webkit_option_menu_item_is_enabled(item));
        g_object_set_data(G_OBJECT(row), "summit-index", GUINT_TO_POINTER(i));
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        if (webkit_option_menu_item_is_selected(item))
            selected = GTK_LIST_BOX_ROW(row);
    }
    if (selected)
        gtk_list_box_select_row(GTK_LIST_BOX(list), selected);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list);
    gtk_popover_set_child(GTK_POPOVER(popover), scroller);
    gtk_widget_set_size_request(popover, std::max(rectangle.width, 120), -1);
    gtk_widget_set_parent(popover, widget);
    GdkRectangle pointing { rectangle.x, rectangle.y, rectangle.width, rectangle.height };
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &pointing);
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_BOTTOM);
    g_object_set_data_full(G_OBJECT(popover), "summit-menu", g_object_ref(menu), g_object_unref);
    g_signal_connect(list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, GtkPopover* popover) {
        auto* menu = WEBKIT_OPTION_MENU(g_object_get_data(G_OBJECT(popover), "summit-menu"));
        webkit_option_menu_activate_item(menu, GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(row), "summit-index")));
        gtk_popover_popdown(popover);
    }), popover);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover* popover, gpointer) {
        auto* menu = WEBKIT_OPTION_MENU(g_object_get_data(G_OBJECT(popover), "summit-menu"));
        webkit_option_menu_close(menu);
        g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); g_object_unref(data); }, g_object_ref(popover)); // its parent may go first
    }), nullptr);
    // The page closed the menu (the element went away).
    g_signal_connect_object(menu, "close", G_CALLBACK(gtk_popover_popdown), popover, G_CONNECT_SWAPPED);
    gtk_popover_popup(GTK_POPOVER(popover));
    return true;
}

bool BrowserWindow::showContextMenu(ContextMenuInfo& info)
{
    auto* widget = webWidget(*info.tab);
    if (!widget)
        return false;
    auto* menu = g_menu_new();
    auto section = [&]() {
        auto* part = g_menu_new();
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
        g_object_unref(part);
        return part;
    };
    // The engine's items this menu has no match for: a misspelt word's, which
    // come first as in other browsers, and Inspect Element at the end. The
    // items themselves are kept: the engine empties its menu once the signal
    // has been handled (WebKitWebView.cpp), and an emptied menu's items could
    // not be chosen.
    auto* chosen = g_ptr_array_new_with_free_func(g_object_unref);
    g_object_set_data_full(G_OBJECT(fWindow), "summit-context-items", chosen, reinterpret_cast<GDestroyNotify>(g_ptr_array_unref));
    auto engineItems = [&](WebKitContextMenuAction wanted, const char* label, guint most, GMenu* part) {
        for (guint i = 0; info.menu && most && i < webkit_context_menu_get_n_items(info.menu); ++i) {
            auto* item = webkit_context_menu_get_item_at_position(info.menu, i);
            if (webkit_context_menu_item_get_stock_action(item) != wanted)
                continue;
            // A guess is its word (the item's title).
            const char* title = webkit_context_menu_item_get_title(item);
            GMenuItem* entry = g_menu_item_new(label ? label : title && *title ? title : "Spelling Suggestion", nullptr);
            g_menu_item_set_action_and_target_value(entry, "win.context-item", g_variant_new_int32(chosen->len));
            g_menu_append_item(part, entry);
            g_object_unref(entry);
            g_ptr_array_add(chosen, g_object_ref(item));
            --most;
        }
    };
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_SPELLING_GUESS, nullptr, 5, section());
    auto* spelling = section();
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_IGNORE_SPELLING, "Ignore Spelling", 1, spelling);
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_LEARN_SPELLING, "Add to Dictionary", 1, spelling);
    if (!info.linkUrl.empty()) {
        auto* part = section();
        AppendItem(part, "Open Link in New Tab", "win.open-new-tab", info.linkUrl);
        // A private window's links open in private windows.
        AppendItem(part, fModel->isTor() ? "Open Link in New Tor Window" : fModel->isPrivate() ? "Open Link in New Private Window" : "Open Link in New Window",
            "win.open-new-window", info.linkUrl);
        if (!fModel->isPrivate())
            AppendItem(part, "Open Link in New Private Window", "win.open-private-window", info.linkUrl);
        // The other places, one level down: windows, tiles, containers.
        auto* places = g_menu_new();
        auto placesSection = [places] {
            auto* group = g_menu_new();
            g_menu_append_section(places, nullptr, G_MENU_MODEL(group));
            g_object_unref(group);
            return group;
        };
        auto* windows = placesSection();
        if (!fModel->isTor() && fModel->webApp().empty())
            AppendItem(windows, "Small Window", "win.open-small-window", info.linkUrl);
        if (!fModel->isTor() && (g_str_has_prefix(info.linkUrl.c_str(), "http://") || g_str_has_prefix(info.linkUrl.c_str(), "https://")))
            AppendItem(windows, "New Tor Window", "win.open-tor-window", info.linkUrl);
        auto* tiles = placesSection();
        AppendItem(tiles, "Tiled Tab", "win.open-link-tiled", info.linkUrl);
        AppendItem(tiles, "Tiled Follower Tab", "win.open-link-follower", info.linkUrl);
        // Containers (#528): not offered in private and Tor windows, which have none.
        if (!fModel->isPrivate()) {
            auto* containers = placesSection();
            if (fModel->webApp().empty())
                AppendItem(containers, "New Temporary Container", "win.open-container-tab", "t " + info.linkUrl);
            for (const auto& container : browser().containers())
                AppendItem(containers, container.name.c_str(), "win.open-container-tab", std::to_string(container.id) + " " + info.linkUrl);
        }
        g_menu_append_submenu(part, "Open Link in", G_MENU_MODEL(places));
        g_object_unref(places);
        // Link preview (#645), for the selected tab's links.
        if (info.tab == selectedTab() && !fModel->preview() && !summit::WebActionURL(info.linkUrl).empty())
            AppendItem(part, "Preview Link", "win.preview-link", info.linkUrl);
        part = section();
        AppendItem(part, "Download Linked File", "win.download", info.linkUrl);
        AppendItem(part, "Save Linked File As…", "win.save-link-as", info.linkUrl);
        part = section();
        // As every copied address (#822), and the other one of the two where
        // they differ: with its tracking parameters, or without (#324).
        const auto copied = browser().copiedAddress(info.linkUrl, fModel->isPrivate());
        AppendItem(part, "Copy Link", "win.copy-text", copied);
        if (copied != info.linkUrl)
            AppendItem(part, "Copy Original Link", "win.copy-text", info.linkUrl);
        else if (auto clean = browser().protections().cleanForSharing(info.linkUrl); clean != info.linkUrl)
            AppendItem(part, "Copy Clean Link", "win.copy-text", clean);
        // As air/OS's: the link, titled with its text.
        auto linkItem = [&](const char* label, const char* action) {
            GMenuItem* entry = g_menu_item_new(label, nullptr);
            g_menu_item_set_action_and_target_value(entry, action, g_variant_new("(ss)", info.linkUrl.c_str(), info.linkText.c_str()));
            g_menu_append_item(part, entry);
            g_object_unref(entry);
        };
        if (summit::IsBookmarkableURL(info.linkUrl))
            linkItem("Bookmark Link", "win.bookmark-link");
        if (!fModel->isPrivate() && summit::IsReadingListURL(info.linkUrl))
            linkItem("Add Link to Reading List", "win.add-link-reading-list");
        if (!info.tab->unrecorded())
            appendSendToDevice(part, info.linkUrl, info.linkText);
    }
    if (!info.imageUrl.empty()) {
        auto* part = section();
        AppendItem(part, "Open Image in New Tab", "win.open-new-tab", info.imageUrl);
        AppendItem(part, "Save Image As…", "win.save-link-as", info.imageUrl);
        AppendItem(part, "Download Image", "win.download", info.imageUrl);
        // The picture itself, as the page has it: nothing is loaded again (#954).
        engineItems(WEBKIT_CONTEXT_MENU_ACTION_COPY_IMAGE_TO_CLIPBOARD, "Copy Image", 1, part);
        AppendItem(part, "Copy Image Address", "win.copy-text", info.imageUrl);
    }
    if (!info.mediaUrl.empty()) {
        auto* part = section();
        AppendItem(part, "Open Media in New Tab", "win.open-new-tab", info.mediaUrl);
        if (!g_str_has_prefix(info.mediaUrl.c_str(), "blob:"))
            AppendItem(part, "Save Media As…", "win.save-link-as", info.mediaUrl);
        AppendItem(part, "Copy Media Address", "win.copy-text", info.mediaUrl);
    }
    // The video under the pointer (players cover theirs), as air/OS's.
    if (!info.pictureInPictureToken.empty() || (info.tab && Browser::shared().pictureInPicture().showing(*info.tab))) {
        auto* part = section();
        if (info.tab && Browser::shared().pictureInPicture().showing(*info.tab))
            AppendItem(part, "Exit Picture in Picture", "win.picture-in-picture", "exit");
        else
            AppendItem(part, "Picture in Picture", "win.picture-in-picture", info.pictureInPictureToken);
    }
    if (info.editable) {
        auto* part = section();
        AppendItem(part, "Undo", "win.editing", WEBKIT_EDITING_COMMAND_UNDO);
        AppendItem(part, "Redo", "win.editing", WEBKIT_EDITING_COMMAND_REDO);
        part = section();
        AppendItem(part, "Cut", "win.editing", WEBKIT_EDITING_COMMAND_CUT);
        AppendItem(part, "Copy", "win.editing", WEBKIT_EDITING_COMMAND_COPY);
        AppendItem(part, "Paste", "win.editing", WEBKIT_EDITING_COMMAND_PASTE);
        AppendItem(part, "Force Paste", "win.force-paste");
        AppendItem(part, "Select All", "win.editing", WEBKIT_EDITING_COMMAND_SELECT_ALL);
    } else if (info.menu) {
        // Copy when there is a selection (the engine's menu has it then).
        for (guint i = 0; i < webkit_context_menu_get_n_items(info.menu); ++i) {
            auto* item = webkit_context_menu_get_item_at_position(info.menu, i);
            if (webkit_context_menu_item_get_stock_action(item) == WEBKIT_CONTEXT_MENU_ACTION_COPY) {
                auto* part = section();
                AppendItem(part, "Copy", "win.editing", WEBKIT_EDITING_COMMAND_COPY);
                break;
            }
        }
    }
    if (!info.selectedText.empty()) {
        // After Copy, as Safari's and air/OS's "Search with …".
        auto* part = section();
        // 30 characters, not bytes: a cut must not split one.
        g_autofree char* shortened = g_utf8_substring(info.selectedText.c_str(), 0, 30);
        std::string label = "Search for “" + std::string(shortened) + "”";
        AppendItem(part, label.c_str(), "win.search", info.selectedText);
        // On this computer, in the Translate window (#334), as air/OS's.
        AppendItem(part, "Translate Selection", "win.translate-selection", info.selectedText);
        g_menu_append(part, "Speak", "win.start-speaking");
        // A link that opens the page at this passage (#644).
        if (info.tab->url().starts_with("https://") || info.tab->url().starts_with("http://"))
            g_menu_append(part, "Copy Link with Highlight", "win.copy-highlight-link");
    }
    if (info.linkUrl.empty() && info.imageUrl.empty() && info.mediaUrl.empty() && !info.editable) {
        auto* part = section();
        g_menu_append(part, "Back", "win.back");
        g_menu_append(part, "Forward", "win.forward");
        if (info.tab->loading())
            g_menu_append(part, "Stop", "win.stop");
        else
            g_menu_append(part, "Reload", "win.reload");
        // Off the record (#345), as air/OS's page menu.
        if (info.tab->offTheRecord())
            g_menu_append(part, "End Off-the-Record Visit", "win.tab-end-otr");
        else if (browser().canGoOffTheRecord(*info.tab))
            g_menu_append(part, "Reload Off the Record", "win.tab-reload-otr");
        // The page itself, as air/OS's menu.
        auto* page = section();
        const std::string& url = info.tab->url();
        if (summit::IsBookmarkableURL(url))
            g_menu_append(page, browser().isBookmarked(url) ? "Remove Bookmark" : "Bookmark This Page", "win.bookmark");
        if (!fModel->isPrivate() && summit::IsReadingListURL(url))
            g_menu_append(page, "Add to Reading List", "win.add-reading-list");
        // Since Last Visit: the next visit shows what changed since now.
        if (browser().sinceLastVisit().canTrack(*info.tab))
            g_menu_append(page, browser().sinceLastVisit().tracked(*info.tab) ? "Stop Tracking Changes" : "Track Changes",
                browser().sinceLastVisit().tracked(*info.tab) ? "win.untrack-changes" : "win.track-changes");
        if (browser().pageWatches().canWatch(*info.tab) || browser().pageWatches().watched(*info.tab))
            g_menu_append(page, "Notify Me When This Page Changes…", "win.command-watch-page");
        const auto copied = browser().copiedAddress(url, fModel->isPrivate());
        if (!url.empty())
            AppendItem(page, "Copy Page Address", "win.copy-text", copied);
        if (copied != url)
            AppendItem(page, "Copy Original Address", "win.copy-text", url);
        else if (const auto clean = browser().protections().cleanForSharing(url); clean != url)
            AppendItem(page, "Copy Clean Link", "win.copy-text", clean);
        AppendItem(page, "Select All", "win.editing", WEBKIT_EDITING_COMMAND_SELECT_ALL);
        auto* more = section();
        g_menu_append(more, "Save Page As…", "win.save-page");
        g_menu_append(more, "Print…", "win.print");
        g_menu_append(more, "View Page Source", "win.view-source");
    }
    // Block Element… (#320): web pages.
    if (!info.editable && (g_str_has_prefix(info.tab->url().c_str(), "https://") || g_str_has_prefix(info.tab->url().c_str(), "http://"))) {
        char point[64];
        snprintf(point, sizeof(point), "%.1f,%.1f", info.x, info.y);
        AppendItem(section(), "Block Element…", "win.block-element", point);
    }
    engineItems(WEBKIT_CONTEXT_MENU_ACTION_INSPECT_ELEMENT, "Inspect Element", 1, section());
    if (!info.extensionMenus.empty())
        AppendExtensionMenus(section(), info.extensionMenus);
    double x, y;
    summit_web_view_widget_get_pointer(SUMMIT_WEB_VIEW_WIDGET(widget), &x, &y);
    auto* popover = showMenu(widget, G_MENU_MODEL(menu), x, y);
    g_object_unref(menu);
    // menus.onHidden, after the item chosen (if any) was performed.
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover*, gpointer) {
        g_idle_add_once([](gpointer) { browser().extensions().contextMenuClosed(); }, nullptr);
    }), nullptr);
    return true;
}

bool BrowserWindow::showShareMenu(std::shared_ptr<summit::desktop::ShareRequest> share)
{
    // As air/OS's share menu, at the pointer over the page.
    auto* tab = selectedTab();
    auto* widget = tab && tab->id() == share->tab ? webWidget(*tab) : nullptr;
    if (!widget)
        return false;
    auto* menu = g_menu_new();
    if (!share->url.empty())
        AppendItem(menu, "Copy Link", "win.share-choice", "link");
    if (!share->text.empty())
        AppendItem(menu, "Copy Text", "win.share-choice", "text");
    if (!share->url.empty() || !share->text.empty())
        AppendItem(menu, "E-mail…", "win.share-choice", "email");
    if (const size_t files = share->files.size())
        AppendItem(menu, files == 1 ? "Save File to Downloads" : ("Save " + std::to_string(files) + " Files to Downloads").c_str(), "win.share-choice", "files");
    if (!g_menu_model_get_n_items(G_MENU_MODEL(menu))) {
        g_object_unref(menu);
        return false;
    }
    if (fShare)
        browser().answerShare(*fShare, false);
    fShare = share;
    double x, y;
    summit_web_view_widget_get_pointer(SUMMIT_WEB_VIEW_WIDGET(widget), &x, &y);
    auto* popover = showMenu(widget, G_MENU_MODEL(menu), x, y);
    g_object_unref(menu);
    // Gone without a choice: the page's promise fails (after a choice's
    // action, which comes first).
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover*, BrowserWindow* self) {
        auto* pending = new std::shared_ptr<summit::desktop::ShareRequest>(self->fShare);
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::shared_ptr<summit::desktop::ShareRequest>> share(static_cast<std::shared_ptr<summit::desktop::ShareRequest>*>(data));
            if (*share)
                browser().answerShare(**share, false);
        }, pending);
    }), this);
    return true;
}

GtkWidget* BrowserWindow::showMenu(GtkWidget* parent, GMenuModel* model, double x, double y)
{
    auto* popover = gtk_popover_menu_new_from_model(model);
    gtk_widget_set_parent(popover, parent);
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    gtk_widget_set_halign(popover, GTK_ALIGN_START);
    GdkRectangle at { static_cast<int>(x), static_cast<int>(y), 1, 1 };
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &at);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkPopover* popover, gpointer) {
        g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); g_object_unref(data); }, g_object_ref(popover)); // its parent may go first
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(popover));
    return popover;
}

bool BrowserWindow::showColorChooser(Tab&, WebKitColorChooserRequest* request)
{
    auto* dialog = gtk_color_dialog_new();
    gtk_color_dialog_set_with_alpha(dialog, FALSE);
    WebKitColor color;
    webkit_color_chooser_request_get_color(request, &color);
    GdkRGBA initial = { static_cast<float>(color.red), static_cast<float>(color.green), static_cast<float>(color.blue), 1 };
    g_object_ref(request);
    gtk_color_dialog_choose_rgba(dialog, GTK_WINDOW(fWindow), &initial, nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
        auto* request = WEBKIT_COLOR_CHOOSER_REQUEST(data);
        if (GdkRGBA* color = gtk_color_dialog_choose_rgba_finish(GTK_COLOR_DIALOG(source), result, nullptr)) {
            WebKitColor chosen = { color->red, color->green, color->blue, 1 };
            webkit_color_chooser_request_set_color(request, &chosen);
            webkit_color_chooser_request_finish(request);
            gdk_rgba_free(color);
        } else
            webkit_color_chooser_request_cancel(request);
        g_object_unref(request);
    }, request);
    g_object_unref(dialog);
    return true;
}

void BrowserWindow::authenticate(Tab& tab, WebKitAuthenticationRequest* request)
{
    std::string host = webkit_authentication_request_get_host(request);
    const char* realm = webkit_authentication_request_get_realm(request);
    const auto asked = Browser::signInRequest(request);
    std::string text;
    for (const auto& line : summit::httpsignin::Lines(asked))
        text += (text.empty() ? "" : "\n\n") + line;
    auto* dialog = adw_alert_dialog_new(summit::httpsignin::Heading(asked).c_str(), text.empty() ? nullptr : text.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "sign-in", "_Sign In", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "sign-in", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "sign-in");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* user = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(user), "User Name");
    // The keyring fills in both fields: Enter signs in from here too.
    gtk_entry_set_activates_default(GTK_ENTRY(user), TRUE);
    NameField(user, "User Name");
    auto* password = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(password), TRUE);
    g_object_set(password, "placeholder-text", "Password", "activates-default", TRUE, nullptr);
    NameField(password, "Password");
    if (auto* proposed = webkit_authentication_request_get_proposed_credential(request)) {
        if (const char* name = webkit_credential_get_username(proposed))
            gtk_editable_set_text(GTK_EDITABLE(user), name);
        webkit_credential_free(proposed);
    }
    gtk_box_append(GTK_BOX(box), user);
    gtk_box_append(GTK_BOX(box), password);
    // Sign-ins kept in the desktop's keyring (#487), never from private windows,
    // but for the proxy that Preferences give them (#952).
    GtkWidget* remember = nullptr;
    auto* signIn = new summit::desktop::HttpSignIn { host, webkit_authentication_request_get_port(request), realm ? realm : "" };
    g_object_set_data_full(G_OBJECT(dialog), "summit-sign-in", signIn, [](gpointer data) { delete static_cast<summit::desktop::HttpSignIn*>(data); });
    if ((!tab.isPrivate() || (asked.proxy && browser().profile().OwnPrivateProxy())) && summit::desktop::SecretsAvailable()) {
        remember = gtk_check_button_new_with_label("Remember in the keyring");
        gtk_box_append(GTK_BOX(box), remember);
        // Kept until the keyring answers, however the dialog went.
        for (GObject* object : { G_OBJECT(dialog), G_OBJECT(user), G_OBJECT(password), G_OBJECT(remember) })
            g_object_ref(object);
        summit::desktop::LookUpSignIn(*signIn, [dialog, user, password, remember, failed = asked.failed](const std::string& name, const std::string& secret) {
            if (!name.empty() && !*gtk_editable_get_text(GTK_EDITABLE(password))) {
                gtk_editable_set_text(GTK_EDITABLE(user), name.c_str());
                gtk_editable_select_region(GTK_EDITABLE(user), 0, -1); // Another name is typed over it.
                // Not a password that was just refused.
                if (!failed)
                    gtk_editable_set_text(GTK_EDITABLE(password), secret.c_str());
                gtk_check_button_set_active(GTK_CHECK_BUTTON(remember), TRUE);
                g_object_set_data(G_OBJECT(dialog), "summit-saved", GINT_TO_POINTER(1));
            }
            for (GObject* object : { G_OBJECT(dialog), G_OBJECT(user), G_OBJECT(password), G_OBJECT(remember) })
                g_object_unref(object);
        });
    }
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    // The cursor waits where there is something to type, not on Sign In.
    adw_dialog_set_focus(ADW_DIALOG(dialog), *gtk_editable_get_text(GTK_EDITABLE(user)) ? password : user);
    g_object_set_data(G_OBJECT(dialog), "summit-user", user);
    g_object_set_data(G_OBJECT(dialog), "summit-password", password);
    g_object_set_data(G_OBJECT(dialog), "summit-remember", remember);
    g_object_set_data_full(G_OBJECT(dialog), "summit-request", g_object_ref(request), g_object_unref);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, gpointer) {
        // The answer goes nowhere now.
        if (g_object_get_data(G_OBJECT(dialog), "summit-hidden"))
            return;
        auto* request = WEBKIT_AUTHENTICATION_REQUEST(g_object_get_data(G_OBJECT(dialog), "summit-request"));
        if (g_strcmp0(response, "sign-in")) {
            Browser::shared().cancelSignIn(request);
            return;
        }
        auto* user = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-user"));
        auto* password = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-password"));
        auto* remember = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-remember"));
        auto* signIn = static_cast<summit::desktop::HttpSignIn*>(g_object_get_data(G_OBJECT(dialog), "summit-sign-in"));
        if (remember && gtk_check_button_get_active(GTK_CHECK_BUTTON(remember)))
            summit::desktop::SaveSignInWhenAccepted(request, *signIn, gtk_editable_get_text(GTK_EDITABLE(user)), gtk_editable_get_text(GTK_EDITABLE(password)));
        else if (remember && g_object_get_data(G_OBJECT(dialog), "summit-saved"))
            summit::desktop::SaveSignIn(*signIn, { }, { });
        Browser::shared().signIn(request, gtk_editable_get_text(GTK_EDITABLE(user)), gtk_editable_get_text(GTK_EDITABLE(password)));
    }), nullptr);
    // A click or Enter meant for the page answers nothing.
    for (const char* response : { "sign-in", "cancel" })
        adw_alert_dialog_set_response_enabled(ADW_ALERT_DIALOG(dialog), response, FALSE);
    g_timeout_add_full(G_PRIORITY_DEFAULT, summit::desktop::kPromptSettles, [](gpointer dialog) -> gboolean {
        for (const char* response : { "sign-in", "cancel" })
            adw_alert_dialog_set_response_enabled(ADW_ALERT_DIALOG(dialog), response, TRUE);
        return G_SOURCE_REMOVE;
    }, g_object_ref(dialog), g_object_unref);
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void BrowserWindow::signInHidden(WebKitAuthenticationRequest* request)
{
    GListModel* dialogs = adw_application_window_get_dialogs(ADW_APPLICATION_WINDOW(fWindow));
    for (guint i = g_list_model_get_n_items(dialogs); i--;) {
        auto* dialog = static_cast<AdwDialog*>(g_list_model_get_item(dialogs, i));
        if (g_object_get_data(G_OBJECT(dialog), "summit-request") == request) {
            g_object_set_data(G_OBJECT(dialog), "summit-hidden", GINT_TO_POINTER(1));
            adw_dialog_force_close(dialog);
        }
        g_object_unref(dialog);
    }
    g_object_unref(dialogs);
}

void BrowserWindow::showHistoryList(GtkWidget* button)
{
    auto* tab = selectedTab();
    if (!tab)
        return;
    const auto entries = browser().historyEntries(*tab, button == fBack);
    if (entries.empty())
        return;
    GMenu* menu = g_menu_new();
    for (const auto& entry : entries) {
        std::string label = entry.title.empty() ? entry.url : entry.title;
        if (g_utf8_strlen(label.c_str(), -1) > 60) {
            gchar* start = g_utf8_substring(label.c_str(), 0, 57);
            label = std::string(start) + "…";
            g_free(start);
        }
        AppendItem(menu, label.c_str(), "win.history-go", std::to_string(entry.offset));
    }
    GtkWidget* popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    gtk_widget_set_parent(popover, button);
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    gtk_widget_set_halign(popover, GTK_ALIGN_START);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, gpointer) {
        // After the item's action ran.
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
            gtk_widget_unparent(GTK_WIDGET(data));
            return G_SOURCE_REMOVE;
        }, g_object_ref(popover), g_object_unref);
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(popover));
}

void BrowserWindow::aidsChanged()
{
    for (const char* name : { "aid-caret-browsing", "aid-zoom-text-only", "aid-reduce-motion", "aid-increase-contrast", "aid-override-colors" }) {
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), name))
            g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(browser().aid(AidForAction(name))));
    }
}

namespace {
// A folder's contents as a menu: Open All in Tabs, then its bookmarks and
// folders (submenus), at most 300 items, as air/OS's AddBookmarkItems.
void AppendBookmarkFolder(GMenu* menu, const summit::BookmarkNode& folder, size_t& budget)
{
    // Not for a smart folder's result folders (made for the menu, with no id).
    if (folder.id) {
        auto* top = g_menu_new();
        AppendItem(top, "Open All in Tabs", "win.open-bookmark-folder", std::to_string(folder.id));
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(top));
        g_object_unref(top);
    }
    auto* part = g_menu_new();
    for (const auto& child : folder.children) {
        if (!budget)
            break;
        --budget;
        if (child.separator) {
            g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
            g_object_unref(part);
            part = g_menu_new();
        } else if (child.folder) {
            auto* sub = g_menu_new();
            AppendBookmarkFolder(sub, child, budget);
            g_menu_append_submenu(part, child.title.empty() ? "Untitled Folder" : child.title.c_str(), G_MENU_MODEL(sub));
            g_object_unref(sub);
        } else if (child.url.empty()) {
            // A smart folder's note (no results, an error): not a link.
            g_autofree char* label = g_utf8_substring(child.title.c_str(), 0, 60);
            g_menu_append(part, label, nullptr);
        } else {
            g_autofree char* label = g_utf8_substring((child.title.empty() ? summit::ShortAddress(child.url) : child.title).c_str(), 0, 60);
            AppendItem(part, label, "win.open-bookmark", child.url);
        }
    }
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
    g_object_unref(part);
}

// A bookmark folder's menu as it is now: smart folders hold their live
// results (Pages::menuFolder).
GMenu* BookmarkFolderMenu(const summit::BookmarkNode& folder, size_t& budget)
{
    const auto& profile = browser().profile();
    auto* menu = g_menu_new();
    AppendBookmarkFolder(menu, summit::desktop::Pages::menuFolder(folder, profile.bookmarks, profile.history), budget);
    return menu;
}

// A bar folder's menu, made again each time it opens (before it shows).
void FillFolderButton(GtkMenuButton* button, gpointer data)
{
    const auto* node = browser().profile().bookmarks.Find(static_cast<int64_t>(GPOINTER_TO_SIZE(data)));
    if (!node)
        return;
    size_t budget = 300;
    auto* menu = BookmarkFolderMenu(*node, budget);
    gtk_menu_button_set_menu_model(button, G_MENU_MODEL(menu));
    g_object_unref(menu);
}
} // namespace

void BrowserWindow::containersChanged()
{
    if (!fContainersMenu)
        return;
    g_menu_remove_all(fContainersMenu);
    // A new temporary container first (#634), then the containers.
    auto* temporary = g_menu_new();
    AppendItem(temporary, "New Temporary Container", "win.open-container-tab", "t ");
    g_menu_append_section(fContainersMenu, nullptr, G_MENU_MODEL(temporary));
    g_object_unref(temporary);
    auto* list = g_menu_new();
    for (const auto& container : browser().containers())
        AppendItem(list, container.name.c_str(), "win.open-container-tab", std::to_string(container.id) + " ");
    g_menu_append_section(fContainersMenu, nullptr, G_MENU_MODEL(list));
    g_object_unref(list);
}

void BrowserWindow::showNewTabMenu(GtkWidget* anchor, double x, double y)
{
    auto* menu = g_menu_new();
    auto* first = g_menu_new();
    // "0": without the default container.
    AppendItem(first, fModel->isPrivate() ? "New Tab" : "New Tab Without Container", "win.open-container-tab", "0 ");
    if (!fModel->isPrivate() && fModel->webApp().empty())
        AppendItem(first, "New Temporary Container Tab", "win.open-container-tab", "t ");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(first));
    g_object_unref(first);
    if (!fModel->isPrivate() && fModel->webApp().empty()) {
        auto* list = g_menu_new();
        for (const auto& container : browser().containers())
            AppendItem(list, container.name.c_str(), "win.open-container-tab", std::to_string(container.id) + " ");
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(list));
        g_object_unref(list);
        auto* manage = g_menu_new();
        g_menu_append(manage, "Manage Containers…", "win.manage-containers");
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(manage));
        g_object_unref(manage);
    }
    auto* popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    gtk_widget_set_parent(popover, anchor);
    GdkRectangle point { int(x), int(y), 1, 1 };
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &point);
    g_signal_connect(popover, "closed", G_CALLBACK(+[](GtkWidget* popover, gpointer) {
        // After its item (if one was chosen) has run.
        g_idle_add_once([](gpointer data) { gtk_widget_unparent(GTK_WIDGET(data)); g_object_unref(data); }, g_object_ref(popover)); // its parent may go first
    }), nullptr);
    gtk_popover_popup(GTK_POPOVER(popover));
}

void BrowserWindow::fillTabContainerMenus(const Tab& tab)
{
    g_menu_remove_all(fContainerSection);
    if (fModel->isPrivate() || !fModel->webApp().empty() || tab.offTheRecord())
        return;
    // Reopen in ▸: none, a new temporary container, the others.
    auto* reopen = g_menu_new();
    if (tab.container())
        AppendItem(reopen, "No Container", "win.tab-reopen-in", "0");
    AppendItem(reopen, "New Temporary Container", "win.tab-reopen-in", "t");
    auto* others = g_menu_new();
    for (const auto& container : browser().containers())
        if (container.id != tab.container())
            AppendItem(others, container.name.c_str(), "win.tab-reopen-in", std::to_string(container.id));
    g_menu_append_section(reopen, nullptr, G_MENU_MODEL(others));
    g_object_unref(others);
    g_menu_append_submenu(fContainerSection, "Reopen in Container", G_MENU_MODEL(reopen));
    g_object_unref(reopen); // the menu keeps it
    // Always Open This Site in ▸: the lasting containers, the rule's
    // marked, and Any Container (no rule).
    if (Browser::containerRuleSite(tab).empty())
        return;
    if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "tab-always-open"))
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_string(std::to_string(browser().siteRuleContainer(tab)).c_str()));
    auto* always = g_menu_new();
    auto* lasting = g_menu_new();
    for (const auto& container : browser().containers())
        if (!browser().isTemporaryContainer(container.id))
            AppendItem(lasting, container.name.c_str(), "win.tab-always-open", std::to_string(container.id));
    g_menu_append_section(always, nullptr, G_MENU_MODEL(lasting));
    g_object_unref(lasting);
    auto* any = g_menu_new();
    AppendItem(any, "Any Container", "win.tab-always-open", "0");
    g_menu_append_section(always, nullptr, G_MENU_MODEL(any));
    g_object_unref(any);
    auto* rule = g_menu_new();
    g_menu_append_submenu(rule, "Always Open This Site in", G_MENU_MODEL(always));
    g_menu_append_section(reopen, nullptr, G_MENU_MODEL(rule));
    g_object_unref(rule);
    g_object_unref(always);
}

void BrowserWindow::confirmChoice(const std::string& title, const std::string& text, const std::string& button, std::function<void()> yes)
{
    auto* dialog = adw_alert_dialog_new(title.c_str(), text.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "yes", ("_" + button).c_str(), nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "yes", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "yes");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, std::function<void()>* yes) {
        if (!g_strcmp0(response, "yes"))
            (*yes)();
    }), new std::function<void()>(std::move(yes)), [](gpointer data, GClosure*) { delete static_cast<std::function<void()>*>(data); }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void BrowserWindow::actionNotice(const std::string& text, std::vector<summit::desktop::WindowDelegate::NoticeAction> actions)
{
    if (!fActionNotice)
        return;
    while (auto* child = gtk_widget_get_first_child(fActionNoticeButtons))
        gtk_box_remove(GTK_BOX(fActionNoticeButtons), child);
    fNoticeActions = std::move(actions);
    gtk_label_set_text(GTK_LABEL(fActionNoticeLabel), text.c_str());
    for (size_t i = 0; i < fNoticeActions.size(); ++i) {
        if (fNoticeActions[i].label.empty())
            continue;
        auto* button = gtk_button_new_with_label(fNoticeActions[i].label.c_str());
        if (i == 0)
            gtk_widget_add_css_class(button, "suggested-action");
        g_object_set_data(G_OBJECT(button), "summit-action", GSIZE_TO_POINTER(i));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            const size_t index = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-action"));
            if (index >= self->fNoticeActions.size())
                return;
            // The bar goes first: the action may show another message.
            auto run = std::move(self->fNoticeActions[index].run);
            self->closeActionNotice();
            if (run)
                run();
        }), this);
        gtk_box_append(GTK_BOX(fActionNoticeButtons), button);
    }
    gtk_action_bar_set_revealed(GTK_ACTION_BAR(fActionNotice), TRUE);
    Announce(GTK_ACCESSIBLE(fWindow), text.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

void BrowserWindow::dismissNotice(const std::string& text)
{
    if (fActionNotice && gtk_action_bar_get_revealed(GTK_ACTION_BAR(fActionNotice))
        && text == gtk_label_get_text(GTK_LABEL(fActionNoticeLabel)))
        closeActionNotice();
}

void BrowserWindow::closeActionNotice()
{
    gtk_action_bar_set_revealed(GTK_ACTION_BAR(fActionNotice), FALSE);
    // Not the button being clicked now: later.
    g_idle_add_once([](gpointer data) {
        if (auto* self = BrowserWindow::fromWindowId(GPOINTER_TO_SIZE(data)); self && !gtk_action_bar_get_revealed(GTK_ACTION_BAR(self->fActionNotice))) {
            while (auto* child = gtk_widget_get_first_child(self->fActionNoticeButtons))
                gtk_box_remove(GTK_BOX(self->fActionNoticeButtons), child);
        }
    }, GSIZE_TO_POINTER(fModel->id()));
    fNoticeActions.clear();
}

void BrowserWindow::fillMainMenus()
{
    updateZoomRow();
    fillSpacesMenu();
    g_menu_remove_all(fPageOffersMenu);
    if (fFeed && gtk_widget_get_visible(fFeed))
        g_menu_append(fPageOffersMenu, "Feeds of This Page…", "win.feed");
    if (fOnion && gtk_widget_get_visible(fOnion))
        g_menu_append(fPageOffersMenu, "Open .onion Address", "win.onion-location");
    g_menu_remove_all(fVpnMenu);
    if (fVpn && gtk_widget_get_visible(fVpn))
        g_menu_append(fVpnMenu, "VPN…", "win.vpn");
    if (fSendPageMenu) {
        g_menu_remove_all(fSendPageMenu);
        if (auto* tab = selectedTab(); tab && !tab->unrecorded())
            appendSendToDevice(fSendPageMenu, tab->url(), tab->title());
    }
    updateReaderActions();
    if (fCleanedMenu) {
        // Newest first; choosing one opens it in a new tab (#633).
        g_menu_remove_all(fCleanedMenu);
        const auto cleaned = browser().cleanedMenu();
        auto* pages = g_menu_new();
        for (const auto& [id, name] : cleaned) {
            g_autofree char* label = g_utf8_substring(name.c_str(), 0, 60);
            AppendItem(pages, label, "win.reopen-cleaned", id);
        }
        if (cleaned.empty())
            g_menu_append(pages, "No Tabs Cleaned Up", nullptr);
        g_menu_append_section(fCleanedMenu, nullptr, G_MENU_MODEL(pages));
        g_object_unref(pages);
        auto* all = g_menu_new();
        g_menu_append(all, "Show All…", "win.show-archive");
        g_menu_append_section(fCleanedMenu, nullptr, G_MENU_MODEL(all));
        g_object_unref(all);
    }
    if (fBookmarksMenu) {
        g_menu_remove_all(fBookmarksMenu);
        auto* commands = g_menu_new();
        g_menu_append(commands, "Bookmark This Page", "win.bookmark");
        AppendItem(commands, "Edit Bookmark…", "win.edit-bookmark", "");
        g_menu_append(commands, "Add to Folder…", "win.add-to-folder");
        g_menu_append(commands, "Add to Bookmarks Bar", "win.add-to-bookmarks-bar");
        g_menu_append(commands, "Bookmarks Bar", "win.bookmarks-bar");
        g_menu_append(commands, "Show All Bookmarks", "win.show-bookmarks");
        g_menu_append_section(fBookmarksMenu, nullptr, G_MENU_MODEL(commands));
        g_object_unref(commands);
        // The bar's folder and Other Bookmarks, as air/OS's menu lists them.
        size_t budget = 300;
        const auto* bar = browser().profile().bookmarks.Find(summit::kBookmarksBarFolder);
        const auto* other = browser().profile().bookmarks.Find(summit::kOtherBookmarksFolder);
        auto* folders = g_menu_new();
        g_menu_append_submenu(folders, "Reading List and Feeds", G_MENU_MODEL(fReadingMenu));
        if (bar && !bar->children.empty()) {
            auto* sub = BookmarkFolderMenu(*bar, budget);
            g_menu_append_submenu(folders, "Bookmarks Bar", G_MENU_MODEL(sub));
            g_object_unref(sub);
        }
        g_menu_append_section(fBookmarksMenu, nullptr, G_MENU_MODEL(folders));
        g_object_unref(folders);
        if (other && !other->children.empty()) {
            auto* items = BookmarkFolderMenu(*other, budget);
            g_menu_append_section(fBookmarksMenu, nullptr, G_MENU_MODEL(items));
            g_object_unref(items);
        }
    }
    if (fSidebarMenu) {
        g_menu_remove_all(fSidebarMenu);
        auto& extensions = browser().extensions();
        auto* items = g_menu_new();
        const auto shown = extensions.shownSidebar(*fModel);
        const auto sidebars = extensions.sidebarAllowed(*fModel) ? extensions.sidebars() : std::vector<summit::desktop::Extensions::Sidebar>();
        for (const auto& sidebar : sidebars) {
            g_autofree char* label = g_utf8_substring(sidebar.title.c_str(), 0, 60);
            AppendItem(items, (std::string(sidebar.extension == shown ? "✓ " : "") + label).c_str(), "win.sidebar", sidebar.extension);
        }
        if (sidebars.empty())
            g_menu_append(items, extensions.sidebarAllowed(*fModel) ? "No Extension Has a Sidebar" : "No Sidebar in This Window", nullptr);
        g_menu_append_section(fSidebarMenu, nullptr, G_MENU_MODEL(items));
        g_object_unref(items);
        auto* close = g_menu_new();
        g_menu_append(close, "Close Sidebar", "win.close-sidebar");
        g_menu_append_section(fSidebarMenu, nullptr, G_MENU_MODEL(close));
        g_object_unref(close);
        if (auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "close-sidebar"))
            g_simple_action_set_enabled(G_SIMPLE_ACTION(action), !shown.empty());
    }
    if (fReadingMenu) {
        g_menu_remove_all(fReadingMenu);
        auto* commands = g_menu_new();
        g_menu_append(commands, "Add to Reading List", "win.add-reading-list");
        g_menu_append(commands, "Show Reading List", "win.reading-list");
        g_menu_append(commands, "Show Feeds", "win.feeds");
        g_menu_append_section(fReadingMenu, nullptr, G_MENU_MODEL(commands));
        g_object_unref(commands);
        auto* unread = g_menu_new();
        auto items = browser().pages().unread();
        for (const auto& item : items) {
            g_autofree char* label = g_utf8_substring(item.title.c_str(), 0, 60);
            AppendItem(unread, label, "win.open-reading-item", item.id);
        }
        if (items.empty())
            g_menu_append(unread, "No Unread Pages", nullptr);
        g_menu_append_section(fReadingMenu, nullptr, G_MENU_MODEL(unread));
        g_object_unref(unread);
    }
}

void BrowserWindow::siteIconChanged(const std::string& url, const summit::desktop::Icon& icon)
{
    pinIconChanged(url);
    auto [first, last] = fBookmarkImages.equal_range(url);
    if (first == last)
        return;
    if (GdkTexture* texture = IconTexture(icon)) {
        for (; first != last; ++first)
            gtk_image_set_from_paintable(first->second, GDK_PAINTABLE(texture));
        g_object_unref(texture);
    }
}

void BrowserWindow::updateBookmarksBar()
{
    if (!fBookmarksRow || !fSidebarBookmarks)
        return;
    auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), "bookmarks-bar");
    if (action)
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(browser().bookmarksBarShown()));
    // Not in pop-ups and web apps (as air/OS's), unless extensions' actions
    // are there. With vertical tabs, the items are in the tabs' sidebar
    // instead (when the bar is on).
    const bool normal = fModel->type() != "popup" && fModel->webApp().empty();
    const bool vertical = browser().profile().verticalTabs;
    const auto& bar = browser().profile().bookmarks.Bar();
    const bool barShown = browser().bookmarksBarShown() && normal && !vertical && !bar.children.empty();
    const bool sidebarShown = browser().bookmarksBarShown() && normal && vertical;
    const bool actions = gtk_widget_get_visible(fBookmarkActions) && gtk_widget_get_first_child(fBookmarkActions);
    gtk_widget_set_visible(fBookmarksRow, barShown || actions);
    gtk_widget_set_visible(fBookmarksScroll, barShown);
    fBookmarkImages.clear();
    while (auto* child = gtk_widget_get_first_child(fBookmarksBox))
        gtk_box_remove(GTK_BOX(fBookmarksBox), child);
    while (auto* child = gtk_widget_get_first_child(fSidebarBookmarks))
        gtk_box_remove(GTK_BOX(fSidebarBookmarks), child);
    gtk_widget_set_visible(fSidebarBookmarks, sidebarShown && !bar.children.empty());
    if (sidebarShown) {
        const bool collapsed = sidebarCollapsed();
        for (const auto& item : bar.children)
            if (auto* row = sidebarBookmark(item, collapsed))
                gtk_box_append(GTK_BOX(fSidebarBookmarks), row);
        if (!fModel->isPrivate())
            browser().loadSiteIcons();
    }
    if (!barShown)
        return;
    for (const auto& item : bar.children) {
        if (item.separator) {
            // Its menu (Delete Separator) comes from the bar's own gesture.
            auto* separator = gtk_separator_new(GTK_ORIENTATION_VERTICAL);
            gtk_widget_set_margin_start(separator, 3);
            gtk_widget_set_margin_end(separator, 3);
            g_object_set_data_full(G_OBJECT(separator), "summit-bookmark-id", g_strdup(std::to_string(item.id).c_str()), g_free);
            gtk_box_append(GTK_BOX(fBookmarksBox), separator);
            continue;
        }
        GtkWidget* button;
        const std::string title = item.title.empty() ? (item.folder ? "Untitled Folder" : summit::ShortAddress(item.url)) : item.title;
        auto* label = gtk_label_new(title.c_str());
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 22);
        if (item.folder || summit::IsBookmarkQueryURL(item.url)) {
            // A folder, or a smart folder (its results): the menu is made
            // when it opens, so it lists what is there then.
            button = gtk_menu_button_new();
            auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            gtk_box_append(GTK_BOX(box), gtk_image_new_from_icon_name(item.folder ? "folder-symbolic" : "folder-saved-search-symbolic"));
            gtk_box_append(GTK_BOX(box), label);
            gtk_menu_button_set_child(GTK_MENU_BUTTON(button), box);
            gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(button), FillFolderButton,
                GSIZE_TO_POINTER(static_cast<gsize>(item.id)), nullptr);
        } else {
            button = gtk_button_new();
            // Its site's icon, as air/OS's bar shows.
            auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            auto* image = gtk_image_new_from_icon_name("web-browser-symbolic");
            gtk_image_set_pixel_size(GTK_IMAGE(image), 16);
            gtk_box_append(GTK_BOX(box), image);
            fBookmarkImages.emplace(item.url, GTK_IMAGE(image));
            if (auto icon = browser().siteIcon(item.url)) {
                if (auto* texture = IconTexture(*icon)) {
                    gtk_image_set_from_paintable(GTK_IMAGE(image), GDK_PAINTABLE(texture));
                    g_object_unref(texture);
                }
            }
            gtk_box_append(GTK_BOX(box), label);
            gtk_button_set_child(GTK_BUTTON(button), box);
            gtk_widget_set_tooltip_text(button, (title + "\n" + item.url).c_str());
            gtk_actionable_set_action_name(GTK_ACTIONABLE(button), "win.open-bookmark");
            gtk_actionable_set_action_target_value(GTK_ACTIONABLE(button), g_variant_new_string(item.url.c_str()));
        }
        gtk_widget_add_css_class(button, "flat");
        attachBookmarkControls(button, item.id);
        gtk_box_append(GTK_BOX(fBookmarksBox), button);
    }
    if (!fModel->isPrivate())
        browser().loadSiteIcons();
    // » : the whole bar as a menu (what is cut off is at its end).
    auto* all = g_menu_new();
    auto* part = g_menu_new();
    size_t budget = 300;
    for (const auto& item : bar.children) {
        if (!budget--)
            break;
        if (item.folder || summit::IsBookmarkQueryURL(item.url)) {
            auto* sub = BookmarkFolderMenu(item, budget);
            g_menu_append_submenu(part, item.title.empty() ? "Untitled Folder" : item.title.c_str(), G_MENU_MODEL(sub));
            g_object_unref(sub);
        } else if (!item.separator) {
            g_autofree char* label = g_utf8_substring((item.title.empty() ? summit::ShortAddress(item.url) : item.title).c_str(), 0, 60);
            AppendItem(part, label, "win.open-bookmark", item.url);
        }
    }
    g_menu_append_section(all, nullptr, G_MENU_MODEL(part));
    g_object_unref(part);
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(fBookmarksOverflow), G_MENU_MODEL(all));
    g_object_unref(all);
}

void BrowserWindow::attachBookmarkControls(GtkWidget* button, int64_t id)
{
    // A middle click: a new tab; the secondary button: the item's menu.
    auto* clicks = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(clicks), 0);
    g_object_set_data(G_OBJECT(clicks), "summit-id", GINT_TO_POINTER(0));
    g_object_set_data_full(G_OBJECT(button), "summit-bookmark-id", g_strdup(std::to_string(id).c_str()), g_free);
    g_signal_connect(clicks, "pressed", G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, BrowserWindow* self) {
        const guint which = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
        auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        const char* id = static_cast<const char*>(g_object_get_data(G_OBJECT(widget), "summit-bookmark-id"));
        const auto* node = id ? browser().profile().bookmarks.Find(std::strtoll(id, nullptr, 10)) : nullptr;
        if (!node || (which != GDK_BUTTON_MIDDLE && which != GDK_BUTTON_SECONDARY))
            return;
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        if (which == GDK_BUTTON_MIDDLE) {
            if (node->folder || summit::IsBookmarkQueryURL(node->url))
                browser().openFolderInTabs(*self->fModel, node->id);
            else
                self->fModel->newTab(node->url, false, self->selectedTab());
        } else
            self->showBookmarkMenu(widget, *node, x, y);
    }), this);
    gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(clicks));
    // Dragged: to another place on the bar or into a folder (its
    // address elsewhere, as a link).
    auto* drag = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag, static_cast<GdkDragAction>(GDK_ACTION_COPY | GDK_ACTION_MOVE));
    g_object_set_data(G_OBJECT(drag), "summit-bookmark", GSIZE_TO_POINTER(static_cast<gsize>(id)));
    g_signal_connect(drag, "prepare", G_CALLBACK(+[](GtkDragSource* source, double, double, gpointer) -> GdkContentProvider* {
        const auto id = static_cast<int64_t>(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(source), "summit-bookmark")));
        const auto* node = browser().profile().bookmarks.Find(id);
        if (!node)
            return nullptr;
        return gdk_content_provider_new_typed(G_TYPE_STRING, (node->folder ? node->title : node->url).c_str());
    }), nullptr);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkDragSource* source, GdkDrag*, gpointer) {
        sDraggedBookmark = static_cast<int64_t>(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(source), "summit-bookmark")));
        auto* widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
        GdkPaintable* paintable = gtk_widget_paintable_new(widget);
        gtk_drag_source_set_icon(source, paintable, 0, 0);
        g_object_unref(paintable);
    }), nullptr);
    g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkDragSource*, GdkDrag*, gboolean, gpointer) { sDraggedBookmark = 0; }), nullptr);
    gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(drag));
}

GtkWidget* BrowserWindow::sidebarBookmark(const summit::BookmarkNode& item, bool collapsed)
{
    // A bookmarks bar item in the vertical tabs' sidebar: a row of its icon
    // and title (the icon alone when collapsed, its title the tooltip); a
    // folder opens its menu beside it; middle click or Ctrl: a new tab.
    if (item.separator) {
        auto* separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
        g_object_set_data_full(G_OBJECT(separator), "summit-bookmark-id", g_strdup(std::to_string(item.id).c_str()), g_free);
        return separator;
    }
    const bool folder = item.folder || summit::IsBookmarkQueryURL(item.url);
    const std::string title = item.title.empty() ? (item.folder ? "Untitled Folder" : summit::ShortAddress(item.url)) : item.title;
    auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* image;
    if (folder)
        image = gtk_image_new_from_icon_name(item.folder ? "folder-symbolic" : "folder-saved-search-symbolic");
    else {
        image = gtk_image_new_from_icon_name("web-browser-symbolic");
        fBookmarkImages.emplace(item.url, GTK_IMAGE(image));
        if (auto icon = browser().siteIcon(item.url)) {
            if (auto* texture = IconTexture(*icon)) {
                gtk_image_set_from_paintable(GTK_IMAGE(image), GDK_PAINTABLE(texture));
                g_object_unref(texture);
            }
        }
    }
    gtk_image_set_pixel_size(GTK_IMAGE(image), 16);
    gtk_box_append(GTK_BOX(box), image);
    auto* label = gtk_label_new(title.c_str());
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_widget_set_visible(label, !collapsed);
    gtk_box_append(GTK_BOX(box), label);
    gtk_widget_set_halign(box, collapsed ? GTK_ALIGN_CENTER : GTK_ALIGN_FILL);
    GtkWidget* button;
    if (folder) {
        button = gtk_menu_button_new();
        gtk_menu_button_set_child(GTK_MENU_BUTTON(button), box);
        gtk_menu_button_set_direction(GTK_MENU_BUTTON(button), GTK_ARROW_RIGHT);
        gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(button), FillFolderButton,
            GSIZE_TO_POINTER(static_cast<gsize>(item.id)), nullptr);
        gtk_widget_set_tooltip_text(button, title.c_str());
    } else {
        button = gtk_button_new();
        gtk_button_set_child(GTK_BUTTON(button), box);
        gtk_widget_set_tooltip_text(button, (title + "\n" + item.url).c_str());
        g_object_set_data_full(G_OBJECT(button), "summit-url", g_strdup(item.url.c_str()), g_free);
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkWidget* button, BrowserWindow* self) {
            const char* url = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-url"));
            GdkDevice* keyboard = gdk_seat_get_keyboard(gdk_display_get_default_seat(gtk_widget_get_display(button)));
            if (keyboard && (gdk_device_get_modifier_state(keyboard) & GDK_CONTROL_MASK))
                self->fModel->newTab(url, false, self->selectedTab());
            else
                self->fModel->go(url);
        }), this);
    }
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, title.c_str(), -1);
    gtk_widget_add_css_class(button, "flat");
    attachBookmarkControls(button, item.id);
    return button;
}

BrowserWindow::BarDrop BrowserWindow::barDropAt(double x) const
{
    // As air/OS's BookmarksBar::DropIndex: before the first button whose
    // middle is right of x, into a folder in its middle half, else the end.
    BarDrop where { summit::kBookmarksBarFolder, summit::kBookmarkEnd, nullptr, nullptr };
    const auto& bar = browser().profile().bookmarks.Bar();
    size_t index = 0;
    GtkWidget* last = nullptr;
    for (GtkWidget* child = gtk_widget_get_first_child(fBookmarksBox); child; child = gtk_widget_get_next_sibling(child)) {
        const char* id = static_cast<const char*>(g_object_get_data(G_OBJECT(child), "summit-bookmark-id"));
        graphene_rect_t bounds;
        if (!id || !gtk_widget_compute_bounds(child, fBookmarksScroll, &bounds))
            continue;
        last = child;
        const float left = bounds.origin.x, width = bounds.size.width;
        const auto* node = index < bar.children.size() ? &bar.children[index] : nullptr;
        if (x <= left + width) {
            if (node && node->folder && !summit::IsBookmarkQueryURL(node->url) && x > left + width / 4 && x < left + width * 3 / 4)
                return { node->id, summit::kBookmarkEnd, child, "summit-drop-into" };
            if (x < left + width / 2)
                return { summit::kBookmarksBarFolder, index, child, "summit-drop-before" };
            GtkWidget* next = gtk_widget_get_next_sibling(child);
            return { summit::kBookmarksBarFolder, index + 1, next ? next : child, next ? "summit-drop-before" : "summit-drop-after" };
        }
        ++index;
    }
    where.target = last;
    where.mark = last ? "summit-drop-after" : nullptr;
    return where;
}

void BrowserWindow::markBarDrop(const BarDrop* where)
{
    for (GtkWidget* child = gtk_widget_get_first_child(fBookmarksBox); child; child = gtk_widget_get_next_sibling(child)) {
        for (const char* mark : { "summit-drop-before", "summit-drop-after", "summit-drop-into" })
            gtk_widget_remove_css_class(child, mark);
    }
    if (where && where->target && where->mark)
        gtk_widget_add_css_class(where->target, where->mark);
}

void BrowserWindow::showBookmarkMenu(GtkWidget* button, const summit::BookmarkNode& node, double x, double y)
{
    // As air/OS's bar buttons' menus.
    auto* menu = g_menu_new();
    const std::string id = std::to_string(node.id);
    if (node.separator)
        AppendItem(menu, "Delete Separator", "win.delete-bookmark", id);
    else if (node.folder) {
        AppendItem(menu, "Open All in Tabs", "win.open-bookmark-folder", id);
        AppendItem(menu, "Edit Folder…", "win.edit-bookmark", id);
        AppendItem(menu, "New Folder…", "win.new-bookmark-folder", id);
        AppendItem(menu, "Delete Folder", "win.delete-bookmark", id);
    } else if (node.id) {
        AppendItem(menu, "Open", "win.open-bookmark", node.url);
        AppendItem(menu, "Open in New Tab", "win.open-new-tab", node.url);
        AppendItem(menu, "Copy Address", "win.copy-text", browser().copiedAddress(node.url, fModel->isPrivate()));
        AppendItem(menu, "Edit Bookmark…", "win.edit-bookmark", id);
        AppendItem(menu, "Remove from Bookmarks Bar", "win.remove-from-bar", id);
        AppendItem(menu, "Delete Bookmark", "win.delete-bookmark", id);
    } else
        // The bar's empty space (node: none).
        AppendItem(menu, "New Folder…", "win.new-bookmark-folder", std::to_string(summit::kBookmarksBarFolder));
    auto* more = g_menu_new();
    AppendItem(more, "Show All Bookmarks", "win.show-bookmarks");
    AppendItem(more, "Hide Bookmarks Bar", "win.bookmarks-bar");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(more));
    g_object_unref(more);
    showMenu(button, G_MENU_MODEL(menu), x, y);
    g_object_unref(menu);
}

void BrowserWindow::printTab(Tab& tab, uint64_t frame, double width, double height)
{
    // As air/OS's Print…: the system's print dialog (printer, paper, copies,
    // pages), then the engine's PDF of the page on that paper, sent to the
    // printer by GTK's print job (CUPS, or Print to File).
    auto* dialog = gtk_print_unix_dialog_new("Print", GTK_WINDOW(fWindow));
    gtk_print_unix_dialog_set_embed_page_setup(GTK_PRINT_UNIX_DIALOG(dialog), TRUE);
    if (width && height) {
        auto* setup = gtk_page_setup_new();
        auto* paper = gtk_paper_size_new_custom("summit-page", "Page size", std::min(width, height), std::max(width, height), GTK_UNIT_POINTS);
        gtk_page_setup_set_paper_size_and_default_margins(setup, paper);
        gtk_paper_size_free(paper);
        gtk_page_setup_set_orientation(setup, width > height ? GTK_PAGE_ORIENTATION_LANDSCAPE : GTK_PAGE_ORIENTATION_PORTRAIT);
        gtk_print_unix_dialog_set_page_setup(GTK_PRINT_UNIX_DIALOG(dialog), setup);
        g_object_unref(setup);
    }
    gtk_print_unix_dialog_set_manual_capabilities(GTK_PRINT_UNIX_DIALOG(dialog),
        static_cast<GtkPrintCapabilities>(GTK_PRINT_CAPABILITY_GENERATE_PDF | GTK_PRINT_CAPABILITY_COPIES | GTK_PRINT_CAPABILITY_COLLATE
            | GTK_PRINT_CAPABILITY_REVERSE | GTK_PRINT_CAPABILITY_PAGE_SET | GTK_PRINT_CAPABILITY_NUMBER_UP));
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    struct Request {
        BrowserWindow* window;
        uint64_t tab, frame;
        std::string title;
        // Print to File: a private window's file stays out of the lists too.
        std::shared_ptr<PrivateDialogs> quiet;
        guint looks = 0;
        ~Request() { g_clear_handle_id(&looks, g_source_remove); }
    };
    auto* request = new Request { this, tab.id(), frame, tab.title(), PrivateDialogs::For(tab.unrecorded()) };
    static const auto chose = [](Request& request, GtkPrintUnixDialog* dialog) {
        g_autoptr(GtkPrintSettings) settings = gtk_print_unix_dialog_get_settings(dialog);
        const char* uri = settings ? gtk_print_settings_get(settings, GTK_PRINT_SETTINGS_OUTPUT_URI) : nullptr;
        g_autoptr(GFile) file = uri ? g_file_new_for_uri(uri) : nullptr;
        request.quiet->chose(file);
    };
    // Its file is chosen in a dialog of its own, more than once if one likes.
    if (request->quiet) {
        g_object_set_data(G_OBJECT(dialog), "summit-request", request);
        request->looks = g_timeout_add(50, [](gpointer dialog) -> gboolean {
            chose(*static_cast<Request*>(g_object_get_data(G_OBJECT(dialog), "summit-request")), GTK_PRINT_UNIX_DIALOG(dialog));
            return G_SOURCE_CONTINUE;
        }, dialog);
    }
    g_signal_connect(dialog, "response", G_CALLBACK(+[](GtkDialog* dialog, int response, Request* request) {
        std::unique_ptr<Request> owned(request);
        if (request->quiet)
            chose(*request, GTK_PRINT_UNIX_DIALOG(dialog));
        GtkPrinter* printer = gtk_print_unix_dialog_get_selected_printer(GTK_PRINT_UNIX_DIALOG(dialog));
        g_autoptr(GtkPrintSettings) settings = gtk_print_unix_dialog_get_settings(GTK_PRINT_UNIX_DIALOG(dialog));
        GtkPageSetup* setup = gtk_print_unix_dialog_get_page_setup(GTK_PRINT_UNIX_DIALOG(dialog));
        const bool print = response == GTK_RESPONSE_OK && printer && setup && settings;
        // The dialog's objects outlive it: the PDF comes later.
        if (print) {
            g_object_ref(printer);
            g_object_ref(setup);
        }
        gtk_window_destroy(GTK_WINDOW(dialog));
        auto* tab = print ? request->window->fModel->find(request->tab) : nullptr;
        if (!tab) {
            if (print) {
                g_object_unref(printer);
                g_object_unref(setup);
            }
            return;
        }
        // (These follow the orientation chosen.)
        summit::desktop::Browser::Paper paper;
        paper.width = gtk_page_setup_get_paper_width(setup, GTK_UNIT_POINTS);
        paper.height = gtk_page_setup_get_paper_height(setup, GTK_UNIT_POINTS);
        paper.top = gtk_page_setup_get_top_margin(setup, GTK_UNIT_POINTS);
        paper.right = gtk_page_setup_get_right_margin(setup, GTK_UNIT_POINTS);
        paper.bottom = gtk_page_setup_get_bottom_margin(setup, GTK_UNIT_POINTS);
        paper.left = gtk_page_setup_get_left_margin(setup, GTK_UNIT_POINTS);
        const bool backgrounds = gtk_print_settings_get_bool(settings, "summit-backgrounds");
        auto* window = request->window;
        const std::string title = request->title.empty() ? std::string("Summit") : request->title;
        g_object_ref(settings);
        browser().printToPDF(*tab, request->frame, paper, backgrounds,
            [window, title, printer, setup, settings = static_cast<GtkPrintSettings*>(settings)](std::string pdf, unsigned) {
                auto release = [&] {
                    g_object_unref(printer);
                    g_object_unref(setup);
                    g_object_unref(settings);
                };
                if (pdf.empty()) {
                    window->toast("The page could not be printed.");
                    release();
                    return;
                }
                if (!gtk_printer_accepts_pdf(printer)) {
                    window->toast(std::string("The printer ") + gtk_printer_get_name(printer) + " does not take PDF documents.");
                    release();
                    return;
                }
                g_autofree char* path = g_build_filename(g_get_user_runtime_dir(), "summit-print-XXXXXX.pdf", nullptr);
                const int fd = g_mkstemp(path);
                if (fd < 0 || write(fd, pdf.data(), pdf.size()) != static_cast<ssize_t>(pdf.size())) {
                    if (fd >= 0)
                        close(fd);
                    window->toast("The page could not be printed: no room for it.");
                    release();
                    return;
                }
                close(fd);
                auto* job = gtk_print_job_new(title.c_str(), printer, settings, setup);
                g_autoptr(GError) error = nullptr;
                if (!gtk_print_job_set_source_file(job, path, &error)) {
                    window->toast(std::string("The page could not be printed: ") + (error ? error->message : ""));
                    g_unlink(path);
                    g_object_unref(job);
                    release();
                    return;
                }
                gtk_print_job_send(job, +[](GtkPrintJob* job, gpointer path, const GError* error) {
                    g_unlink(static_cast<char*>(path));
                    g_free(path);
                    if (error)
                        g_warning("Summit: printing failed: %s", log::Private(error->message));
                }, g_strdup(path), nullptr);
                g_object_unref(job);
                release();
            });
    }), request);
    gtk_window_present(GTK_WINDOW(dialog));
}

void BrowserWindow::addToFolder()
{
    // As air/OS's star menu's Add to Folder…: the editor of a new bookmark
    // of the page, its folder to choose.
    auto* tab = selectedTab();
    if (!tab)
        return;
    if (const int64_t id = browser().bookmarkOf(*tab)) {
        editBookmark(id);
        return;
    }
    browser().toggleBookmark(*tab);
    updateToolbar();
    editBookmark(browser().bookmarkOf(*tab), true);
}

void BrowserWindow::editBookmark(int64_t id, bool added)
{
    // As air/OS's BookmarkEditor: name, address, folder, tags, keywords, description.
    auto fields = std::make_shared<summit::desktop::Browser::BookmarkFields>();
    if (!id || !browser().bookmarkFields(id, *fields)) {
        toast("This page is not bookmarked.");
        return;
    }
    auto* dialog = adw_alert_dialog_new(added ? "Add Bookmark" : fields->isFolder ? "Edit Folder" : "Edit Bookmark", nullptr);
    auto* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    int row = 0;
    auto add = [&](const char* label, GtkWidget* widget) {
        auto* title = gtk_label_new(label);
        gtk_label_set_xalign(GTK_LABEL(title), 1);
        gtk_widget_set_valign(title, GTK_ALIGN_START);
        gtk_widget_set_margin_top(title, 6);
        gtk_widget_set_hexpand(widget, TRUE);
        NameField(widget, label);
        gtk_grid_attach(GTK_GRID(grid), title, 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), widget, 1, row, 1, 1);
        ++row;
        return widget;
    };
    auto entry = [](const std::string& text) {
        auto* widget = gtk_entry_new();
        gtk_editable_set_text(GTK_EDITABLE(widget), text.c_str());
        gtk_entry_set_activates_default(GTK_ENTRY(widget), TRUE);
        return widget;
    };
    auto* name = add("Name", entry(fields->title));
    gtk_widget_set_size_request(name, 340, -1);
    GtkWidget* address = fields->isFolder ? nullptr : add("Address", entry(fields->url));
    auto* folders = gtk_string_list_new(nullptr);
    guint selected = 0;
    for (size_t i = 0; i < fields->folders.size(); ++i) {
        const auto& choice = fields->folders[i];
        gtk_string_list_append(folders, (std::string(choice.depth * 4, ' ') + choice.title).c_str());
        if (choice.id == fields->folder)
            selected = i;
    }
    auto* folder = add("Folder", gtk_drop_down_new(G_LIST_MODEL(folders), nullptr));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(folder), selected);
    auto* tags = add("Tags", entry(fields->tags));
    gtk_widget_set_tooltip_text(tags, "Separate tags with commas. Quote a tag that contains a comma.");
    GtkWidget* keywords = nullptr;
    if (!fields->isFolder) {
        keywords = add("Keywords", entry(fields->keywords));
        gtk_widget_set_tooltip_text(keywords, "Shortcuts to type in the address bar, separated by commas.");
    }
    auto* description = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(description), GTK_WRAP_WORD_CHAR);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(description)), fields->description.c_str(), -1);
    auto* scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scrolled), 64);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), description);
    gtk_widget_add_css_class(scrolled, "card");
    add("Description", scrolled);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), grid);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "save", "_Save", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    struct Editor {
        BrowserWindow* window;
        std::shared_ptr<summit::desktop::Browser::BookmarkFields> fields;
        GtkWidget *name, *address, *folder, *tags, *keywords, *description;
        bool added;
    };
    auto* editor = new Editor { this, fields, name, address, folder, tags, keywords, description, added };
    g_object_set_data_full(G_OBJECT(dialog), "summit-editor", editor, [](gpointer data) { delete static_cast<Editor*>(data); });
    auto respond = +[](AdwAlertDialog* dialog, const char* response, gpointer) {
        auto* editor = static_cast<Editor*>(g_object_get_data(G_OBJECT(dialog), "summit-editor"));
        if (g_strcmp0(response, "save")) {
            if (editor->added) {
                browser().deleteBookmark(editor->fields->id);
                editor->window->updateToolbar();
            }
            return;
        }
        auto& fields = *editor->fields;
        fields.title = gtk_editable_get_text(GTK_EDITABLE(editor->name));
        if (editor->address)
            fields.url = gtk_editable_get_text(GTK_EDITABLE(editor->address));
        if (const guint index = gtk_drop_down_get_selected(GTK_DROP_DOWN(editor->folder)); index < fields.folders.size())
            fields.folder = fields.folders[index].id;
        fields.tags = gtk_editable_get_text(GTK_EDITABLE(editor->tags));
        if (editor->keywords)
            fields.keywords = gtk_editable_get_text(GTK_EDITABLE(editor->keywords));
        GtkTextIter start, end;
        auto* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(editor->description));
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        g_autofree char* text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
        fields.description = text ? text : "";
        if (auto message = browser().editBookmark(fields); !message.empty())
            editor->window->toast(message);
    };
    g_signal_connect(dialog, "response", G_CALLBACK(respond), nullptr);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), name);
}

void BrowserWindow::tabGroupsChanged()
{
    for (auto& tab : fModel->tabs())
        updateTabPage(*tab);
    updateSidebarRows();
}

void BrowserWindow::nameGroup(int64_t id)
{
    const auto* group = fModel->group(id);
    if (!group)
        return;
    auto* dialog = adw_alert_dialog_new("Name Group", nullptr);
    auto* entry = gtk_entry_new();
    // A new group's name, from what its tabs share (#723).
    gtk_editable_set_text(GTK_EDITABLE(entry), (group->title.empty() ? fModel->suggestedGroupName(id) : group->title).c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Group name");
    NameField(entry, "Group name");
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), entry);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "save", "_Save", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    g_object_set_data(G_OBJECT(dialog), "summit-group", GSIZE_TO_POINTER(static_cast<gsize>(id)));
    auto respond = +[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (g_strcmp0(response, "save"))
            return;
        auto* entry = GTK_WIDGET(g_object_get_data(G_OBJECT(dialog), "summit-entry"));
        const auto id = static_cast<int64_t>(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(dialog), "summit-group")));
        self->fModel->updateGroup(id, std::string(gtk_editable_get_text(GTK_EDITABLE(entry))), std::nullopt, std::nullopt);
    };
    g_signal_connect(dialog, "response", G_CALLBACK(respond), this);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), entry);
}

// ---------------------------------------------------------------- Responsive Design Mode

namespace {

struct ResponsiveBar {
    BrowserWindow* window;
    uint64_t tab;
    GtkWidget* box;
    GtkWidget* devices;
    GtkWidget* width;
    GtkWidget* height;
    GtkWidget* agents;
    GtkWidget* shown;
    bool updating = false;
};

GtkWidget* DropDown(const std::vector<std::string>& names)
{
    std::vector<const char*> strings;
    for (const auto& name : names)
        strings.push_back(name.c_str());
    strings.push_back(nullptr);
    auto* dropDown = gtk_drop_down_new_from_strings(strings.data());
    gtk_widget_set_valign(dropDown, GTK_ALIGN_CENTER);
    return dropDown;
}

// A control of the bar changed the tab's state (the tab may be gone).
void ResponsiveEdit(ResponsiveBar* bar, const std::function<void(summit::desktop::ResponsiveState&)>& edit)
{
    if (bar->updating)
        return;
    auto* tab = bar->window->window().find(bar->tab);
    if (!tab)
        return;
    auto state = tab->responsive();
    edit(state);
    browser().setResponsive(*tab, state);
}

} // namespace

void BrowserWindow::responsiveChanged(Tab& tab)
{
    using namespace summit::desktop;
    auto* container = tabContainer(tab);
    if (!container)
        return;
    auto* bar = static_cast<ResponsiveBar*>(g_object_get_data(G_OBJECT(container), "summit-responsive-state"));
    const auto& state = tab.responsive();
    if (!bar && state.active) {
        bar = new ResponsiveBar { this, tab.id() };
        g_object_set_data_full(G_OBJECT(container), "summit-responsive-state", bar, [](gpointer data) { delete static_cast<ResponsiveBar*>(data); });
        bar->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_add_css_class(bar->box, "toolbar");
        std::vector<std::string> names;
        for (const auto& device : ResponsiveDevices())
            names.push_back(std::string(device.name) + "  " + std::to_string(device.width) + "×" + std::to_string(device.height));
        names.push_back("Custom");
        bar->devices = DropDown(names);
        gtk_widget_set_tooltip_text(bar->devices, "Device");
        bar->width = gtk_spin_button_new_with_range(kResponsiveMinimum, kResponsiveMaximum, 1);
        bar->height = gtk_spin_button_new_with_range(kResponsiveMinimum, kResponsiveMaximum, 1);
        for (auto* spin : { bar->width, bar->height }) {
            gtk_widget_set_valign(spin, GTK_ALIGN_CENTER);
            gtk_editable_set_width_chars(GTK_EDITABLE(spin), 4);
        }
        gtk_widget_set_tooltip_text(bar->width, "Width (CSS pixels)");
        gtk_widget_set_tooltip_text(bar->height, "Height (CSS pixels)");
        auto* times = gtk_label_new("×");
        auto* rotate = gtk_button_new_from_icon_name("object-rotate-right-symbolic");
        gtk_widget_set_tooltip_text(rotate, "Rotate");
        gtk_widget_set_valign(rotate, GTK_ALIGN_CENTER);
        names.clear();
        for (const auto& agent : ResponsiveAgents())
            names.push_back(agent.name);
        bar->agents = DropDown(names);
        gtk_widget_set_tooltip_text(bar->agents, "User agent");
        bar->shown = gtk_label_new("");
        gtk_widget_add_css_class(bar->shown, "dim-label");
        gtk_widget_set_hexpand(bar->shown, TRUE);
        gtk_label_set_xalign(GTK_LABEL(bar->shown), 0);
        auto* exit = gtk_button_new_with_label("Exit");
        gtk_widget_set_valign(exit, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(exit, "Leave Responsive Design Mode");
        auto* title = gtk_label_new("Responsive Design Mode");
        gtk_widget_add_css_class(title, "heading");
        gtk_widget_set_margin_start(title, 6);
        for (auto* child : { title, bar->devices, bar->width, times, bar->height, rotate, bar->agents, bar->shown, exit })
            gtk_box_append(GTK_BOX(bar->box), child);
        gtk_widget_set_margin_end(exit, 6);
        gtk_box_prepend(GTK_BOX(container), bar->box);
        g_object_set_data(G_OBJECT(container), "summit-responsive-bar", bar->box);

        // Each control changes the tab's state (ResponsiveEdit).
        g_signal_connect(bar->devices, "notify::selected", G_CALLBACK(+[](GtkDropDown* dropDown, GParamSpec*, ResponsiveBar* bar) {
            const int index = static_cast<int>(gtk_drop_down_get_selected(dropDown));
            ResponsiveEdit(bar, [index](ResponsiveState& state) {
                const auto devices = ResponsiveDevices();
                if (index < 0 || index >= static_cast<int>(devices.size()))
                    return; // Custom: the size stays
                const bool landscape = state.width > state.height;
                state.device = index;
                state.width = landscape ? devices[index].height : devices[index].width;
                state.height = landscape ? devices[index].width : devices[index].height;
            });
        }), bar);
        auto sized = +[](GtkSpinButton*, ResponsiveBar* bar) {
            const int width = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(bar->width));
            const int height = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(bar->height));
            ResponsiveEdit(bar, [width, height](ResponsiveState& state) {
                state.width = width;
                state.height = height;
            });
        };
        g_signal_connect(bar->width, "value-changed", G_CALLBACK(sized), bar);
        g_signal_connect(bar->height, "value-changed", G_CALLBACK(sized), bar);
        g_signal_connect(rotate, "clicked", G_CALLBACK(+[](GtkButton*, ResponsiveBar* bar) {
            ResponsiveEdit(bar, [](ResponsiveState& state) { std::swap(state.width, state.height); });
        }), bar);
        g_signal_connect(bar->agents, "notify::selected", G_CALLBACK(+[](GtkDropDown* dropDown, GParamSpec*, ResponsiveBar* bar) {
            const auto index = gtk_drop_down_get_selected(dropDown);
            ResponsiveEdit(bar, [index](ResponsiveState& state) {
                const auto agents = ResponsiveAgents();
                if (index < agents.size())
                    state.agent = agents[index].id;
            });
        }), bar);
        g_signal_connect(exit, "clicked", G_CALLBACK(+[](GtkButton*, ResponsiveBar* bar) {
            ResponsiveEdit(bar, [](ResponsiveState& state) { state.active = false; });
        }), bar);
    }
    if (bar) {
        gtk_widget_set_visible(bar->box, state.active);
        bar->updating = true;
        const auto devices = ResponsiveDevices();
        gtk_drop_down_set_selected(GTK_DROP_DOWN(bar->devices), state.device >= 0 ? static_cast<guint>(state.device) : static_cast<guint>(devices.size()));
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(bar->width), state.width);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(bar->height), state.height);
        const auto agents = ResponsiveAgents();
        for (guint i = 0; i < agents.size(); ++i)
            if (state.agent == agents[i].id)
                gtk_drop_down_set_selected(GTK_DROP_DOWN(bar->agents), i);
        // The page's device pixel ratio stays the display's (as on air/OS).
        const int scale = gtk_widget_get_scale_factor(fWindow);
        gtk_label_set_text(GTK_LABEL(bar->shown), scale > 1 ? ("@" + std::to_string(scale) + "×").c_str() : "");
        bar->updating = false;
    }
    if (auto* widget = webWidget(tab))
        summit_web_view_widget_set_page_size(SUMMIT_WEB_VIEW_WIDGET(widget), state.active ? state.width : 0, state.active ? state.height : 0);
}

} // namespace summit::gnome
