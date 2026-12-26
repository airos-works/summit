// Spaces' themes on GNOME (#1035): drawing one behind the vertical tabs'
// sidebar, and the dialog that edits it. What of a theme shows, so that text
// stays readable, is src/core/SpaceTheme.h's. docs/spaces.md.
#include "SpaceThemes.h"
#include "BrowserWindow.h"
#include "core/TabStrip.h"

#include <adwaita.h>

#include <algorithm>
#include <cmath>

using summit::SpaceTheme;
using summit::desktop::Browser;

namespace {
struct ThemeState {
    std::optional<SpaceTheme> theme;
    std::optional<bool> preview;
    std::optional<uint32_t> tint;
    summit::ThemePaint paint;
    GdkTexture* grain = nullptr;
    ~ThemeState() { g_clear_object(&grain); }
    std::string fade; // the class that sets how much faded texts fade
};
}

struct SummitThemeColumn {
    GtkBox parent;
    ThemeState* state;
};
struct SummitThemeColumnClass {
    GtkBoxClass parent;
};
G_DEFINE_TYPE(SummitThemeColumn, summit_theme_column, GTK_TYPE_BOX)

namespace {
// libadwaita's: dim-label's opacity, and the rows' backgrounds in a
// navigation sidebar, of the text's colour (the selected one under the
// pointer).
constexpr double kDim = 0.55, kHoverRow = 0.07, kSelectedRow = 0.13;

Browser& browser() { return Browser::shared(); }

uint32_t Opaque(const GdkRGBA& color, uint32_t on)
{
    auto part = [&](float value, int shift) {
        const double under = on >> shift & 255;
        return uint32_t(std::lround(under + (value * 255 - under) * color.alpha)) << shift;
    };
    return part(color.red, 16) | part(color.green, 8) | part(color.blue, 0);
}

GskColorStop Stop(uint32_t rgb, float offset)
{
    return { offset, { float(rgb >> 16 & 255) / 255, float(rgb >> 8 & 255) / 255, float(rgb & 255) / 255, 1 } };
}

// The grain with an opacity. It is in the texture, since GTK 4.22 leaves out
// the opacity of a repeated one.
GdkTexture* Grain(double opacity)
{
    const auto& tile = summit::GrainTile();
    auto* pixels = static_cast<guint8*>(g_malloc(tile.size() * 2));
    for (size_t i = 0; i < tile.size() / 2; ++i) {
        pixels[4 * i] = pixels[4 * i + 1] = pixels[4 * i + 2] = tile[2 * i];
        pixels[4 * i + 3] = static_cast<guint8>(tile[2 * i + 1] * opacity);
    }
    g_autoptr(GBytes) bytes = g_bytes_new_take(pixels, tile.size() * 2);
    return gdk_memory_texture_new(summit::kGrainSize, summit::kGrainSize, GDK_MEMORY_R8G8B8A8, bytes, summit::kGrainSize * 4);
}

summit::ThemeSurface Surface(GtkWidget* column, std::optional<bool> preview, std::optional<uint32_t> tint)
{
    summit::ThemeSurface surface;
    uint32_t text;
    if (preview) {
        // libadwaita's window colours.
        surface.background = *preview ? 0x222226 : 0xfafafb;
        text = Opaque(*preview ? GdkRGBA { 1, 1, 1, 1 } : GdkRGBA { 0, 0, 6 / 255.f, 0.8f }, surface.background);
    } else {
        GdkRGBA background, ink;
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        if (gtk_style_context_lookup_color(gtk_widget_get_style_context(column), "window_bg_color", &background))
            surface.background = Opaque(background, 0xffffff);
        G_GNUC_END_IGNORE_DEPRECATIONS
        gtk_widget_get_color(column, &ink);
        text = Opaque(ink, surface.background);
    }
    // Under the space's light tint (InstallStyle in BrowserWindowSpaces.cpp).
    const uint32_t under = tint ? Opaque({ float(*tint >> 16 & 255) / 255, float(*tint >> 8 & 255) / 255, float(*tint & 255) / 255, 0.13f }, surface.background)
                                : surface.background;
    // Dimmed no more than can be read (#1252).
    const double dim = std::max(summit::ReadableFade({ text, kDim }, under), summit::ReadableFade({ text, kDim, text, kHoverRow }, under));
    surface.texts = { { text }, { text, 1, text, kSelectedRow }, { text, dim }, { text, dim, text, kHoverRow } };
    return surface;
}

bool Refresh(SummitThemeColumn* self)
{
    auto* widget = GTK_WIDGET(self);
    auto& state = *self->state;
    if (!state.fade.empty()) {
        gtk_widget_remove_css_class(widget, state.fade.c_str());
        gtk_widget_remove_css_class(widget, "themed");
        state.fade.clear();
    }
    state.paint = {};
    g_clear_object(&state.grain);
    // Under high contrast the space has its marks' ring only, and libadwaita
    // dims less by itself.
    if (state.preview || !adw_style_manager_get_high_contrast(adw_style_manager_get_default())) {
        const auto surface = Surface(widget, state.preview, state.tint);
        double fade = surface.texts[2].alpha;
        if (state.theme) {
            state.paint = summit::PaintTheme(*state.theme, surface);
            fade = std::max(state.paint.alphas[2], state.paint.alphas[3]);
            gtk_widget_add_css_class(widget, "themed");
        }
        state.fade = "fade-" + std::to_string(std::clamp(int(std::ceil(fade * 20 - 1e-9)) * 5, 55, 100));
        gtk_widget_add_css_class(widget, state.fade.c_str());
    }
    if (state.paint.grain > 0)
        state.grain = Grain(state.paint.grain);
    gtk_widget_queue_draw(widget);
    return state.paint.lowered;
}

void Snapshot(GtkWidget* widget, GtkSnapshot* snapshot)
{
    const auto& paint = reinterpret_cast<SummitThemeColumn*>(widget)->state->paint;
    const float width = gtk_widget_get_width(widget), height = gtk_widget_get_height(widget);
    if (!paint.stops.empty() && width > 0 && height > 0) {
        const auto area = GRAPHENE_RECT_INIT(0, 0, width, height);
        if (paint.stops.size() == 1) {
            const auto stop = Stop(paint.stops[0], 0);
            gtk_snapshot_append_color(snapshot, &stop.color, &area);
        } else {
            std::vector<GskColorStop> stops;
            for (size_t i = 0; i < paint.stops.size(); ++i)
                stops.push_back(Stop(paint.stops[i], float(i) / float(paint.stops.size() - 1)));
            const auto line = summit::ThemeLine(reinterpret_cast<SummitThemeColumn*>(widget)->state->theme->angle, width, height);
            const auto from = GRAPHENE_POINT_INIT(float(line[0]), float(line[1])), to = GRAPHENE_POINT_INIT(float(line[2]), float(line[3]));
            gtk_snapshot_append_linear_gradient(snapshot, &area, &from, &to, stops.data(), stops.size());
        }
        if (auto* grain = reinterpret_cast<SummitThemeColumn*>(widget)->state->grain) {
            // One of its pixels for each of the screen's.
            auto* native = gtk_widget_get_native(widget);
            const double scale = native ? gdk_surface_get_scale(gtk_native_get_surface(native)) : 1;
            const auto tile = GRAPHENE_RECT_INIT(0, 0, float(summit::kGrainSize / scale), float(summit::kGrainSize / scale));
            gtk_snapshot_push_repeat(snapshot, &area, &tile);
            gtk_snapshot_append_scaled_texture(snapshot, grain, GSK_SCALING_FILTER_NEAREST, &tile);
            gtk_snapshot_pop(snapshot);
        }
    }
    GTK_WIDGET_CLASS(summit_theme_column_parent_class)->snapshot(widget, snapshot);
}

void InstallStyle()
{
    static bool styled = false;
    if (std::exchange(styled, true))
        return;
    std::string css =
        ".summit-theme-preview { border-radius: 12px; }"
        ".summit-theme-preview .light { background-color: #fafafb; color: rgba(0, 0, 6, 0.8); }"
        ".summit-theme-preview .dark { background-color: #222226; color: white; }"
        // (Margins, not padding: the gradient is drawn within that.)
        ".summit-theme-preview .tab { margin: 0 10px; padding: 6px 10px; border-radius: 6px; }"
        ".summit-theme-preview .tab:first-child { margin-top: 10px; }"
        ".summit-theme-preview .tab:last-child { margin-bottom: 10px; }"
        ".summit-theme-preview .tab.selected { background-color: alpha(currentColor, 0.1); }";
    for (int fade = 55; fade <= 100; fade += 5)
        css += ".fade-" + std::to_string(fade) + " .dim-label { opacity: " + (fade == 100 ? "1" : "0." + std::to_string(fade)) + "; }";
    auto* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css.c_str());
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}
}

static void summit_theme_column_init(SummitThemeColumn* self)
{
    self->state = new ThemeState;
    // (Once the new style has reached the widget.)
    auto changed = +[](GObject*, GParamSpec*, SummitThemeColumn* self) {
        if (!self->state->preview)
            g_idle_add_full(G_PRIORITY_HIGH_IDLE, +[](gpointer data) -> gboolean {
                Refresh(static_cast<SummitThemeColumn*>(data));
                return G_SOURCE_REMOVE;
            }, g_object_ref(self), g_object_unref);
    };
    // (The window's colours are known once it is in one.)
    g_signal_connect(self, "map", G_CALLBACK(+[](SummitThemeColumn* self, gpointer) {
        if (!self->state->preview)
            Refresh(self);
    }), nullptr);
    for (const char* name : { "notify::dark", "notify::high-contrast" })
        g_signal_connect_object(adw_style_manager_get_default(), name, G_CALLBACK(changed), self, G_CONNECT_DEFAULT);
}

static void summit_theme_column_class_init(SummitThemeColumnClass* type)
{
    GTK_WIDGET_CLASS(type)->snapshot = Snapshot;
    G_OBJECT_CLASS(type)->finalize = +[](GObject* object) {
        delete reinterpret_cast<SummitThemeColumn*>(object)->state;
        G_OBJECT_CLASS(summit_theme_column_parent_class)->finalize(object);
    };
}

namespace summit::gnome {

GtkWidget* NewThemeColumn()
{
    InstallStyle();
    return GTK_WIDGET(g_object_new(summit_theme_column_get_type(), "orientation", GTK_ORIENTATION_VERTICAL, nullptr));
}

bool SetColumnTheme(GtkWidget* column, const std::optional<SpaceTheme>& theme, std::optional<bool> preview, std::optional<uint32_t> tint)
{
    auto* self = reinterpret_cast<SummitThemeColumn*>(column);
    if (self->state->theme == theme && self->state->preview == preview && self->state->tint == tint)
        return self->state->paint.lowered;
    self->state->theme = theme;
    self->state->preview = preview;
    self->state->tint = tint;
    return Refresh(self);
}

namespace {
constexpr const char* kOrdinals[] = { "First Colour", "Second Colour", "Third Colour" };
constexpr const char* kRemoves[] = { "Remove First Colour", "Remove Second Colour", "Remove Third Colour" };

struct Editor {
    uint64_t window;
    std::string space;
    SpaceTheme theme;
    bool filling = false;
    GtkWidget *light, *dark, *note, *add;
    GtkWidget *rows[summit::kMaxThemeColors], *buttons[summit::kMaxThemeColors], *removes[summit::kMaxThemeColors];
    GtkWidget *angle, *strength, *grain;
};

// The controls and the preview, after a change.
void Show(Editor& editor)
{
    editor.filling = true;
    for (size_t i = 0; i < summit::kMaxThemeColors; ++i) {
        const bool used = i < editor.theme.colors.size();
        gtk_widget_set_visible(editor.rows[i], used);
        gtk_widget_set_visible(editor.removes[i], used && editor.theme.colors.size() > 1);
        if (!used)
            continue;
        const uint32_t rgb = editor.theme.colors[i];
        const auto color = Stop(rgb, 0).color;
        gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(editor.buttons[i]), &color);
        // The colour by its name, for whoever cannot see it.
        const std::string name = summit::FindGroupColor(summit::NearestSpaceColor(rgb)).label;
        adw_action_row_set_subtitle(ADW_ACTION_ROW(editor.rows[i]), (name + ", " + summit::ThemeColorText(rgb)).c_str());
        gtk_accessible_update_property(GTK_ACCESSIBLE(editor.buttons[i]), GTK_ACCESSIBLE_PROPERTY_LABEL,
            (std::string(kOrdinals[i]) + ": " + name).c_str(), -1);
    }
    gtk_widget_set_sensitive(editor.add, editor.theme.colors.size() < summit::kMaxThemeColors);
    gtk_widget_set_sensitive(editor.angle, editor.theme.colors.size() > 1);
    const bool light = SetColumnTheme(editor.light, editor.theme, false), dark = SetColumnTheme(editor.dark, editor.theme, true);
    gtk_label_set_text(GTK_LABEL(editor.note), light && dark ? "Shown weaker than chosen, so that text stays readable."
            : light ? "Shown weaker than chosen in light colours, so that text stays readable."
            : dark  ? "Shown weaker than chosen in dark colours, so that text stays readable." : "");
    editor.filling = false;
}

// One side of the preview: a sidebar in light or dark colours.
GtkWidget* Preview(const char* title, const char* style)
{
    auto* column = NewThemeColumn();
    gtk_widget_add_css_class(column, style);
    gtk_widget_set_hexpand(column, TRUE);
    gtk_box_set_spacing(GTK_BOX(column), 2);
    auto line = [column](const char* text, std::initializer_list<const char*> classes) {
        auto* label = gtk_label_new(text);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_box_append(GTK_BOX(row), label);
        for (const char* name : classes)
            gtk_widget_add_css_class(g_str_equal(name, "dim-label") || g_str_equal(name, "heading") ? label : row, name);
        gtk_box_append(GTK_BOX(column), row);
    };
    line(title, { "tab", "heading" });
    line("Selected Tab", { "tab", "selected" });
    line("Open Tab", { "tab" });
    line("Sleeping Tab", { "tab", "dim-label" });
    return column;
}
}

// The theme of a space: one to three colours, how they run and how strong
// they are, with what comes of it in light and dark colours.
void BrowserWindow::editSpaceTheme(const std::string& id)
{
    const auto entry = summit::ResolveSpace(browser().spaces(), id);
    auto* editor = new Editor { fModel->id(), entry.id, {} };
    if (entry.space.theme)
        editor->theme = *entry.space.theme;
    else
        editor->theme.colors = { summit::FindGroupColor(entry.space.color.empty() ? "blue" : entry.space.color).rgb };

    auto* dialog = adw_dialog_new();
    adw_dialog_set_title(dialog, ("Theme of “" + entry.space.name + "”").c_str());
    adw_dialog_set_content_width(dialog, 440);
    g_object_set_data_full(G_OBJECT(dialog), "summit-editor", editor, +[](gpointer data) { delete static_cast<Editor*>(data); });

    auto* header = adw_header_bar_new();
    adw_header_bar_set_show_start_title_buttons(ADW_HEADER_BAR(header), FALSE);
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(header), FALSE);
    auto* cancel = gtk_button_new_with_mnemonic("_Cancel");
    g_signal_connect_object(cancel, "clicked", G_CALLBACK(adw_dialog_close), dialog, G_CONNECT_SWAPPED);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), cancel);
    auto* done = gtk_button_new_with_mnemonic("_Done");
    gtk_widget_add_css_class(done, "suggested-action");
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), done);
    adw_dialog_set_default_widget(dialog, done);
    g_signal_connect_object(done, "clicked", G_CALLBACK(+[](AdwDialog* dialog) {
        const auto* editor = static_cast<Editor*>(g_object_get_data(G_OBJECT(dialog), "summit-editor"));
        browser().setSpaceTheme(editor->space, editor->theme);
        adw_dialog_close(dialog);
    }), dialog, G_CONNECT_SWAPPED);

    auto* page = adw_preferences_page_new();
    auto addGroup = [page](const char* title) {
        auto* group = adw_preferences_group_new();
        if (title)
            adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), title);
        adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(group));
        return ADW_PREFERENCES_GROUP(group);
    };
    auto* group = addGroup(nullptr);
    auto* preview = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(preview, "summit-theme-preview");
    gtk_widget_add_css_class(preview, "card");
    gtk_widget_set_overflow(preview, GTK_OVERFLOW_HIDDEN);
    gtk_box_set_homogeneous(GTK_BOX(preview), TRUE);
    gtk_box_append(GTK_BOX(preview), editor->light = Preview("Light", "light"));
    gtk_box_append(GTK_BOX(preview), editor->dark = Preview("Dark", "dark"));
    adw_preferences_group_add(group, preview);
    // Its line stays when it is empty, so that nothing jumps.
    editor->note = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(editor->note), TRUE);
    gtk_label_set_lines(GTK_LABEL(editor->note), 2);
    gtk_label_set_xalign(GTK_LABEL(editor->note), 0);
    gtk_widget_add_css_class(editor->note, "caption");
    gtk_widget_set_margin_top(editor->note, 6);
    gtk_widget_set_size_request(editor->note, -1, 32);
    adw_preferences_group_add(group, editor->note);

    group = addGroup("Colours");
    editor->add = gtk_button_new_from_icon_name("list-add-symbolic");
    gtk_widget_add_css_class(editor->add, "flat");
    gtk_widget_set_tooltip_text(editor->add, "Add Colour");
    g_signal_connect(editor->add, "clicked", G_CALLBACK(+[](GtkButton*, Editor* editor) {
        // Not one that is there already.
        for (const char* name : { "pink", "yellow", "cyan", "blue" }) {
            const uint32_t rgb = summit::FindGroupColor(name).rgb;
            if (std::find(editor->theme.colors.begin(), editor->theme.colors.end(), rgb) != editor->theme.colors.end())
                continue;
            editor->theme.colors.push_back(rgb);
            break;
        }
        Show(*editor);
        gtk_widget_grab_focus(editor->buttons[editor->theme.colors.size() - 1]);
    }), editor);
    adw_preferences_group_set_header_suffix(group, editor->add);
    for (size_t i = 0; i < summit::kMaxThemeColors; ++i) {
        auto* row = editor->rows[i] = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), kOrdinals[i]);
        auto* colors = gtk_color_dialog_new();
        gtk_color_dialog_set_title(colors, kOrdinals[i]);
        gtk_color_dialog_set_with_alpha(colors, FALSE);
        auto* button = editor->buttons[i] = gtk_color_dialog_button_new(colors);
        gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
        g_object_set_data(G_OBJECT(button), "summit-place", GSIZE_TO_POINTER(i));
        g_signal_connect(button, "notify::rgba", G_CALLBACK(+[](GtkColorDialogButton* button, GParamSpec*, Editor* editor) {
            const auto place = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-place"));
            if (editor->filling || place >= editor->theme.colors.size())
                return;
            editor->theme.colors[place] = Opaque(*gtk_color_dialog_button_get_rgba(button), 0xffffff);
            Show(*editor);
        }), editor);
        auto* remove = editor->removes[i] = gtk_button_new_from_icon_name("list-remove-symbolic");
        gtk_widget_add_css_class(remove, "flat");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, kRemoves[i]);
        g_object_set_data(G_OBJECT(remove), "summit-place", GSIZE_TO_POINTER(i));
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, Editor* editor) {
            const auto place = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-place"));
            if (editor->theme.colors.size() < 2 || place >= editor->theme.colors.size())
                return;
            editor->theme.colors.erase(editor->theme.colors.begin() + place);
            Show(*editor);
            gtk_widget_grab_focus(editor->buttons[std::min(place, editor->theme.colors.size() - 1)]);
        }), editor);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        // (As its activatable widget the button would lose its own name.)
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
        g_signal_connect_object(row, "activated", G_CALLBACK(+[](GtkWidget* button) {
            gtk_widget_activate(gtk_widget_get_first_child(button));
        }), button, G_CONNECT_SWAPPED);
        adw_preferences_group_add(group, row);
    }

    // The wheel scrolls the page: over a number or a slider it changed that
    // instead (#1325). As in libadwaita's own rows.
    auto keepFromWheel = [](GtkWidget* control) {
        g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(control);
        for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
            g_autoptr(GtkEventController) controller = GTK_EVENT_CONTROLLER(g_list_model_get_item(controllers, i));
            if (GTK_IS_EVENT_CONTROLLER_SCROLL(controller))
                gtk_event_controller_set_propagation_phase(controller, GTK_PHASE_NONE);
        }
    };
    group = addGroup("Look");
    // (Not an AdwSpinRow: a screen reader is not told of one.)
    auto* turn = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(turn), "Angle");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(turn), "0° up, 90° right, 180° down");
    editor->angle = gtk_spin_button_new_with_range(0, 359, 15);
    keepFromWheel(editor->angle);
    gtk_widget_set_valign(editor->angle, GTK_ALIGN_CENTER);
    gtk_spin_button_set_wrap(GTK_SPIN_BUTTON(editor->angle), TRUE);
    gtk_editable_set_width_chars(GTK_EDITABLE(editor->angle), 5);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(editor->angle), FALSE); // for the sign
    g_signal_connect(editor->angle, "output", G_CALLBACK(+[](GtkSpinButton* button, gpointer) -> gboolean {
        gtk_editable_set_text(GTK_EDITABLE(button), (std::to_string(gtk_spin_button_get_value_as_int(button)) + "°").c_str());
        return TRUE;
    }), nullptr);
    // (A number is read as far as it goes, before the sign.)
    g_signal_connect(editor->angle, "input", G_CALLBACK(+[](GtkSpinButton* button, double* value, gpointer) -> int {
        const char* text = gtk_editable_get_text(GTK_EDITABLE(button));
        char* end = nullptr;
        *value = g_strtod(text, &end);
        return end == text ? GTK_INPUT_ERROR : TRUE;
    }), nullptr);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(editor->angle), editor->theme.angle);
    gtk_accessible_update_property(GTK_ACCESSIBLE(editor->angle), GTK_ACCESSIBLE_PROPERTY_LABEL, "Angle", -1);
    g_signal_connect(editor->angle, "value-changed", G_CALLBACK(+[](GtkSpinButton* button, Editor* editor) {
        editor->theme.angle = gtk_spin_button_get_value_as_int(button);
        Show(*editor);
    }), editor);
    adw_action_row_add_suffix(ADW_ACTION_ROW(turn), editor->angle);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(turn), editor->angle);
    adw_preferences_group_add(group, turn);
    auto slider = [&](const char* title, int value, GCallback changed) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        auto* scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 5);
        keepFromWheel(scale);
        gtk_scale_set_draw_value(GTK_SCALE(scale), TRUE);
        gtk_scale_set_value_pos(GTK_SCALE(scale), GTK_POS_LEFT);
        gtk_scale_set_digits(GTK_SCALE(scale), 0);
        gtk_range_set_value(GTK_RANGE(scale), value);
        gtk_widget_set_size_request(scale, 220, -1);
        gtk_accessible_update_property(GTK_ACCESSIBLE(scale), GTK_ACCESSIBLE_PROPERTY_LABEL, title, -1);
        g_signal_connect(scale, "value-changed", changed, editor);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), scale);
        adw_preferences_group_add(group, row);
        return scale;
    };
    editor->strength = slider("Strength", editor->theme.strength, G_CALLBACK(+[](GtkRange* range, Editor* editor) {
        editor->theme.strength = int(std::lround(gtk_range_get_value(range)));
        Show(*editor);
    }));
    editor->grain = slider("Grain", editor->theme.grain, G_CALLBACK(+[](GtkRange* range, Editor* editor) {
        editor->theme.grain = int(std::lround(gtk_range_get_value(range)));
        Show(*editor);
    }));

    if (entry.space.theme) {
        group = addGroup(nullptr);
        auto* none = gtk_button_new_with_mnemonic("_No Theme");
        gtk_widget_set_tooltip_text(none, "The space keeps the nearest colour");
        gtk_widget_add_css_class(none, "pill");
        gtk_widget_set_halign(none, GTK_ALIGN_CENTER);
        g_signal_connect_object(none, "clicked", G_CALLBACK(+[](AdwDialog* dialog) {
            browser().setSpaceTheme(static_cast<Editor*>(g_object_get_data(G_OBJECT(dialog), "summit-editor"))->space, {});
            adw_dialog_close(dialog);
        }), dialog, G_CONNECT_SWAPPED);
        adw_preferences_group_add(group, none);
    }

    Show(*editor);
    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), page);
    adw_dialog_set_child(dialog, view);
    adw_dialog_present(dialog, fWindow);
    adw_dialog_set_focus(dialog, editor->buttons[0]);
}

} // namespace summit::gnome
