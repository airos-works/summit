#include "NoticeBar.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <Window.h>

namespace summit {
NoticeBar::NoticeBar() : BGroupView("notice-bar", B_HORIZONTAL, B_USE_HALF_ITEM_SPACING)
{
    SetFlags(Flags() | B_WILL_DRAW);
    fLabel = new BStringView("notice", "");
    ApplyColors();
    fLabel->SetTruncation(B_TRUNCATE_END);
    fLabel->SetExplicitMinSize(BSize(60, B_SIZE_UNSET));
    fLabel->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this)
        .SetInsets(B_USE_DEFAULT_SPACING, B_USE_HALF_ITEM_SPACING, B_USE_HALF_ITEM_SPACING, B_USE_HALF_ITEM_SPACING).Add(fLabel, 1);
    for (int i = 0; i < 3; ++i) {
        auto* button = new BButton("notice-button", "", nullptr);
        button->Hide();
        GroupLayout()->AddView(button);
        fButtons.push_back(button);
    }
}
void NoticeBar::ApplyColors()
{
    // A pale yellow information bar, as in other browsers, that still reads
    // in a dark system theme.
    const bool dark = ui_color(B_PANEL_BACKGROUND_COLOR).IsDark();
    const rgb_color back = dark ? rgb_color{78, 70, 40, 255} : rgb_color{255, 244, 196, 255};
    SetViewColor(back);
    fLabel->SetViewColor(back);
    fLabel->SetLowColor(back);
    fLabel->SetHighColor(dark ? rgb_color{246, 238, 210, 255} : rgb_color{48, 40, 10, 255});
    fLabel->Invalidate();
    Invalidate();
}
void NoticeBar::MessageReceived(BMessage* message)
{
    if (message->what == B_COLORS_UPDATED) ApplyColors();
    BGroupView::MessageReceived(message);
}
void NoticeBar::SetNotice(const std::string& text, std::vector<std::pair<std::string, BMessage*>> buttons)
{
    fText = text;
    fLabel->SetText(text.c_str());
    for (size_t i = 0; i < fButtons.size(); ++i) {
        auto* button = fButtons[i];
        if (i < buttons.size()) {
            button->SetLabel(buttons[i].first.c_str());
            button->SetMessage(buttons[i].second);
            if (Window()) button->SetTarget(Window());
            if (button->IsHidden(button)) button->Show();
        } else {
            button->SetMessage(nullptr);
            if (!button->IsHidden(button)) button->Hide();
        }
    }
    for (size_t i = fButtons.size(); i < buttons.size(); ++i) delete buttons[i].second;
    if (IsHidden(this)) Show();
}
void NoticeBar::Clear()
{
    fText.clear();
    if (!IsHidden(this)) Hide();
}
void NoticeBar::Draw(BRect update)
{
    BGroupView::Draw(update);
    SetHighColor(tint_color(ViewColor(), B_DARKEN_2_TINT));
    StrokeLine(Bounds().LeftBottom(), Bounds().RightBottom());
}
}
