#pragma once
// "Search YouTube" before the text of the address field while a site is
// searched (#721). It takes no focus; a click leaves the site search.
#include <ControlLook.h>
#include <String.h>
#include <View.h>
#include <Window.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace summit {
constexpr uint32 kLeaveSiteSearch = 'lvss';

class SiteSearchChip final : public BView {
public:
    SiteSearchChip() : BView("site-search", B_WILL_DRAW)
    {
        SetViewColor(B_TRANSPARENT_COLOR);
        SetToolTip("Backspace or Escape goes back to the address field");
    }
    void SetLabel(const std::string& label)
    {
        fLabel = label;
        Invalidate();
    }
    const std::string& Label() const { return fLabel; }
    float WantedWidth() const { return std::ceil(StringWidth(fLabel.c_str()) + be_plain_font->Size() * 1.4f); }
    void MouseDown(BPoint) override { if (Window()) Window()->PostMessage(kLeaveSiteSearch); }
    void Draw(BRect) override
    {
        const rgb_color field = Parent() ? Parent()->LowColor() : ui_color(B_DOCUMENT_BACKGROUND_COLOR);
        SetHighColor(field);
        const BRect plate = Bounds().InsetByCopy(2, 2);
        const float radius = std::min(6.0f, plate.Height() / 3);
        SetDrawingMode(B_OP_ALPHA);
        SetHighColor(ui_color(B_LIST_SELECTED_BACKGROUND_COLOR));
        FillRoundRect(plate, radius, radius);
        SetLowColor(ui_color(B_LIST_SELECTED_BACKGROUND_COLOR));
        SetHighColor(ui_color(B_LIST_SELECTED_ITEM_TEXT_COLOR));
        font_height height;
        GetFontHeight(&height);
        BString shown(fLabel.c_str());
        const float side = be_plain_font->Size() * 0.5f;
        TruncateString(&shown, B_TRUNCATE_END, plate.Width() - 2 * side + 1);
        DrawString(shown.String(), BPoint(plate.left + side, std::floor((plate.top + plate.bottom + height.ascent - height.descent) / 2)));
    }

private:
    std::string fLabel;
};
}
