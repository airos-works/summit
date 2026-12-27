// Summit for GNOME: extensions in a browser window (linux/common/Extensions.h):
// the actions' buttons in the header bar and their popups, adding an
// extension (from a file or a store page), and the list of extensions.
#include "Announce.h"
#include "BrowserWindow.h"
#include "PrivateDialogs.h"

#include "WebViewWidget.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Extensions;

namespace summit::gnome {

namespace {

constexpr const char* kExtensionKey = "summit-extension";
constexpr const char* kChromeWebStore = "https://chromewebstore.google.com/category/extensions";
constexpr const char* kFirefoxAddons = "https://addons.mozilla.org/firefox/extensions/";

Browser& browser()
{
    return Browser::shared();
}

// GMenu labels take "_" as a mnemonic.
std::string MenuLabel(const std::string& text)
{
    std::string label;
    for (char c : text) {
        if (c == '_')
            label += '_';
        label += c;
    }
    return label;
}

// An action's icon (unpremultiplied BGRA): the 32 pixel art when there is one.
GdkTexture* ActionTexture(const Extensions::Action& action)
{
    bool large = !action.icon32.empty();
    auto& pixels = large ? action.icon32 : action.icon16;
    if (pixels.empty())
        return nullptr;
    int size = large ? 32 : 16;
    GBytes* bytes = g_bytes_new(pixels.data(), pixels.size());
    GdkTexture* texture = gdk_memory_texture_new(size, size, GDK_MEMORY_B8G8R8A8, bytes, size * 4);
    g_bytes_unref(bytes);
    return texture;
}

void InstallStyle()
{
    static bool installed;
    if (installed)
        return;
    installed = true;
    auto* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider,
        ".summit-badge { font-size: 8pt; font-weight: bold; padding: 0 3px; border-radius: 7px;"
        " background-color: @accent_bg_color; color: @accent_fg_color; }"
        ".summit-action-letter { font-weight: bold; }");
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

// GTK finds a menu's submenus by their labels, and a second one with the same
// label ("Bitwarden" in "Bitwarden") cannot be opened: it gets a character
// nobody sees.
std::string SubmenuLabel(std::string label, std::set<std::string>& used)
{
    while (!used.insert(label).second)
        label += "\u200B";
    return label;
}

void AppendItems(GMenu* menu, const std::vector<Extensions::MenuItem>& items, std::set<std::string>& used)
{
    GMenu* part = g_menu_new();
    auto flush = [&] {
        if (g_menu_model_get_n_items(G_MENU_MODEL(part)))
            g_menu_append_section(menu, nullptr, G_MENU_MODEL(part));
        g_object_unref(part);
        part = g_menu_new();
    };
    for (auto& item : items) {
        if (item.separator) {
            flush();
            continue;
        }
        std::string label = MenuLabel((item.checkable && item.checked ? "✓ " : "") + item.title);
        if (!item.items.empty()) {
            GMenu* submenu = g_menu_new();
            label = SubmenuLabel(std::move(label), used);
            AppendItems(submenu, item.items, used);
            g_menu_append_submenu(part, label.c_str(), G_MENU_MODEL(submenu));
            g_object_unref(submenu);
            continue;
        }
        GMenuItem* entry = g_menu_item_new(label.c_str(), nullptr);
        if (item.enabled && item.token)
            g_menu_item_set_action_and_target_value(entry, "win.extension-item", g_variant_new_uint64(item.token));
        else
            g_menu_item_set_detailed_action(entry, "win.extension-item-off");
        g_menu_append_item(part, entry);
        g_object_unref(entry);
    }
    flush();
    g_object_unref(part);
}

// Runs after the signal being handled: the list it changes is rebuilt.
void Later(std::function<void()> work)
{
    g_idle_add_once([](gpointer data) {
        std::unique_ptr<std::function<void()>> work(static_cast<std::function<void()>*>(data));
        (*work)();
    }, new std::function<void()>(std::move(work)));
}

const char* Identifier(gpointer widget)
{
    return static_cast<const char*>(g_object_get_data(G_OBJECT(widget), kExtensionKey));
}

void SetIdentifier(GtkWidget* widget, const std::string& identifier)
{
    g_object_set_data_full(G_OBJECT(widget), kExtensionKey, g_strdup(identifier.c_str()), g_free);
}

std::string Escaped(const std::string& text)
{
    gchar* escaped = g_markup_escape_text(text.c_str(), -1);
    std::string result = escaped;
    g_free(escaped);
    return result;
}

// The extensions whose site access the person opened in the list (kept
// while the list is rebuilt).
std::set<std::string> sSiteAccessOpen;

constexpr const char* kSiteModes[] = { "click", "sites", "all" };

// "Site access" (#446) of a running extension, as air/OS's Extensions window:
// when it may read and change sites, the sites it has (for a day or always),
// a site to add, and its user scripts.
void AddSiteAccessRows(GtkWidget* group, const Extensions::Installed& extension, const Extensions::SiteAccess& state)
{
    const auto mode = state.mode();
    const bool asks = !state.requested.empty();
    auto* expander = adw_expander_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(expander), "Site access");
    std::string summary = !state.error.empty() ? state.error
        : !asks ? (state.granted.empty() ? "It asks for no sites." : "Only on the sites you allowed when it asked.")
        : mode == "click" ? "When you click it: it gets a site when you click its button there, until you leave the site."
        : mode == "sites" ? "Only on the sites listed. On others, click its button to let it in."
        : "On every site it asks for.";
    adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(expander), Escaped(summary).c_str());
    adw_expander_row_set_expanded(ADW_EXPANDER_ROW(expander), sSiteAccessOpen.contains(extension.identifier));
    SetIdentifier(expander, extension.identifier);
    g_signal_connect(expander, "notify::expanded", G_CALLBACK(+[](AdwExpanderRow* row, GParamSpec*, gpointer) {
        if (adw_expander_row_get_expanded(row))
            sSiteAccessOpen.insert(Identifier(row));
        else
            sSiteAccessOpen.erase(Identifier(row));
    }), nullptr);
    // Of one that asks only later (#1055) too.
    auto addGranted = [&] {
        const double now = static_cast<double>(std::time(nullptr)) * 1000;
        for (auto& [origin, expires] : state.granted) {
            auto* site = adw_action_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(site), Escaped(origin).c_str());
            if (expires > 0) {
                double hours = std::max(0.0, (expires - now) / 3600000);
                adw_action_row_set_subtitle(ADW_ACTION_ROW(site),
                    hours < 1 ? "Less than an hour left" : (std::to_string(static_cast<int>(std::ceil(hours))) + " hours left").c_str());
            }
            auto* remove = gtk_button_new_from_icon_name("list-remove-symbolic");
            gtk_widget_set_tooltip_text(remove, "Remove This Site");
            gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
            gtk_widget_add_css_class(remove, "flat");
            SetIdentifier(remove, extension.identifier);
            g_object_set_data_full(G_OBJECT(remove), "summit-origin", g_strdup(origin.c_str()), g_free);
            g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
                std::string identifier = Identifier(button);
                std::string origin = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-origin"));
                Later([identifier, origin] { browser().extensions().revokeSite(identifier, origin); });
            }), nullptr);
            adw_action_row_add_suffix(ADW_ACTION_ROW(site), remove);
            adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), site);
        }
    };
    if (asks) {
        auto* choices = gtk_string_list_new(nullptr);
        for (const char* label : { "When you click it", "On specific sites", "On all sites it asks for" })
            gtk_string_list_append(choices, label);
        auto* modeRow = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(modeRow), "Can read and change sites");
        adw_combo_row_set_model(ADW_COMBO_ROW(modeRow), G_LIST_MODEL(choices));
        g_object_unref(choices);
        for (guint i = 0; i < std::size(kSiteModes); ++i) {
            if (mode == kSiteModes[i])
                adw_combo_row_set_selected(ADW_COMBO_ROW(modeRow), i);
        }
        SetIdentifier(modeRow, extension.identifier);
        g_signal_connect(modeRow, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
            guint selected = adw_combo_row_get_selected(row);
            if (selected >= std::size(kSiteModes))
                return;
            std::string identifier = Identifier(row);
            Later([identifier, selected] { browser().extensions().setSiteAccessMode(identifier, kSiteModes[selected]); });
        }), nullptr);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), modeRow);
        addGranted();
        // A site to allow, always or for one day (as Safari).
        auto* add = adw_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(add), "Allow on a site (example.com)");
        adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(add), TRUE);
        auto* oneDay = gtk_check_button_new_with_label("For one day");
        gtk_widget_set_valign(oneDay, GTK_ALIGN_CENTER);
        adw_entry_row_add_suffix(ADW_ENTRY_ROW(add), oneDay);
        g_object_set_data(G_OBJECT(add), "summit-one-day", oneDay);
        SetIdentifier(add, extension.identifier);
        g_signal_connect(add, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
            std::string identifier = Identifier(row);
            std::string site = gtk_editable_get_text(GTK_EDITABLE(row));
            bool oneDay = gtk_check_button_get_active(GTK_CHECK_BUTTON(g_object_get_data(G_OBJECT(row), "summit-one-day")));
            Later([identifier, site, oneDay] { browser().extensions().allowSite(identifier, site, oneDay); });
        }), nullptr);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), add);
    }
    if (!asks)
        addGranted();
    // What it asked for later and got: it can be taken back.
    for (const auto& permission : state.added) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), Escaped(Extensions::permissionText(permission)).c_str());
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "Allowed when it asked");
        auto* remove = gtk_button_new_from_icon_name("list-remove-symbolic");
        gtk_widget_set_tooltip_text(remove, "No Longer Allow");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(remove, "flat");
        SetIdentifier(remove, extension.identifier);
        g_object_set_data_full(G_OBJECT(remove), "summit-permission", g_strdup(permission.c_str()), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
            std::string identifier = Identifier(button);
            std::string permission = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-permission"));
            Later([identifier, permission] { browser().extensions().revokePermission(identifier, permission); });
        }), nullptr);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), row);
    }
    // userScripts: off until the person turns it on, as in Chrome and Firefox.
    if (state.userScriptsRequested) {
        auto* scripts = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(scripts), "Allow user scripts");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(scripts), "Lets it run scripts you add to it on the sites it may change.");
        adw_switch_row_set_active(ADW_SWITCH_ROW(scripts),
            std::find(state.permissions.begin(), state.permissions.end(), "userScripts") != state.permissions.end());
        SetIdentifier(scripts, extension.identifier);
        g_signal_connect(scripts, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
            std::string identifier = Identifier(row);
            bool allowed = adw_switch_row_get_active(row);
            Later([identifier, allowed] { browser().extensions().setUserScriptsAllowed(identifier, allowed); });
        }), nullptr);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), scripts);
    }
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), expander);
}

} // namespace

// As other browsers: an extension with one item shows it in the menu itself
// (Bitwarden's has a submenu of its own), one with more a submenu named after
// the extension.
void AppendExtensionMenus(GMenu* menu, const std::vector<Extensions::ExtensionMenu>& menus)
{
    std::set<std::string> used;
    for (auto& extension : menus) {
        if (extension.items.size() == 1)
            AppendItems(menu, extension.items, used);
        else if (!extension.items.empty()) {
            GMenu* submenu = g_menu_new();
            const auto label = SubmenuLabel(MenuLabel(extension.name), used);
            AppendItems(submenu, extension.items, used);
            g_menu_append_submenu(menu, label.c_str(), G_MENU_MODEL(submenu));
            g_object_unref(submenu);
        }
    }
}

void BrowserWindow::installExtensionActions()
{
    InstallStyle();
    auto add = [this](const char* name, const GVariantType* type, GCallback callback, bool enabled = true) {
        GSimpleAction* action = g_simple_action_new(name, type);
        g_simple_action_set_enabled(action, enabled);
        if (callback)
            g_signal_connect(action, "activate", callback, this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    };
    add("extensions", nullptr, G_CALLBACK(+[](GSimpleAction*, GVariant*, BrowserWindow* self) { self->showExtensions(); }));
    add("extension-item", G_VARIANT_TYPE_UINT64, G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, BrowserWindow*) {
        browser().extensions().performContextMenuItem(g_variant_get_uint64(parameter));
    }));
    add("extension-item-off", nullptr, nullptr, false);
}

void BrowserWindow::toast(const std::string& text, int seconds)
{
    auto* toast = adw_toast_new(text.c_str());
    adw_toast_set_timeout(toast, seconds);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(g_object_get_data(G_OBJECT(fWindow), "summit-toasts")), toast);
}

// ---------------------------------------------------------------- actions

void BrowserWindow::extensionActionsChanged()
{
    if (!fActionButtons || !fModel)
        return;
    // A badge or icon change can rebuild these buttons while a popup is open.
    for (auto* box : { fActionButtons, fTabActions, fBookmarkActions, fMenuActions }) {
        for (auto* child = gtk_widget_get_first_child(box); child;) {
            auto* next = gtk_widget_get_next_sibling(child);
            if (GTK_IS_BUTTON(child) && child != fNewTabButton) gtk_box_remove(GTK_BOX(box), child);
            child = next;
        }
    }
    bool hasBookmarkAction = false;
    for (auto& action : browser().extensions().actions(*fModel)) {
        auto* box = fActionButtons;
        if (action.area == "tabstrip") box = fTabActions;
        else if (action.area == "personaltoolbar") {
            box = fBookmarkActions;
            hasBookmarkAction = true;
        }
        else if (action.area == "menupanel" || narrow()) box = fMenuActions;
        auto* button = gtk_button_new();
        gtk_widget_add_css_class(button, "flat");
        gtk_widget_set_tooltip_text(button, action.title.c_str());
        gtk_widget_set_sensitive(button, action.enabled);
        auto* overlay = gtk_overlay_new();
        GtkWidget* icon;
        if (GdkTexture* texture = ActionTexture(action)) {
            icon = gtk_image_new_from_paintable(GDK_PAINTABLE(texture));
            gtk_image_set_pixel_size(GTK_IMAGE(icon), 16);
            g_object_unref(texture);
        } else {
            // No icon: the name's first letter.
            gchar* letter = g_utf8_substring(action.name.c_str(), 0, 1);
            icon = gtk_label_new(letter);
            gtk_widget_add_css_class(icon, "summit-action-letter");
            g_free(letter);
        }
        gtk_overlay_set_child(GTK_OVERLAY(overlay), icon);
        if (!action.badge.empty()) {
            auto* badge = gtk_label_new(action.badge.c_str());
            gtk_widget_add_css_class(badge, "summit-badge");
            gtk_widget_set_halign(badge, GTK_ALIGN_END);
            gtk_widget_set_valign(badge, GTK_ALIGN_END);
            gtk_widget_set_margin_end(badge, -8);
            gtk_widget_set_margin_bottom(badge, -6);
            gtk_widget_set_can_target(badge, FALSE);
            gtk_overlay_add_overlay(GTK_OVERLAY(overlay), badge);
        }
        if (box == fMenuActions) {
            auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            gtk_box_append(GTK_BOX(row), overlay);
            gtk_box_append(GTK_BOX(row), gtk_label_new(action.title.c_str()));
            gtk_button_set_child(GTK_BUTTON(button), row);
        } else gtk_button_set_child(GTK_BUTTON(button), overlay);
        g_object_set_data_full(G_OBJECT(button), kExtensionKey, g_strdup(action.extension.c_str()), g_free);
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            if (!self->fModel)
                return;
            std::string extension = static_cast<const char*>(g_object_get_data(G_OBJECT(button), kExtensionKey));
            for (auto& action : browser().extensions().actions(*self->fModel)) {
                if (action.extension == extension) {
                    if (gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_POPOVER)) gtk_menu_button_popdown(GTK_MENU_BUTTON(self->fActionMenuButton));
                    browser().extensions().activate(action, *self->fModel);
                    return;
                }
            }
        }), this);
        gtk_box_append(GTK_BOX(box), button);
    }
    gtk_widget_set_visible(fBookmarkActions, fModel->type() != "popup" && hasBookmarkAction);
    updateBookmarksBar();
    gtk_widget_set_visible(fActionMenuButton, gtk_widget_get_first_child(fMenuActions) != nullptr);
}

void BrowserWindow::showExtensionPopup(const Extensions::Popup& popup)
{
    // Its button may be in hidden bars (Compact Mode, a keyboard command).
    const auto serial = ++fPopupSerial;
    withChrome([this, serial, popup] {
        if (serial == fPopupSerial)
            openExtensionPopup(popup);
    });
}

void BrowserWindow::openExtensionPopup(const Extensions::Popup& popup)
{
    if (fPopup) {
        gtk_widget_unparent(fPopup);
        fPopup = nullptr;
    }
    // Keep the popup outside the bars so its size cannot displace its own button.
    GtkWidget* anchor = fActionButtons;
    for (auto* box : { fActionButtons, fTabActions, fBookmarkActions, fMenuActions }) {
        for (auto* child = gtk_widget_get_first_child(box); child; child = gtk_widget_get_next_sibling(child)) {
            auto* extension = static_cast<const char*>(g_object_get_data(G_OBJECT(child), kExtensionKey));
            if (extension && popup.extension == extension) {
                anchor = box == fMenuActions ? fActionMenuButton : child;
                break;
            }
        }
        if (anchor != fActionButtons) break;
    }
    // Where the keys go again when it closes: not to a button of these bars.
    auto* focus = gtk_window_get_focus(GTK_WINDOW(fWindow));
    for (auto* box : { fActionButtons, fTabActions, fBookmarkActions, fMenuActions, fActionMenuButton })
        if (focus && (focus == box || gtk_widget_is_ancestor(focus, box))) focus = nullptr;
    g_set_weak_pointer(&fPopupFocus, focus);
    fPopup = gtk_popover_new();
    gtk_overlay_add_overlay(GTK_OVERLAY(fActionOverlay), fPopup);
    gtk_popover_set_position(GTK_POPOVER(fPopup), GTK_POS_BOTTOM);
    graphene_rect_t bounds;
    if (gtk_widget_compute_bounds(anchor, fActionOverlay, &bounds)) {
        GdkRectangle at { static_cast<int>(bounds.origin.x), static_cast<int>(bounds.origin.y),
            static_cast<int>(bounds.size.width), static_cast<int>(bounds.size.height) };
        gtk_popover_set_pointing_to(GTK_POPOVER(fPopup), &at);
    }
    auto* view = summit_web_view_widget_new(popup.view);
    installPageDrops(view);
    gtk_widget_set_size_request(view, 360, 120);
    auto* column = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    auto* notice = gtk_label_new(summit::kPreparingRules);
    gtk_widget_set_visible(notice, browser().extensions().popupPreparingRules());
    gtk_box_append(GTK_BOX(column), notice);
    gtk_box_append(GTK_BOX(column), view);
    gtk_popover_set_child(GTK_POPOVER(fPopup), column);
    auto timer = g_timeout_add(500, [](gpointer label) -> gboolean {
        gtk_widget_set_visible(GTK_WIDGET(label), browser().extensions().popupPreparingRules());
        return G_SOURCE_CONTINUE;
    }, notice);
    g_object_set_data_full(G_OBJECT(notice), "rulesTimer", GUINT_TO_POINTER(timer), [](gpointer id) {
        g_source_remove(GPOINTER_TO_UINT(id));
    });
    gtk_widget_add_css_class(fPopup, "menu");
    g_signal_connect(fPopup, "closed", G_CALLBACK(+[](GtkPopover* popover, BrowserWindow* self) {
        // The person clicked elsewhere or pressed Escape: the popup goes
        // (Extensions then asks this window to take its widget away).
        if (self->fPopup != GTK_WIDGET(popover))
            return;
        self->fPopupLeft = true; // GTK has already given the keys to some other widget
        g_idle_add_once([](gpointer) { browser().extensions().closePopup(); }, nullptr);
    }), this);
    gtk_popover_popup(GTK_POPOVER(fPopup));
    gtk_widget_grab_focus(view);
}

void BrowserWindow::resizeExtensionPopup(const Extensions::Popup&, int width, int height)
{
    if (!fPopup)
        return;
    if (auto* column = gtk_popover_get_child(GTK_POPOVER(fPopup)))
        gtk_widget_set_size_request(gtk_widget_get_last_child(column), width, height);
}

void BrowserWindow::closeExtensionPopup(const Extensions::Popup&)
{
    ++fPopupSerial;
    if (!fPopup)
        return;
    auto* popover = fPopup;
    fPopup = nullptr;
    auto* focus = gtk_window_get_focus(GTK_WINDOW(fWindow));
    const bool had = std::exchange(fPopupLeft, false) || !focus || gtk_widget_is_ancestor(focus, popover);
    gtk_popover_popdown(GTK_POPOVER(popover));
    if (had) {
        gtk_window_set_focus(GTK_WINDOW(fWindow), nullptr);
        if (!fPopupFocus || !gtk_widget_get_mapped(fPopupFocus) || !gtk_widget_grab_focus(fPopupFocus))
            focusPage();
    }
    g_clear_weak_pointer(&fPopupFocus);
    g_idle_add_once([](gpointer data) {
        if (gtk_widget_get_parent(GTK_WIDGET(data)))
            gtk_widget_unparent(GTK_WIDGET(data));
        g_object_unref(data);
    }, g_object_ref(popover));
}

// ---------------------------------------------------------------- adding and listing

void BrowserWindow::showExtensionApproval(const Extensions::Pending& pending)
{
    std::string heading = "Add “" + pending.name + "”?";
    std::string body;
    auto access = Extensions::describeAccess(pending);
    if (access.empty())
        body = "It asks for no special access.";
    else {
        body = "It can:";
        for (auto& line : access)
            body += "\n• " + line;
    }
    auto* dialog = adw_alert_dialog_new(heading.c_str(), body.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "add", "_Add Extension", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "add", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer) {
        browser().extensions().approve(!g_strcmp0(response, "add"));
    }), nullptr);
    present();
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

std::function<void()> BrowserWindow::askExtensionAccess(const std::string& heading, const std::string& text, std::function<void(bool)> answer)
{
    auto* dialog = adw_alert_dialog_new(heading.c_str(), text.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "deny", "_Don't Allow", "allow", "_Allow", nullptr);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "deny");
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "deny");
    using Answer = std::function<void(bool)>;
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        if (auto once = std::exchange(*static_cast<Answer*>(data), { }))
            once(!g_strcmp0(response, "allow"));
    }), new Answer(std::move(answer)), [](gpointer data, GClosure*) {
        // Without an answer (the window went away): no.
        std::unique_ptr<Answer> answer(static_cast<Answer*>(data));
        if (*answer)
            (*answer)(false);
    }, GConnectFlags(0));
    present();
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
    auto* weak = g_new0(GWeakRef, 1);
    g_weak_ref_init(weak, dialog);
    std::shared_ptr<GWeakRef> held(weak, [](GWeakRef* weak) {
        g_weak_ref_clear(weak);
        g_free(weak);
    });
    return [held] {
        if (auto* dialog = static_cast<GtkWidget*>(g_weak_ref_get(held.get()))) {
            adw_dialog_force_close(ADW_DIALOG(dialog));
            g_object_unref(dialog);
        }
    };
}

void ConfirmOver(GtkWidget* parent, const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer)
{
    auto* dialog = adw_alert_dialog_new(title.c_str(), message.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "accept", accept.c_str(), nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "accept", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
    auto* callback = new std::function<void(bool)>(std::move(answer));
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        auto& answer = *static_cast<std::function<void(bool)>*>(data);
        if (answer) {
            auto once = std::move(answer);
            answer = nullptr;
            once(!g_strcmp0(response, "accept"));
        }
    }), callback, [](gpointer data, GClosure*) { delete static_cast<std::function<void(bool)>*>(data); }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), parent);
}

void BrowserWindow::confirm(const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer)
{
    present();
    ConfirmOver(fWindow, title, message, accept, std::move(answer));
}

void BrowserWindow::confirmWithOption(const std::string& title, const std::string& message, const std::string& accept,
    const std::string& option, std::function<void(bool, bool)> answer)
{
    auto* dialog = adw_alert_dialog_new(title.c_str(), message.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "accept", accept.c_str(), nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "accept", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
    GtkWidget* check = nullptr;
    if (!option.empty()) {
        check = gtk_check_button_new_with_label(option.c_str());
        gtk_widget_set_halign(check, GTK_ALIGN_CENTER);
        adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), check);
    }
    struct Pending {
        std::function<void(bool, bool)> answer;
        GtkWidget* check;
    };
    auto* pending = new Pending { std::move(answer), check };
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        auto& pending = *static_cast<Pending*>(data);
        if (pending.answer) {
            auto once = std::move(pending.answer);
            pending.answer = nullptr;
            once(!g_strcmp0(response, "accept"), pending.check && gtk_check_button_get_active(GTK_CHECK_BUTTON(pending.check)));
        }
    }), pending, [](gpointer data, GClosure*) {
        // Closed without an answer (the window went away): cancelled.
        auto* pending = static_cast<Pending*>(data);
        if (pending->answer)
            pending->answer(false, false);
        delete pending;
    }, GConnectFlags(0));
    // An open popover would keep the keyboard (the list of downloads).
    if (fDownloadsButton)
        gtk_menu_button_popdown(GTK_MENU_BUTTON(fDownloadsButton));
    present();
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void BrowserWindow::blockingNotice(const std::string& text, bool closable)
{
    // Hidden, too: a banner that only slid away is still there for screen readers.
    if (text.empty()) {
        adw_banner_set_revealed(ADW_BANNER(fBlockingBanner), FALSE);
        gtk_widget_set_visible(fBlockingBanner, FALSE);
        return;
    }
    const bool changed = !gtk_widget_get_visible(fBlockingBanner) || text != adw_banner_get_title(ADW_BANNER(fBlockingBanner));
    adw_banner_set_title(ADW_BANNER(fBlockingBanner), text.c_str());
    adw_banner_set_button_label(ADW_BANNER(fBlockingBanner), closable ? "_Dismiss" : nullptr);
    gtk_widget_set_visible(fBlockingBanner, TRUE);
    adw_banner_set_revealed(ADW_BANNER(fBlockingBanner), TRUE);
    if (changed)
        Announce(GTK_ACCESSIBLE(fWindow), text.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

void BrowserWindow::extensionStatus(const std::string& status)
{
    // With the Extensions dialog open, it says it (the dialog covers the
    // window's toasts, and the window is not active right after a file
    // chooser closed); the line stays until the next status or Dismiss.
    if (fExtensionsBanner) {
        adw_banner_set_title(ADW_BANNER(fExtensionsBanner), status.c_str());
        adw_banner_set_revealed(ADW_BANNER(fExtensionsBanner), !status.empty());
        return;
    }
    // Else the active window says it.
    if (!status.empty() && gtk_window_is_active(GTK_WINDOW(fWindow)))
        toast(status);
}

void BrowserWindow::updateAvailable(const std::string& version, const std::string& page)
{
    // Until dismissed (#481): the release page has the packages.
    auto* toast = adw_toast_new(("Summit " + version + " is out").c_str());
    adw_toast_set_timeout(toast, 0);
    adw_toast_set_button_label(toast, "Download");
    g_object_set_data_full(G_OBJECT(toast), "summit-page", g_strdup(page.c_str()), g_free);
    g_signal_connect(toast, "button-clicked", G_CALLBACK(+[](AdwToast* toast, BrowserWindow* self) {
        self->window().newTab(static_cast<const char*>(g_object_get_data(G_OBJECT(toast), "summit-page")));
    }), this);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(g_object_get_data(G_OBJECT(fWindow), "summit-toasts")), toast);
}

void BrowserWindow::sidebarChanged(WebKitWebView* view, const std::string& title)
{
    if (!fSidebarBox)
        return;
    gtk_label_set_text(GTK_LABEL(fSidebarTitle), title.c_str());
    if (view && view == fSidebarView)
        return;
    if (fSidebarPage) {
        gtk_box_remove(GTK_BOX(fSidebarBox), fSidebarPage);
        fSidebarPage = nullptr;
    }
    fSidebarView = view;
    if (!view) {
        gtk_widget_set_visible(fSidebarBox, FALSE);
        return;
    }
    fSidebarPage = summit_web_view_widget_new(view);
    installPageDrops(fSidebarPage);
    gtk_widget_set_vexpand(fSidebarPage, TRUE);
    gtk_box_append(GTK_BOX(fSidebarBox), fSidebarPage);
    gtk_widget_set_visible(fSidebarBox, !fFullscreenPage);
}

void BrowserWindow::extensionsChanged()
{
    const auto& installed = browser().extensions().installed();
    if (fOptionsCard && std::none_of(installed.begin(), installed.end(), [this](const auto& item) {
        return item.identifier == fOptionsIdentifier && item.loaded;
    }))
        closeExtensionOptions();
    if (fExtensionsDialog)
        fillExtensionsList();
}

void BrowserWindow::showExtensions()
{
    if (fExtensionsDialog) {
        adw_dialog_present(ADW_DIALOG(fExtensionsDialog), fWindow);
        return;
    }
    auto* dialog = adw_dialog_new();
    adw_dialog_set_title(ADW_DIALOG(dialog), "Extensions");
    adw_dialog_set_content_width(ADW_DIALOG(dialog), 560);
    adw_dialog_set_content_height(ADW_DIALOG(dialog), 520);
    auto* toolbar = adw_toolbar_view_new();
    auto* header = adw_header_bar_new();
    auto* add = gtk_button_new_with_mnemonic("_Add from File…");
    g_signal_connect(add, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
        auto* chooser = gtk_file_dialog_new();
        gtk_file_dialog_set_title(chooser, "Add Extension");
        auto* filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, "Extensions (.xpi, .crx, .zip)");
        for (const char* pattern : { "*.xpi", "*.crx", "*.zip" })
            gtk_file_filter_add_pattern(filter, pattern);
        auto* filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
        g_list_store_append(filters, filter);
        gtk_file_dialog_set_filters(chooser, G_LIST_MODEL(filters));
        gtk_file_dialog_set_default_filter(chooser, filter);
        g_object_unref(filters);
        g_object_unref(filter);
        if (auto quiet = PrivateDialogs::For(self->fModel->isPrivate()))
            g_object_set_data_full(G_OBJECT(chooser), "summit-private", new std::shared_ptr<PrivateDialogs>(quiet),
                [](gpointer data) { delete static_cast<std::shared_ptr<PrivateDialogs>*>(data); });
        gtk_file_dialog_open(chooser, GTK_WINDOW(self->fWindow), nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* self = static_cast<BrowserWindow*>(data);
            GFile* file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, nullptr);
            if (!file)
                return;
            if (auto* quiet = static_cast<std::shared_ptr<PrivateDialogs>*>(g_object_get_data(source, "summit-private")))
                (*quiet)->chose(file);
            if (char* path = g_file_get_path(file)) {
                browser().extensions().install(path, self->fModel);
                g_free(path);
            }
            g_object_unref(file);
        }, self);
        g_object_unref(chooser);
    }), this);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), add);
    // Updates from the Chrome Web Store and Firefox Add-ons (#481): daily by themselves, or now.
    auto* check = gtk_button_new_with_mnemonic("_Check for Updates");
    g_signal_connect(check, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { browser().extensions().checkForUpdates(); }), nullptr);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), check);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);
    // What adding, removing or updating an extension came to.
    fExtensionsBanner = adw_banner_new("");
    adw_banner_set_use_markup(ADW_BANNER(fExtensionsBanner), FALSE);
    adw_banner_set_button_label(ADW_BANNER(fExtensionsBanner), "_Dismiss");
    g_signal_connect(fExtensionsBanner, "button-clicked", G_CALLBACK(+[](AdwBanner* banner, gpointer) {
        adw_banner_set_revealed(banner, FALSE);
    }), nullptr);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), fExtensionsBanner);
    fExtensionsPage = adw_preferences_page_new();
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), fExtensionsPage);

    // Where to find more.
    auto* stores = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(stores), "Get Extensions");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(stores),
        "Summit adds extensions from their store pages: open one and choose Add to Summit.");
    for (auto [title, url] : { std::pair { "Chrome Web Store", kChromeWebStore }, std::pair { "Firefox Add-ons", kFirefoxAddons } }) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), gtk_image_new_from_icon_name("adw-external-link-symbolic"));
        g_object_set_data(G_OBJECT(row), "summit-url", const_cast<char*>(url));
        g_signal_connect(row, "activated", G_CALLBACK(+[](AdwActionRow* row, BrowserWindow* self) {
            self->fModel->newTab(static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-url")), true);
            adw_dialog_close(ADW_DIALOG(self->fExtensionsDialog));
        }), this);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(stores), row);
    }
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(fExtensionsPage), ADW_PREFERENCES_GROUP(stores));

    fExtensionsStack = gtk_stack_new();
    gtk_stack_add_named(GTK_STACK(fExtensionsStack), toolbar, "list");
    adw_dialog_set_child(ADW_DIALOG(dialog), fExtensionsStack);
    fExtensionsDialog = GTK_WIDGET(dialog);
    g_signal_connect(dialog, "closed", G_CALLBACK(+[](AdwDialog*, BrowserWindow* self) {
        self->fExtensionsStack = nullptr;
        self->fOptionsCard = nullptr;
        self->fOptionsIdentifier.clear();
        self->fExtensionsDialog = nullptr;
        self->fExtensionsPage = nullptr;
        self->fExtensionsGroup = nullptr;
        self->fExtensionsBanner = nullptr;
    }), this);
    fillExtensionsList();
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void BrowserWindow::closeExtensionOptions()
{
    if (!fOptionsCard) return;
    gtk_stack_set_visible_child_name(GTK_STACK(fExtensionsStack), "list");
    gtk_stack_remove(GTK_STACK(fExtensionsStack), fOptionsCard);
    fOptionsCard = nullptr;
    fOptionsIdentifier.clear();
}

bool BrowserWindow::showExtensionOptions(const std::string& identifier, const std::string& url)
{
    showExtensions();
    if (fOptionsCard && fOptionsIdentifier == identifier && fOptionsURL == url) return true;
    auto* page = browser().extensions().makeOptionsView(identifier, url);
    if (!page) return false;
    closeExtensionOptions();
    fOptionsCard = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* back = gtk_button_new_with_label("Back to Extensions");
    gtk_widget_set_halign(back, GTK_ALIGN_START);
    g_signal_connect(back, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
        self->closeExtensionOptions();
    }), this);
    gtk_box_append(GTK_BOX(fOptionsCard), back);
    auto* view = summit_web_view_widget_new(page);
    installPageDrops(view);
    g_object_unref(page);
    gtk_widget_set_vexpand(view, TRUE);
    gtk_box_append(GTK_BOX(fOptionsCard), view);
    fOptionsIdentifier = identifier;
    fOptionsURL = url;
    gtk_stack_add_named(GTK_STACK(fExtensionsStack), fOptionsCard, "options");
    gtk_stack_set_visible_child(GTK_STACK(fExtensionsStack), fOptionsCard);
    return true;
}

void BrowserWindow::fillExtensionsList()
{
    if (!fExtensionsPage)
        return;
    // An on/off switch with the keyboard focus keeps it across the rebuild.
    std::string focused;
    if (fExtensionsDialog) {
        // Or the switch a rebuild before this one is still to focus.
        auto* focus = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(fExtensionsDialog), "summit-refocus"));
        if (!focus)
            focus = adw_dialog_get_focus(ADW_DIALOG(fExtensionsDialog));
        if (focus && GTK_IS_SWITCH(focus) && g_object_get_data(G_OBJECT(focus), kExtensionKey))
            focused = Identifier(focus);
    }
    GtkWidget* refocus = nullptr;
    if (fExtensionsGroup)
        adw_preferences_page_remove(ADW_PREFERENCES_PAGE(fExtensionsPage), ADW_PREFERENCES_GROUP(fExtensionsGroup));
    fExtensionsGroup = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(fExtensionsGroup), "Installed");
    auto& extensions = browser().extensions();
    if (!extensions.ready())
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(fExtensionsGroup), "Extensions are not available in this build.");
    else if (extensions.installed().empty())
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(fExtensionsGroup), "No extensions are installed.");
    for (auto& extension : extensions.installed()) {
        auto* row = adw_action_row_new();
        gchar* title = g_markup_escape_text(extension.name.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        g_free(title);
        std::string subtitle = extension.version;
        if (!extension.entry.blockReason.empty() && !extension.entry.blockOverridden)
            subtitle += " — " + extension.entry.blockReason;
        else if (!extension.error.empty())
            subtitle += " — " + extension.error;
        else if (!extension.loaded)
            subtitle += " — starting…";
        else if (const auto reason = extensions.blockingFaultReason(extension.identifier); !reason.empty())
            subtitle += " — " + reason;
        gchar* escaped = g_markup_escape_text(subtitle.c_str(), -1);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), escaped);
        g_free(escaped);
        // On or off (as air/OS's list): off unloads it and keeps it installed.
        auto* onOff = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(onOff), extension.entry.enabled);
        gtk_widget_set_valign(onOff, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(onOff, extension.entry.enabled ? "Turn Off" : "Turn On");
        gtk_accessible_update_property(GTK_ACCESSIBLE(onOff), GTK_ACCESSIBLE_PROPERTY_LABEL,
            ("Turn " + extension.name + " on or off").c_str(), -1);
        SetIdentifier(onOff, extension.identifier);
        g_signal_connect(onOff, "state-set", G_CALLBACK(+[](GtkSwitch* toggle, gboolean on, gpointer) -> gboolean {
            std::string identifier = Identifier(toggle);
            // Later: the list is rebuilt when the extension changes.
            Later([identifier, on] { browser().extensions().setEnabledByPerson(identifier, on); });
            return FALSE;
        }), nullptr);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), onOff);
        if (extension.identifier == focused)
            refocus = onOff;
        auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_tooltip_text(remove, "Remove");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(remove, "flat");
        g_object_set_data_full(G_OBJECT(remove), kExtensionKey, g_strdup(extension.identifier.c_str()), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
            browser().extensions().remove(static_cast<const char*>(g_object_get_data(G_OBJECT(button), kExtensionKey)));
        }), nullptr);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(fExtensionsGroup), row);
        // Whether it runs in private windows (off unless the person allows it).
        auto* privateRow = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(privateRow), "Run in private windows");
        adw_switch_row_set_active(ADW_SWITCH_ROW(privateRow), extension.entry.allowPrivateBrowsing);
        gtk_widget_set_sensitive(privateRow, !extension.entry.restrictPrivateBrowsing.value_or(false));
        g_object_set_data_full(G_OBJECT(privateRow), kExtensionKey, g_strdup(extension.identifier.c_str()), g_free);
        g_signal_connect(privateRow, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
            std::string identifier = static_cast<const char*>(g_object_get_data(G_OBJECT(row), kExtensionKey));
            bool allowed = adw_switch_row_get_active(row);
            // Later: the list is rebuilt when the extension changes.
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<std::pair<std::string, bool>> change(static_cast<std::pair<std::string, bool>*>(data));
                browser().extensions().setAllowedInPrivate(change->first, change->second);
            }, new std::pair<std::string, bool>(identifier, allowed));
        }), nullptr);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(fExtensionsGroup), privateRow);
        // Whether new versions from its store install by themselves (as
        // air/OS's); one added from a file has no store.
        auto* updateSwitch = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(updateSwitch), "Update automatically");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(updateSwitch), extension.entry.source.empty()
            ? "Added from a file: there is no store to update it from."
            : "Versions that ask for more access wait for you.");
        adw_switch_row_set_active(ADW_SWITCH_ROW(updateSwitch), extension.entry.autoUpdate && !extension.entry.source.empty());
        gtk_widget_set_sensitive(updateSwitch, !extension.entry.source.empty());
        SetIdentifier(updateSwitch, extension.identifier);
        g_signal_connect(updateSwitch, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
            std::string identifier = Identifier(row);
            bool automatic = adw_switch_row_get_active(row);
            // Later: the list is rebuilt when the extension changes.
            Later([identifier, automatic] { browser().extensions().setAutoUpdate(identifier, automatic); });
        }), nullptr);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(fExtensionsGroup), updateSwitch);
        // A newer version that asks for more access waits for Update (#481).
        if (auto* waiting = extensions.waitingUpdate(extension.identifier)) {
            auto* updateRow = adw_action_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(updateRow), Escaped("Version " + waiting->version + " is ready").c_str());
            std::string access;
            for (auto& item : waiting->access)
                access += (access.empty() ? "" : ", ") + item;
            adw_action_row_set_subtitle(ADW_ACTION_ROW(updateRow), Escaped("It asks for more access: " + access + ".").c_str());
            auto* update = gtk_button_new_with_label("Update");
            gtk_widget_set_valign(update, GTK_ALIGN_CENTER);
            gtk_widget_add_css_class(update, "suggested-action");
            SetIdentifier(update, extension.identifier);
            g_signal_connect(update, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
                std::string identifier = Identifier(button);
                Later([identifier] { browser().extensions().approveUpdate(identifier); });
            }), nullptr);
            adw_action_row_add_suffix(ADW_ACTION_ROW(updateRow), update);
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(fExtensionsGroup), updateRow);
        }
        if (extension.loaded) {
            if (auto* state = extensions.siteAccess(extension.identifier))
                AddSiteAccessRows(fExtensionsGroup, extension, *state);
        }
    }
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(fExtensionsPage), ADW_PREFERENCES_GROUP(fExtensionsGroup));
    if (refocus && fExtensionsDialog) {
        // Once the new rows are shown.
        g_object_set_data_full(G_OBJECT(fExtensionsDialog), "summit-refocus", g_object_ref(refocus), g_object_unref);
        g_idle_add_once([](gpointer dialog) {
            if (auto* widget = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-refocus"))) {
                if (gtk_widget_get_root(widget))
                    adw_dialog_set_focus(ADW_DIALOG(dialog), widget);
                g_object_set_data(G_OBJECT(dialog), "summit-refocus", nullptr);
            }
        }, fExtensionsDialog);
    }
}

// ---------------------------------------------------------------- windows

void BrowserWindow::setWindowState(const std::string& state)
{
    auto* window = GTK_WINDOW(fWindow);
    if (state == "minimized")
        gtk_window_minimize(window);
    else if (state == "maximized")
        gtk_window_maximize(window);
    else if (state == "fullscreen")
        gtk_window_fullscreen(window);
    else if (state == "normal") {
        gtk_window_unfullscreen(window);
        gtk_window_unmaximize(window);
    }
}

void BrowserWindow::setFrame(const summit::desktop::WindowFrame& frame)
{
    // No larger than the largest screen: which one it opens on is the
    // compositor's choice, as is its place.
    int mostWidth = 0, mostHeight = 0;
    GListModel* monitors = gdk_display_get_monitors(gtk_widget_get_display(fWindow));
    for (guint i = 0; i < g_list_model_get_n_items(monitors); ++i) {
        g_autoptr(GdkMonitor) monitor = GDK_MONITOR(g_list_model_get_item(monitors, i));
        GdkRectangle area {};
        gdk_monitor_get_geometry(monitor, &area);
        mostWidth = std::max(mostWidth, area.width);
        mostHeight = std::max(mostHeight, area.height);
    }
    fSettingFrame = true;
    gtk_window_set_default_size(GTK_WINDOW(fWindow), mostWidth > 0 ? std::min(frame.width, mostWidth) : frame.width,
        mostHeight > 0 ? std::min(frame.height, mostHeight) : frame.height);
    fSettingFrame = false;
    if (frame.maximized)
        gtk_window_maximize(GTK_WINDOW(fWindow));
}

void BrowserWindow::setWindowSize(double width, double height)
{
    auto* window = GTK_WINDOW(fWindow);
    int currentWidth = gtk_widget_get_width(fWindow), currentHeight = gtk_widget_get_height(fWindow);
    if (currentWidth <= 0 || currentHeight <= 0)
        gtk_window_get_default_size(window, &currentWidth, &currentHeight);
    int newWidth = std::isnan(width) ? currentWidth : std::max(320, static_cast<int>(width));
    int newHeight = std::isnan(height) ? currentHeight : std::max(240, static_cast<int>(height));
    gtk_window_set_default_size(window, newWidth, newHeight);
}

} // namespace summit::gnome
