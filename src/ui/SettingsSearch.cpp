// Preferences' search (SettingsSearch.h, #727).
#include "SettingsSearch.h"
#include "ScrollingPanel.h"
#include "core/SettingsIndex.h"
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
// The setting's name, and below it the section it is in.
class SettingItem final : public BStringItem {
public:
    SettingItem(const settings::Setting& setting, std::string section)
        : BStringItem(std::string(setting.label).c_str()), id(setting.id), fSection(std::move(section)) { }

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
        draw(fSection.c_str());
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

    const std::string id;

private:
    std::string fSection;
    float fAscent = 0, fLine = 0, fMargin = 0;
};

// One click is enough to go there.
class FoundList final : public BListView {
public:
    FoundList() : BListView("preferences-found") { }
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

SettingsSearch::SettingsSearch()
    : BGroupView("Search", B_VERTICAL, 0)
{
    fField = new BTextControl("preferences-search", "Search:", "", nullptr);
    fField->SetModificationMessage(new BMessage(kSettingsSearchChanged));
    fField->SetExplicitMinSize(BSize(18 * be_plain_font->Size(), B_SIZE_UNSET));
    fField->SetToolTip("Finds a setting by its name or by another word for it (Command+F)");
    fList = new FoundList();
    fList->SetInvocationMessage(new BMessage(kSettingsSearchChosen));
    fNone = new BStringView("preferences-found-none", "No settings found");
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
        fList->AddItem(new SettingItem(*row.setting,
            std::string(settings::SectionName(settings::SectionOn(*row.setting, settings::kAirOS)))));
    if (!found.empty()) fList->Select(0);
    if (found.empty() != fNoneShown) {
        fNoneShown = found.empty();
        if (fNoneShown) fNone->Show();
        else fNone->Hide();
    }
    fList->ScrollTo(0, 0);
}

void SettingsSearch::ChooseCurrent()
{
    auto* item = dynamic_cast<SettingItem*>(fList->ItemAt(fList->CurrentSelection()));
    if (!item || !Window()) return;
    BMessage chosen(kSettingsSearchChosen);
    chosen.AddString("id", item->id.c_str());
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
    case B_DOWN_ARROW: case B_UP_ARROW:
        if (!inField || !Active() || count == 0) return false;
        fList->Select(std::clamp<int32>(fList->CurrentSelection() + (bytes[0] == B_DOWN_ARROW ? 1 : -1), 0, count - 1));
        fList->ScrollToSelection();
        return true;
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
