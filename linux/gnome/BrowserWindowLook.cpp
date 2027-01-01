// Summit for GNOME: website colours (#643), Page Tweaks (#637) and the media
// and call cards (#646) of a browser window, as air/OS's
// (src/ui/BrowserWindowWebsiteColors.cpp, BrowserWindowPageTweaks.cpp,
// PageTweaksPanel.cpp, BrowserWindowMediaCards.cpp); the shared part is
// linux/common/Look.cpp.
#include "BrowserWindow.h"

#include "core/Address.h"

#include <algorithm>
#include <cstdlib>
#include <pango/pangocairo.h>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::MediaCard;
using summit::desktop::Tab;

namespace summit::gnome {

std::vector<std::string> FontFamilies()
{
    PangoFontFamily** families = nullptr;
    int count = 0;
    pango_font_map_list_families(pango_cairo_font_map_get_default(), &families, &count);
    std::vector<std::string> names;
    for (int i = 0; i < count; ++i)
        names.emplace_back(pango_font_family_get_name(families[i]));
    g_free(families);
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

namespace {

Browser& browser()
{
    return Browser::shared();
}

constexpr int kTextSizes[] = { 80, 90, 100, 110, 125, 150, 175, 200 };

GdkTexture* Texture(const summit::desktop::Icon& icon)
{
    if (icon.empty())
        return nullptr;
    GBytes* bytes = g_bytes_new(icon.pixels.data(), icon.pixels.size());
    GdkTexture* texture = gdk_memory_texture_new(icon.width, icon.height, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, icon.stride);
    g_bytes_unref(bytes);
    return texture;
}

GdkTexture* PngTexture(const std::string& png)
{
    if (png.empty())
        return nullptr;
    GBytes* bytes = g_bytes_new(png.data(), png.size());
    GdkTexture* texture = gdk_texture_new_from_bytes(bytes, nullptr);
    g_bytes_unref(bytes);
    return texture;
}

GtkWidget* CardButton(const char* icon, const char* tip, uint64_t tab, const char* command)
{
    auto* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_add_css_class(button, "flat");
    gtk_widget_add_css_class(button, "circular");
    gtk_widget_set_tooltip_text(button, tip);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), "win.media-card");
    gtk_actionable_set_action_target(GTK_ACTIONABLE(button), "s", (std::to_string(tab) + ":" + command).c_str());
    return button;
}

void SetButton(GtkWidget* button, const char* icon, const char* tip)
{
    if (!button)
        return;
    gtk_button_set_icon_name(GTK_BUTTON(button), icon);
    gtk_widget_set_tooltip_text(button, tip);
}

GtkWidget* Part(GtkWidget* card, const char* name)
{
    return static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(card), name));
}

// What makes a card's widgets: another tab or other buttons need new ones.
std::string CardShape(const MediaCard& card)
{
    return std::to_string(card.tab) + (card.call ? "c" : "m") + (card.session ? "s" : "") + (card.video ? "v" : "")
        + (card.camera ? "k" : "") + (card.microphone ? "u" : "");
}

void UpdateCard(GtkWidget* widget, const MediaCard& card, Tab* tab)
{
    gtk_label_set_text(GTK_LABEL(Part(widget, "title")), card.title.c_str());
    gtk_widget_set_tooltip_text(Part(widget, "title"), card.title.c_str());
    gtk_label_set_text(GTK_LABEL(Part(widget, "artist")), card.artist.c_str());
    gtk_widget_set_visible(Part(widget, "artist"), !card.artist.empty());
    auto* shownArt = static_cast<std::string*>(g_object_get_data(G_OBJECT(widget), "artwork"));
    if (*shownArt != card.artwork + (card.artwork.empty() && tab ? std::to_string(tab->icon().pixels.size()) : std::string())) {
        *shownArt = card.artwork + (card.artwork.empty() && tab ? std::to_string(tab->icon().pixels.size()) : std::string());
        GdkTexture* texture = card.artwork.empty() ? (tab ? Texture(tab->icon()) : nullptr) : PngTexture(card.artwork);
        if (texture) {
            gtk_image_set_from_paintable(GTK_IMAGE(Part(widget, "art")), GDK_PAINTABLE(texture));
            g_object_unref(texture);
        } else
            gtk_image_set_from_icon_name(GTK_IMAGE(Part(widget, "art")), card.call ? "call-start-symbolic" : "audio-x-generic-symbolic");
    }
    if (auto* progress = Part(widget, "progress")) {
        gtk_widget_set_visible(progress, card.position >= 0);
        if (card.position >= 0)
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progress), card.position);
    }
    SetButton(Part(widget, "toggle"), card.playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic", card.playing ? "Pause" : "Play");
    SetButton(Part(widget, "mute"), card.muted ? "audio-volume-muted-symbolic" : "audio-volume-high-symbolic", card.muted ? "Unmute Tab" : "Mute Tab");
    SetButton(Part(widget, "microphone"), card.microphoneMuted ? "microphone-disabled-symbolic" : "audio-input-microphone-symbolic",
        card.microphoneMuted ? "Turn On Microphone" : "Mute Microphone");
    SetButton(Part(widget, "camera"), card.cameraMuted ? "camera-disabled-symbolic" : "camera-web-symbolic",
        card.cameraMuted ? "Turn On Camera" : "Turn Off Camera");
}

GtkWidget* NewCard(const MediaCard& card)
{
    auto* widget = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(widget, "card");
    gtk_widget_add_css_class(widget, "summit-media-card");
    gtk_widget_set_margin_start(widget, 6);
    gtk_widget_set_margin_end(widget, 6);
    gtk_widget_set_margin_bottom(widget, 6);
    g_object_set_data_full(G_OBJECT(widget), "artwork", new std::string("-"), [](gpointer data) { delete static_cast<std::string*>(data); });
    auto* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(top, 6);
    gtk_widget_set_margin_start(top, 6);
    gtk_widget_set_margin_end(top, 4);
    // The picture and the titles show the tab.
    auto* show = gtk_button_new();
    gtk_widget_add_css_class(show, "flat");
    gtk_widget_set_hexpand(show, TRUE);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(show), "win.media-card");
    gtk_actionable_set_action_target(GTK_ACTIONABLE(show), "s", (std::to_string(card.tab) + ":show").c_str());
    auto* what = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_button_set_child(GTK_BUTTON(show), what);
    gtk_box_append(GTK_BOX(top), show);
    auto* art = gtk_image_new();
    gtk_image_set_pixel_size(GTK_IMAGE(art), 40);
    gtk_box_append(GTK_BOX(what), art);
    auto* labels = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(labels, TRUE);
    gtk_widget_set_valign(labels, GTK_ALIGN_CENTER);
    auto* title = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(title, "heading");
    auto* artist = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(artist), 0);
    gtk_label_set_ellipsize(GTK_LABEL(artist), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(artist, "caption");
    gtk_widget_add_css_class(artist, "dim-label");
    gtk_box_append(GTK_BOX(labels), title);
    gtk_box_append(GTK_BOX(labels), artist);
    gtk_box_append(GTK_BOX(what), labels);
    if (!card.call)
        gtk_box_append(GTK_BOX(top), CardButton("window-close-symbolic", "Hide", card.tab, "close"));
    gtk_box_append(GTK_BOX(widget), top);
    g_object_set_data(G_OBJECT(widget), "title", title);
    g_object_set_data(G_OBJECT(widget), "artist", artist);
    g_object_set_data(G_OBJECT(widget), "art", art);
    if (!card.call) {
        auto* progress = gtk_progress_bar_new();
        gtk_widget_set_margin_start(progress, 8);
        gtk_widget_set_margin_end(progress, 8);
        gtk_box_append(GTK_BOX(widget), progress);
        g_object_set_data(G_OBJECT(widget), "progress", progress);
    }
    auto* controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_set_halign(controls, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_bottom(controls, 4);
    auto add = [&](const char* name, const char* icon, const char* tip, const char* command) {
        auto* button = CardButton(icon, tip, card.tab, command);
        gtk_box_append(GTK_BOX(controls), button);
        if (name)
            g_object_set_data(G_OBJECT(widget), name, button);
    };
    if (card.call) {
        if (card.microphone)
            add("microphone", "audio-input-microphone-symbolic", "Mute Microphone", "microphone");
        if (card.camera)
            add("camera", "camera-web-symbolic", "Turn Off Camera", "camera");
        add(nullptr, "go-jump-symbolic", "Show Tab", "show");
    } else {
        if (card.session)
            add(nullptr, "media-skip-backward-symbolic", "Previous", "previous");
        add("toggle", "media-playback-pause-symbolic", "Pause", "toggle");
        if (card.session)
            add(nullptr, "media-skip-forward-symbolic", "Next", "next");
        add("mute", "audio-volume-high-symbolic", "Mute Tab", "mute");
        if (card.video)
            add(nullptr, "view-restore-symbolic", "Picture in Picture", "pip");
    }
    gtk_box_append(GTK_BOX(widget), controls);
    return widget;
}

} // namespace

// ---------------------------------------------------------------- website colours

void BrowserWindow::websiteColorChanged()
{
    setExtensionTheme(fExtensionTheme);
}

// ---------------------------------------------------------------- Page Tweaks and media actions

void BrowserWindow::installLookActions()
{
    auto* tweaks = g_simple_action_new("page-tweaks", nullptr);
    g_signal_connect(tweaks, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant*, BrowserWindow* self) {
        if (self->fTweaks && gtk_widget_get_visible(self->fTweaks))
            self->withChrome([self] {
                self->revealSlot(self->fTweaks, [self] { gtk_menu_button_popup(GTK_MENU_BUTTON(self->fTweaks)); });
            });
    }), this);
    g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(tweaks));
    g_object_unref(tweaks);
    auto* media = g_simple_action_new("media-card", G_VARIANT_TYPE_STRING);
    g_signal_connect(media, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, BrowserWindow* self) {
        const std::string value = g_variant_get_string(parameter, nullptr);
        const size_t colon = value.find(':');
        if (colon == std::string::npos || !self->fModel)
            return;
        if (Tab* tab = self->fModel->find(std::strtoull(value.c_str(), nullptr, 10)))
            browser().look().mediaCommand(*tab, value.substr(colon + 1));
    }), this);
    g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(media));
    g_object_unref(media);
}

GtkWidget* BrowserWindow::buildTweaksButton()
{
    installLookActions();
    fTweaks = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fTweaks), "applications-graphics-symbolic");
    gtk_widget_set_tooltip_text(fTweaks, "Page Tweaks");
    gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(fTweaks), [](GtkMenuButton* button, gpointer data) {
        auto* self = static_cast<BrowserWindow*>(data);
        gtk_menu_button_set_popover(button, self->buildTweaksPanel());
    }, this, nullptr);
    return fTweaks;
}

GtkWidget* BrowserWindow::buildTweaksPanel()
{
    auto* popover = gtk_popover_new();
    Tab* tab = selectedTab();
    const std::string host = tab ? summit::PageTweakHost(tab->url()) : std::string();
    fTweaksTab = tab ? tab->id() : 0;
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_widget_set_size_request(box, 340, -1);
    // At most this wide: long rows (a selector, the note of an empty list)
    // wrap rather than widen the panel past the window's edge.
    auto* clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 420);
    adw_clamp_set_tightening_threshold(ADW_CLAMP(clamp), 420);
    adw_clamp_set_child(ADW_CLAMP(clamp), box);
    // It scrolls where the screen is not high enough: a popover with no room
    // does not open.
    auto* scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scrolled), TRUE);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scrolled), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), clamp);
    gtk_popover_set_child(GTK_POPOVER(popover), scrolled);
    auto* site = gtk_label_new(host.empty() ? "Page Tweaks are for websites (http and https pages)." : host.c_str());
    gtk_widget_add_css_class(site, "title-4");
    gtk_label_set_xalign(GTK_LABEL(site), 0);
    gtk_label_set_ellipsize(GTK_LABEL(site), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_append(GTK_BOX(box), site);
    if (host.empty())
        return popover;
    const bool saved = !tab->unrecorded();
    const summit::PageTweak tweak = browser().look().tweak(host);
    auto* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_widget_set_sensitive(list, saved);
    auto addSwitch = [&](const char* title, bool active, void (*toggled)(AdwSwitchRow*, GParamSpec*, BrowserWindow*)) {
        auto* row = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        adw_switch_row_set_active(ADW_SWITCH_ROW(row), active);
        g_signal_connect(row, "notify::active", G_CALLBACK(toggled), this);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    };
    addSwitch("On for this site", !tweak.off, [](AdwSwitchRow* row, GParamSpec*, BrowserWindow* self) {
        const bool on = adw_switch_row_get_active(row);
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [on](summit::PageTweak& tweak) { tweak.off = !on; });
    });
    addSwitch("Dark", tweak.dark, [](AdwSwitchRow* row, GParamSpec*, BrowserWindow* self) {
        const bool on = adw_switch_row_get_active(row);
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [on](summit::PageTweak& tweak) { tweak.dark = on; });
    });
    // Font: the page's own, or one of the desktop's families.
    auto* fonts = gtk_string_list_new(nullptr);
    gtk_string_list_append(fonts, "The page's own");
    {
        const auto names = FontFamilies();
        for (size_t i = 0; i < names.size() && i < 400; ++i)
            gtk_string_list_append(fonts, names[i].c_str());
    }
    auto* font = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(font), "Font");
    adw_combo_row_set_model(ADW_COMBO_ROW(font), G_LIST_MODEL(fonts));
    // The search filters by the names (it needs an expression to read them).
    adw_combo_row_set_expression(ADW_COMBO_ROW(font), gtk_property_expression_new(GTK_TYPE_STRING_OBJECT, nullptr, "string"));
    adw_combo_row_set_enable_search(ADW_COMBO_ROW(font), TRUE);
    for (guint i = 1; !tweak.font.empty() && i < g_list_model_get_n_items(G_LIST_MODEL(fonts)); ++i)
        if (tweak.font == gtk_string_list_get_string(fonts, i))
            adw_combo_row_set_selected(ADW_COMBO_ROW(font), i);
    g_object_unref(fonts);
    g_signal_connect(font, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, BrowserWindow* self) {
        const guint selected = adw_combo_row_get_selected(row);
        auto* model = GTK_STRING_LIST(adw_combo_row_get_model(row));
        const std::string name = selected == 0 || selected == GTK_INVALID_LIST_POSITION ? "" : gtk_string_list_get_string(model, selected);
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [name](summit::PageTweak& tweak) { tweak.font = name; });
    }), this);
    gtk_list_box_append(GTK_LIST_BOX(list), font);
    auto* sizes = gtk_string_list_new(nullptr);
    guint sizeIndex = 2;
    for (guint i = 0; i < G_N_ELEMENTS(kTextSizes); ++i) {
        gtk_string_list_append(sizes, (std::to_string(kTextSizes[i]) + " %").c_str());
        if (kTextSizes[i] == tweak.textSize)
            sizeIndex = i;
    }
    auto* size = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(size), "Text size");
    adw_combo_row_set_model(ADW_COMBO_ROW(size), G_LIST_MODEL(sizes));
    adw_combo_row_set_selected(ADW_COMBO_ROW(size), sizeIndex);
    g_object_unref(sizes);
    g_signal_connect(size, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, BrowserWindow* self) {
        const guint selected = adw_combo_row_get_selected(row);
        const int percent = selected < G_N_ELEMENTS(kTextSizes) ? kTextSizes[selected] : 100;
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [percent](summit::PageTweak& tweak) { tweak.textSize = percent; });
    }), this);
    gtk_list_box_append(GTK_LIST_BOX(list), size);
    addSwitch("Hide sticky headers", tweak.hideSticky, [](AdwSwitchRow* row, GParamSpec*, BrowserWindow* self) {
        const bool on = adw_switch_row_get_active(row);
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [on](summit::PageTweak& tweak) { tweak.hideSticky = on; });
    });
    addSwitch("Allow copy and paste", tweak.allowCopy, [](AdwSwitchRow* row, GParamSpec*, BrowserWindow* self) {
        const bool on = adw_switch_row_get_active(row);
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [on](summit::PageTweak& tweak) { tweak.allowCopy = on; });
    });
    auto* cases = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(cases), "Capitals");
    auto* caseNames = gtk_string_list_new(nullptr);
    for (const auto& [label, value] : desktop::kLetterCases)
        gtk_string_list_append(caseNames, label);
    adw_combo_row_set_model(ADW_COMBO_ROW(cases), G_LIST_MODEL(caseNames));
    g_object_unref(caseNames);
    for (guint i = 0; i < std::size(desktop::kLetterCases); ++i)
        if (tweak.letterCase == desktop::kLetterCases[i].second)
            adw_combo_row_set_selected(ADW_COMBO_ROW(cases), i);
    g_signal_connect(cases, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, BrowserWindow* self) {
        const guint selected = adw_combo_row_get_selected(row);
        if (Tab* tab = self->fModel && selected < std::size(desktop::kLetterCases) ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [selected](summit::PageTweak& tweak) { tweak.letterCase = desktop::kLetterCases[selected].second; });
    }), this);
    gtk_list_box_append(GTK_LIST_BOX(list), cases);
    gtk_box_append(GTK_BOX(box), list);

    // Colors (#1362): a tint over the page, and filters.
    auto* colorsTitle = gtk_label_new("Colors");
    gtk_label_set_xalign(GTK_LABEL(colorsTitle), 0);
    gtk_widget_add_css_class(colorsTitle, "heading");
    gtk_box_append(GTK_BOX(box), colorsTitle);
    auto* colors = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(colors), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(colors, "boxed-list");
    gtk_widget_set_sensitive(colors, saved);
    auto* tint = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(tint), "Tint");
    adw_switch_row_set_active(ADW_SWITCH_ROW(tint), !tweak.tint.empty());
    auto* choice = gtk_color_dialog_new();
    gtk_color_dialog_set_with_alpha(choice, FALSE);
    gtk_color_dialog_set_title(choice, "Tint");
    auto* color = gtk_color_dialog_button_new(choice);
    GdkRGBA shade;
    gdk_rgba_parse(&shade, tweak.tint.empty() ? "#ffc864" : tweak.tint.c_str());
    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(color), &shade);
    gtk_widget_set_valign(color, GTK_ALIGN_CENTER);
    gtk_accessible_update_property(GTK_ACCESSIBLE(color), GTK_ACCESSIBLE_PROPERTY_LABEL, "Color of the tint", -1);
    adw_action_row_add_prefix(ADW_ACTION_ROW(tint), color);
    g_object_set_data(G_OBJECT(color), "summit-tint", tint);
    g_object_set_data(G_OBJECT(tint), "summit-color", color);
    auto shaded = +[](GtkWidget* color, GtkWidget* tint, BrowserWindow* self) {
        const GdkRGBA* shade = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(color));
        char text[8];
        g_snprintf(text, sizeof text, "#%02x%02x%02x", unsigned(shade->red * 255 + 0.5), unsigned(shade->green * 255 + 0.5), unsigned(shade->blue * 255 + 0.5));
        const std::string chosen = adw_switch_row_get_active(ADW_SWITCH_ROW(tint)) ? text : "";
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [chosen](summit::PageTweak& tweak) { tweak.tint = chosen; });
    };
    static auto apply_tint = shaded;
    g_signal_connect(color, "notify::rgba", G_CALLBACK(+[](GtkWidget* color, GParamSpec*, BrowserWindow* self) {
        auto* tint = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(color), "summit-tint"));
        // A color chosen is a tint wanted.
        if (!adw_switch_row_get_active(ADW_SWITCH_ROW(tint)))
            adw_switch_row_set_active(ADW_SWITCH_ROW(tint), TRUE);
        else
            apply_tint(color, tint, self);
    }), this);
    g_signal_connect(tint, "notify::active", G_CALLBACK(+[](GtkWidget* tint, GParamSpec*, BrowserWindow* self) {
        apply_tint(static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(tint), "summit-color")), tint, self);
    }), this);
    gtk_list_box_append(GTK_LIST_BOX(colors), tint);
    for (size_t i = 0; i < std::size(desktop::kTweakScales); ++i) {
        const auto& scale = desktop::kTweakScales[i];
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), scale.label);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
        auto* slider = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, scale.least, scale.most, 5);
        gtk_range_set_value(GTK_RANGE(slider), tweak.*scale.part);
        gtk_widget_set_size_request(slider, 180, -1);
        gtk_widget_set_valign(slider, GTK_ALIGN_CENTER);
        gtk_scale_set_draw_value(GTK_SCALE(slider), TRUE);
        gtk_scale_set_value_pos(GTK_SCALE(slider), GTK_POS_RIGHT);
        gtk_scale_set_format_value_func(GTK_SCALE(slider), +[](GtkScale*, double value, gpointer) { return g_strdup_printf("%d %%", int(value)); }, nullptr, nullptr);
        if (scale.least < 100 && scale.most > 100)
            gtk_scale_add_mark(GTK_SCALE(slider), 100, GTK_POS_BOTTOM, nullptr);
        gtk_accessible_update_property(GTK_ACCESSIBLE(slider), GTK_ACCESSIBLE_PROPERTY_LABEL, scale.label, -1);
        g_object_set_data(G_OBJECT(slider), "summit-scale", GSIZE_TO_POINTER(i));
        g_signal_connect(slider, "value-changed", G_CALLBACK(+[](GtkRange* slider, BrowserWindow* self) {
            const auto& scale = desktop::kTweakScales[GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(slider), "summit-scale"))];
            if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
                browser().look().changeTweakSoon(*tab, scale.part, int(gtk_range_get_value(slider)));
        }), this);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), slider);
        gtk_list_box_append(GTK_LIST_BOX(colors), row);
    }
    gtk_box_append(GTK_BOX(box), colors);

    // Edit Text: this page only, never kept.
    auto* edit = gtk_button_new_with_label("Edit Text");
    gtk_widget_set_tooltip_text(edit, "Lets you change the text of this page (until it is loaded again)");
    gtk_widget_set_halign(edit, GTK_ALIGN_START);
    g_signal_connect(edit, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().toggleEditText(*tab);
    }), this);
    gtk_box_append(GTK_BOX(box), edit);
    g_object_set_data(G_OBJECT(popover), "summit-edit", edit);

    auto* hiddenTitle = gtk_label_new("Hidden elements (Block Element…)");
    gtk_label_set_xalign(GTK_LABEL(hiddenTitle), 0);
    gtk_widget_add_css_class(hiddenTitle, "heading");
    gtk_box_append(GTK_BOX(box), hiddenTitle);
    auto* hidden = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(hidden), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(hidden, "boxed-list");
    gtk_widget_set_sensitive(hidden, saved);
    gtk_box_append(GTK_BOX(box), hidden);
    g_object_set_data(G_OBJECT(popover), "summit-hidden", hidden);

    auto* cssTitle = gtk_label_new("Custom CSS");
    gtk_label_set_xalign(GTK_LABEL(cssTitle), 0);
    gtk_widget_add_css_class(cssTitle, "heading");
    gtk_box_append(GTK_BOX(box), cssTitle);
    auto* css = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(css), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(css), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(css), saved);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(css)), tweak.css.c_str(), -1);
    auto* cssScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(cssScroll), css);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(cssScroll), 80);
    gtk_widget_add_css_class(cssScroll, "card");
    gtk_box_append(GTK_BOX(box), cssScroll);
    auto* script = gtk_text_view_new();
    auto* label = gtk_label_new("JavaScript for this site (only use code you trust)");
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_box_append(GTK_BOX(box), label);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(script), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(script), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(script), saved);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(script)), tweak.script.c_str(), -1);
    auto* code = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(code), script);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(code), 80);
    gtk_box_append(GTK_BOX(box), code);
    auto* enable = gtk_check_button_new_with_label("Run on this device");
    auto* inPrivate = gtk_check_button_new_with_label("Also in private windows");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(enable), tweak.runScript);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(inPrivate), tweak.runInPrivate);
    auto* run = gtk_button_new_with_label("Apply script");
    for (auto* control : { enable, inPrivate, run }) {
        gtk_widget_set_sensitive(control, saved);
        gtk_box_append(GTK_BOX(box), control);
    }
    auto* error = gtk_label_new(nullptr);
    gtk_label_set_wrap(GTK_LABEL(error), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(error), PANGO_WRAP_WORD_CHAR);
    gtk_box_append(GTK_BOX(box), error);
    g_object_set_data(G_OBJECT(popover), "summit-script-error", error);
    g_object_set_data(G_OBJECT(run), "body", script);
    g_object_set_data(G_OBJECT(run), "enabled", enable);
    g_object_set_data(G_OBJECT(run), "private", inPrivate);
    g_object_set_data_full(G_OBJECT(run), "host", g_strdup(host.c_str()), g_free);
    g_signal_connect(run, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
        auto get = [button](const char* key) { return g_object_get_data(G_OBJECT(button), key); };
        auto* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(get("body")));
        GtkTextIter start;
        GtkTextIter end;
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        g_autofree char* text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
        if (auto* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().saveSiteScript(*tab, static_cast<const char*>(get("host")), text ? text : "",
                gtk_check_button_get_active(GTK_CHECK_BUTTON(get("enabled"))),
                gtk_check_button_get_active(GTK_CHECK_BUTTON(get("private"))));
    }), this);
    auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    auto* reset = gtk_button_new_with_label("Reset Site");
    gtk_widget_add_css_class(reset, "destructive-action");
    gtk_widget_set_sensitive(reset, saved);
    g_signal_connect(reset, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().resetTweak(*tab);
        // The panel shows the defaults when it opens again.
        if (auto* popover = gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_POPOVER))
            gtk_popover_popdown(GTK_POPOVER(popover));
    }), this);
    auto* apply = gtk_button_new_with_label("Apply CSS");
    gtk_widget_set_tooltip_text(apply, "url(), @import and backslashes are left out");
    gtk_widget_set_sensitive(apply, saved);
    gtk_widget_set_hexpand(apply, TRUE);
    gtk_widget_set_halign(apply, GTK_ALIGN_END);
    g_object_set_data(G_OBJECT(apply), "summit-css", css);
    g_signal_connect(apply, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
        auto* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g_object_get_data(G_OBJECT(button), "summit-css")));
        GtkTextIter start;
        GtkTextIter end;
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        g_autofree char* text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
        const std::string value = text ? text : "";
        if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
            browser().look().changeTweak(*tab, [value](summit::PageTweak& tweak) { tweak.css = value; });
    }), this);
    gtk_box_append(GTK_BOX(buttons), reset);
    gtk_box_append(GTK_BOX(buttons), apply);
    gtk_box_append(GTK_BOX(box), buttons);
    auto* files = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    for (const bool save : { true, false }) {
        auto* button = gtk_button_new_with_label(save ? "Export…" : "Import…");
        gtk_widget_set_sensitive(button, saved);
        g_object_set_data(G_OBJECT(button), "summit-save", GINT_TO_POINTER(save));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr;
            const bool save = g_object_get_data(G_OBJECT(button), "summit-save");
            if (auto* popover = gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_POPOVER))
                gtk_popover_popdown(GTK_POPOVER(popover));
            if (tab)
                save ? browser().look().exportTweak(*tab) : browser().look().importTweak(*tab);
        }), this);
        gtk_box_append(GTK_BOX(files), button);
    }
    gtk_box_append(GTK_BOX(box), files);
    if (!saved) {
        auto* note = gtk_label_new("Tweaks are not changed from private windows.");
        gtk_widget_add_css_class(note, "dim-label");
        gtk_label_set_xalign(GTK_LABEL(note), 0);
        gtk_box_append(GTK_BOX(box), note);
    }
    g_object_set_data(G_OBJECT(fTweaks), "summit-panel", popover);
    // Replaced by the next one (made each time it opens), or gone with the button.
    g_signal_connect(popover, "destroy", G_CALLBACK(+[](GtkWidget* popover, GtkWidget* button) {
        if (g_object_get_data(G_OBJECT(button), "summit-panel") == popover)
            g_object_set_data(G_OBJECT(button), "summit-panel", nullptr);
    }), fTweaks);
    refreshTweaksPanel();
    browser().look().countHiddenElements(*tab);
    return popover;
}

void BrowserWindow::refreshTweaksPanel()
{
    auto* popover = fTweaks ? static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(fTweaks), "summit-panel")) : nullptr;
    Tab* tab = fModel ? fModel->find(fTweaksTab) : nullptr;
    if (!popover || !tab)
        return;
    if (auto* error = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(popover), "summit-script-error"))) {
        const auto message = browser().look().scriptError(*tab);
        gtk_label_set_text(GTK_LABEL(error), message.c_str());
        gtk_widget_set_visible(error, !message.empty());
    }
    if (auto* edit = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(popover), "summit-edit")))
        gtk_button_set_label(GTK_BUTTON(edit), browser().look().editingText(*tab) ? "Stop Editing" : "Edit Text");
    auto* hidden = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(popover), "summit-hidden"));
    if (!hidden)
        return;
    gtk_list_box_remove_all(GTK_LIST_BOX(hidden));
    const auto rows = browser().look().hiddenElements(*tab);
    for (const auto& row : rows) {
        auto* item = adw_action_row_new();
        g_autofree char* escaped = g_markup_escape_text(row.selector.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(item), escaped);
        const std::string count = row.count == -2 ? "" : row.count == -1 ? "Not valid here"
            : std::to_string(row.count) + (row.count == 1 ? " element on this page" : " elements on this page");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(item), count.c_str());
        auto* remove = gtk_button_new_from_icon_name("list-remove-symbolic");
        gtk_widget_add_css_class(remove, "flat");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, "Show Again");
        g_object_set_data(G_OBJECT(remove), "summit-line", GSIZE_TO_POINTER(row.line));
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            const size_t line = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-line"));
            if (Tab* tab = self->fModel ? self->fModel->find(self->fTweaksTab) : nullptr)
                browser().look().removeHiddenElement(*tab, line);
        }), this);
        adw_action_row_add_suffix(ADW_ACTION_ROW(item), remove);
        gtk_list_box_append(GTK_LIST_BOX(hidden), item);
    }
    if (rows.empty()) {
        auto* none = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(none), "None: Block Element… in the page's menu hides one");
        gtk_list_box_append(GTK_LIST_BOX(hidden), none);
    }
}

void BrowserWindow::pageTweaksChanged()
{
    refreshTweaksPanel();
}

// ---------------------------------------------------------------- media and call cards

namespace {

// The toolbar music button's menu: a card's title, then its controls.
void FillMediaMenu(GMenu* menu, const std::vector<desktop::MediaCard>& cards)
{
    g_menu_remove_all(menu);
    for (const auto& card : cards) {
        auto* section = g_menu_new();
        auto item = [&](const std::string& label, const char* command) {
            GMenuItem* entry = g_menu_item_new(label.c_str(), nullptr);
            g_menu_item_set_action_and_target_value(entry, "win.media-card",
                g_variant_new_string((std::to_string(card.tab) + ":" + command).c_str()));
            g_menu_append_item(section, entry);
            g_object_unref(entry);
        };
        const std::string heading = card.artist.empty() ? card.title : card.title + " — " + card.artist;
        item(heading.substr(0, 80), "show");
        if (card.call) {
            if (card.microphone)
                item(card.microphoneMuted ? "Turn On Microphone" : "Mute Microphone", "microphone");
            if (card.camera)
                item(card.cameraMuted ? "Turn On Camera" : "Turn Off Camera", "camera");
        } else {
            item(card.playing ? "Pause" : "Play", "toggle");
            if (card.session) {
                item("Previous", "previous");
                item("Next", "next");
            }
            item(card.muted ? "Unmute Tab" : "Mute Tab", "mute");
            if (card.video)
                item("Picture in Picture", "pip");
        }
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(section));
        g_object_unref(section);
    }
}

} // namespace

GtkWidget* BrowserWindow::buildMediaButton()
{
    fMediaButton = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(fMediaButton), "audio-x-generic-symbolic");
    gtk_widget_set_tooltip_text(fMediaButton, "Now playing in another tab");
    gtk_widget_set_visible(fMediaButton, FALSE);
    // A menu button without a menu is insensitive: it keeps one model,
    // filled again as the cards change and as it opens.
    GMenu* menu = g_menu_new();
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(fMediaButton), G_MENU_MODEL(menu));
    g_object_unref(menu);
    g_signal_connect(fMediaButton, "notify::active", G_CALLBACK(+[](GtkMenuButton* button, GParamSpec*, BrowserWindow* self) {
        if (gtk_menu_button_get_active(button) && self->fModel)
            FillMediaMenu(G_MENU(gtk_menu_button_get_menu_model(button)), browser().look().mediaCards(*self->fModel));
    }), this);
    return fMediaButton;
}

// The command: the button's menu, or the first control of the cards at the
// sidebar's foot.
void BrowserWindow::showMediaControls()
{
    mediaCardsChanged();
    if (fMediaButton && gtk_widget_get_visible(fMediaButton))
        revealSlot(fMediaButton, [this] { gtk_menu_button_popup(GTK_MENU_BUTTON(fMediaButton)); });
    else if (!fMediaCards || !gtk_widget_get_visible(fMediaCards) || !gtk_widget_child_focus(fMediaCards, GTK_DIR_TAB_FORWARD))
        toast("Nothing is playing in this window's tabs.");
}

void BrowserWindow::mediaCardsChanged()
{
    if (!fModel || !fMediaCards)
        return;
    auto cards = browser().look().mediaCards(*fModel);
    const bool sidebar = browser().profile().verticalTabs && !sidebarCollapsed() && fTabSidebar && gtk_widget_get_visible(fTabSidebar);
    gtk_widget_set_visible(fMediaCards, sidebar && !cards.empty());
    if (fMediaButton) {
        gtk_widget_set_visible(fMediaButton, !sidebar && !cards.empty() && !fFullscreenPage);
        if (!sidebar && !gtk_menu_button_get_active(GTK_MENU_BUTTON(fMediaButton)))
            FillMediaMenu(G_MENU(gtk_menu_button_get_menu_model(GTK_MENU_BUTTON(fMediaButton))), cards);
    }
    if (!sidebar)
        cards.clear();
    // The cards there are keep their widgets while their shape is the same
    // (a click is not lost to a widget made again every second).
    std::vector<GtkWidget*> shown;
    for (GtkWidget* child = gtk_widget_get_first_child(fMediaCards); child; child = gtk_widget_get_next_sibling(child))
        shown.push_back(child);
    bool same = shown.size() == cards.size();
    for (size_t i = 0; same && i < cards.size(); ++i)
        same = CardShape(cards[i]) == static_cast<const char*>(g_object_get_data(G_OBJECT(shown[i]), "summit-shape"));
    if (!same) {
        for (GtkWidget* child : shown)
            gtk_box_remove(GTK_BOX(fMediaCards), child);
        shown.clear();
        for (const auto& card : cards) {
            GtkWidget* widget = NewCard(card);
            g_object_set_data_full(G_OBJECT(widget), "summit-shape", g_strdup(CardShape(card).c_str()), g_free);
            gtk_box_append(GTK_BOX(fMediaCards), widget);
            shown.push_back(widget);
        }
    }
    for (size_t i = 0; i < cards.size(); ++i)
        UpdateCard(shown[i], cards[i], fModel->find(cards[i].tab));
}

} // namespace summit::gnome
