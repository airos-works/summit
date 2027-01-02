#if SUMMIT_MODERN_WEBKIT
#include "GroupPanel.h"
#include "Chrome.h"
#include "FontSize.h"
#include "FeatureMessages.h"
#include "core/Suggest.h"
#include <LayoutBuilder.h>
#include <ListView.h>
#include <Screen.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <String.h>
#include <StringView.h>
#include <TextControl.h>
#include <algorithm>
#include <cmath>
#include <utility>

namespace summit {
namespace {
constexpr uint32 kFilterChanged = 'gpfl', kRowPicked = 'gprw';
constexpr size_t kMostRows = 12;


class TabRow final : public BListItem {
public:
    explicit TabRow(const GroupPanelTab& tab) : fTab(tab) { }
    int64 ID() const { return fTab.id; }
    void Update(BView* owner, const BFont* font) override
    {
        BListItem::Update(owner, font);
        SetHeight(std::ceil(24 * FontScale()));
    }
    void DrawItem(BView* owner, BRect frame, bool) override
    {
        const rgb_color back = ui_color(IsSelected() ? B_LIST_SELECTED_BACKGROUND_COLOR : B_LIST_BACKGROUND_COLOR);
        const rgb_color text = ui_color(IsSelected() ? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_LIST_ITEM_TEXT_COLOR);
        owner->SetLowColor(back);
        owner->FillRect(frame, B_SOLID_LOW);
        const float middle = std::floor((frame.top + frame.bottom) / 2);
        DrawSiteIcon(owner, fTab.icon.get(), BPoint(frame.left + 6, middle - 8), fTab.unloaded);
        font_height metrics;
        owner->GetFontHeight(&metrics);
        BString title(fTab.title.c_str());
        owner->TruncateString(&title, B_TRUNCATE_END, frame.Width() - 36);
        owner->SetHighColor(text);
        owner->DrawString(title.String(), BPoint(frame.left + 30, std::floor(middle + (metrics.ascent - metrics.descent) / 2)));
    }
private:
    GroupPanelTab fTab;
};

// A click opens a tab, as a menu's: BListView only selects it.
class TabList final : public BListView {
public:
    TabList() : BListView("Tabs", B_SINGLE_SELECTION_LIST, B_WILL_DRAW | B_NAVIGABLE | B_FRAME_EVENTS | B_FULL_UPDATE_ON_RESIZE) { }
    void MouseDown(BPoint where) override
    {
        const int32 row = IndexOf(where);
        if (row < 0) return;
        Select(row);
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        fPressed = row;
    }
    void MouseUp(BPoint where) override
    {
        const int32 pressed = std::exchange(fPressed, -1);
        if (pressed >= 0 && IndexOf(where) == pressed) Window()->PostMessage(kRowPicked);
    }
private:
    int32 fPressed = -1;
};
}

GroupPanelWindow::GroupPanelWindow(BWindow* owner)
    : BWindow(BRect(0, 0, 100, 100), "Tabs", B_BORDERED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
        B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE | B_WILL_ACCEPT_FIRST_CLICK
            | B_ASYNCHRONOUS_CONTROLS | B_AVOID_FOCUS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fOwner(owner)
{
    AddToSubset(owner);
    fTitle = new BStringView("group-panel-title", "");
    BFont bold(be_bold_font);
    fTitle->SetFont(&bold);
    fTitle->SetTruncation(B_TRUNCATE_END);
    fTitle->SetExplicitSize(BSize(std::ceil(264 * FontScale()), B_SIZE_UNSET));
    fFilter = new BTextControl("filter", "Filter:", "", nullptr);
    fFilter->SetModificationMessage(new BMessage(kFilterChanged));
    fList = new TabList;
    fList->SetInvocationMessage(new BMessage(kRowPicked));
    fScroll = new BScrollView("tabs", fList, 0, false, true);
    BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
        .SetInsets(B_USE_SMALL_INSETS)
        .Add(fTitle)
        .Add(fFilter)
        .Add(fScroll);
    // Run the window hidden, so later calls only need its lock.
    Hide();
    Show();
}

void GroupPanelWindow::ShowTabs(const std::string& title, std::vector<GroupPanelTab> tabs, int64 selected, BRect from, bool beside, bool focus, bool left)
{
    fTabs = std::move(tabs);
    fSelected = selected;
    SetTitle(title.c_str());
    fTitle->SetText(title.c_str());
    fFilter->SetText("");
    Fill();
    const size_t rows = std::clamp<size_t>(fTabs.size(), 1, kMostRows);
    // The list keeps its height while the filter hides rows.
    fScroll->SetExplicitSize(BSize(std::ceil(264 * FontScale()), rows * (std::ceil(24 * FontScale()) + 1) + 3));
    InvalidateLayout(true);
    Layout(true);
    const BSize size = GetLayout()->PreferredSize();
    ResizeTo(size.width, size.height);
    const BRect screen = BScreen(this).Frame();
    // It touches what it is for: the pointer can go straight to it.
    BPoint at = beside ? BPoint(from.right + 1, from.top) : BPoint(from.left, from.bottom + 1);
    if (beside && ((left && from.left - 1 - size.width >= screen.left + 4) || at.x + size.width > screen.right - 4)) at.x = from.left - 1 - size.width;
    if (!beside && at.y + size.height > screen.bottom - 4) at.y = from.top - 1 - size.height;
    at.x = std::max(screen.left + 4, std::min(at.x, screen.right - 4 - size.width));
    at.y = std::max(screen.top + 4, std::min(at.y, screen.bottom - 4 - size.height));
    MoveTo(at);
    SetFlags(focus ? Flags() & ~B_AVOID_FOCUS : Flags() | B_AVOID_FOCUS);
    if (IsHidden()) Show();
    if (focus) {
        Activate();
        fFilter->MakeFocus();
    }
}

void GroupPanelWindow::HidePanel()
{
    if (!IsHidden()) Hide();
}

void GroupPanelWindow::Fill()
{
    for (int32 i = fList->CountItems(); i-- > 0;) delete fList->RemoveItem(i);
    // As the address field finds open tabs: every word, in the title or the
    // address.
    std::vector<OpenTab> open;
    for (const auto& tab : fTabs) open.push_back({ tab.id, tab.url, tab.title, "" });
    AddressMatches found;
    std::string typed = fFilter->Text();
    if (typed.find_first_not_of(' ') == std::string::npos) typed.clear();
    if (!typed.empty()) AddOpenTabs(found, open, typed, open.size());
    int32 current = 0;
    for (const auto& tab : fTabs) {
        if (!typed.empty() && std::none_of(found.pages.begin(), found.pages.end(), [&](const Suggestion& row) { return row.tabID == tab.id; })) continue;
        if (tab.id == fSelected && typed.empty()) current = fList->CountItems();
        fList->AddItem(new TabRow(tab));
    }
    if (fList->CountItems()) fList->Select(current);
    fList->ScrollToSelection();
}

void GroupPanelWindow::Pick()
{
    const auto* row = static_cast<TabRow*>(fList->ItemAt(fList->CurrentSelection()));
    if (!row) return;
    BMessage pick(kGroupPanelPick);
    pick.AddInt64("id", row->ID());
    HidePanel();
    fOwner.SendMessage(&pick);
}

void GroupPanelWindow::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kFilterChanged: Fill(); break;
    case kRowPicked: Pick(); break;
    default: BWindow::MessageReceived(message);
    }
}

void GroupPanelWindow::DispatchMessage(BMessage* message, BHandler* handler)
{
    if (message->what == B_MOUSE_DOWN && (Flags() & B_AVOID_FOCUS)) {
        // Shown under the pointer it leaves the keyboard where it was, until
        // it is clicked.
        SetFlags(Flags() & ~B_AVOID_FOCUS);
        Activate();
        fFilter->MakeFocus();
    }
    // Up, Down and Return from the filter, as in a menu.
    if (message->what == B_KEY_DOWN && fFilter->TextView()->IsFocus()) {
        const char key = message->GetInt32("raw_char", 0);
        if (key == B_UP_ARROW || key == B_DOWN_ARROW) {
            const int32 count = fList->CountItems(), to = fList->CurrentSelection() + (key == B_DOWN_ARROW ? 1 : -1);
            if (to >= 0 && to < count) {
                fList->Select(to);
                fList->ScrollToSelection();
            }
            return;
        }
        if (key == B_RETURN) { Pick(); return; }
    }
    BWindow::DispatchMessage(message, handler);
}

void GroupPanelWindow::WindowActivated(bool active)
{
    BWindow::WindowActivated(active);
    if (!active) QuitRequested();
}

// Escape: the window stays for the next group.
bool GroupPanelWindow::QuitRequested()
{
    if (IsHidden()) return false;
    HidePanel();
    fOwner.SendMessage(kGroupPanelClosed);
    return false;
}
}
#endif
