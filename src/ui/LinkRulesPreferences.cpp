#if SUMMIT_MODERN_WEBKIT
#include "LinkRulesPreferences.h"
#include "FontSize.h"
#include "EntryProblem.h"

#include "Containers.h"
#include "LinkRouter.h"
#include "Messages.h"
#include "Profiles.h"
#include "SharedProfile.h"
#include <Application.h>
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <List.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <Roster.h>
#include <StringView.h>
#include <TextControl.h>
#include <Window.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <algorithm>
#include <strings.h>

namespace summit {
namespace {
constexpr uint32 kAdd = 'lrad', kEdit = 'lred', kRemove = 'lrrm', kUp = 'lrup', kDown = 'lrdn', kRuleSelected = 'lrsl', kFallback = 'lrfb',
    kAddRewrite = 'lrra', kRemoveRewrite = 'lrrr', kRewriteSelected = 'lrrs', kRewriteEdited = 'lrre', kTestEdited = 'lrte',
    kRuleSaved = 'lrsv', kSave = 'lrok', kCancel = 'lrcn', kMatchChosen = 'lrmc', kTargetChosen = 'lrtc', kChoice = 'lrch';

BStringView* Title(const char* name, const char* text)
{
    auto* view = new BStringView(name, text);
    view->SetFont(be_bold_font);
    return view;
}

BStringView* Hint(const char* name, const char* text)
{
    auto* view = new BStringView(name, text);
    view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    return view;
}

// An application's name for its signature, while the system knows it.
std::string ApplicationName(const std::string& signature)
{
    entry_ref ref;
    return be_roster->FindApp(signature.c_str(), &ref) == B_OK && ref.name ? ref.name : signature;
}

std::string LinksOf(const routing::Rule& rule)
{
    std::string text;
    switch (rule.match) {
    case routing::Match::Any: text = "Every link"; break;
    case routing::Match::Site: text = rule.text; break;
    case routing::Match::Pattern: text = "Addresses like " + rule.text; break;
    case routing::Match::Contains: text = "Addresses with “" + rule.text + "”"; break;
    }
    return rule.enabled ? text : text + " (off)";
}

std::string PlaceOf(const routing::Rule& rule)
{
    std::string place;
    switch (rule.target) {
    case routing::Target::Default: place = "As usual"; break;
    case routing::Target::Tab: place = "New tab"; break;
    case routing::Target::Window: place = "New window"; break;
    case routing::Target::PrivateWindow: place = "Private window"; break;
    case routing::Target::SmallWindow: place = "Small window"; break;
    }
    if (!rule.container.empty()) place += ", container " + rule.container;
    if (!rule.space.empty()) place += ", space " + rule.space;
    if (!rule.profile.empty()) place += ", profile " + rule.profile;
    return place;
}

BMenuField* Choices(const char* name, const char* label, const std::vector<std::pair<std::string, std::string>>& items,
    const std::string& value, uint32 what = kChoice)
{
    auto* menu = new BPopUpMenu(name);
    for (const auto& [id, text] : items) {
        auto* message = new BMessage(what);
        message->AddString("value", id.c_str());
        auto* item = new BMenuItem(text.c_str(), message);
        item->SetMarked(!strcasecmp(id.c_str(), value.c_str()));
        menu->AddItem(item);
    }
    // Something this computer does not have (a synced rule): kept as it is.
    if (!menu->FindMarked()) {
        auto* message = new BMessage(what);
        message->AddString("value", value.c_str());
        auto* item = new BMenuItem((value + " (not on this computer)").c_str(), message);
        item->SetMarked(true);
        menu->AddItem(item);
    }
    return new BMenuField(name, label, menu);
}

std::string Chosen(BMenuField* field)
{
    auto* item = field->Menu()->FindMarked();
    return item && item->Message() ? item->Message()->GetString("value", "") : "";
}

// One rule: "index" (-1: a new one) and the rule go back with kRuleSaved.
class LinkRuleWindow final : public BWindow {
public:
    LinkRuleWindow(const BMessenger& target, int32 index, const routing::Rule& rule, const std::vector<SpaceEntry>& spaces)
        : BWindow(BRect(0, 0, 100, 60), index < 0 ? "Add link rule" : "Edit link rule", B_TITLED_WINDOW_LOOK, B_MODAL_APP_WINDOW_FEEL,
            B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_V_RESIZABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
        , fTarget(target), fIndex(index)
    {
        fMatch = Choices("rule-match", "Links to:", { { "site", "A site and its subdomains" }, { "pattern", "Addresses like a pattern" },
            { "contains", "Addresses that contain" }, { "any", "Any site" } }, routing::MatchName(rule.match), kMatchChosen);
        fText = new BTextControl("rule-text", "Site:", rule.text.c_str(), nullptr);
        fText->SetModificationMessage(new BMessage(kMatchChosen));
        std::vector<std::pair<std::string, std::string>> sources { { "", "Any application" } };
        BList teams;
        be_roster->GetAppList(&teams);
        for (int32 i = 0; i < teams.CountItems(); ++i) {
            app_info info;
            if (be_roster->GetRunningAppInfo(team_id(addr_t(teams.ItemAt(i))), &info) != B_OK || (info.flags & (B_BACKGROUND_APP | B_ARGV_ONLY))) continue;
            std::string signature = info.signature;
            std::transform(signature.begin(), signature.end(), signature.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            app_info own;
            if (be_app->GetAppInfo(&own) == B_OK && !strcasecmp(own.signature, info.signature)) continue;
            if (std::none_of(sources.begin(), sources.end(), [&](const auto& known) { return known.first == signature; }))
                sources.emplace_back(signature, info.ref.name ? info.ref.name : signature);
        }
        if (!rule.source.empty() && std::none_of(sources.begin(), sources.end(), [&](const auto& known) { return known.first == rule.source; }))
            sources.emplace_back(rule.source, ApplicationName(rule.source));
        std::sort(sources.begin() + 1, sources.end(), [](const auto& a, const auto& b) { return strcasecmp(a.second.c_str(), b.second.c_str()) < 0; });
        fSource = Choices("rule-source", "From:", sources, rule.source);
        fPages = new BCheckBox("rule-pages", "Also links from one site to another in pages", nullptr);
        fPages->SetValue(rule.pages ? B_CONTROL_ON : B_CONTROL_OFF);
        fOpenIn = Choices("rule-target", "Open in:", { { "tab", "A new tab" }, { "window", "A new window" }, { "private", "A private window" },
            { "small", "A small window" } }, rule.target == routing::Target::Default ? "tab" : routing::TargetName(rule.target), kTargetChosen);
        std::vector<std::pair<std::string, std::string>> containers { { "", "None" } }, spaceNames { { "", "The window's" } }, profiles { { "", "This one" } };
        for (const auto& container : Containers::Shared().List()) if (!container.temporary) containers.emplace_back(container.name, container.name);
        for (const auto& space : spaces) spaceNames.emplace_back(space.space.name, space.space.name);
        for (const auto& profile : KnownProfiles().entries) if (profile.id != CurrentProfileID()) profiles.emplace_back(profile.name, profile.name);
        fContainer = Choices("rule-container", "Container:", containers, rule.container);
        fSpace = Choices("rule-space", "Space:", spaceNames, rule.space);
        fProfileMenu = Choices("rule-profile", "Profile:", profiles, rule.profile);
        fEnabled = new BCheckBox("rule-enabled", "Use this rule", nullptr);
        fEnabled->SetValue(rule.enabled ? B_CONTROL_ON : B_CONTROL_OFF);
        fProblem = new BStringView("rule-problem", "");
        auto* cancel = new BButton("cancel", "Cancel", new BMessage(kCancel));
        auto* save = new BButton("save", "Save", new BMessage(kSave));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
                .AddMenuField(fMatch, 0, 0)
                .AddTextControl(fText, 0, 1)
                .AddMenuField(fSource, 0, 2)
                .Add(fPages, 1, 3)
                .AddMenuField(fOpenIn, 0, 4)
                .AddMenuField(fContainer, 0, 5)
                .AddMenuField(fSpace, 0, 6)
                .AddMenuField(fProfileMenu, 0, 7)
                .Add(fEnabled, 1, 8)
            .End()
            .Add(fProblem)
            .AddGroup(B_HORIZONTAL).AddGlue().Add(cancel).Add(save).End();
        fText->SetExplicitMinSize(BSize(Scaled(320), B_SIZE_UNSET));
        SetDefaultButton(save);
        ShowMatch();
        ShowTarget();
        CenterOnScreen();
        fText->MakeFocus();
    }
    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kMatchChosen: ShowMatch(); break;
        case kTargetChosen: ShowTarget(); break;
        case kCancel: PostMessage(B_QUIT_REQUESTED); break;
        case kSave: {
            routing::Rule rule;
            const std::string match = Chosen(fMatch), target = Chosen(fOpenIn);
            for (const auto value : { routing::Match::Any, routing::Match::Site, routing::Match::Pattern, routing::Match::Contains })
                if (match == routing::MatchName(value)) rule.match = value;
            for (const auto value : { routing::Target::Tab, routing::Target::Window, routing::Target::PrivateWindow, routing::Target::SmallWindow })
                if (target == routing::TargetName(value)) rule.target = value;
            rule.text = fText->Text();
            rule.source = Chosen(fSource);
            rule.pages = fPages->Value() == B_CONTROL_ON;
            rule.enabled = fEnabled->Value() == B_CONTROL_ON;
            rule.container = Chosen(fContainer);
            rule.space = Chosen(fSpace);
            rule.profile = Chosen(fProfileMenu);
            rule = routing::Cleaned(rule);
            if (const auto problem = routing::Problem(rule); !problem.empty()) {
                fProblem->SetText(problem.c_str());
                AnnounceText(problem);
                (rule.match == routing::Match::Any ? static_cast<BView*>(fSource) : fText)->MakeFocus();
                break;
            }
            routing::Rules one;
            one.rules.push_back(rule);
            BMessage saved(kRuleSaved);
            saved.AddInt32("index", fIndex);
            saved.AddString("rule", routing::ToJson(one).dump().c_str());
            fTarget.SendMessage(&saved);
            PostMessage(B_QUIT_REQUESTED);
            break;
        }
        default: BWindow::MessageReceived(message);
        }
    }

private:
    void ShowMatch()
    {
        const std::string match = Chosen(fMatch);
        fText->SetLabel(match == "pattern" ? "Pattern:" : match == "contains" ? "Text:" : "Site:");
        fText->SetEnabled(match != "any");
        fText->TextView()->SetToolTip(match == "pattern" ? "Such as *.example.com/docs/*" : nullptr);
        fProblem->SetText(match == "pattern" ? "A * stands for anything, as in *.example.com/docs/*." : "");
    }
    // A private window is in no container and no space.
    void ShowTarget()
    {
        const bool ordinary = Chosen(fOpenIn) != "private";
        fContainer->SetEnabled(ordinary);
        fSpace->SetEnabled(ordinary);
    }
    BMessenger fTarget;
    int32 fIndex;
    BMenuField *fMatch, *fSource, *fOpenIn, *fContainer, *fSpace, *fProfileMenu;
    BTextControl* fText;
    BCheckBox *fPages, *fEnabled;
    BStringView* fProblem;
};
}

LinkRulesPreferences::LinkRulesPreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("link-rules", B_VERTICAL, 8)
    , fProfile(std::move(profile))
{
    fRules = new BColumnListView("link-rules-list", B_NAVIGABLE, B_FANCY_BORDER, true);
    fRules->AddColumn(new BStringColumn("Links to", Scaled(210), Scaled(80), Scaled(600), B_TRUNCATE_MIDDLE), 0);
    fRules->AddColumn(new BStringColumn("From", Scaled(150), Scaled(60), Scaled(400), B_TRUNCATE_END), 1);
    fRules->AddColumn(new BStringColumn("Open in", Scaled(190), Scaled(80), Scaled(500), B_TRUNCATE_END), 2);
    fRules->SetSortingEnabled(false);
    fRules->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fRules->SetSelectionMessage(new BMessage(kRuleSelected));
    fRules->SetInvocationMessage(new BMessage(kEdit));
    fRules->SetExplicitMinSize(ScaledListSize(470, 120));
    fAdd = new BButton("link-rule-add", "Add…", new BMessage(kAdd));
    fEdit = new BButton("link-rule-edit", "Edit…", new BMessage(kEdit));
    fRemove = new BButton("link-rule-remove", "Remove", new BMessage(kRemove));
    fUp = new BButton("link-rule-up", "Move up", new BMessage(kUp));
    fDown = new BButton("link-rule-down", "Move down", new BMessage(kDown));
    fFallback = new BMenuField("link-fallback", "Other links from applications open in:", new BPopUpMenu("fallback"));
    fRewrites = new BColumnListView("link-rewrites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fRewrites->AddColumn(new BStringColumn("Instead of", Scaled(260), Scaled(80), Scaled(600), B_TRUNCATE_MIDDLE), 0);
    fRewrites->AddColumn(new BStringColumn("Open", Scaled(260), Scaled(80), Scaled(600), B_TRUNCATE_MIDDLE), 1);
    fRewrites->SetSortingEnabled(false);
    fRewrites->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fRewrites->SetSelectionMessage(new BMessage(kRewriteSelected));
    fRewrites->SetExplicitMinSize(ScaledListSize(470, 80));
    fFrom = new BTextControl("rewrite-from", "Instead of:", "", new BMessage(kAddRewrite));
    fTo = new BTextControl("rewrite-to", "open:", "", new BMessage(kAddRewrite));
    fFrom->SetModificationMessage(new BMessage(kRewriteEdited));
    fTo->SetModificationMessage(new BMessage(kRewriteEdited));
    fAddRewrite = new BButton("rewrite-add", "Add", new BMessage(kAddRewrite));
    fRemoveRewrite = new BButton("rewrite-remove", "Remove", new BMessage(kRemoveRewrite));
    fProblem = Hint("rewrite-problem", "Only the site's name changes, as in www.example.com to old.example.com.");
    fTest = new BTextControl("link-test", "Test a link:", "", nullptr);
    fTest->SetModificationMessage(new BMessage(kTestEdited));
    fResult = new BStringView("link-test-result", "");
    fResult->SetTruncation(B_TRUNCATE_END);
    fResult->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this)
        .Add(Title("link-rules-title", "Where links open"))
        .Add(Hint("link-rules-hint", "The first rule that fits a link decides where it opens."))
        .Add(fRules)
        .AddGroup(B_HORIZONTAL, 8).Add(fAdd).Add(fEdit).Add(fRemove).AddGlue().Add(fUp).Add(fDown).End()
        .AddGroup(B_HORIZONTAL, 0).Add(fFallback).AddGlue().End()
        .Add(fTest)
        .Add(fResult)
        .AddStrut(6)
        .Add(Title("link-rewrites-title", "Other site names"))
        .Add(fRewrites)
        .AddGroup(B_HORIZONTAL, 8).Add(fFrom).Add(fTo).Add(fAddRewrite).Add(fRemoveRewrite).End()
        .Add(fProblem)
        .AddStrut(6);
}

void LinkRulesPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BButton* button : { fAdd, fEdit, fRemove, fUp, fDown, fAddRewrite, fRemoveRewrite }) button->SetTarget(this);
    for (BTextControl* field : { fFrom, fTo, fTest }) field->SetTarget(this);
    fRules->SetTarget(this);
    fRewrites->SetTarget(this);
    fProfile->AddListener(BMessenger(this));
    ShowRules();
}

void LinkRulesPreferences::DetachedFromWindow()
{
    fProfile->RemoveListener(BMessenger(this));
    fEditor.SendMessage(B_QUIT_REQUESTED);
    BGroupView::DetachedFromWindow();
}

void LinkRulesPreferences::ShowRules()
{
    const auto rules = fProfile->Read([](const Profile& profile) { return profile.linkRouting; });
    auto fill = [](BColumnListView* list, size_t count, auto&& fields) {
        auto* current = list->CurrentSelection();
        const int32 selected = current ? list->IndexOf(current) : -1;
        list->Clear();
        for (size_t i = 0; i < count; ++i) {
            auto* row = new BRow();
            int32 column = 0;
            for (const auto& text : fields(i)) row->SetField(new BStringField(text.c_str()), column++);
            list->AddRow(row);
        }
        if (selected >= 0 && count) list->SetFocusRow(std::min<int32>(selected, int32(count) - 1), true);
    };
    fill(fRules, rules.rules.size(), [&](size_t i) {
        const auto& rule = rules.rules[i];
        const std::string from = rule.source.empty() ? "Any application" : ApplicationName(rule.source);
        return std::vector<std::string> { LinksOf(rule), rule.pages ? from + ", pages" : from, PlaceOf(rule) };
    });
    fill(fRewrites, rules.rewrites.size(), [&](size_t i) { return std::vector<std::string> { rules.rewrites[i].from, rules.rewrites[i].to }; });
    auto* menu = fFallback->Menu();
    while (menu->CountItems() > 0) delete menu->RemoveItem(int32(0));
    const bool simple = rules.fallback.container.empty() && rules.fallback.space.empty() && rules.fallback.profile.empty();
    for (const auto& [target, label] : std::initializer_list<std::pair<routing::Target, const char*>> { { routing::Target::Default, "The front window, as usual" },
            { routing::Target::Window, "A new window" }, { routing::Target::PrivateWindow, "A private window" }, { routing::Target::SmallWindow, "A small window" } }) {
        auto* message = new BMessage(kFallback);
        message->AddString("target", routing::TargetName(target));
        auto* item = new BMenuItem(label, message);
        item->SetMarked(simple && rules.fallback.target == target);
        item->SetTarget(this);
        menu->AddItem(item);
    }
    // Set on another device, with a place this menu does not offer.
    if (!menu->FindMarked()) {
        auto* item = new BMenuItem(PlaceOf(rules.fallback).c_str(), nullptr);
        item->SetMarked(true);
        menu->AddItem(item);
    }
    ShowButtons();
    Test();
}

void LinkRulesPreferences::ShowButtons()
{
    auto* row = fRules->CurrentSelection();
    const int32 index = row ? fRules->IndexOf(row) : -1, count = fRules->CountRows();
    fAdd->SetEnabled(count < int32(routing::kMaxRules));
    fEdit->SetEnabled(index >= 0);
    fRemove->SetEnabled(index >= 0);
    fUp->SetEnabled(index > 0);
    fDown->SetEnabled(index >= 0 && index + 1 < count);
    fAddRewrite->SetEnabled(*fFrom->Text() && *fTo->Text() && fRewrites->CountRows() < int32(routing::kMaxRewrites));
    fRemoveRewrite->SetEnabled(fRewrites->CurrentSelection() != nullptr);
}

void LinkRulesPreferences::Test()
{
    std::string url = fTest->Text();
    if (url.empty()) {
        fResult->SetText("");
        return;
    }
    if (url.find("://") == std::string::npos) url = "https://" + url;
    const auto rules = LinkRules();
    fResult->SetText(routing::Explain(fProfile->Read([](const Profile& profile) { return profile.linkRouting; }),
        { WithoutRedirector(url), {}, true }).c_str());
}

void LinkRulesPreferences::Edit(int32 index)
{
    if (fEditor.IsValid()) return;
    const auto [rules, spaces] = fProfile->Read([](const Profile& profile) {
        return std::pair { profile.linkRouting.rules, OrderedSpaces(profile.spaces, profile.spaceContainers) };
    });
    if (index >= int32(rules.size())) return;
    auto* window = new LinkRuleWindow(BMessenger(this), index, index < 0 ? routing::Rule() : rules[index], spaces);
    fEditor = BMessenger(window);
    window->Show();
}

void LinkRulesPreferences::MessageReceived(BMessage* message)
{
    auto change = [&](auto&& edit) {
        fProfile->Change([&](Profile& profile) -> uint32 { return edit(profile.linkRouting) ? SharedProfile::kSettingsChanged : 0; });
    };
    auto* row = fRules->CurrentSelection();
    const int32 index = row ? fRules->IndexOf(row) : -1;
    switch (message->what) {
    case kProfileChanged:
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) ShowRules();
        break;
    case kRuleSelected: case kRewriteSelected: case kRewriteEdited: ShowButtons(); break;
    case kTestEdited: Test(); break;
    case kAdd: Edit(-1); break;
    case kEdit: if (index >= 0) Edit(index); break;
    case kRuleSaved: {
        const auto saved = routing::FromJson(nlohmann::json::parse(message->GetString("rule", ""), nullptr, false));
        const int32 at = message->GetInt32("index", -1);
        if (!saved.rules.empty()) change([&](routing::Rules& rules) {
            if (at >= 0 && size_t(at) < rules.rules.size()) rules.rules[at] = saved.rules.front();
            else if (rules.rules.size() < routing::kMaxRules) rules.rules.push_back(saved.rules.front());
            return true;
        });
        break;
    }
    case kRemove:
        change([&](routing::Rules& rules) {
            if (index < 0 || size_t(index) >= rules.rules.size()) return false;
            rules.rules.erase(rules.rules.begin() + index);
            return true;
        });
        break;
    case kUp: case kDown: {
        const int32 other = message->what == kUp ? index - 1 : index + 1;
        bool moved = false;
        change([&](routing::Rules& rules) {
            if (index < 0 || other < 0 || size_t(std::max(index, other)) >= rules.rules.size()) return false;
            std::swap(rules.rules[index], rules.rules[other]);
            return moved = true;
        });
        // The selection goes with the rule.
        if (moved) {
            ShowRules();
            fRules->SetFocusRow(other, true);
            ShowButtons();
        }
        break;
    }
    case kFallback:
        change([&](routing::Rules& rules) {
            routing::Rule fallback { true, {}, routing::Match::Any, {}, false, routing::Target::Default, {}, {}, {} };
            for (const auto target : { routing::Target::Window, routing::Target::PrivateWindow, routing::Target::SmallWindow })
                if (!std::strcmp(message->GetString("target", ""), routing::TargetName(target))) fallback.target = target;
            rules.fallback = fallback;
            return true;
        });
        break;
    case kAddRewrite: {
        const auto rewrite = routing::Cleaned(routing::HostRewrite { true, fFrom->Text(), fTo->Text() });
        if (rewrite.from.empty() && rewrite.to.empty()) break;
        auto problem = routing::Problem(rewrite);
        if (!problem.empty()) {
            fProblem->SetText(problem.c_str());
            AnnounceText(problem);
            break;
        }
        change([&](routing::Rules& rules) {
            std::erase_if(rules.rewrites, [&](const auto& old) { return old.from == rewrite.from; });
            if (rules.rewrites.size() < routing::kMaxRewrites) rules.rewrites.push_back(rewrite);
            return true;
        });
        fFrom->SetText("");
        fTo->SetText("");
        fProblem->SetText("Only the site's name changes, as in www.example.com to old.example.com.");
        fFrom->MakeFocus();
        break;
    }
    case kRemoveRewrite:
        change([&](routing::Rules& rules) {
            auto* selected = fRewrites->CurrentSelection();
            const int32 at = selected ? fRewrites->IndexOf(selected) : -1;
            if (at < 0 || size_t(at) >= rules.rewrites.size()) return false;
            rules.rewrites.erase(rules.rewrites.begin() + at);
            return true;
        });
        break;
    default: BGroupView::MessageReceived(message);
    }
}

} // namespace summit
#endif
