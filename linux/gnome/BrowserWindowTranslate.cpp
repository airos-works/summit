// Summit for GNOME: Translate Text… and Translate Selection (#334), as
// air/OS's Translate window (src/ui/TranslateWindow.cpp): typed, pasted or
// selected text translated on this computer with the same models as pages
// (Translation::translateText), the source language detected or chosen, swap
// and copy.
#include "BrowserWindow.h"

#include "common/Translation.h"

#include <memory>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Translation;

namespace summit::gnome {

namespace {

Browser& browser()
{
    return Browser::shared();
}

// The dialog's parts, freed with it.
struct TranslateDialog {
    GtkWidget* dialog = nullptr;
    GtkWidget *from = nullptr, *to = nullptr, *source = nullptr, *result = nullptr, *status = nullptr, *translate = nullptr;
    std::vector<std::string> codes; // the dropdowns' languages (from's first item is "Detect")
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    uint64_t request = 0;
};

std::string BufferText(GtkWidget* view)
{
    GtkTextIter start, end;
    auto* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    g_autofree char* text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
    return text ? text : "";
}

GtkWidget* TextArea(GtkWidget** view, bool editable)
{
    *view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(*view), editable);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(*view), editable);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(*view), GTK_WRAP_WORD_CHAR);
    for (auto margin : { gtk_text_view_set_left_margin, gtk_text_view_set_right_margin, gtk_text_view_set_top_margin, gtk_text_view_set_bottom_margin })
        margin(GTK_TEXT_VIEW(*view), 10);
    auto* scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), *view);
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_widget_set_hexpand(scrolled, TRUE);
    gtk_widget_add_css_class(scrolled, "card");
    return scrolled;
}

void Translate(TranslateDialog* state)
{
    const std::string text = BufferText(state->source);
    const guint from = gtk_drop_down_get_selected(GTK_DROP_DOWN(state->from));
    const guint to = gtk_drop_down_get_selected(GTK_DROP_DOWN(state->to));
    const std::string source = from == 0 || from > state->codes.size() ? std::string() : state->codes[from - 1];
    const std::string target = to < state->codes.size() ? state->codes[to] : std::string();
    gtk_label_set_text(GTK_LABEL(state->status), "Translating…");
    gtk_widget_set_sensitive(state->translate, FALSE);
    const uint64_t request = ++state->request;
    std::weak_ptr<bool> alive = state->alive;
    browser().translation().translateText(text, source, target, [state, alive, request](const Translation::TextResult& answer) {
        if (alive.expired() || request != state->request)
            return;
        gtk_widget_set_sensitive(state->translate, TRUE);
        if (!answer.error.empty()) {
            gtk_label_set_text(GTK_LABEL(state->status), answer.error.c_str());
            return;
        }
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->result)), answer.translation.c_str(), -1);
        const std::string line = "Translated from " + Translation::languageName(answer.from) + " to " + Translation::languageName(answer.to)
            + " on this computer";
        gtk_label_set_text(GTK_LABEL(state->status), line.c_str());
    });
}

} // namespace

void BrowserWindow::showTranslateText(const std::string& text)
{
    auto* state = new TranslateDialog;
    state->codes = Translation::languages();
    auto* dialog = adw_dialog_new();
    state->dialog = GTK_WIDGET(dialog);
    adw_dialog_set_title(ADW_DIALOG(dialog), "Translate");
    adw_dialog_set_content_width(ADW_DIALOG(dialog), 620);
    adw_dialog_set_content_height(ADW_DIALOG(dialog), 520);
    g_object_set_data_full(G_OBJECT(dialog), "summit-translate", state, [](gpointer data) {
        delete static_cast<TranslateDialog*>(data);
    });
    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    for (auto margin : { gtk_widget_set_margin_start, gtk_widget_set_margin_end, gtk_widget_set_margin_bottom })
        margin(box, 18);

    // From (Detect, or a language), swap, to.
    std::vector<std::string> names;
    for (const auto& code : state->codes)
        names.push_back(Translation::languageName(code));
    std::vector<const char*> fromNames { "Detect Language" }, toNames;
    for (const auto& name : names) {
        fromNames.push_back(name.c_str());
        toNames.push_back(name.c_str());
    }
    fromNames.push_back(nullptr);
    toNames.push_back(nullptr);
    state->from = gtk_drop_down_new_from_strings(fromNames.data());
    state->to = gtk_drop_down_new_from_strings(toNames.data());
    const std::string target = browser().translation().targetLanguage();
    for (size_t i = 0; i < state->codes.size(); ++i) {
        if (state->codes[i] == target)
            gtk_drop_down_set_selected(GTK_DROP_DOWN(state->to), i);
    }
    gtk_widget_set_hexpand(state->from, TRUE);
    gtk_widget_set_hexpand(state->to, TRUE);
    auto* swap = gtk_button_new_from_icon_name("object-flip-horizontal-symbolic");
    gtk_widget_set_tooltip_text(swap, "Swap Languages");
    g_signal_connect(swap, "clicked", G_CALLBACK(+[](GtkButton*, TranslateDialog* state) {
        // The text's language becomes the target, and the translation the text.
        const guint from = gtk_drop_down_get_selected(GTK_DROP_DOWN(state->from));
        const guint to = gtk_drop_down_get_selected(GTK_DROP_DOWN(state->to));
        if (from == 0)
            return;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(state->from), to + 1);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(state->to), from - 1);
        const std::string translated = BufferText(state->result);
        if (!translated.empty()) {
            gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->source)), translated.c_str(), -1);
            gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->result)), "", -1);
        }
    }), state);
    auto* languages = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(languages), state->from);
    gtk_box_append(GTK_BOX(languages), swap);
    gtk_box_append(GTK_BOX(languages), state->to);
    gtk_box_append(GTK_BOX(box), languages);

    gtk_box_append(GTK_BOX(box), TextArea(&state->source, true));
    gtk_box_append(GTK_BOX(box), TextArea(&state->result, false));
    if (!text.empty())
        gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(state->source)), text.c_str(), -1);

    state->status = gtk_label_new("Nothing leaves this computer: the language files are downloaded once.");
    gtk_label_set_xalign(GTK_LABEL(state->status), 0);
    gtk_label_set_wrap(GTK_LABEL(state->status), TRUE);
    gtk_widget_add_css_class(state->status, "dim-label");
    gtk_box_append(GTK_BOX(box), state->status);

    auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    auto* copy = gtk_button_new_with_label("Copy Translation");
    g_signal_connect(copy, "clicked", G_CALLBACK(+[](GtkButton* button, TranslateDialog* state) {
        const std::string translated = BufferText(state->result);
        if (!translated.empty())
            gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(button)), translated.c_str());
    }), state);
    state->translate = gtk_button_new_with_label("Translate");
    gtk_widget_add_css_class(state->translate, "suggested-action");
    g_signal_connect(state->translate, "clicked", G_CALLBACK(+[](GtkButton*, TranslateDialog* state) { Translate(state); }), state);
    gtk_box_append(GTK_BOX(buttons), copy);
    gtk_box_append(GTK_BOX(buttons), state->translate);
    gtk_box_append(GTK_BOX(box), buttons);

    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), box);
    adw_dialog_set_child(ADW_DIALOG(dialog), view);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(fWindow));
    adw_dialog_set_focus(ADW_DIALOG(dialog), state->source);
    // Translate Selection: at once.
    if (!text.empty())
        Translate(state);
}

} // namespace summit::gnome
