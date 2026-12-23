// Summit for GNOME: Preferences › General › Links: where links from other
// applications open, the rules for links (#715, core's LinkRouting.h) with
// their editor and Test a Link, and the addresses that are rewritten.
#include "Preferences.h"
#include "Announce.h"

#include "common/Browser.h"
#include "core/BrowserProfiles.h"
#include "core/LinkRouting.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

using summit::desktop::Browser;
namespace routing = summit::routing;

namespace summit::gnome {

namespace {

constexpr routing::Target kTargets[] = { routing::Target::Tab, routing::Target::Window, routing::Target::PrivateWindow, routing::Target::SmallWindow };
constexpr const char* kTargetLabels[] = { "A tab", "A new window", "A private window", "A small window" };
constexpr routing::Match kMatches[] = { routing::Match::Site, routing::Match::Pattern, routing::Match::Contains };
constexpr const char* kMatchLabels[] = { "A site", "An address pattern", "Text in the address" };

// The editor's copy: a rule that is not finished stays here, and is not in
// the profile. (Rows know their rule by its place; the lists are made anew
// when a place changes.)
struct Editor {
    routing::Rules rules;
    AdwPreferencesGroup* ruleGroup = nullptr;
    AdwPreferencesGroup* rewriteGroup = nullptr;
    GtkWidget* link = nullptr;
    GtkWidget* answer = nullptr;
    std::vector<GtkWidget*> rows, rewriteRows;
    int open = -1, openRewrite = -1;

    void save()
    {
        // Without those that cannot be kept.
        Browser::shared().profile().linkRouting = routing::FromJson(routing::ToJson(rules));
        Browser::shared().saveSoon();
        test();
    }

    void test()
    {
        const std::string typed = gtk_editable_get_text(GTK_EDITABLE(link));
        std::string text = "Type or paste an address to see where it opens.";
        if (!typed.empty()) {
            const std::string url = typed.find("://") == std::string::npos ? "https://" + typed : typed;
            text = routing::Explain(Browser::shared().profile().linkRouting, { url, "", true });
        }
        gtk_label_set_text(GTK_LABEL(answer), text.c_str());
    }

    void fillRules();
    void fillRewrites();
};

void Connect(gpointer object, const char* signal, std::function<void()> run)
{
    g_signal_connect_data(object, signal, G_CALLBACK(+[](gpointer, gpointer data) { (*static_cast<std::function<void()>*>(data))(); }),
        new std::function<void()>(std::move(run)), [](gpointer data, GClosure*) { delete static_cast<std::function<void()>*>(data); }, G_CONNECT_DEFAULT);
}

void ConnectNotify(gpointer object, const char* signal, std::function<void()> run)
{
    g_signal_connect_data(object, signal, G_CALLBACK(+[](gpointer, GParamSpec*, gpointer data) { (*static_cast<std::function<void()>*>(data))(); }),
        new std::function<void()>(std::move(run)), [](gpointer data, GClosure*) { delete static_cast<std::function<void()>*>(data); }, G_CONNECT_DEFAULT);
}

// Not from inside a signal of a row that goes.
void Later(std::function<void()> run)
{
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer data) -> gboolean {
        (*static_cast<std::function<void()>*>(data))();
        return G_SOURCE_REMOVE;
    }, new std::function<void()>(std::move(run)), [](gpointer data) { delete static_cast<std::function<void()>*>(data); });
}

GtkWidget* Combo(const char* title, const std::vector<std::string>& labels, size_t selected, std::function<void(size_t)> set)
{
    auto* names = gtk_string_list_new(nullptr);
    for (const auto& label : labels)
        gtk_string_list_append(names, label.c_str());
    auto* row = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
    g_object_unref(names);
    adw_combo_row_set_selected(ADW_COMBO_ROW(row), guint(selected));
    ConnectNotify(row, "notify::selected", [row, set = std::move(set)] {
        const guint at = adw_combo_row_get_selected(ADW_COMBO_ROW(row));
        if (at != GTK_INVALID_LIST_POSITION)
            set(at);
    });
    return row;
}

// A choice of names, "None" first; a name this computer lacks stays, marked.
GtkWidget* NameCombo(const char* title, const char* none, std::vector<std::string> names, std::string& value, std::function<void()> changed)
{
    size_t selected = 0;
    std::vector<std::string> labels { none };
    for (size_t i = 0; i < names.size(); ++i) {
        labels.push_back(names[i]);
        if (!g_ascii_strcasecmp(names[i].c_str(), value.c_str()))
            selected = i + 1;
    }
    if (!value.empty() && !selected) {
        names.push_back(value);
        labels.push_back(value + " (not on this computer)");
        selected = names.size();
    }
    // (value is the editor's rule, whose rows go before it does.)
    return Combo(title, labels, selected, [names, target = &value, changed = std::move(changed)](size_t index) {
        *target = index ? names[index - 1] : std::string();
        changed();
    });
}

std::string RuleText(const routing::Rule& rule)
{
    if (rule.text.empty())
        return rule.match == routing::Match::Any ? "Links from " + rule.source : "New rule";
    return rule.match == routing::Match::Contains ? "Addresses with “" + rule.text + "”" : rule.text;
}

std::string RulePlace(const routing::Rule& rule)
{
    if (auto problem = routing::Problem(rule); !problem.empty())
        return problem;
    std::string text = "Opens in ";
    const auto at = std::find(std::begin(kTargets), std::end(kTargets), rule.target);
    text += at == std::end(kTargets) ? "the usual place" : std::string(1, char(g_ascii_tolower(*kTargetLabels[at - kTargets]))) + (kTargetLabels[at - kTargets] + 1);
    if (!rule.container.empty())
        text += ", container " + rule.container;
    if (!rule.space.empty())
        text += ", space " + rule.space;
    if (!rule.profile.empty())
        text += ", profile " + rule.profile;
    if (!rule.source.empty())
        text += ", from " + rule.source;
    return text;
}

void SetTexts(GtkWidget* row, const std::string& title, const std::string& subtitle)
{
    g_autofree char* escaped = g_markup_escape_text(title.c_str(), -1);
    g_autofree char* place = g_markup_escape_text(subtitle.c_str(), -1);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), escaped);
    adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(row), place);
}

GtkWidget* IconButton(const char* icon, const std::string& name, std::function<void()> run)
{
    auto* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(button, "flat");
    gtk_widget_set_tooltip_text(button, name.c_str());
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name.c_str(), -1);
    Connect(button, "clicked", std::move(run));
    return button;
}

GtkWidget* Entry(const char* title, std::string& value, std::function<void()> changed, std::function<std::string()> problem = {})
{
    auto* entry = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(entry), title);
    gtk_editable_set_text(GTK_EDITABLE(entry), value.c_str());
    Connect(entry, "changed", [entry, target = &value, changed = std::move(changed)] {
        *target = gtk_editable_get_text(GTK_EDITABLE(entry));
        changed();
    });
    // Its row says what is wrong while it is typed; a screen reader does when
    // the typing is done (#839).
    if (problem) {
        auto say = [entry, problem = std::move(problem)] {
            if (const auto text = problem(); !text.empty())
                Announce(GTK_ACCESSIBLE(entry), text.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
        };
        Connect(entry, "entry-activated", say);
        auto* focus = gtk_event_controller_focus_new();
        Connect(focus, "leave", say);
        gtk_widget_add_controller(entry, focus);
    }
    return entry;
}

void Editor::fillRules()
{
    for (auto* row : rows)
        adw_preferences_group_remove(ruleGroup, row);
    rows.clear();
    GtkWidget* first = nullptr; // a new rule's name is typed at once
    auto& browser = Browser::shared();
    for (size_t i = 0; i < rules.rules.size(); ++i) {
        auto& rule = rules.rules[i];
        auto* row = adw_expander_row_new();
        SetTexts(row, RuleText(rule), RulePlace(rule));
        auto changed = [this, row, i] {
            SetTexts(row, RuleText(rules.rules[i]), RulePlace(rules.rules[i]));
            save();
        };
        auto* enabled = gtk_switch_new();
        gtk_widget_set_valign(enabled, GTK_ALIGN_CENTER);
        gtk_switch_set_active(GTK_SWITCH(enabled), rule.enabled);
        gtk_accessible_update_property(GTK_ACCESSIBLE(enabled), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Use the rule " + RuleText(rule)).c_str(), -1);
        ConnectNotify(enabled, "notify::active", [this, enabled, i] {
            rules.rules[i].enabled = gtk_switch_get_active(GTK_SWITCH(enabled));
            save();
        });
        adw_expander_row_add_suffix(ADW_EXPANDER_ROW(row), enabled);

        if (rule.match != routing::Match::Any) {
            GtkWidget* typed = nullptr;
            const auto match = std::find(std::begin(kMatches), std::end(kMatches), rule.match);
            adw_expander_row_add_row(ADW_EXPANDER_ROW(row), Combo("Links to", { std::begin(kMatchLabels), std::end(kMatchLabels) },
                match == std::end(kMatches) ? 0 : size_t(match - kMatches), [this, i, changed](size_t index) {
                    rules.rules[i].match = kMatches[std::min(index, std::size(kMatches) - 1)];
                    changed();
                }));
            adw_expander_row_add_row(ADW_EXPANDER_ROW(row), typed = Entry("Site, pattern (*.example.com/docs/*) or text", rule.text, changed,
                [this, i] { return i < rules.rules.size() ? routing::Problem(rules.rules[i]) : std::string(); }));
            if (int(i) == open && rule.text.empty())
                first = typed;
        }
        const auto target = std::find(std::begin(kTargets), std::end(kTargets), rule.target);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(row), Combo("Open in", { std::begin(kTargetLabels), std::end(kTargetLabels) },
            target == std::end(kTargets) ? 0 : size_t(target - kTargets), [this, i, changed](size_t index) {
                rules.rules[i].target = kTargets[std::min(index, std::size(kTargets) - 1)];
                changed();
            }));
        std::vector<std::string> containers, spaces, profiles;
        for (const auto& container : browser.containers())
            if (!browser.isTemporaryContainer(container.id))
                containers.push_back(container.name);
        for (const auto& space : browser.spaces())
            spaces.push_back(space.space.name);
        for (const auto& profile : browser.profiles().entries)
            profiles.push_back(profile.name);
        if (!containers.empty() || !rule.container.empty())
            adw_expander_row_add_row(ADW_EXPANDER_ROW(row), NameCombo("Container", "None", containers, rule.container, changed));
        if (spaces.size() > 1 || !rule.space.empty())
            adw_expander_row_add_row(ADW_EXPANDER_ROW(row), NameCombo("Space", "The one on show", spaces, rule.space, changed));
        if (profiles.size() > 1 || !rule.profile.empty())
            adw_expander_row_add_row(ADW_EXPANDER_ROW(row), NameCombo("Profile", "This one", profiles, rule.profile, changed));
        auto* pages = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(pages), "Also links from one site to another");
        adw_switch_row_set_active(ADW_SWITCH_ROW(pages), rule.pages);
        ConnectNotify(pages, "notify::active", [this, i, pages, changed] {
            rules.rules[i].pages = adw_switch_row_get_active(ADW_SWITCH_ROW(pages));
            changed();
        });
        adw_expander_row_add_row(ADW_EXPANDER_ROW(row), pages);

        auto* tools = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(tools), "The first rule that applies decides");
        auto swap = [this, i](int step) {
            Later([this, i, step] {
                std::swap(rules.rules[i], rules.rules[size_t(int(i) + step)]);
                open = int(i) + step;
                save();
                fillRules();
            });
        };
        auto* up = IconButton("go-up-symbolic", "Move rule up", [swap] { swap(-1); });
        gtk_widget_set_sensitive(up, i > 0);
        auto* down = IconButton("go-down-symbolic", "Move rule down", [swap] { swap(1); });
        gtk_widget_set_sensitive(down, i + 1 < rules.rules.size());
        auto* remove = IconButton("user-trash-symbolic", "Remove rule", [this, i] {
            Later([this, i] {
                rules.rules.erase(rules.rules.begin() + ptrdiff_t(i));
                open = -1;
                save();
                fillRules();
            });
        });
        for (auto* button : { up, down, remove })
            adw_action_row_add_suffix(ADW_ACTION_ROW(tools), button);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(row), tools);
        adw_expander_row_set_expanded(ADW_EXPANDER_ROW(row), int(i) == open);
        adw_preferences_group_add(ruleGroup, row);
        rows.push_back(row);
    }
    if (first)
        gtk_widget_grab_focus(first);
}

void Editor::fillRewrites()
{
    for (auto* row : rewriteRows)
        adw_preferences_group_remove(rewriteGroup, row);
    rewriteRows.clear();
    GtkWidget* first = nullptr;
    for (size_t i = 0; i < rules.rewrites.size(); ++i) {
        auto& rewrite = rules.rewrites[i];
        auto texts = [](GtkWidget* row, const routing::HostRewrite& rewrite) {
            const auto problem = routing::Problem(rewrite);
            SetTexts(row, rewrite.from.empty() ? "New site" : rewrite.from, problem.empty() ? "Opens " + rewrite.to : problem);
        };
        auto* row = adw_expander_row_new();
        GtkWidget* typed = nullptr;
        texts(row, rewrite);
        auto changed = [this, row, i, texts] {
            texts(row, rules.rewrites[i]);
            save();
        };
        adw_expander_row_add_row(ADW_EXPANDER_ROW(row), typed = Entry("Instead of (www.example.com)", rewrite.from, changed));
        if (int(i) == openRewrite && rewrite.from.empty())
            first = typed;
        adw_expander_row_add_row(ADW_EXPANDER_ROW(row), Entry("Open (old.example.com)", rewrite.to, changed,
            [this, i] { return i < rules.rewrites.size() ? routing::Problem(rules.rewrites[i]) : std::string(); }));
        adw_expander_row_add_suffix(ADW_EXPANDER_ROW(row), IconButton("user-trash-symbolic", "Remove " + rewrite.from, [this, i] {
            Later([this, i] {
                rules.rewrites.erase(rules.rewrites.begin() + ptrdiff_t(i));
                openRewrite = -1;
                save();
                fillRewrites();
            });
        }));
        adw_expander_row_set_expanded(ADW_EXPANDER_ROW(row), int(i) == openRewrite);
        adw_preferences_group_add(rewriteGroup, row);
        rewriteRows.push_back(row);
    }
    if (first)
        gtk_widget_grab_focus(first);
}

GtkWidget* AddButton(const char* label, std::function<void()> run)
{
    auto* button = gtk_button_new_with_label(label);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(button, "flat");
    Connect(button, "clicked", std::move(run));
    return button;
}

AdwNavigationPage* LinkRulesPage()
{
    auto* editor = new Editor;
    editor->rules = Browser::shared().profile().linkRouting;
    auto* page = adw_preferences_page_new();

    auto* test = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(test), "Test a Link");
    editor->link = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(editor->link), "Address");
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(test), editor->link);
    editor->answer = gtk_label_new(nullptr);
    gtk_label_set_xalign(GTK_LABEL(editor->answer), 0);
    gtk_label_set_wrap(GTK_LABEL(editor->answer), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(editor->answer), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_margin_top(editor->answer, 8);
    gtk_widget_add_css_class(editor->answer, "dim-label");
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(test), editor->answer);
    Connect(editor->link, "changed", [editor] { editor->test(); });
    editor->test();

    editor->ruleGroup = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(editor->ruleGroup, "Rules");
    adw_preferences_group_set_description(editor->ruleGroup, "For links from other applications. Links in private windows always stay there.");
    adw_preferences_group_set_header_suffix(editor->ruleGroup, AddButton("Add Rule", [editor] {
        if (editor->rules.rules.size() >= routing::kMaxRules)
            return;
        editor->rules.rules.emplace_back();
        editor->open = int(editor->rules.rules.size()) - 1;
        editor->fillRules();
    }));
    editor->rewriteGroup = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(editor->rewriteGroup, "Sites to replace");
    adw_preferences_group_set_description(editor->rewriteGroup, "The rest of the address stays the same.");
    adw_preferences_group_set_header_suffix(editor->rewriteGroup, AddButton("Add Site", [editor] {
        if (editor->rules.rewrites.size() >= routing::kMaxRewrites)
            return;
        editor->rules.rewrites.emplace_back();
        editor->openRewrite = int(editor->rules.rewrites.size()) - 1;
        editor->fillRewrites();
    }));
    editor->fillRules();
    editor->fillRewrites();
    for (auto* group : { ADW_PREFERENCES_GROUP(test), editor->ruleGroup, editor->rewriteGroup })
        adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), group);

    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), page);
    auto* navigation = adw_navigation_page_new(view, "Link Rules");
    // (After the rows, whose signals use it.)
    g_object_set_data_full(G_OBJECT(navigation), "summit-editor", editor, [](gpointer data) {
        Later([editor = static_cast<Editor*>(data)] { delete editor; });
    });
    return navigation;
}

} // namespace

void AddLinksGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Links");
    static constexpr routing::Target kFallbacks[] = { routing::Target::Default, routing::Target::Window, routing::Target::PrivateWindow, routing::Target::SmallWindow };
    const auto now = std::find(std::begin(kFallbacks), std::end(kFallbacks), Browser::shared().profile().linkRouting.fallback.target);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), Combo("Open links from other applications in",
        { "A tab", "A new window", "A private window", "A small window" }, now == std::end(kFallbacks) ? 0 : size_t(now - kFallbacks),
        [](size_t index) {
            Browser::shared().profile().linkRouting.fallback.target = kFallbacks[std::min(index, std::size(kFallbacks) - 1)];
            Browser::shared().saveSoon();
        }));
    auto* rules = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(rules), "Link rules");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(rules), "Where the links to a site open, and sites to replace by others");
    adw_action_row_add_suffix(ADW_ACTION_ROW(rules), gtk_image_new_from_icon_name("go-next-symbolic"));
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(rules), TRUE);
    Connect(rules, "activated", [rules] {
        if (auto* dialog = gtk_widget_get_ancestor(rules, ADW_TYPE_PREFERENCES_DIALOG))
            adw_preferences_dialog_push_subpage(ADW_PREFERENCES_DIALOG(dialog), LinkRulesPage());
    });
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), rules);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

} // namespace summit::gnome
