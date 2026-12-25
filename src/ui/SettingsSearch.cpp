// Preferences' search (SettingsSearch.h, #727, #1275).
#include "SettingsSearch.h"
#include "ScrollingPanel.h"
#include "SharedProfile.h"
#include "ShortcutKeys.h"
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include "core/Shortcuts.h"
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuBar.h>
#include <MenuField.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <Window.h>
#include <algorithm>
#include <cmath>

namespace summit {
namespace {
// The setting's name, and below it the section it is in; or a command's name
// and its keys.
class FoundItem final : public BStringItem {
public:
    FoundItem(const char* field, std::string_view id, std::string_view label, std::string detail)
        : BStringItem(std::string(label).c_str()), field(field), id(id), fDetail(std::move(detail)) { }

    void DrawItem(BView* owner, BRect frame, bool) override
    {
        const bool selected = IsSelected();
        const rgb_color back = ui_color(selected ? B_LIST_SELECTED_BACKGROUND_COLOR : B_LIST_BACKGROUND_COLOR);
        const rgb_color ink = ui_color(selected ? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_LIST_ITEM_TEXT_COLOR);
        owner->SetLowColor(back);
        owner->SetHighColor(back);
        owner->FillRect(frame);
        owner->SetHighColor(ink);
        BPoint at(frame.left + fMargin, frame.top + fMargin / 2 + fAscent);
        const float width = frame.Width() - 2 * fMargin;
        auto draw = [&](const char* text) {
            BString shown(text);
            owner->TruncateString(&shown, B_TRUNCATE_END, width);
            owner->DrawString(shown.String(), at);
        };
        draw(Text());
        at.y += fLine;
        owner->SetHighColor(mix_color(ink, back, 90));
        draw(fDetail.c_str());
        owner->SetHighColor(ink);
    }

    void Update(BView* owner, const BFont* font) override
    {
        BStringItem::Update(owner, font);
        font_height height;
        font->GetHeight(&height);
        fAscent = std::ceil(height.ascent);
        fLine = std::ceil(height.ascent + height.descent + height.leading) + 1;
        fMargin = std::ceil(font->Size() * 0.7f);
        SetHeight(2 * fLine + fMargin);
    }

    // What kSettingsSearchChosen names it by: "id" or "command".
    const char* const field;
    const std::string id;

private:
    std::string fDetail;
    float fAscent = 0, fLine = 0, fMargin = 0;
};

// Above the commands; it can't be selected.
class HeadingItem final : public BStringItem {
public:
    HeadingItem(const char* text) : BStringItem(text) { SetEnabled(false); }

    void DrawItem(BView* owner, BRect frame, bool) override
    {
        const rgb_color back = ui_color(B_LIST_BACKGROUND_COLOR), ink = ui_color(B_LIST_ITEM_TEXT_COLOR);
        owner->SetLowColor(back);
        owner->SetHighColor(back);
        owner->FillRect(frame);
        owner->SetHighColor(ink);
        BFont font;
        owner->GetFont(&font);
        owner->PushState();
        font.SetFace(B_BOLD_FACE);
        owner->SetFont(&font);
        owner->DrawString(Text(), BPoint(frame.left + fMargin, frame.bottom - fMargin / 2 - fDescent));
        owner->PopState();
    }

    void Update(BView* owner, const BFont* font) override
    {
        BStringItem::Update(owner, font);
        font_height height;
        font->GetHeight(&height);
        fDescent = std::ceil(height.descent);
        fMargin = std::ceil(font->Size() * 0.7f);
        SetHeight(std::ceil(height.ascent) + fDescent + 2 * fMargin);
    }

private:
    float fDescent = 0, fMargin = 0;
};

// One click is enough to go there.
class FoundList final : public BListView {
public:
    FoundList() : BListView("preferences-found") { }
    void MouseDown(BPoint where) override
    {
        // A click on the heading keeps the selection.
        if (auto* item = ItemAt(IndexOf(where)); !item || item->IsEnabled()) BListView::MouseDown(where);
    }
    void MouseUp(BPoint where) override
    {
        BListView::MouseUp(where);
        const int32 index = IndexOf(where);
        if (index >= 0 && index == CurrentSelection()) Invoke();
    }
};

bool Shown(const std::vector<std::pair<std::string, BView*>>& sections, const settings::Setting& setting)
{
    const auto section = settings::SectionOn(setting, settings::kAirOS);
    for (const auto& [id, content] : sections) {
        if (id != section) continue;
        // Sync's rows change with its state: its section is found anyway.
        if (setting.id.starts_with("sync:")) return true;
        BView* view = SettingsSearch::FindSetting(content, setting.id);
        return view && !view->IsHidden(content);
    }
    return false;
}
}

SettingsSearch::SettingsSearch(std::shared_ptr<SharedProfile> profile)
    : BGroupView("Search", B_VERTICAL, 0), fProfile(std::move(profile))
{
    fField = new BTextControl("preferences-search", "Search:", "", nullptr);
    fField->SetModificationMessage(new BMessage(kSettingsSearchChanged));
    fField->SetExplicitMinSize(BSize(18 * be_plain_font->Size(), B_SIZE_UNSET));
    fList = new FoundList();
    fList->SetInvocationMessage(new BMessage(kSettingsSearchChosen));
    fNone = new BStringView("preferences-found-none", "Nothing found");
    fNone->SetAlignment(B_ALIGN_CENTER);
    fNone->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this)
        .SetInsets(B_USE_WINDOW_SPACING)
        .Add(fNone)
        .Add(new BScrollView("preferences-found-scroll", fList, 0, false, true));
    fNone->Hide();
}

bool SettingsSearch::Active() const
{
    const std::string_view text(fField->Text());
    return text.find_first_not_of(' ') != std::string_view::npos;
}

void SettingsSearch::Clear()
{
    fField->SetText("");
}

void SettingsSearch::Update(const std::vector<std::pair<std::string, BView*>>& sections)
{
    while (fList->CountItems() > 0) delete fList->RemoveItem(static_cast<int32>(0));
    const auto found = settings::Search(fField->Text(), settings::kAirOS, 30,
        [&](const settings::Setting& setting) { return Shown(sections, setting); });
    for (const auto& row : found)
        fList->AddItem(new FoundItem("id", row.setting->id, row.setting->label,
            std::string(settings::SectionName(settings::SectionOn(*row.setting, settings::kAirOS)))));
#if SUMMIT_MODERN_WEBKIT
    const auto commands = settings::SearchCommands(fField->Text(), 10, HasShortcutRow);
    if (!commands.empty()) fList->AddItem(new HeadingItem("Commands"));
    const auto keys = fProfile ? fProfile->Read([](const Profile& profile) { return profile.shortcuts; }) : Profile::ShortcutSettings();
    for (const auto& row : commands) {
        const auto now = shortcuts::ShortcutFor(keys, row.command->id);
        fList->AddItem(new FoundItem("command", row.command->id, row.command->label,
            now.empty() ? "No keys" : ShortcutKeysLabel(now)));
    }
#endif
    // The first that is no heading.
    const bool none = fList->IsEmpty();
    if (!none) fList->Select(found.empty() ? 1 : 0);
    if (none != fNoneShown) {
        fNoneShown = none;
        if (fNoneShown) fNone->Show();
        else fNone->Hide();
    }
    fList->ScrollTo(0, 0);
}

void SettingsSearch::ChooseCurrent()
{
    auto* item = dynamic_cast<FoundItem*>(fList->ItemAt(fList->CurrentSelection()));
    if (!item || !Window()) return;
    BMessage chosen(kSettingsSearchChosen);
    chosen.AddString(item->field, item->id.c_str());
    Window()->PostMessage(&chosen);
}

bool SettingsSearch::KeyDown(const BMessage& message)
{
    const bool inField = fField->TextView()->IsFocus();
    if ((!inField && !fList->IsFocus()) || (modifiers() & (B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY))) return false;
    const char* bytes = message.GetString("bytes", "");
    const int32 count = fList->CountItems();
    switch (bytes[0]) {
    case B_ESCAPE:
        if (!*fField->Text()) return false;
        Clear();
        fField->MakeFocus(true);
        return true;
    case B_RETURN:
        if (!Active()) return false;
        ChooseCurrent();
        return true;
    case B_DOWN_ARROW: case B_UP_ARROW: {
        if (!inField || !Active() || count == 0) return false;
        const int32 step = bytes[0] == B_DOWN_ARROW ? 1 : -1;
        int32 index = fList->CurrentSelection() + step;
        // Past the heading.
        if (auto* item = fList->ItemAt(index); item && !item->IsEnabled()) index += step;
        if (index < 0 || index >= count) return true;
        fList->Select(index);
        fList->ScrollToSelection();
        return true;
    }
    }
    return false;
}

BView* SettingsSearch::FindSetting(BView* section, std::string_view id)
{
    // A row of Sync is named without "sync:"; the blocker's switches by
    // their short names.
    for (const std::string_view prefix : {std::string_view(), std::string_view("sync:"), std::string_view("content-blocking-")}) {
        if (!id.starts_with(prefix)) continue;
        if (auto* view = section->FindView(std::string(id.substr(prefix.size())).c_str())) return view;
    }
    return nullptr;
}

void SettingsSearch::Reveal(BView* section, std::string_view id)
{
    BView* view = FindSetting(section, id);
    if (!view || view->IsHidden(section)) return;
    HighlightInPanel(section, view);
    if (auto* menu = dynamic_cast<BMenuField*>(view)) menu->MakeFocus(true);
    else if (auto* text = dynamic_cast<BTextControl*>(view)) text->MakeFocus(true);
    else if (view->Flags() & B_NAVIGABLE) view->MakeFocus(true);
}
}
