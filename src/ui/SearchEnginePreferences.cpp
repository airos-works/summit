// Search engines of one's own (SearchEnginePreferences.h, #721).
#if SUMMIT_MODERN_WEBKIT
#include "SearchEnginePreferences.h"
#include "FontSize.h"
#include "EntryProblem.h"
#include "SessionRequest.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/LinkPrivacy.h"
#include "core/Address.h"
#include "core/SearchSuggest.h"
#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <GridView.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <Window.h>
#include <ctime>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>

namespace summit {
namespace {
constexpr uint32 kOpenTabFirst = 'seot', kSuggest = 'sesg', kSelected = 'sesl', kAdd = 'sead', kEdit = 'seed', kRemove = 'serm',
    kRemoveConfirmed = 'serc', kUsual = 'sedf', kSave = 'sesv';

class EngineWindow final : public BWindow {
public:
    EngineWindow(std::shared_ptr<SharedProfile> profile, BMessenger near, CustomEngine engine, const std::string& note)
        : BWindow(BRect(0, 0, 460, 200), engine.id.empty() ? "Add Search Engine" : "Edit Search Engine", B_TITLED_WINDOW_LOOK,
              B_NORMAL_WINDOW_FEEL, B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS
                  | B_CLOSE_ON_ESCAPE),
          fProfile(std::move(profile)), fEngine(std::move(engine))
    {
        auto* grid = new BGridView(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING);
        auto field = [&](const char* name, const char* label, const std::string& value, size_t limit, int32 row) {
            auto* control = new BTextControl(name, label, value.c_str(), nullptr);
            control->TextView()->SetMaxBytes(limit);
            control->TextView()->SetExplicitMinSize(BSize(28 * be_plain_font->Size(), B_SIZE_UNSET));
            BLayoutBuilder::Grid<>(grid).AddTextControl(control, 0, row);
            return control;
        };
        fName = field("engine-name", "Name:", fEngine.name, 4 * kMaxEngineName, 0);
        fKeyword = field("engine-keyword", "Keyword:", fEngine.keyword, kMaxEngineKeyword, 1);
        fAddress = field("engine-address", "Address:", fEngine.address, kMaxEngineAddress, 2);
        auto hint = [](const char* name, const char* text) {
            auto* view = new BStringView(name, text);
            view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
            return view;
        };
        fProblem = new BStringView("engine-problem", note.c_str());
        fProblem->SetFont(be_bold_font);
        fProblem->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        auto* save = new BButton("engine-save", fEngine.id.empty() ? "Add" : "Save", new BMessage(kSave));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(grid)
            .AddGroup(B_VERTICAL, 2)
                .Add(hint("engine-hint", "%s in the address is where the text goes: https://example.com/search?q=%s"))
                .Add(hint("engine-hint2", "The keyword, if there is one, is typed before the text in the address field."))
            .End()
            .Add(fProblem)
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(new BButton("engine-cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(save)
            .End();
        save->MakeDefault(true);
        fName->MakeFocus();
        BHandler* handler = nullptr;
        BLooper* looper = nullptr;
        handler = near.Target(&looper);
        (void)handler;
        BRect over;
        if (auto* window = dynamic_cast<BWindow*>(looper); window && window->LockWithTimeout(200000) == B_OK) {
            over = window->Frame();
            window->Unlock();
        }
        if (over.IsValid()) CenterIn(over);
        else CenterOnScreen();
    }

    void MessageReceived(BMessage* message) override
    {
        if (message->what != kSave) {
            BWindow::MessageReceived(message);
            return;
        }
        fEngine.name = fName->Text();
        fEngine.keyword = fKeyword->Text();
        fEngine.address = fAddress->Text();
        std::string problem;
        fProfile->Change([&](Profile& profile) -> uint32 {
            problem = profile.SaveCustomEngine(fEngine);
            return problem.empty() ? SharedProfile::kSettingsChanged : 0;
        });
        if (problem.empty()) PostMessage(B_QUIT_REQUESTED);
        else {
            fProblem->SetText(problem.c_str());
            AnnounceText(problem);
        }
    }

private:
    std::shared_ptr<SharedProfile> fProfile;
    CustomEngine fEngine;
    BTextControl *fName, *fKeyword, *fAddress;
    BStringView* fProblem;
};
}

void EditSearchEngine(std::shared_ptr<SharedProfile> profile, BMessenger near, CustomEngine engine, const std::string& note)
{
    if (profile) (new EngineWindow(std::move(profile), near, std::move(engine), note))->Show();
}

void FetchSearchEngine(std::shared_ptr<SharedProfile> profile, BMessenger near, const OpenSearchLink& link, BWebKitView* view)
{
    std::vector<std::string> accepted;
    if (profile) accepted = profile->Read([&](const Profile& kept) {
        return kept.AcceptedCertificates(linkprivacy::HostOf(link.url), std::time(nullptr));
    });
    GetWithSession(view, link.url, "application/opensearchdescription+xml, application/xml;q=0.9, text/xml;q=0.9",
        kMaxOpenSearchBytes, std::move(accepted), [profile = std::move(profile), near, link](SessionResponse response) {
            std::string error;
            std::optional<CustomEngine> engine;
            if (response.status == 200) engine = ParseOpenSearch(response.body, error);
            else if (response.status) error = "The site answered " + std::to_string(response.status) + ".";
            else error = response.error;
            BMessage read(kAddSearchEngine);
            read.AddBool("read", true);
            near.SendMessage(&read);
            if (engine && engine->name.empty()) engine->name = link.title;
            EditSearchEngine(profile, near, engine.value_or(CustomEngine{}), engine ? "" : "The page's search engine could not be read. " + error);
        });
}

SearchEnginePreferences::SearchEnginePreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("search-engine-preferences", B_VERTICAL, 6), fProfile(std::move(profile))
{
    fOpenTabFirst = new BCheckBox("open-tab-first", "Return goes to an open tab first", new BMessage(kOpenTabFirst));
    fOpenTabFirst->SetToolTip("When the page typed in the address field is open in a tab, Return shows that tab instead of loading the page again.");
    fSuggest = new BCheckBox("search-suggestions", "Show suggestions from the search engine", new BMessage(kSuggest));
    fSuggestNote = new BTextView("search-suggestions-hint");
    fSuggestNote->MakeEditable(false);
    fSuggestNote->MakeSelectable(false);
    fSuggestNote->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    fSuggestNote->SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
    const rgb_color noteColor = tint_color(ui_color(B_PANEL_TEXT_COLOR), B_DARKEN_2_TINT);
    fSuggestNote->SetFontAndColor(be_plain_font, B_FONT_ALL, &noteColor);
    auto* title = new BStringView("own-engines-title", "Your own search engines and site searches:");
    fList = new BColumnListView("own-search-engines", B_NAVIGABLE, B_FANCY_BORDER, true);
    fList->AddColumn(new BStringColumn("Name", Scaled(150), Scaled(60), Scaled(400), B_TRUNCATE_END), 0);
    fList->AddColumn(new BStringColumn("Keyword", Scaled(80), Scaled(50), Scaled(200), B_TRUNCATE_END), 1);
    fList->AddColumn(new BStringColumn("Address", Scaled(260), Scaled(80), Scaled(900), B_TRUNCATE_MIDDLE), 2);
    fList->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    // Rows stay in fEngines' order.
    fList->SetSortingEnabled(false);
    fList->SetSelectionMessage(new BMessage(kSelected));
    fList->SetInvocationMessage(new BMessage(kEdit));
    fList->SetExplicitMinSize(ScaledListSize(470, 100));
    fEdit = new BButton("engine-edit", "Edit…", new BMessage(kEdit));
    fRemove = new BButton("engine-remove", "Remove…", new BMessage(kRemove));
    fDefault = new BButton("engine-default", "Make Default", new BMessage(kUsual));
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    BLayoutBuilder::Group<>(this)
        .Add(fOpenTabFirst)
        .Add(fSuggest)
        .Add(fSuggestNote)
        .AddStrut(2)
        .Add(title)
        .Add(fList)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(new BButton("engine-add", "Add…", new BMessage(kAdd)))
            .Add(fEdit)
            .Add(fRemove)
            .AddGlue()
            .Add(fDefault)
        .End()
        .Add(hint("engines-hint", "In the address field, type a keyword or a site's address and press Tab to search there."));
}

void SearchEnginePreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fOpenTabFirst->SetTarget(this);
    fSuggest->SetTarget(this);
    fList->SetTarget(this);
    for (BButton* button : {static_cast<BButton*>(FindView("engine-add")), fEdit, fRemove, fDefault}) button->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    Refresh();
    ShowSelection();
}

void SearchEnginePreferences::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

const CustomEngine* SearchEnginePreferences::Selected() const
{
    auto* row = fList->CurrentSelection();
    const int32 index = row ? fList->IndexOf(row) : -1;
    return index >= 0 && size_t(index) < fEngines.size() ? &fEngines[index] : nullptr;
}

void SearchEnginePreferences::Refresh()
{
    if (!fProfile) return;
    std::vector<CustomEngine> engines;
    std::string usual;
    bool openTabFirst = false, suggest = false;
    fProfile->Read([&](const Profile& profile) {
        for (const auto& [id, engine] : profile.customEngines) engines.push_back(engine);
        usual = profile.searchEngine;
        openTabFirst = profile.openTabFirst;
        suggest = profile.searchSuggestions;
    });
    std::sort(engines.begin(), engines.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    fOpenTabFirst->SetValue(openTabFirst ? B_CONTROL_ON : B_CONTROL_OFF);
    fSuggest->SetValue(suggest ? B_CONTROL_ON : B_CONTROL_OFF);
    if (const auto note = SearchSuggestionsNote(SuggestionSearchEngine(false)); note != fSuggestNote->Text()) fSuggestNote->SetText(note.c_str());
    if (engines == fEngines && usual == fUsual) return;
    const auto* before = Selected();
    const std::string selected = before ? before->id : std::string();
    const bool changed = engines != fEngines;
    fEngines = std::move(engines);
    fUsual = usual;
    fList->Clear();
    for (const auto& engine : fEngines) {
        auto* row = new BRow();
        row->SetField(new BStringField((engine.name + (engine.id == fUsual ? " (default)" : "")).c_str()), 0);
        row->SetField(new BStringField(engine.keyword.c_str()), 1);
        row->SetField(new BStringField(engine.address.c_str()), 2);
        fList->AddRow(row);
        if (engine.id == selected) fList->AddToSelection(row);
    }
    ShowSelection();
    if (changed && Window()) Window()->PostMessage(kSearchEnginesChanged);
}

void SearchEnginePreferences::ShowSelection()
{
    const auto* engine = Selected();
    fEdit->SetEnabled(engine);
    fRemove->SetEnabled(engine);
    fDefault->SetEnabled(engine && engine->id != fUsual);
}

void SearchEnginePreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kProfileChanged:
        Refresh();
        break;
    case kOpenTabFirst: {
        const bool on = fOpenTabFirst->Value() == B_CONTROL_ON;
        fProfile->Change([&](Profile& profile) -> uint32 {
            if (profile.openTabFirst == on) return 0;
            profile.openTabFirst = on;
            return SharedProfile::kSettingsChanged;
        });
        break;
    }
    case kSuggest: {
        const bool on = fSuggest->Value() == B_CONTROL_ON;
        fProfile->Change([&](Profile& profile) -> uint32 {
            if (profile.searchSuggestions == on) return 0;
            profile.searchSuggestions = on;
            return SharedProfile::kSettingsChanged;
        });
        break;
    }
    case kSelected:
        ShowSelection();
        break;
    case kAdd:
        EditSearchEngine(fProfile, BMessenger(Window()), {});
        break;
    case kEdit:
        if (const auto* engine = Selected()) EditSearchEngine(fProfile, BMessenger(Window()), *engine);
        break;
    case kRemove:
        if (const auto* engine = Selected()) {
            auto* confirmed = new BMessage(kRemoveConfirmed);
            confirmed->AddString("id", engine->id.c_str());
            auto* alert = new BAlert("remove engine", ("Remove the search engine “" + engine->name + "”?").c_str(), "Cancel", "Remove",
                nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
            alert->SetShortcut(0, B_ESCAPE);
            alert->Go(new BInvoker(confirmed, this));
        }
        break;
    case kRemoveConfirmed:
        if (message->GetInt32("which", 0) == 1)
            fProfile->Change([&](Profile& profile) -> uint32 {
                return profile.RemoveCustomEngine(message->GetString("id", "")) ? SharedProfile::kSettingsChanged : 0;
            });
        break;
    case kUsual:
        if (const auto* engine = Selected())
            fProfile->Change([&](Profile& profile) -> uint32 {
                return profile.ChooseSearchEngine(engine->id) ? SharedProfile::kSettingsChanged : 0;
            });
        break;
    default:
        BGroupView::MessageReceived(message);
    }
}
}
#endif
