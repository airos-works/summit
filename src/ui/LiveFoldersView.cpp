// Live folders in the sidebar (LiveFoldersView.h, #737).
#if SUMMIT_MODERN_WEBKIT
#include "LiveFoldersView.h"
#include "FeedService.h"
#include "Messages.h"
#include "SessionRequest.h"
#include "SharedProfile.h"
#include "core/LinkPrivacy.h"
#include "core/OwnConnections.h"
#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <GridView.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <OutlineListView.h>
#include <PopUpMenu.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextControl.h>
#include <Window.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <mutex>
#include <random>
#include <set>

namespace summit {
namespace {
constexpr uint32 kStatesChanged = 'lvst', kTick = 'lvtk', kInvoked = 'lviv', kRemoveConfirmed = 'lvrc', kSave = 'lvsv',
    kFormChanged = 'lvfm';
constexpr size_t kMaxAnswer = 2 << 20;

// What the sites answered, for all windows. Never written anywhere.
struct States {
    std::mutex lock;
    std::map<std::string, live::State> states;
    std::set<std::string> asking;
    std::vector<BMessenger> listeners;
    void Tell()
    {
        std::vector<BMessenger> targets;
        {
            std::lock_guard guard(lock);
            targets = listeners;
        }
        for (const auto& target : targets) target.SendMessage(kStatesChanged);
    }
    live::State Of(const std::string& id)
    {
        std::lock_guard guard(lock);
        const auto found = states.find(id);
        return found == states.end() ? live::State{} : found->second;
    }
};
States& All()
{
    static auto* states = new States;
    return *states;
}

// The feeds (#1368), which are asked for only once there is a folder of one.
std::shared_ptr<FeedStore> FeedsOf(const SharedProfile& profile) { return FeedService::For(profile.Path().parent_path()).Store(); }

live::State StateOf(const live::Folder& folder, const SharedProfile& profile)
{
    if (folder.service != live::Service::Feed) return All().Of(folder.id);
    live::State state;
    live::ReadFeed(folder, state, *FeedsOf(profile));
    return state;
}

std::string NameOf(const live::Folder& folder, const SharedProfile& profile)
{
    return live::FolderName(folder, folder.service == live::Service::Feed ? FeedsOf(profile).get() : nullptr);
}

// What a folder says below its rows.
std::string Note(const live::Folder& folder, const live::State& state)
{
    if (folder.service == live::Service::Feed) return live::Message(folder, state);
    if (!OwnConnectionAllowed("live-folders")) return "Live folders are off in Settings › Privacy.";
    return live::Message(folder, state);
}

class Item final : public BListItem {
public:
    enum class Kind { Folder, Row, Note };
    Item(Kind kind, std::string folder, std::string title, std::string detail, std::string url, live::Row::State state, bool expanded)
        : BListItem(kind == Kind::Folder ? 0 : 1, expanded), kind(kind), folder(std::move(folder)), title(std::move(title)),
          detail(std::move(detail)), url(std::move(url)), state(state) {}
    void Update(BView* owner, const BFont* font) override
    {
        BListItem::Update(owner, font);
        font_height height;
        font->GetHeight(&height);
        fLine = std::ceil(height.ascent + height.descent + height.leading);
        fAscent = std::ceil(height.ascent);
        SetHeight(detail.empty() ? fLine + 8 : 2 * fLine + 8);
    }
    void DrawItem(BView* owner, BRect frame, bool) override
    {
        const rgb_color background = ui_color(IsSelected() ? B_LIST_SELECTED_BACKGROUND_COLOR : B_PANEL_BACKGROUND_COLOR);
        const rgb_color text = ui_color(IsSelected() ? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_PANEL_TEXT_COLOR);
        owner->SetLowColor(background);
        owner->FillRect(frame, B_SOLID_LOW);
        float x = frame.left + 4;
        if (kind == Kind::Row) {
            // Open: a ring; draft: a dotted one; merged or closed: filled. A feed's post: a dot.
            const float radius = std::floor(fLine * 0.26f);
            const BPoint center(x + radius + 1, frame.top + 4 + fLine / 2);
            owner->SetHighColor(mix_color(text, background, 60));
            owner->SetPenSize(1.5f);
            if (state == live::Row::State::Post) owner->FillRect(BRect(center.x - 2, center.y - 2, center.x + 2, center.y + 2));
            else if (state == live::Row::State::Merged || state == live::Row::State::Closed) owner->FillEllipse(center, radius, radius);
            else if (state == live::Row::State::Draft)
                for (int i = 0; i < 6; ++i) owner->StrokeArc(center, radius, radius, i * 60, 30);
            else owner->StrokeEllipse(center, radius, radius);
            owner->SetPenSize(1);
            x += 2 * radius + 8;
        }
        const float width = std::max(10.0f, frame.right - x - 4);
        BFont font;
        owner->GetFont(&font);
        if (kind == Kind::Folder) {
            BFont bold(be_bold_font);
            bold.SetSize(font.Size());
            owner->SetFont(&bold);
        }
        owner->SetHighColor(kind == Kind::Note ? mix_color(text, background, 80) : text);
        BString shown(title.c_str());
        owner->TruncateString(&shown, B_TRUNCATE_END, width);
        owner->DrawString(shown.String(), BPoint(x, frame.top + 4 + fAscent));
        owner->SetFont(&font);
        if (!detail.empty()) {
            shown = detail.c_str();
            owner->TruncateString(&shown, B_TRUNCATE_END, width);
            owner->SetHighColor(mix_color(text, background, 90));
            owner->DrawString(shown.String(), BPoint(x, frame.top + 4 + fLine + fAscent));
        }
    }
    const Kind kind;
    const std::string folder, title, detail, url;
    const live::Row::State state;

private:
    float fLine = 0, fAscent = 0;
};
}

class LiveFolderList final : public BOutlineListView {
public:
    explicit LiveFolderList(LiveFoldersView* owner)
        : BOutlineListView("live-folders", B_SINGLE_SELECTION_LIST), fOwner(owner)
    {
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    }
    // The whole of what the narrow column cuts off.
    bool GetToolTipAt(BPoint where, BToolTip** tip) override
    {
        auto* item = Bounds().Contains(where) ? dynamic_cast<Item*>(ItemAt(IndexOf(where))) : nullptr;
        if (!item) return false;
        SetToolTip((item->title + (item->detail.empty() ? "" : "\n" + item->detail)).c_str());
        *tip = ToolTip();
        return true;
    }
    void MouseDown(BPoint where) override
    {
        uint32 buttons = 0;
        BPoint point;
        GetMouse(&point, &buttons, false);
        const int32 index = IndexOf(where);
        auto* item = dynamic_cast<Item*>(ItemAt(index));
        if (buttons & B_SECONDARY_MOUSE_BUTTON) {
            fOwner->ShowFolderMenu(ConvertToScreen(where), item ? item->folder : "");
            return;
        }
        BOutlineListView::MouseDown(where);
        fPressed = item;
    }
    // A row opens with one click, as a tab does.
    void MouseUp(BPoint where) override
    {
        BOutlineListView::MouseUp(where);
        auto* item = dynamic_cast<Item*>(ItemAt(IndexOf(where)));
        const bool same = item && item == std::exchange(fPressed, nullptr);
        if (same && item->kind != Item::Kind::Folder) Open(*item);
    }
    void KeyDown(const char* bytes, int32 count) override
    {
        auto* item = dynamic_cast<Item*>(ItemAt(CurrentSelection()));
        if (item && count == 1 && (bytes[0] == B_ENTER || bytes[0] == B_SPACE)) {
            if (item->kind != Item::Kind::Folder) Open(*item);
            else if (item->IsExpanded()) Collapse(item);
            else Expand(item);
            return;
        }
        if (item && count == 1 && bytes[0] == B_DELETE) {
            fOwner->Command("remove", item->folder);
            return;
        }
        BOutlineListView::KeyDown(bytes, count);
    }
    void ExpandOrCollapse(BListItem* listItem, bool expand) override
    {
        BOutlineListView::ExpandOrCollapse(listItem, expand);
        auto* item = dynamic_cast<Item*>(listItem);
        if (!item || fOwner->fFilling) return;
        fOwner->fProfile->Change([&](Profile& profile) -> uint32 {
            for (auto& folder : profile.liveFolders)
                if (folder.id == item->folder && folder.collapsed == expand) {
                    folder.collapsed = !expand;
                    return SharedProfile::kSettingsChanged;
                }
            return 0;
        });
        fOwner->FitHeight();
    }
    // The list does not own its rows.
    void Clear()
    {
        std::vector<std::unique_ptr<BListItem>> rows;
        for (int32 i = 0; auto* item = FullListItemAt(i); ++i) rows.emplace_back(item);
        fPressed = nullptr;
        MakeEmpty();
    }
    ~LiveFolderList() override { Clear(); }

private:
    void Open(const Item& item)
    {
        // A note leads to the site's own list, to sign in or look there.
        BMessage open(kLiveFolderCommand);
        open.AddString("action", item.url.empty() ? "page" : "open");
        open.AddString("folder", item.folder.c_str());
        open.AddString("url", item.url.c_str());
        Window()->PostMessage(&open);
    }
    LiveFoldersView* fOwner;
    Item* fPressed = nullptr;
};

LiveFoldersView::LiveFoldersView(std::shared_ptr<SharedProfile> profile, std::function<BWebKitView*()> page)
    : BGroupView("live-folders-pane", B_VERTICAL, 0), fProfile(std::move(profile)), fPage(std::move(page))
{
    fList = new LiveFolderList(this);
    fScroll = new BScrollView("live-folders-scroll", fList, 0, false, true, B_PLAIN_BORDER);
    AddChild(fScroll);
    Hide();
}

LiveFoldersView::~LiveFoldersView() = default;

void LiveFoldersView::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fList->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    {
        auto& all = All();
        std::lock_guard lock(all.lock);
        all.listeners.push_back(BMessenger(this));
    }
    BMessage tick(kTick);
    fTick = std::make_unique<BMessageRunner>(BMessenger(this), &tick, 30000000);
    Refresh();
}

// Rows know their height only once the list is in a window.
void LiveFoldersView::AllAttached()
{
    BGroupView::AllAttached();
    FitHeight();
}

void LiveFoldersView::DetachedFromWindow()
{
    fTick.reset();
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    if (std::exchange(fFeeds, false)) FeedService::For(fProfile->Path().parent_path()).RemoveListener(BMessenger(this));
    {
        auto& all = All();
        std::lock_guard lock(all.lock);
        std::erase(all.listeners, BMessenger(this));
    }
    BGroupView::DetachedFromWindow();
}

void LiveFoldersView::SetPlace(bool shown, const std::string& space)
{
    if (shown == fPlace && space == fSpace) return;
    fPlace = shown;
    fSpace = space;
    Refresh();
    Ask();
}

void LiveFoldersView::Refresh()
{
    const auto before = std::exchange(fFolders, {});
    if (fPlace && fProfile)
        fProfile->Read([&](const Profile& profile) {
            for (const auto& folder : profile.liveFolders)
                if (folder.space.empty() || folder.space == fSpace) fFolders.push_back(folder);
        });
    if (!fFeeds && std::any_of(fFolders.begin(), fFolders.end(), [](const auto& folder) { return folder.service == live::Service::Feed; })) {
        fFeeds = true;
        FeedService::For(fProfile->Path().parent_path()).AddListener(BMessenger(this));
    }
    const bool shown = !fFolders.empty();
    if (shown == IsHidden(this)) { if (shown) Show(); else Hide(); }
    // Only what is shown decides whether the rows are made again, so that
    // the selection and the scroll position stay.
    std::string key;
    for (const auto& folder : fFolders) {
        const auto state = StateOf(folder, *fProfile);
        key += folder.id + NameOf(folder, *fProfile) + char('0' + folder.collapsed) + Note(folder, state) + std::to_string(state.more);
        for (const auto& row : state.rows)
            key += row.url + row.title + row.place + std::to_string(row.comments) + char('0' + int(row.state));
        key += '\n';
    }
    if (key == fShownKey) return;
    fShownKey = key;
    std::string selected;
    if (auto* item = dynamic_cast<Item*>(fList->ItemAt(fList->CurrentSelection()))) selected = item->folder + item->url;
    float top = fList->Bounds().top;
    fFilling = true;
    fList->Clear();
    for (const auto& folder : fFolders) {
        const auto state = StateOf(folder, *fProfile);
        auto* parent = new Item(Item::Kind::Folder, folder.id, NameOf(folder, *fProfile), "", "",
            live::Row::State::Open, !folder.collapsed);
        fList->AddItem(parent);
        auto add = [&](Item::Kind kind, const std::string& title, const std::string& detail, const std::string& url, live::Row::State state) {
            fList->AddUnder(new Item(kind, folder.id, title, detail, url, state, false), parent);
        };
        // AddUnder puts items right below their superitem: from the last up.
        if (state.more) add(Item::Kind::Note, std::to_string(state.more) + (folder.service == live::Service::Feed ? " more in the feed" : " more on the site"), "", "", live::Row::State::Open);
        for (auto row = state.rows.rbegin(); row != state.rows.rend(); ++row) {
            // The state first: a narrow column cuts off the end.
            std::string detail = live::StateName(row->state);
            if (!detail.empty() && !row->place.empty()) detail += " · ";
            detail += row->place;
            if (row->comments) detail += " · " + std::to_string(row->comments) + (row->comments == 1 ? " comment" : " comments");
            add(Item::Kind::Row, row->title, detail, row->url, row->state);
        }
        if (const auto note = Note(folder, state); !note.empty()) add(Item::Kind::Note, note, "", "", live::Row::State::Open);
        if (folder.collapsed) fList->Collapse(parent);
    }
    for (int32 i = 0; auto* item = dynamic_cast<Item*>(fList->ItemAt(i)); ++i)
        if (!selected.empty() && item->folder + item->url == selected) {
            fList->Select(i);
            break;
        }
    fFilling = false;
    FitHeight();
    // Where the list was; a folder just added is shown until its rows came.
    if (!before.empty() && fFolders.size() == before.size() + 1 && fFolders.back().id != before.back().id) fNew = fFolders.back().id;
    if (Window()) Window()->UpdateIfNeeded();
    for (int32 i = 0; auto* item = dynamic_cast<Item*>(fList->ItemAt(i)); ++i)
        if (!fNew.empty() && item->kind == Item::Kind::Folder && item->folder == fNew) {
            top = fList->ItemFrame(i).top;
            fList->Select(i);
        }
    fList->ScrollTo(BPoint(0, top));
    if (!All().Of(fNew).rows.empty()) fNew.clear();
}

// As tall as its rows, at most two fifths of the window.
void LiveFoldersView::FitHeight()
{
    float height = 4;
    for (int32 i = 0; auto* item = fList->ItemAt(i); ++i) height += item->Height() + 1;
    const float most = Window() ? std::floor(Window()->Bounds().Height() * 0.4f) : 240;
    height = std::min(height, most);
    if (height == fHeight) return;
    fHeight = height;
    fScroll->SetExplicitMinSize(BSize(60, height));
    fScroll->SetExplicitPreferredSize(BSize(B_SIZE_UNSET, height));
    fScroll->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, height));
}

void LiveFoldersView::Ask(bool manual, const std::string& only)
{
    if (!fProfile || !Window() || !OwnConnectionAllowed("live-folders")) return;
    if (!manual && ScheduledConnectionsWait()) return; // only Tor windows (#831)
    const bool visible = fPlace && !Window()->IsHidden() && !Window()->IsMinimized();
    const int64_t now = std::time(nullptr);
    auto& all = All();
    for (const auto& folder : fFolders) {
        if (!only.empty() && folder.id != only) continue;
        if (folder.service == live::Service::Feed || (folder.collapsed && !manual)) continue;
        {
            std::lock_guard lock(all.lock);
            if (all.asking.count(folder.id) || !live::Due(all.states[folder.id], visible, now, manual)) continue;
        }
        // The ordinary store's page to ask through; without one, later.
        auto* page = fPage();
        if (!page) return;
        {
            std::lock_guard lock(all.lock);
            all.asking.insert(folder.id);
        }
        const auto address = live::RequestURL(folder);
        auto accepted = fProfile->Read([&](const Profile& profile) { return profile.AcceptedCertificates(linkprivacy::HostOf(address), now); });
        GetWithSession(page, address, "application/json", kMaxAnswer, std::move(accepted), [folder](SessionResponse response) {
            auto& all = All();
            {
                std::lock_guard lock(all.lock);
                all.asking.erase(folder.id);
                auto& state = all.states[folder.id];
                if (response.status) live::Read(folder, state, response.status, response.body, std::time(nullptr));
                else live::Failed(state, std::time(nullptr));
            }
            all.Tell();
        });
    }
}

void LiveFoldersView::ShowFolderMenu(BPoint screen, const std::string& folder)
{
    auto* menu = new BPopUpMenu("live-folder", false, false);
    auto add = [&](const char* label, const char* action) {
        auto* message = new BMessage(kLiveFolderCommand);
        message->AddString("action", action);
        message->AddString("folder", folder.c_str());
        menu->AddItem(new BMenuItem(label, message));
    };
    if (!folder.empty()) {
        add("Refresh", "refresh");
        const auto found = std::find_if(fFolders.begin(), fFolders.end(), [&](const auto& one) { return one.id == folder; });
        add(found != fFolders.end() && found->service == live::Service::Feed ? "Show in feeds" : "Open list on the site", "page");
        menu->AddSeparatorItem();
        add("Edit live folder…", "edit");
        add("Remove live folder…", "remove");
        menu->AddSeparatorItem();
    }
    add("New live folder…", "new");
    menu->SetTargetForItems(Window());
    menu->SetAsyncAutoDestruct(true);
    menu->Go(screen, true, true, true);
}

void LiveFoldersView::Command(const std::string& action, const std::string& id)
{
    const auto found = std::find_if(fFolders.begin(), fFolders.end(), [&](const auto& folder) { return folder.id == id; });
    if (action == "new") EditLiveFolder(fProfile, Window()->Frame(), {}, fSpace);
    else if (found == fFolders.end()) return;
    else if (action == "edit") EditLiveFolder(fProfile, Window()->Frame(), *found, fSpace);
    else if (action == "refresh") {
        if (found->service == live::Service::Feed) FeedService::For(fProfile->Path().parent_path()).Refresh(found->query);
        else Ask(true, id);
    }
    else if (action == "page") {
        BMessage open(kLiveFolderCommand);
        open.AddString("action", "open");
        open.AddString("url", live::PageURL(*found).c_str());
        if (found->service == live::Service::Feed) open.AddString("feed", found->query.c_str());
        Window()->PostMessage(&open);
    } else if (action == "remove") {
        auto* confirmed = new BMessage(kRemoveConfirmed);
        confirmed->AddString("id", id.c_str());
        auto* alert = new BAlert("remove live folder", ("Remove the live folder “" + NameOf(*found, *fProfile)
            + (found->service == live::Service::Feed ? "”? Summit keeps following the feed." : "”? Nothing changes on the site.")).c_str(), "Cancel", "Remove");
        alert->SetShortcut(0, B_ESCAPE);
        alert->Go(new BInvoker(confirmed, this));
    }
}

void LiveFoldersView::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kProfileChanged:
        if (!(message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged)) break;
        Refresh();
        Ask();
        break;
    case kStatesChanged: case FeedService::kFeedsChanged: Refresh(); break;
    case kTick: Ask(); break;
    case kRemoveConfirmed:
        if (message->GetInt32("which", 0) != 1) break;
        fProfile->Change([&](Profile& profile) -> uint32 {
            return std::erase_if(profile.liveFolders, [&](const auto& folder) { return folder.id == message->GetString("id", ""); })
                ? SharedProfile::kSettingsChanged : 0;
        });
        break;
    default: BGroupView::MessageReceived(message);
    }
}

namespace {
class FolderWindow final : public BWindow {
public:
    FolderWindow(std::shared_ptr<SharedProfile> profile, BRect over, live::Folder folder, std::string space)
        : BWindow(BRect(0, 0, 420, 240), folder.id.empty() ? "New live folder" : "Edit live folder", B_TITLED_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL,
              B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fProfile(std::move(profile)), fFolder(std::move(folder)), fThisSpace(std::move(space))
    {
        auto* grid = new BGridView(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING);
        auto menu = [&](const char* name, const char* label, std::initializer_list<const char*> choices, int chosen, int32 row) {
            auto* popup = new BPopUpMenu(name);
            for (const char* choice : choices) popup->AddItem(new BMenuItem(choice, new BMessage(kFormChanged)));
            popup->ItemAt(chosen)->SetMarked(true);
            auto* field = new BMenuField(name, label, popup);
            BLayoutBuilder::Grid<>(grid).AddMenuField(field, 0, row);
            return field;
        };
        auto text = [&](const char* name, const char* label, const std::string& value, int32 row) {
            auto* control = new BTextControl(name, label, value.c_str(), nullptr);
            control->SetModificationMessage(new BMessage(kFormChanged));
            control->TextView()->SetExplicitMinSize(BSize(26 * be_plain_font->Size(), B_SIZE_UNSET));
            BLayoutBuilder::Grid<>(grid).AddTextControl(control, 0, row);
            return control;
        };
        fService = menu("live-service", "From:", {"GitHub", "GitLab", "A feed"}, int(fFolder.service), 0);
        fHost = text("live-host", "Server:", fFolder.host, 1);
        fHost->SetToolTip("Your GitLab server, such as gitlab.example.com. Empty: gitlab.com.");
        fKind = menu("live-kind", "Show:", {"Pull requests", "Issues"}, int(fFolder.kind), 2);
        fListed = menu("live-list", "Which:", {"Mine", "Waiting for my review", "Assigned to me", "Matching a search"}, int(fFolder.list), 3);
        fQuery = text("live-query", "Search:", fFolder.query, 4);
        // The feeds that Summit follows (#1368).
        auto* feeds = new BPopUpMenu("live-feed");
        for (const auto& feed : FeedsOf(*fProfile)->Feeds()) {
            auto* chosen = new BMessage(kFormChanged);
            chosen->AddString("feed", feed.id.c_str());
            auto* item = new BMenuItem((feed.title.empty() ? feed.url : feed.title).c_str(), chosen);
            feeds->AddItem(item);
            item->SetMarked(feed.id == fFolder.query || feeds->CountItems() == 1);
        }
        if (!feeds->CountItems()) {
            feeds->AddItem(new BMenuItem("None followed", nullptr));
            feeds->ItemAt(0)->SetMarked(true);
        }
        fFeed = new BMenuField("live-feed", "Feed:", feeds);
        BLayoutBuilder::Grid<>(grid).AddMenuField(fFeed, 0, 5);
        fName = text("live-name", "Name:", fFolder.name, 6);
        fHideDrafts = new BCheckBox("live-drafts", "Hide drafts", nullptr);
        fHideDrafts->SetValue(fFolder.hideDrafts ? B_CONTROL_ON : B_CONTROL_OFF);
        fOnlyHere = new BCheckBox("live-space", "Only in this space", nullptr);
        fOnlyHere->SetValue(fFolder.space.empty() ? B_CONTROL_OFF : B_CONTROL_ON);
        fNote = new BStringView("live-note", "");
        fNote->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        auto* save = new BButton("live-save", fFolder.id.empty() ? "Add" : "Save", new BMessage(kSave));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(grid)
            .Add(fHideDrafts)
            .Add(fOnlyHere)
            .Add(fNote)
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(new BButton("live-cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(save)
            .End();
        if (fThisSpace.empty()) fOnlyHere->Hide();
        save->MakeDefault(true);
        fService->MakeFocus(true);
        ShowFields();
        CenterIn(over);
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what == kFormChanged) {
            ShowFields();
            return;
        }
        if (message->what != kSave) {
            BWindow::MessageReceived(message);
            return;
        }
        auto folder = live::Cleaned(Entered());
        std::string problem = live::Problem(folder);
        if (problem.empty())
            fProfile->Change([&](Profile& profile) -> uint32 {
                const auto there = std::find_if(profile.liveFolders.begin(), profile.liveFolders.end(),
                    [&](const auto& other) { return other.id == folder.id; });
                if (there != profile.liveFolders.end()) *there = folder;
                else if (profile.liveFolders.size() >= live::kMaxFolders) {
                    problem = "There can be at most " + std::to_string(live::kMaxFolders) + " live folders.";
                    return 0;
                } else profile.liveFolders.push_back(folder);
                return SharedProfile::kSettingsChanged;
            });
        if (!problem.empty()) {
            fNote->SetText(problem.c_str());
            return;
        }
        {
            // What another query answered is not this one's list.
            auto& all = All();
            std::lock_guard lock(all.lock);
            all.states.erase(folder.id);
        }
        All().Tell();
        PostMessage(B_QUIT_REQUESTED);
    }

private:
    static int Chosen(BMenuField* field) { return std::max<int32>(0, field->Menu()->IndexOf(field->Menu()->FindMarked())); }
    live::Folder Entered() const
    {
        auto folder = fFolder;
        folder.service = live::Service(Chosen(fService));
        folder.host = folder.service == live::Service::GitLab ? fHost->Text() : "";
        folder.kind = live::Kind(Chosen(fKind));
        folder.list = live::List(Chosen(fListed));
        folder.query = folder.list == live::List::Query ? fQuery->Text() : "";
        folder.hideDrafts = fHideDrafts->Value() == B_CONTROL_ON;
        if (folder.service == live::Service::Feed) {
            folder.list = live::List::Query;
            auto* feed = fFeed->Menu()->FindMarked();
            folder.query = feed && feed->Message() ? feed->Message()->GetString("feed", "") : "";
        }
        folder.name = fName->Text();
        folder.space = fOnlyHere->Value() == B_CONTROL_ON ? (fFolder.space.empty() ? fThisSpace : fFolder.space) : "";
        if (folder.id.empty()) {
            std::random_device random;
            static const char* digits = "0123456789abcdefghijklmnopqrstuvwxyz";
            for (int i = 0; i < 12; ++i) folder.id += digits[random() % 36];
        }
        return folder;
    }
    void ShowFields()
    {
        const bool gitlab = Chosen(fService) == int(live::Service::GitLab), query = Chosen(fListed) == int(live::List::Query);
        const bool feed = Chosen(fService) == int(live::Service::Feed);
        fHost->SetEnabled(gitlab);
        fKind->SetEnabled(!feed);
        fListed->SetEnabled(!feed);
        fQuery->SetEnabled(query && !feed);
        fFeed->SetEnabled(feed && fFeed->Menu()->ItemAt(0)->Message());
        fHideDrafts->SetEnabled(!feed && Chosen(fKind) == int(live::Kind::Pulls));
        fQuery->SetLabel(gitlab ? "Project:" : "Search:");
        // The closed menu shows the marked item's label as it was.
        auto label = [](BMenuField* field, int32 index, const char* text) {
            auto* item = field->Menu()->ItemAt(index);
            item->SetLabel(text);
            if (item->IsMarked()) field->MenuItem()->SetLabel(text);
        };
        label(fKind, 0, gitlab ? "Merge requests" : "Pull requests");
        label(fListed, 3, gitlab ? "Of one project" : "Matching a search");
        fNote->SetText(feed ? (fFeed->Menu()->ItemAt(0)->Message() ? "Its newest posts. The site is not asked for anything more." : "Follow a feed first: the button in the address field of a site that has one.")
            : !query ? "The site is asked with the sign-in you have there in this browser."
            : gitlab ? "Such as group/name: its open ones." : "GitHub's own search language, such as repo:owner/name label:bug");
        auto folder = Entered();
        folder.name.clear();
        fName->TextView()->SetToolTip(("Empty: " + NameOf(folder, *fProfile)).c_str());
    }
    std::shared_ptr<SharedProfile> fProfile;
    live::Folder fFolder;
    std::string fThisSpace;
    BMenuField *fService, *fKind, *fListed, *fFeed;
    BCheckBox* fHideDrafts;
    BTextControl *fHost, *fQuery, *fName;
    BCheckBox* fOnlyHere;
    BStringView* fNote;
};
}

void EditLiveFolder(std::shared_ptr<SharedProfile> profile, BRect over, live::Folder folder, const std::string& space)
{
    if (profile) (new FolderWindow(std::move(profile), over, std::move(folder), space))->Show();
}
}
#endif
