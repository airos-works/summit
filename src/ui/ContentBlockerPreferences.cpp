#include "ContentBlockerPreferences.h"
#include "EntryProblem.h"
#include "core/ContentBlockerService.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "core/ContentBlocker.h"
#include "core/Profile.h"
#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <File.h>
#include <FilePanel.h>
#include <FindDirectory.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TabView.h>
#include <TextControl.h>
#include <TextView.h>
#include <Window.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <set>
#include <utility>

namespace summit {
namespace {
using contentblocker::Category;
using contentblocker::Level;
using ListState = ContentBlockerService::ListState;

// Preferences › Privacy.
constexpr uint32 kLevelChosen = 'cblv', kUpdate = 'cbup', kRefresh = 'cbrf', kSwitchToggled = 'cbsw', kShowLists = 'cbfl',
    kSiteSelected = 'cbss', kSiteRemove = 'cbsr', kWebFontsChosen = 'cbwf';
// The Filter Lists window.
constexpr uint32 kListToggled = 'cblt', kListSelected = 'cbls', kListInvoked = 'cbli', kUpdateList = 'cbul', kUpdateAll = 'cbua',
    kRemoveList = 'cbrl', kAddressEdited = 'cbae', kAddList = 'cbal', kAddFile = 'cbaf', kFileChosen = 'cbfc',
    kFiltersEdited = 'cbme', kApplyFilters = 'cbma', kRevertFilters = 'cbmr', kProblemSelected = 'cbmp', kTick = 'cbtk',
    kShowFilterLists = 'cbsm';

// The annoyance switches (#337), as ContentBlockerService::SetSwitch names
// them: cookie notices are hidden unless turned off, as in Brave.
struct Switch {
    const char* name;
    const char* label;
    const char* tip;
};
constexpr Switch kSwitches[] = {
    { "cookie-notices", "Hide cookie notices", "Cookie notices are hidden, never answered: a site then treats you as not "
        "having agreed. The shield button shows them again on a site." },
    { "chat", "Hide chat widgets", "Support and sales chat bubbles." },
    { "social", "Hide social media buttons and sign-in prompts", "Like and share buttons, embedded posts, and "
        "“Sign in with Google” or Facebook prompts. Sign-in pages still work." },
    { "notices", "Hide newsletter and open-in-app pop-ups", "Newsletter sign-up pop-ups, “Open in the app” banners and "
        "requests to show notifications." },
    { "embeds", "Click to load embedded videos and posts", "YouTube, Vimeo, X, Facebook, Instagram and TikTok players and posts "
        "in other sites wait for a click, so those sites do not learn what you read (#469)." },
};

// "152,158".
std::string Count(size_t value)
{
    std::string text = std::to_string(value);
    for (int i = int(text.size()) - 3; i > 0; i -= 3) text.insert(size_t(i), ",");
    return text;
}

// "2 Dec 2026, 10:04" (local time).
std::string When(int64 when)
{
    static const char* const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const time_t time = static_cast<time_t>(when);
    struct tm local {};
    if (when <= 0 || !localtime_r(&time, &local)) return "";
    char text[64];
    std::snprintf(text, sizeof(text), "%d %s %d, %02d:%02d", local.tm_mday, months[local.tm_mon], local.tm_year + 1900,
        local.tm_hour, local.tm_min);
    return text;
}

const char* LevelHint(Level level)
{
    switch (level) {
    case Level::Off:
        return "Nothing is blocked. Extensions such as uBlock Origin still work.";
    case Level::Standard:
        return "Trackers and ads from other sites are blocked; a site's own content is not.";
    case Level::Aggressive:
        return "A site's own trackers and ads are blocked too, and ad spaces are hidden everywhere. Some pages may break.";
    }
    return "";
}

BStringView* Hint(const char* name, const char* text)
{
    auto* view = new BStringView(name, text);
    view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    return view;
}

// "https://easylist.to/" -> "easylist.to".
std::string Bare(std::string url)
{
    for (const char* scheme : { "https://", "http://" })
        if (url.rfind(scheme, 0) == 0) url.erase(0, std::strlen(scheme));
    while (!url.empty() && url.back() == '/') url.pop_back();
    return url;
}

std::string Lower(std::string text)
{
    for (auto& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

const char* GroupTitle(Category category)
{
    return category == Category::Custom ? "Added by you" : contentblocker::CategoryName(category);
}

// The order the Filter Lists window groups the lists in.
constexpr Category kCategoryOrder[] = { Category::Ads, Category::Privacy, Category::Security, Category::Multipurpose,
    Category::Unbreak, Category::Regional, Category::CookieNotices, Category::Social, Category::Notices, Category::Chat,
    Category::Annoyances, Category::Custom };

// What the Updated column says about a list.
std::string UpdatedText(const ListState& state)
{
    if (!state.error.empty()) return "Failed: " + state.error;
    if (state.source == "built-in") return "Built into Summit";
    if (state.source == "file") return state.updated ? "From a file, " + When(state.updated) : "From a file";
    if (state.source == "downloaded" && state.updated) return When(state.updated);
    return state.enabled ? "Not downloaded yet" : "";
}

// A row of the Filter Lists window: a list, with a check box in front that
// turns it on and off, or the title of a group of lists. A BStringField, so
// that the title is what the list's accessible text reads.
class ListField : public BStringField {
public:
    ListField(const std::string& title, std::string name, bool checkable, bool checked)
        : BStringField(title.c_str()), name(std::move(name)), checkable(checkable), checked(checked)
    {
    }
    std::string name;
    bool checkable = false, checked = false;
};

class ListColumn : public BStringColumn {
public:
    explicit ListColumn(BMessenger target)
        : BStringColumn("List", 290, 160, 1000, B_TRUNCATE_END), fTarget(target)
    {
        SetWantsEvents(true);
    }

    void DrawField(BField* field, BRect rect, BView* parent) override
    {
        auto* item = dynamic_cast<ListField*>(field);
        if (!item) {
            BStringColumn::DrawField(field, rect, parent);
            return;
        }
        font_height height;
        parent->GetFontHeight(&height);
        float x = rect.left + 6;
        if (item->checkable) {
            // As BCheckBox sizes its box.
            const float size = BoxSize(height);
            BRect box(x, 0, x + size - 1, size - 1);
            box.OffsetTo(x, rect.top + std::floor((rect.Height() - size) / 2));
            be_control_look->DrawCheckBox(parent, box, rect, ui_color(B_PANEL_BACKGROUND_COLOR),
                item->checked ? BControlLook::B_ACTIVATED : 0);
            x += size + 6;
        }
        BFont font;
        parent->GetFont(&font);
        if (!item->checkable) {
            // A group's title.
            const float size = font.Size();
            parent->PushState();
            font = *be_bold_font;
            font.SetSize(size);
            parent->SetFont(&font);
        }
        BString text(item->String());
        font.TruncateString(&text, B_TRUNCATE_END, std::max(0.0f, rect.right - x - 4));
        const float baseline = std::floor(rect.top + height.ascent + (rect.Height() + 1 - (height.ascent + height.descent)) / 2);
        parent->DrawString(text.String(), BPoint(x, baseline));
        if (!item->checkable) parent->PopState();
    }

    void MouseDown(BColumnListView* parent, BRow* row, BField* field, BRect fieldRect, BPoint point, uint32 buttons) override
    {
        auto* item = dynamic_cast<ListField*>(field);
        if (!item || !item->checkable || !(buttons & B_PRIMARY_MOUSE_BUTTON)) return;
        // The field's rectangle does not count the outline's indent (one
        // level for a list): the box and a little around it toggle.
        font_height height;
        parent->GetFontHeight(&height);
        if (point.x > fieldRect.left + 2 * parent->LatchWidth() + 12 + BoxSize(height)) return;
        item->checked = !item->checked;
        parent->UpdateRow(row);
        BMessage toggled(kListToggled);
        toggled.AddString("name", item->name.c_str());
        toggled.AddBool("enabled", item->checked);
        fTarget.SendMessage(&toggled);
    }

private:
    static float BoxSize(const font_height& height) { return std::ceil(3.0f + height.ascent) + 1; }
    BMessenger fTarget;
};

// My filters' text: says each change to its window.
class FiltersView : public BTextView {
public:
    FiltersView() : BTextView("my-filters") { }

protected:
    void InsertText(const char* text, int32 length, int32 offset, const text_run_array* runs) override
    {
        BTextView::InsertText(text, length, offset, runs);
        if (Looper()) Looper()->PostMessage(kFiltersEdited);
    }
    void DeleteText(int32 from, int32 to) override
    {
        BTextView::DeleteText(from, to);
        if (Looper()) Looper()->PostMessage(kFiltersEdited);
    }
};

// Preferences › Privacy › Filter Lists…
class FilterListsWindow : public BWindow {
public:
    FilterListsWindow(BRect near, bool myFilters);
    ~FilterListsWindow() override;
    bool QuitRequested() override;
    void MessageReceived(BMessage*) override;

private:
    void Refresh();
    void ShowLists(const std::vector<ListState>&);
    void ShowSelected();
    void ShowProblems();
    void LoadFilters(const std::string& text);
    void AddByAddress();
    void AddFile(const BMessage&);
    const ListState* Selected() const;
    std::string SelectedName() const;
    BTabView* fTabs = nullptr;
    // Lists.
    BColumnListView* fLists = nullptr;
    BStringView* fDetails = nullptr;
    BStringView* fDetailsMore = nullptr;
    BButton* fUpdateOne = nullptr;
    BButton* fRemove = nullptr;
    BButton* fUpdateAll = nullptr;
    BTextControl* fAddress = nullptr;
    BButton* fAdd = nullptr;
    BButton* fAddFile = nullptr;
    std::unique_ptr<BFilePanel> fPanel;
    std::map<std::string, BRow*> fListRows;
    std::map<Category, BRow*> fGroupRows;
    std::vector<ListState> fStates;
    std::string fSelectAfterRefresh;
    // My filters.
    FiltersView* fFilters = nullptr;
    BStringView* fProblemsTitle = nullptr;
    BListView* fProblems = nullptr;
    std::vector<size_t> fProblemLines;
    BButton* fApply = nullptr;
    BButton* fRevert = nullptr;
    // The text as the service has it, and whether the user changed it since.
    std::string fLoadedFilters;
    bool fFiltersEdited = false;
    // The text the problems were found in; when to look again.
    std::string fCheckedFilters;
    bigtime_t fProblemsDue = 0;
    BStringView* fStatus = nullptr;
    std::string fNote;
    std::unique_ptr<BMessageRunner> fTick;
};

BMessenger gFilterListsWindow;

FilterListsWindow::FilterListsWindow(BRect near, bool myFilters)
    : BWindow(BRect(0, 0, 720, 520), "Filter lists — Summit", B_TITLED_WINDOW,
        B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
{
    const BMessenger self(this);
    // Lists.
    fLists = new BColumnListView("filter-lists", B_NAVIGABLE, B_FANCY_BORDER, true);
    fLists->AddColumn(new ListColumn(self), 0);
    fLists->AddColumn(new BStringColumn("Rules", 80, 50, 140, B_TRUNCATE_END, B_ALIGN_RIGHT), 1);
    fLists->AddColumn(new BStringColumn("Updated", 160, 80, 500, B_TRUNCATE_END), 2);
    fLists->AddColumn(new BStringColumn("Licence", 220, 80, 600, B_TRUNCATE_END), 3);
    fLists->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fLists->SetSortingEnabled(false);
    fLists->SetSelectionMessage(new BMessage(kListSelected));
    fLists->SetInvocationMessage(new BMessage(kListInvoked));
    fLists->SetExplicitMinSize(BSize(560, 220));
    fDetails = Hint("filter-list-details", "");
    fDetails->SetTruncation(B_TRUNCATE_END);
    fDetails->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    fDetails->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fDetailsMore = Hint("filter-list-details-more", "");
    fDetailsMore->SetTruncation(B_TRUNCATE_MIDDLE);
    fDetailsMore->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    fDetailsMore->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fUpdateOne = new BButton("filter-list-update", "Update", new BMessage(kUpdateList));
    fUpdateOne->SetEnabled(false);
    fRemove = new BButton("filter-list-remove", "Remove", new BMessage(kRemoveList));
    fRemove->SetEnabled(false);
    fUpdateAll = new BButton("filter-lists-update", "Update All Now", new BMessage(kUpdateAll));
    fAddress = new BTextControl("filter-list-address", "Add a list by address:", "", new BMessage(kAddList));
    fAddress->SetModificationMessage(new BMessage(kAddressEdited));
    fAdd = new BButton("filter-list-add", "Add", new BMessage(kAddList));
    fAdd->SetEnabled(false);
    fAddFile = new BButton("filter-list-add-file", "Add from File…", new BMessage(kAddFile));
    auto* lists = new BGroupView("Lists", B_VERTICAL, 6);
    BLayoutBuilder::Group<>(lists).SetInsets(B_USE_WINDOW_SPACING)
        .Add(Hint("filter-lists-hint", "Summit blocks with the lists that are on. Lists for other languages and for "
            "annoyances are in their groups."))
        .Add(fLists, 1)
        .Add(fDetails)
        .Add(fDetailsMore)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fUpdateOne)
            .Add(fRemove)
            .AddGlue()
            .Add(fUpdateAll)
        .End()
        .AddStrut(4)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fAddress, 1)
            .Add(fAdd)
            .Add(fAddFile)
        .End()
        .Add(Hint("filter-list-add-hint", "Filter lists in Adblock Plus or uBlock Origin syntax, and hosts files. "
            "Lists added by address are kept up to date."));
    // My filters.
    fFilters = new FiltersView();
    fFilters->SetStylable(true);
    fFilters->SetWordWrap(false);
    fFilters->SetFontAndColor(be_fixed_font);
    fFilters->SetDoesUndo(true);
    auto* filtersScroll = new BScrollView("my-filters-scroll", fFilters, 0, true, true);
    filtersScroll->SetExplicitMinSize(BSize(400, 200));
    fProblemsTitle = new BStringView("my-filters-problems-title", "");
    fProblems = new BListView("my-filters-problems");
    fProblems->SetSelectionMessage(new BMessage(kProblemSelected));
    auto* problemsScroll = new BScrollView("my-filters-problems-scroll", fProblems, 0, false, true);
    problemsScroll->SetExplicitMinSize(BSize(B_SIZE_UNSET, 60));
    fApply = new BButton("my-filters-apply", "Apply", new BMessage(kApplyFilters));
    fApply->SetEnabled(false);
    fRevert = new BButton("my-filters-revert", "Revert", new BMessage(kRevertFilters));
    fRevert->SetEnabled(false);
    auto* filters = new BGroupView("My Filters", B_VERTICAL, 6);
    BLayoutBuilder::Group<>(filters).SetInsets(B_USE_WINDOW_SPACING)
        .Add(Hint("my-filters-hint", "Your own rules, one per line, as uBlock Origin writes them: ||ads.example.com^ "
            "blocks a server,"))
        .Add(Hint("my-filters-hint-2", "example.com##.banner hides an element on a site, @@||example.com^ allows a site; "
            "! starts a comment."))
        .Add(filtersScroll, 3)
        .Add(fProblemsTitle)
        .Add(problemsScroll, 1)
        .AddGroup(B_HORIZONTAL, 8)
            .AddGlue()
            .Add(fRevert)
            .Add(fApply)
        .End();
    fTabs = new BTabView("filter-lists-tabs", B_WIDTH_FROM_LABEL);
    fTabs->AddTab(lists);
    fTabs->AddTab(filters);
    fTabs->SetBorder(B_NO_BORDER);
    fStatus = new BStringView("filter-lists-status", "");
    fStatus->SetTruncation(B_TRUNCATE_END);
    fStatus->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
        .SetInsets(0, B_USE_SMALL_SPACING, 0, 0)
        .Add(fTabs)
        .AddGroup(B_HORIZONTAL, 0)
            .SetInsets(B_USE_WINDOW_SPACING, 0, B_USE_WINDOW_SPACING, B_USE_WINDOW_SPACING)
            .Add(fStatus)
        .End();
    LoadFilters(ContentBlockerService::Shared().MyFilters());
    if (myFilters) fTabs->Select(1);
    Refresh();
    ShowProblems();
    if (near.IsValid()) {
        MoveTo(near.left + 40, near.top + 40);
        MoveOnScreen();
    } else CenterOnScreen();
    BMessage tick(kTick);
    fTick = std::make_unique<BMessageRunner>(self, &tick, 500000);
}

FilterListsWindow::~FilterListsWindow() = default;

bool FilterListsWindow::QuitRequested()
{
    if (fFiltersEdited) {
        auto* alert = new BAlert("My filters", "Your changes to My filters are not applied yet.", "Discard", "Cancel", "Apply",
            B_WIDTH_AS_USUAL, B_WARNING_ALERT);
        alert->SetShortcut(1, B_ESCAPE);
        const int32 which = alert->Go();
        if (which == 1) return false;
        if (which == 2) ContentBlockerService::Shared().SetMyFilters(fFilters->Text());
    }
    fTick.reset();
    return true;
}

void FilterListsWindow::LoadFilters(const std::string& text)
{
    fLoadedFilters = text;
    fFilters->SetText(text.c_str());
    fFiltersEdited = false;
    fApply->SetEnabled(false);
    fRevert->SetEnabled(false);
    fProblemsDue = system_time();
}

const ListState* FilterListsWindow::Selected() const
{
    const std::string name = SelectedName();
    for (const auto& state : fStates)
        if (!name.empty() && state.list.name == name) return &state;
    return nullptr;
}

std::string FilterListsWindow::SelectedName() const
{
    auto* row = fLists->CurrentSelection();
    auto* field = row ? dynamic_cast<ListField*>(row->GetField(0)) : nullptr;
    return field && field->checkable ? field->name : std::string();
}

void FilterListsWindow::Refresh()
{
    auto& service = ContentBlockerService::Shared();
    ShowLists(service.Lists());
    const auto status = service.CurrentStatus();
    std::string text;
    if (!fNote.empty()) text = fNote;
    else if (!status.error.empty()) text = status.error;
    else if (!status.activity.empty()) text = status.activity;
    else if (status.level == Level::Off) text = "Blocking is off in normal windows (Preferences › Privacy); private and Tor windows block at Standard.";
    else if (status.active) text = Count(status.networkRules + status.hidingRules) + " rules in use.";
    else text = "The lists are not in use yet.";
    if (text != fStatus->Text()) fStatus->SetText(text.c_str());
    const bool busy = !status.activity.empty();
    fUpdateAll->SetEnabled(!busy);
    const auto* selected = Selected();
    fUpdateOne->SetEnabled(!busy && selected && selected->enabled && selected->source != "file");
    // A rule from Block Element… (or another window): shown unless the
    // user is changing the text here.
    if (!fFiltersEdited) {
        const std::string filters = service.MyFilters();
        if (filters != fLoadedFilters) LoadFilters(filters);
    }
}

void FilterListsWindow::ShowLists(const std::vector<ListState>& lists)
{
    std::set<std::string> names, shown;
    for (const auto& state : lists) names.insert(state.list.name);
    for (const auto& [name, row] : fListRows) shown.insert(name);
    if (names != shown) {
        // A list was added or removed: the rows are made again, keeping the
        // groups that were open and the selection.
        std::set<Category> open;
        bool first = fGroupRows.empty();
        for (const auto& [category, row] : fGroupRows)
            if (row->IsExpanded()) open.insert(category);
        std::string selected = fSelectAfterRefresh.empty() ? SelectedName() : fSelectAfterRefresh;
        fSelectAfterRefresh.clear();
        fLists->Clear();
        fListRows.clear();
        fGroupRows.clear();
        for (Category category : kCategoryOrder) {
            BRow* group = nullptr;
            bool anyOn = false;
            for (const auto& state : lists) {
                if (state.list.category != category) continue;
                if (!group) {
                    group = new BRow();
                    group->SetField(new ListField(GroupTitle(category), { }, false, false), 0);
                    group->SetField(new BStringField(""), 1);
                    group->SetField(new BStringField(""), 2);
                    group->SetField(new BStringField(""), 3);
                    fLists->AddRow(group);
                    fGroupRows[category] = group;
                }
                auto* row = new BRow();
                row->SetField(new ListField(state.list.title.empty() ? state.list.name : state.list.title, state.list.name, true,
                    state.enabled), 0);
                row->SetField(new BStringField(""), 1);
                row->SetField(new BStringField(""), 2);
                row->SetField(new BStringField(""), 3);
                fLists->AddRow(row, group);
                fListRows[state.list.name] = row;
                anyOn |= state.enabled;
                if (state.list.name == selected) open.insert(category);
            }
            // At first the groups with lists in use are open; Regional and
            // the optional groups are closed until the user opens them.
            if (group) fLists->ExpandOrCollapse(group, first ? anyOn || category == Category::Custom : open.contains(category));
        }
        if (auto found = fListRows.find(selected); found != fListRows.end()) {
            fLists->AddToSelection(found->second);
            fLists->ScrollTo(found->second);
        }
    }
    fStates = lists;
    std::map<Category, size_t> groupRules;
    auto set = [](BRow* row, int32 index, const std::string& text) {
        auto* field = static_cast<BStringField*>(row->GetField(index));
        if (text == field->String()) return false;
        field->SetString(text.c_str());
        return true;
    };
    for (const auto& state : lists) {
        auto found = fListRows.find(state.list.name);
        if (found == fListRows.end()) continue;
        BRow* row = found->second;
        auto* title = static_cast<ListField*>(row->GetField(0));
        bool changed = title->checked != state.enabled;
        title->checked = state.enabled;
        const std::string rules = !state.enabled ? "" : state.rules ? Count(state.rules) : "–";
        changed |= set(row, 1, rules);
        changed |= set(row, 2, UpdatedText(state));
        changed |= set(row, 3, state.list.category == Category::Custom ? "" : state.list.licence);
        if (changed) fLists->UpdateRow(row);
        if (state.enabled) groupRules[state.list.category] += state.rules;
    }
    for (const auto& [category, row] : fGroupRows) {
        const size_t rules = groupRules[category];
        if (set(row, 1, rules ? Count(rules) : "")) fLists->UpdateRow(row);
    }
    ShowSelected();
}

void FilterListsWindow::ShowSelected()
{
    const auto* state = Selected();
    std::string details, more;
    if (state) {
        const auto& list = state->list;
        details = list.title.empty() ? list.name : list.title;
        if (!state->version.empty()) details += " · version " + state->version;
        const std::string home = Bare(state->homepage.empty() ? list.homepage : state->homepage);
        if (!home.empty()) details += " · " + home;
        if (!list.languages.empty()) {
            std::string languages;
            for (const auto& language : list.languages) languages += (languages.empty() ? "" : ", ") + language;
            details += " · for " + languages;
        }
        if (!state->error.empty())
            more = "The last update failed (" + state->error + "); the copy from before is in use.";
        else if (state->source == "file")
            more = "Added from a file.";
        else if (!list.urls.empty())
            more = "Address: " + list.urls.front();
    } else if (fLists->CurrentSelection()) {
        details = "Open a group to see its lists; turn a list on with its check box.";
    }
    if (details != fDetails->Text()) fDetails->SetText(details.c_str());
    if (more != fDetailsMore->Text()) fDetailsMore->SetText(more.c_str());
    fRemove->SetEnabled(state && state->list.category == Category::Custom);
}

void FilterListsWindow::ShowProblems()
{
    const std::string text = fFilters->Text();
    fProblemsDue = 0;
    fCheckedFilters = text;
    const auto problems = ContentBlockerService::Problems(text);
    // The lines Summit does not apply are coloured, and listed with why.
    std::vector<std::pair<int32, int32>> lines;
    for (size_t start = 0; start <= text.size();) {
        const size_t end = std::min(text.find('\n', start), text.size());
        lines.emplace_back(static_cast<int32>(start), static_cast<int32>(end));
        start = end + 1;
    }
    BFont font(be_fixed_font);
    const rgb_color normal = ui_color(B_DOCUMENT_TEXT_COLOR);
    const rgb_color failure = ui_color(B_FAILURE_COLOR);
    int32 selectionStart = 0, selectionEnd = 0;
    fFilters->GetSelection(&selectionStart, &selectionEnd);
    fFilters->SetFontAndColor(0, fFilters->TextLength(), &font, B_FONT_ALL, &normal);
    for (const auto& [line, reason] : problems) {
        if (line == 0 || line > lines.size()) continue;
        const auto [from, to] = lines[line - 1];
        if (to > from) fFilters->SetFontAndColor(from, to, &font, B_FONT_ALL, &failure);
    }
    // Typing goes on in the ordinary colour.
    fFilters->Select(selectionStart, selectionEnd);
    if (selectionStart == selectionEnd) fFilters->SetFontAndColor(selectionStart, selectionStart, &font, B_FONT_ALL, &normal);
    while (auto* item = fProblems->RemoveItem(int32(0))) delete item;
    fProblemLines.clear();
    for (const auto& [line, reason] : problems) {
        const std::string entry = "Line " + std::to_string(line) + ": " + reason;
        fProblems->AddItem(new BStringItem(entry.c_str()));
        fProblemLines.push_back(line);
    }
    std::string title;
    if (problems.empty())
        title = text.find_first_not_of(" \t\r\n") == std::string::npos ? "No rules of your own yet." : "Summit applies every rule.";
    else
        title = problems.size() == 1 ? "1 line is not applied:" : std::to_string(problems.size()) + " lines are not applied:";
    fProblemsTitle->SetText(title.c_str());
}

void FilterListsWindow::AddByAddress()
{
    std::string url = fAddress->Text();
    url.erase(0, url.find_first_not_of(" \t"));
    url.erase(url.find_last_not_of(" \t") + 1);
    if (url.empty()) return;
    std::string error;
    const std::string name = ContentBlockerService::Shared().AddList(url, error);
    if (name.empty()) {
        fNote = error.empty() ? "Summit cannot fetch a list from that address." : error;
        fStatus->SetText(fNote.c_str());
        AnnounceText(fNote);
        return;
    }
    fNote.clear();
    fAddress->SetText("");
    fAdd->SetEnabled(false);
    fSelectAfterRefresh = name;
    Refresh();
}

void FilterListsWindow::AddFile(const BMessage& message)
{
    entry_ref ref;
    if (message.FindRef("refs", &ref) != B_OK) return;
    BPath path(&ref);
    if (path.InitCheck() != B_OK) return;
    std::string error;
    const std::string name = ContentBlockerService::Shared().AddListFile(path.Path(), error);
    if (name.empty()) {
        fNote = error.empty() ? std::string(path.Leaf()) + " is not a filter list or hosts file." : error;
        fStatus->SetText(fNote.c_str());
        AnnounceText(fNote);
        return;
    }
    fNote.clear();
    fSelectAfterRefresh = name;
    Refresh();
}

void FilterListsWindow::MessageReceived(BMessage* message)
{
    auto& service = ContentBlockerService::Shared();
    switch (message->what) {
    case kTick:
        Refresh();
        if (fProblemsDue && system_time() >= fProblemsDue) ShowProblems();
        break;
    case kListToggled: {
        const char* name = message->GetString("name", "");
        if (*name) service.SetListEnabled(name, message->GetBool("enabled", false));
        fNote.clear();
        Refresh();
        break;
    }
    case kListInvoked: {
        // Enter or a double click turns the list on or off.
        auto* row = fLists->CurrentSelection();
        auto* field = row ? dynamic_cast<ListField*>(row->GetField(0)) : nullptr;
        if (!field || !field->checkable) break;
        field->checked = !field->checked;
        fLists->UpdateRow(row);
        service.SetListEnabled(field->name, field->checked);
        Refresh();
        break;
    }
    case kListSelected:
        ShowSelected();
        Refresh();
        break;
    case kUpdateList:
        if (const auto* state = Selected()) {
            service.UpdateNow(state->list.name);
            fNote.clear();
            fUpdateOne->SetEnabled(false);
            fStatus->SetText(("Updating " + state->list.title + "…").c_str());
        }
        break;
    case kUpdateAll:
        service.UpdateNow();
        fNote.clear();
        fUpdateAll->SetEnabled(false);
        fStatus->SetText("Updating the lists…");
        break;
    case kRemoveList:
        if (const auto* state = Selected(); state && state->list.category == Category::Custom) {
            const std::string title = state->list.title.empty() ? state->list.name : state->list.title;
            const std::string question = "Remove “" + title + "”? Its rules no longer apply.";
            auto* alert = new BAlert("Remove list", question.c_str(), "Cancel", "Remove", nullptr, B_WIDTH_AS_USUAL,
                B_WARNING_ALERT);
            alert->SetShortcut(0, B_ESCAPE);
            if (alert->Go() == 1) {
                service.RemoveList(state->list.name);
                fNote.clear();
                Refresh();
            }
        }
        break;
    case kAddressEdited: {
        const std::string text = fAddress->Text();
        fAdd->SetEnabled(text.find_first_not_of(" \t") != std::string::npos);
        // An error about the last address goes when it is changed.
        if (!fNote.empty()) {
            fNote.clear();
            Refresh();
        }
        break;
    }
    case kAddList:
        AddByAddress();
        break;
    case kAddFile:
        if (!fPanel) {
            BMessenger target(this);
            BMessage chosen(kFileChosen);
            fPanel = std::make_unique<BFilePanel>(B_OPEN_PANEL, &target, nullptr, B_FILE_NODE, false, &chosen);
            fPanel->SetButtonLabel(B_DEFAULT_BUTTON, "Add");
            fPanel->Window()->SetTitle("Add a filter list or hosts file — Summit");
        }
        fPanel->Show();
        break;
    case kFileChosen:
        AddFile(*message);
        break;
    case kFiltersEdited: {
        const std::string text = fFilters->Text();
        fFiltersEdited = text != fLoadedFilters;
        fApply->SetEnabled(fFiltersEdited);
        fRevert->SetEnabled(fFiltersEdited);
        if (text != fCheckedFilters) fProblemsDue = system_time() + 400000;
        break;
    }
    case kApplyFilters: {
        const std::string text = fFilters->Text();
        service.SetMyFilters(text);
        fLoadedFilters = text;
        fFiltersEdited = false;
        fApply->SetEnabled(false);
        fRevert->SetEnabled(false);
        fNote.clear();
        ShowProblems();
        break;
    }
    case kRevertFilters:
        LoadFilters(service.MyFilters());
        ShowProblems();
        break;
    case kProblemSelected: {
        // Selects the line in the text.
        const int32 index = fProblems->CurrentSelection();
        if (index < 0 || size_t(index) >= fProblemLines.size()) break;
        const std::string text = fFilters->Text();
        size_t start = 0;
        for (size_t line = 1; line < fProblemLines[index] && start != std::string::npos; ++line) {
            start = text.find('\n', start);
            if (start != std::string::npos) ++start;
        }
        if (start == std::string::npos) break;
        const size_t end = std::min(text.find('\n', start), text.size());
        fFilters->MakeFocus(true);
        fFilters->Select(static_cast<int32>(start), static_cast<int32>(end));
        fFilters->ScrollToSelection();
        break;
    }
    case kShowFilterLists:
        if (message->GetBool("my_filters", false)) fTabs->Select(1);
        Activate(true);
        break;
    default:
        BWindow::MessageReceived(message);
    }
}

// The bool fields of a site's choices in "site_shields" (main.cpp's
// SendPreferencesState), by name without '_' and case: what the Preferences
// say when one is set.
struct ShieldField {
    const char* key;
    const char* label;
};
constexpr ShieldField kShieldFields[] = {
    { "off", "Shields down" },
    { "scriptsoff", "Scripts blocked" },
    { "httpsonly", "Only HTTPS" },
    { "cookienoticesshown", "Cookie notices shown" },
    { "crosssitecookies", "Cross-site cookies allowed" },
    { "blockeroff", "Blocking off" },
    { "fingerprintingoff", "Fingerprinting protection off" },
    { "readeralways", "Always in Reader" },
};

std::string FieldKey(const char* name)
{
    std::string key;
    for (const char* c = name; *c; ++c)
        if (*c != '_' && *c != '-') key += static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
    return key;
}
} // namespace

ContentBlockerPreferences::ContentBlockerPreferences(BMessenger owner)
    : BGroupView("content-blocker", B_VERTICAL, 6)
    , fOwner(owner)
{
    auto* menu = new BPopUpMenu("level");
    for (Level level : { Level::Off, Level::Standard, Level::Aggressive }) {
        auto* message = new BMessage(kLevelChosen);
        message->AddString("level", contentblocker::LevelName(level));
        const char* label = level == Level::Off ? "Off" : level == Level::Standard ? "Standard" : "Aggressive";
        menu->AddItem(new BMenuItem(label, message));
    }
    menu->SetRadioMode(true);
    fLevel = new BMenuField("content-blocking", "Block trackers and ads:", menu);
    auto* fontsMenu = new BPopUpMenu("web-fonts");
    for (const auto& choice : summit::WebFontChoices()) {
        auto* message = new BMessage(kWebFontsChosen);
        message->AddString("fonts", choice.id);
        fontsMenu->AddItem(new BMenuItem(choice.label, message));
    }
    fontsMenu->SetRadioMode(true);
    fWebFonts = new BMenuField("web-fonts", "Web fonts:", fontsMenu);
    fWebFonts->SetToolTip("Blocked fonts save data on font-heavy sites; icons drawn with a font may show as boxes. "
        "The shield button chooses for one site.");
    fHint = Hint("content-blocking-hint", "");
    for (const auto& entry : kSwitches) {
        auto* message = new BMessage(kSwitchToggled);
        message->AddString("name", entry.name);
        auto* box = new BCheckBox((std::string("content-blocking-") + entry.name).c_str(), entry.label, message);
        box->SetToolTip(entry.tip);
        fSwitches[entry.name] = box;
    }
    fStatus = new BStringView("content-blocking-status", "");
    fStatus->SetTruncation(B_TRUNCATE_END);
    fStatus->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fDetails = Hint("content-blocking-details", "");
    fDetails->SetTruncation(B_TRUNCATE_END);
    fDetails->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    fDetails->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fShowLists = new BButton("content-blocking-lists", "Filter Lists…", new BMessage(kShowLists));
    fUpdate = new BButton("content-blocking-update", "Update Now", new BMessage(kUpdate));
    fSites = new BColumnListView("content-blocking-sites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fSites->AddColumn(new BStringColumn("Site", 200, 80, 600, B_TRUNCATE_MIDDLE), 0);
    fSites->AddColumn(new BStringColumn("Changed", 280, 80, 800, B_TRUNCATE_END), 1);
    fSites->SetSelectionMessage(new BMessage(kSiteSelected));
    fSites->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fSites->SetSortingEnabled(false);
    fSites->SetExplicitMinSize(BSize(470, 70));
    fSiteRemove = new BButton("content-blocking-remove", "Remove", new BMessage(kSiteRemove));
    fSiteRemove->SetEnabled(false);
    BLayoutBuilder::Group<>(this)
        .AddGroup(B_HORIZONTAL, 0)
            .Add(fLevel)
            .AddGlue()
        .End()
        .Add(fHint)
        .AddGroup(B_HORIZONTAL, 0)
            .Add(fWebFonts)
            .AddGlue()
        .End()
        .AddGrid(B_USE_DEFAULT_SPACING, 2)
            .Add(fSwitches["cookie-notices"], 0, 0)
            .Add(fSwitches["chat"], 1, 0)
            .Add(fSwitches["social"], 0, 1)
            .Add(fSwitches["notices"], 1, 1)
            .Add(fSwitches["embeds"], 0, 2)
        .End()
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fStatus, 1)
            .Add(fShowLists)
            .Add(fUpdate)
        .End()
        .Add(fDetails)
        .AddStrut(2)
        .Add(new BStringView("content-blocking-sites-title", "Sites with their own settings:"))
        .Add(fSites)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(Hint("content-blocking-sites-hint", "Changed with the shield button in the toolbar."))
            .AddGlue()
            .Add(fSiteRemove)
        .End();
}

ContentBlockerPreferences::~ContentBlockerPreferences() = default;

void ContentBlockerPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fLevel->Menu()->SetTargetForItems(this);
    fWebFonts->Menu()->SetTargetForItems(this);
    for (const auto& [name, box] : fSwitches) box->SetTarget(this);
    fUpdate->SetTarget(this);
    fShowLists->SetTarget(this);
    fSites->SetTarget(this);
    fSiteRemove->SetTarget(this);
    ShowStatus();
    BMessage refresh(kRefresh);
    fRefresh = std::make_unique<BMessageRunner>(BMessenger(this), &refresh, 1000000);
}

void ContentBlockerPreferences::DetachedFromWindow()
{
    fRefresh.reset();
    BGroupView::DetachedFromWindow();
}

void ContentBlockerPreferences::ShowStatus()
{
    auto& service = ContentBlockerService::Shared();
    const auto status = service.CurrentStatus();
    const std::string level = contentblocker::LevelName(status.level);
    for (int32 i = 0; auto* item = fLevel->Menu()->ItemAt(i); ++i)
        if (item->Message() && level == item->Message()->GetString("level", "") && !item->IsMarked()) item->SetMarked(true);
    if (std::string_view(fHint->Text()) != LevelHint(status.level)) fHint->SetText(LevelHint(status.level));
    for (const auto& [name, box] : fSwitches) {
        const int32 value = service.SwitchOn(name) ? B_CONTROL_ON : B_CONTROL_OFF;
        if (box->Value() != value) box->SetValue(value);
    }
    std::string text;
    if (!status.activity.empty())
        text = status.activity;
    else if (status.level == Level::Off)
        text = "";
    else if (status.active)
        text = Count(status.networkRules + status.hidingRules) + " rules in use";
    else
        text = "The lists are not in use yet.";
    std::string details;
    if (!status.error.empty()) {
        details = status.error;
    } else {
        size_t on = 0, failed = 0;
        int64 updated = 0;
        for (const auto& state : service.Lists()) {
            if (!state.enabled) continue;
            ++on;
            failed += !state.error.empty();
            if (state.source == "downloaded") updated = std::max(updated, state.updated);
        }
        details = std::to_string(on) + (on == 1 ? " list on" : " lists on");
        details += updated ? ", updated " + When(updated) : ", as built into Summit";
        if (failed) details += failed == 1 ? "; 1 failed to update (see Filter Lists…)" : "; " + std::to_string(failed)
            + " failed to update (see Filter Lists…)";
        details += ".";
    }
    if (text != fStatus->Text()) fStatus->SetText(text.c_str());
    if (details != fDetails->Text()) fDetails->SetText(details.c_str());
    fUpdate->SetEnabled(status.activity.empty() && status.level != Level::Off);
    ShowSites();
}

void ContentBlockerPreferences::ShowState(const BMessage& state)
{
    // Only a full state has the sites (the debugging server's refreshes
    // have none): it says so, or has the cross-site cookie sites.
    // Web fonts (#639).
    if (const char* fonts = nullptr; state.FindString("web_fonts", &fonts) == B_OK && fonts)
        for (int32 i = 0; auto* item = fWebFonts->Menu()->ItemAt(i); ++i)
            if (item->Message() && !std::strcmp(fonts, item->Message()->GetString("fonts", "")) && !item->IsMarked()) item->SetMarked(true);
    const bool full = state.GetBool("has_site_shields", false) || state.HasMessage("site_shields")
        || state.GetBool("has_cross_site_cookie_sites", false);
    if (!full) return;
    std::vector<SiteEntry> entries;
    auto entryFor = [](const std::string& site, const BMessage& choices) {
        SiteEntry entry { site, { } };
        auto add = [&](const std::string& label) {
            if (entry.changes.find(label) == std::string::npos) entry.changes += (entry.changes.empty() ? "" : ", ") + label;
        };
        char* name = nullptr;
        type_code type = 0;
        int32 count = 0;
        for (int32 i = 0; choices.GetInfo(B_ANY_TYPE, i, &name, &type, &count) == B_OK; ++i) {
            const std::string key = FieldKey(name);
            if (type == B_BOOL_TYPE && choices.GetBool(name, false)) {
                for (const auto& field : kShieldFields)
                    if (key == field.key) add(field.label);
            } else if (type == B_STRING_TYPE && key == "blocking") {
                const std::string level = Lower(choices.GetString(name, ""));
                if (level == "off") add("Blocking off");
                else if (level == "standard") add("Standard blocking");
                else if (level == "aggressive") add("Aggressive blocking");
            } else if (type == B_STRING_TYPE && key == "useragent") {
                // #639.
                const std::string agent = choices.GetString(name, "");
                for (const auto& choice : summit::SiteUserAgentChoices())
                    if (!agent.empty() && agent == choice.id) add(std::string(choice.label) + " user agent");
            } else if (type == B_STRING_TYPE && key == "webfonts") {
                const std::string fonts = choices.GetString(name, "");
                if (fonts == "allow") add("Web fonts allowed");
                else if (fonts == "third-party") add("Other sites' fonts blocked");
            }
        }
        return entry;
    };
    BMessage choices;
    for (int32 i = 0; state.FindMessage("site_shields", i, &choices) == B_OK; ++i) {
        if (const char* site = nullptr; choices.FindString("site", &site) == B_OK && site && *site) {
            entries.push_back(entryFor(site, choices));
            continue;
        }
        // One message with a message per site, named by it.
        char* name = nullptr;
        type_code type = 0;
        int32 count = 0;
        BMessage one;
        for (int32 j = 0; choices.GetInfo(B_MESSAGE_TYPE, j, &name, &type, &count) == B_OK; ++j)
            if (choices.FindMessage(name, &one) == B_OK) entries.push_back(entryFor(name, one));
    }
    std::erase_if(entries, [](const SiteEntry& entry) { return entry.changes.empty(); });
    fStateSites = std::move(entries);
    ShowSites();
}

void ContentBlockerPreferences::ShowSites()
{
    std::vector<SiteEntry> entries = fStateSites.value_or(std::vector<SiteEntry> { });
    // The sites the blocker is off for (Profile::contentBlockingOff), when
    // the state did not say so already.
    for (const auto& site : ContentBlockerService::Shared().SitesOff()) {
        auto found = std::find_if(entries.begin(), entries.end(), [&](const SiteEntry& entry) { return entry.site == site; });
        if (found == entries.end()) entries.push_back({ site, "Blocking off" });
        else if (found->changes.find("Blocking off") == std::string::npos) found->changes += ", Blocking off";
    }
    std::sort(entries.begin(), entries.end(), [](const SiteEntry& a, const SiteEntry& b) { return a.site < b.site; });
    if (entries == fSiteEntries) return;
    const std::string selected = [&] {
        auto* row = fSites->CurrentSelection();
        const auto index = row ? fSites->IndexOf(row) : -1;
        return index >= 0 && size_t(index) < fSiteEntries.size() ? fSiteEntries[index].site : std::string();
    }();
    fSites->Clear();
    fSiteEntries = std::move(entries);
    for (const auto& entry : fSiteEntries) {
        auto* row = new BRow();
        row->SetField(new BStringField(entry.site.c_str()), 0);
        row->SetField(new BStringField(entry.changes.c_str()), 1);
        fSites->AddRow(row);
        if (entry.site == selected) fSites->AddToSelection(row);
    }
    fSiteRemove->SetEnabled(fSites->CurrentSelection() != nullptr);
}

void ContentBlockerPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kWebFontsChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddString("web_fonts", message->GetString("fonts", "allow"));
        fOwner.SendMessage(&changed);
        break;
    }
    case kLevelChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddString("content_blocking", message->GetString("level", "standard"));
        fOwner.SendMessage(&changed);
        if (auto level = contentblocker::ParseLevel(message->GetString("level", ""))) fHint->SetText(LevelHint(*level));
        break;
    }
    case kSwitchToggled: {
        const char* name = message->GetString("name", "");
        auto found = fSwitches.find(name);
        if (found != fSwitches.end()) ContentBlockerService::Shared().SetSwitch(name, found->second->Value() == B_CONTROL_ON);
        break;
    }
    case kShowLists:
        ShowFilterListsWindow(Window() ? Window()->Frame() : BRect());
        break;
    case kUpdate:
        ContentBlockerService::Shared().UpdateNow();
        fUpdate->SetEnabled(false);
        fStatus->SetText("Updating the lists…");
        break;
    case kRefresh:
        ShowStatus();
        break;
    case kSiteSelected:
        fSiteRemove->SetEnabled(fSites->CurrentSelection() != nullptr);
        break;
    case kSiteRemove: {
        auto* row = fSites->CurrentSelection();
        const auto index = row ? fSites->IndexOf(row) : -1;
        if (index < 0 || static_cast<size_t>(index) >= fSiteEntries.size()) break;
        // Every choice the site has is forgotten: it goes back to the
        // defaults.
        BMessage change(kSitePermissionChange);
        change.AddString("permission", "forget");
        change.AddString("origin", fSiteEntries[index].site.c_str());
        change.AddInt32("state", -1);
        fOwner.SendMessage(&change);
        fSiteRemove->SetEnabled(false);
        break;
    }
    default:
        BGroupView::MessageReceived(message);
    }
}

void ShowFilterListsWindow(BRect near, bool myFilters)
{
    if (gFilterListsWindow.IsValid()) {
        BMessage show(kShowFilterLists);
        show.AddBool("my_filters", myFilters);
        if (gFilterListsWindow.SendMessage(&show) == B_OK) return;
    }
    auto* window = new FilterListsWindow(near, myFilters);
    gFilterListsWindow = BMessenger(window);
    window->Show();
}

std::string ContentBlockerLicences()
{
    // Lists of one licence together: "uBlock filters – Ads, Privacy, …".
    std::vector<std::pair<std::string, std::vector<std::string>>> groups;
    for (const auto& list : contentblocker::Catalogue()) {
        if (!list.bundled) continue;
        std::string licence = list.licence.empty() ? "See the list's home page" : list.licence;
        const std::string home = Bare(list.homepage);
        if (!home.empty() && licence.find(home) == std::string::npos) licence += ", " + home;
        auto found = std::find_if(groups.begin(), groups.end(), [&](const auto& group) { return group.first == licence; });
        if (found == groups.end()) found = groups.insert(groups.end(), { licence, { } });
        found->second.push_back(list.title.empty() ? list.name : list.title);
    }
    std::string text = "Blocking lists built into Summit:";
    for (const auto& [licence, titles] : groups) {
        // The prefix of the group's first title ("uBlock filters – ") is
        // said once.
        const std::string& first = titles.front();
        const size_t dash = first.find(" – ");
        const std::string prefix = dash == std::string::npos ? std::string() : first.substr(0, dash + std::strlen(" – "));
        std::string names;
        for (size_t i = 0; i < titles.size(); ++i) {
            std::string title = titles[i];
            if (i && !prefix.empty() && title.rfind(prefix, 0) == 0) title.erase(0, prefix.size());
            names += (i == 0 ? "" : i + 1 == titles.size() ? " and " : ", ") + title;
        }
        text += "\n• " + names + ": " + licence;
    }
    text += "\n• uBlock Origin scriptlets and stand-ins: GPL-3.0-or-later, github.com/gorhill/uBlock"
        "\n• Brave's first-party CNAME list: MPL-2.0";
    return text;
}

namespace {
// The languages regional lists are for, as the offer names them.
std::string LanguageName(const std::string& code)
{
    static const std::map<std::string, std::string> names {
        {"af", "Afrikaans"}, {"ar", "Arabic"}, {"ast", "Asturian"}, {"be", "Belarusian"}, {"bg", "Bulgarian"},
        {"bn", "Bengali"}, {"br", "Breton"}, {"bs", "Bosnian"}, {"ca", "Catalan"}, {"cs", "Czech"}, {"da", "Danish"},
        {"de", "German"}, {"el", "Greek"}, {"es", "Spanish"}, {"et", "Estonian"}, {"eu", "Basque"}, {"fa", "Persian"},
        {"fi", "Finnish"}, {"fr", "French"}, {"fur", "Friulian"}, {"fy", "Frisian"}, {"gl", "Galician"},
        {"gu", "Gujarati"}, {"he", "Hebrew"}, {"hi", "Hindi"}, {"hr", "Croatian"}, {"hu", "Hungarian"},
        {"id", "Indonesian"}, {"is", "Icelandic"}, {"it", "Italian"}, {"ja", "Japanese"}, {"kk", "Kazakh"},
        {"kn", "Kannada"}, {"ko", "Korean"}, {"lb", "Luxembourgish"}, {"lt", "Lithuanian"}, {"lv", "Latvian"},
        {"mk", "Macedonian"}, {"ml", "Malayalam"}, {"mr", "Marathi"}, {"ms", "Malay"}, {"nb", "Norwegian"},
        {"ne", "Nepali"}, {"nl", "Dutch"}, {"nn", "Norwegian"}, {"no", "Norwegian"}, {"oc", "Occitan"},
        {"pa", "Punjabi"}, {"pl", "Polish"}, {"ps", "Pashto"}, {"pt", "Portuguese"}, {"rm", "Romansh"},
        {"ro", "Romanian"}, {"ru", "Russian"}, {"sc", "Sardinian"}, {"si", "Sinhala"}, {"sk", "Slovak"},
        {"sl", "Slovenian"}, {"sr", "Serbian"}, {"sv", "Swedish"}, {"ta", "Tamil"}, {"te", "Telugu"}, {"tg", "Tajik"},
        {"th", "Thai"}, {"tr", "Turkish"}, {"tt", "Tatar"}, {"ug", "Uyghur"}, {"uk", "Ukrainian"}, {"uz", "Uzbek"},
        {"vi", "Vietnamese"}, {"zh", "Chinese"},
    };
    const auto found = names.find(code);
    return found == names.end() ? std::string() : found->second;
}

// The system's first language ("de" for de_DE), from the Locale
// preferences' settings (Summit does not link liblocale).
std::string SystemLanguage()
{
    BPath path;
    BFile file;
    BMessage settings;
    if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) != B_OK || path.Append("Locale settings") != B_OK
        || file.SetTo(path.Path(), B_READ_ONLY) != B_OK || settings.Unflatten(&file) != B_OK)
        return { };
    std::string language = settings.GetString("language", "");
    return Lower(language.substr(0, std::min(language.find_first_of("-_"), language.size())));
}
} // namespace

bool RegionalOfferNotice(BMessage& notice)
{
    auto& service = ContentBlockerService::Shared();
    if (service.CurrentLevel() == Level::Off) return false;
    const auto lists = service.RegionalOffer();
    if (lists.empty()) return false;
    std::string language = SystemLanguage();
    const bool matches = std::any_of(lists.begin(), lists.end(), [&](const contentblocker::FilterList& list) {
        return std::find(list.languages.begin(), list.languages.end(), language) != list.languages.end();
    });
    if (!matches) language = lists.front().languages.empty() ? std::string() : lists.front().languages.front();
    const std::string name = LanguageName(language);
    std::string titles;
    for (size_t i = 0; i < lists.size(); ++i)
        titles += (i == 0 ? "" : i + 1 == lists.size() ? " and " : ", ") + (lists[i].title.empty() ? lists[i].name : lists[i].title);
    const std::string text = "Summit can also block ads on " + (name.empty() ? std::string("local") : name) + " sites with "
        + titles + ".";
    notice.MakeEmpty();
    notice.what = kWindowNotice;
    notice.AddString("text", text.c_str());
    for (const bool accept : { true, false }) {
        BMessage answer(kRegionalListsAnswer);
        answer.AddBool("accept", accept);
        notice.AddString("button", accept ? "Turn On" : "No Thanks");
        notice.AddMessage("reply", &answer);
    }
    return true;
}
} // namespace summit
