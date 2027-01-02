#if SUMMIT_MODERN_WEBKIT
#include "TabCards.h"
#include "Chrome.h"
#include "FontSize.h"
#include "MediaPanel.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include <Button.h>
#include <ControlLook.h>
#include <LayoutBuilder.h>
#include <Screen.h>
#include <StringView.h>
#include <String.h>
#include <algorithm>
#include <cmath>

namespace summit {
namespace {
constexpr uint32 kPinPressed = 'cdpn', kMutePressed = 'cdmt', kPlayPressed = 'cdpl';
constexpr uint32 kPopupFlags = B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE
    | B_WILL_ACCEPT_FIRST_CLICK | B_ASYNCHRONOUS_CONTROLS;


// A picture fills the frame from its top left corner, where pages have their
// headings: what is too high or too wide is cut off at the other ends.
void DrawPagePicture(BView* view, const BBitmap* picture, BRect frame)
{
    BRect source = picture->Bounds();
    const float width = source.Width() + 1, height = source.Height() + 1;
    const float scale = std::max((frame.Width() + 1) / width, (frame.Height() + 1) / height);
    const float shownWidth = std::min(width, std::floor((frame.Width() + 1) / scale)), shownHeight = std::min(height, std::floor((frame.Height() + 1) / scale));
    source.right = source.left + shownWidth - 1;
    source.bottom = source.top + shownHeight - 1;
    view->DrawBitmap(picture, source, frame, B_FILTER_BITMAP_BILINEAR);
}
}

class TabCardWindow::PictureView final : public BView {
public:
    PictureView() : BView("tab-card-picture", B_WILL_DRAW)
    {
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        const float width = std::ceil(kTabPictureWidth * FontScale());
        SetExplicitSize(BSize(width - 1, std::ceil(kTabPictureHeight * FontScale()) - 1));
    }
    void SetPicture(std::shared_ptr<const BBitmap> picture)
    {
        fPicture = std::move(picture);
        Invalidate();
    }
    void Draw(BRect) override
    {
        if (fPicture) DrawPagePicture(this, fPicture.get(), Bounds());
        SetHighColor(tint_color(ViewColor(), B_DARKEN_2_TINT));
        StrokeRect(Bounds());
    }
private:
    std::shared_ptr<const BBitmap> fPicture;
};

TabCardWindow::TabCardWindow(BWindow* owner)
    : BWindow(BRect(0, 0, 100, 100), "Tab details", B_BORDERED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
        kPopupFlags | B_AVOID_FOCUS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fOwner(owner)
{
    AddToSubset(owner);
    fPicture = new PictureView;
    fTitle = new BStringView("tab-card-title", "");
    BFont bold(be_bold_font);
    fTitle->SetFont(&bold);
    fAddress = new BStringView("tab-card-address", "");
    fState = new BStringView("tab-card-state", "");
    fState->SetHighUIColor(B_PANEL_TEXT_COLOR, 0.8f);
    const float width = std::ceil(kTabPictureWidth * FontScale()) - 1;
    for (auto* view : { fTitle, fAddress, fState }) {
        view->SetTruncation(view == fAddress ? B_TRUNCATE_MIDDLE : B_TRUNCATE_END);
        view->SetExplicitSize(BSize(width, B_SIZE_UNSET));
    }
    fPin = new BButton("tab-card-pin", "Unpin tab", new BMessage(kPinPressed));
    fMute = new BButton("tab-card-mute", "Unmute tab", new BMessage(kMutePressed));
    fPlay = new BButton("tab-card-play", "Pause", new BMessage(kPlayPressed));
    fTime = new BStringView("tab-card-time", "");
    fDuration = new BStringView("tab-card-duration", "");
    fSeek = new MediaSlider("seek", 10000);
    fSeek->SetToolTip("Seek");
    fSeek->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
    BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
        .SetInsets(B_USE_SMALL_INSETS)
        .Add(fPicture)
        .Add(fTitle)
        .Add(fAddress)
        .Add(fState)
        .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
            .Add(fTime)
            .Add(fSeek, 1)
            .Add(fDuration)
        .End()
        .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
            .Add(fPlay)
            .Add(fPin)
            .Add(fMute)
            .AddGlue()
        .End();
    // Run the window hidden, so later calls only need its lock.
    Hide();
    Show();
}

void TabCardWindow::ShowTab(const TabCardInfo& info, BRect tab, bool beside, bool focus, bool left)
{
    const bool same = info.id == fInfo.id && !IsHidden();
    if (!same || info.picture != fInfo.picture) {
        fPicture->SetPicture(info.picture);
        if (info.picture && fPicture->IsHidden(fPicture)) fPicture->Show();
        else if (!info.picture && !fPicture->IsHidden(fPicture)) fPicture->Hide();
    }
    fInfo = info;
    fTitle->SetText(info.title.c_str());
    fAddress->SetText(info.address.c_str());
    fState->SetText(info.state.c_str());
    fPin->SetLabel(info.pinned ? "Unpin tab" : "Pin tab");
    fPin->SetEnabled(info.canPin);
    fMute->SetLabel(info.muted ? "Unmute tab" : "Mute tab");
    BMessage row;
    row.AddInt64("tab", info.id);
    row.AddUInt64("generation", info.generation);
    fPlay->SetLabel(info.playing ? "Pause" : "Play");
    const bool seek = info.seekable && info.duration > 0;
    fSeek->Refresh(seek ? std::lround(10000 * std::clamp(info.time / info.duration, 0., 1.)) : 0, row);
    fTime->SetText(seek ? MediaTime(info.time).c_str() : "");
    fDuration->SetText(seek ? MediaTime(info.duration).c_str() : "");
    bool grown = false;
    const auto visible = [&](BView* view, bool show) {
        if (show != view->IsHidden(view)) return;
        grown = true;
        if (show) view->Show();
        else view->Hide();
    };
    visible(fPlay, info.media);
    for (BView* view : { static_cast<BView*>(fTime), static_cast<BView*>(fSeek), static_cast<BView*>(fDuration) }) visible(view, seek);
    if (same && !focus && !grown) return;
    InvalidateLayout(true);
    Layout(true);
    const BSize size = GetLayout()->PreferredSize();
    ResizeTo(size.width, size.height);
    // Below the tab, or beside it; on the other side where the screen ends.
    const BRect screen = BScreen(this).Frame();
    constexpr float kGap = 6;
    BPoint at = beside ? BPoint(tab.right + kGap, tab.top) : BPoint(tab.left, tab.bottom + kGap);
    if (beside) {
        if ((left && tab.left - kGap - size.width >= screen.left + 4) || at.x + size.width > screen.right - 4) at.x = tab.left - kGap - size.width;
        at.y = std::max(screen.top + 4, std::min(at.y, screen.bottom - 4 - size.height));
    } else {
        if (at.y + size.height > screen.bottom - 4) at.y = tab.top - kGap - size.height;
        at.x = std::max(screen.left + 4, std::min(at.x, screen.right - 4 - size.width));
    }
    MoveTo(at);
    if (same && !focus) return;
    fFocused = focus;
    SetFlags(focus ? Flags() & ~B_AVOID_FOCUS : Flags() | B_AVOID_FOCUS);
    if (IsHidden()) Show();
    if (focus) {
        Activate();
        (fPin->IsEnabled() ? fPin : fMute)->MakeFocus();
    }
}

void TabCardWindow::HideCard()
{
    fInfo.id = 0;
    fFocused = false;
    if (!IsHidden()) Hide();
}

void TabCardWindow::MessageReceived(BMessage* message)
{
    if (message->what == kMediaCardCommand || message->what == kPlayPressed) {
        BMessage command(kMediaCardCommand);
        command.AddInt64("tab", message->GetInt64("tab", fInfo.id));
        command.AddUInt64("generation", message->GetUInt64("generation", fInfo.generation));
        command.AddString("command", message->GetString("command", "toggle"));
        command.AddInt32("value", message->GetInt32("be:value", 0));
        fOwner.SendMessage(&command);
        return;
    }
    if (message->what != kPinPressed && message->what != kMutePressed) {
        BWindow::MessageReceived(message);
        return;
    }
    if (!fInfo.id) return;
    BMessage command(message->what == kPinPressed ? kPinTab : kToggleTabMute);
    command.AddInt64("id", fInfo.id);
    if (message->what == kPinPressed) command.AddBool("pinned", !fInfo.pinned);
    fOwner.SendMessage(&command);
    fOwner.SendMessage(kTabCardRefresh);
}

void TabCardWindow::WindowActivated(bool active)
{
    BWindow::WindowActivated(active);
    if (!active && fFocused) QuitRequested();
}

// Escape: the window stays for the next card.
bool TabCardWindow::QuitRequested()
{
    if (IsHidden()) return false;
    HideCard();
    fOwner.SendMessage(kTabCardClosed);
    return false;
}

class TabSwitcherWindow::CardsView final : public BView {
public:
    explicit CardsView(BWindow* owner)
        : BView(BRect(0, 0, 99, 99), "tab-switcher", B_FOLLOW_ALL, B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE), fOwner(owner)
    {
        SetViewColor(B_TRANSPARENT_COLOR);
    }
    float CardWidth() const { return std::ceil(200 * FontScale()); }
    float CardHeight() const { return std::ceil(200 * FontScale() * kTabPictureHeight / kTabPictureWidth) + TextHeight(); }
    float TextHeight() const { return std::ceil(28 * FontScale()); }
    float Gap() const { return std::ceil(12 * FontScale()); }
    void SetCards(std::vector<SwitcherCard> cards, int64 selected, int columns)
    {
        fCards = std::move(cards);
        fSelected = selected;
        fColumns = std::max(1, columns);
        Invalidate();
    }
    BRect CardRect(size_t i) const
    {
        const float x = Gap() + float(i % fColumns) * (CardWidth() + Gap()), y = Gap() + float(i / fColumns) * (CardHeight() + Gap());
        return BRect(x, y, x + CardWidth() - 1, y + CardHeight() - 1);
    }
    void Draw(BRect update) override
    {
        const rgb_color panel = ui_color(B_PANEL_BACKGROUND_COLOR), text = ui_color(B_PANEL_TEXT_COLOR);
        SetLowColor(panel);
        FillRect(update, B_SOLID_LOW);
        SetHighColor(tint_color(panel, B_DARKEN_3_TINT));
        StrokeRect(Bounds());
        font_height height;
        GetFontHeight(&height);
        for (size_t i = 0; i < fCards.size(); ++i) {
            const auto& card = fCards[i];
            const BRect frame = CardRect(i);
            const bool selected = card.id == fSelected;
            if (selected) {
                SetHighUIColor(B_CONTROL_HIGHLIGHT_COLOR);
                FillRoundRect(frame.InsetByCopy(-5, -5), 6, 6);
            }
            BRect picture = frame;
            picture.bottom -= TextHeight();
            SetHighUIColor(B_DOCUMENT_BACKGROUND_COLOR);
            FillRect(picture);
            if (card.picture) DrawPagePicture(this, card.picture.get(), picture);
            else {
                // No picture yet: the site, under its icon at twice the
                // size it has in the strip.
                const float middle = std::floor((picture.left + picture.right) / 2);
                const float half = card.icon ? std::ceil(16 * FontScale()) : 0;
                const float top = std::floor((picture.top + picture.bottom) / 2 - half - height.ascent / 2);
                if (card.icon) {
                    SetDrawingMode(B_OP_ALPHA);
                    DrawBitmap(card.icon.get(), card.icon->Bounds(), BRect(middle - half, top, middle + half - 1, top + 2 * half - 1), B_FILTER_BITMAP_BILINEAR);
                    SetDrawingMode(B_OP_COPY);
                }
                BString site(card.site.c_str());
                TruncateString(&site, B_TRUNCATE_MIDDLE, picture.Width() - 12);
                const rgb_color page = ui_color(B_DOCUMENT_BACKGROUND_COLOR), ink = ui_color(B_DOCUMENT_TEXT_COLOR);
                SetLowColor(page);
                SetHighColor(rgb_color { uint8((page.red + 2 * ink.red) / 3), uint8((page.green + 2 * ink.green) / 3), uint8((page.blue + 2 * ink.blue) / 3), 255 });
                DrawString(site.String(), BPoint(std::floor(middle - StringWidth(site.String()) / 2), top + 2 * half + height.ascent + 4));
                SetLowColor(panel);
            }
            SetHighColor(tint_color(panel, B_DARKEN_2_TINT));
            StrokeRect(picture);
            float left = frame.left + 2;
            const float top = picture.bottom + 1;
            if (card.icon) {
                DrawSiteIcon(this, card.icon.get(), BPoint(left, top + std::floor((TextHeight() - 16) / 2)));
                left += 22;
            }
            BString title(card.title.c_str());
            TruncateString(&title, B_TRUNCATE_END, frame.right - left - 2);
            const rgb_color back = selected ? ui_color(B_CONTROL_HIGHLIGHT_COLOR) : panel;
            SetLowColor(back);
            SetHighColor(selected ? (back.IsLight() ? rgb_color { 0, 0, 0, 255 } : rgb_color { 255, 255, 255, 255 }) : text);
            DrawString(title.String(), BPoint(left, top + std::floor((TextHeight() + height.ascent - height.descent) / 2)));
            SetLowColor(panel);
        }
    }
    void MouseDown(BPoint where) override
    {
        for (size_t i = 0; i < fCards.size(); ++i)
            if (CardRect(i).Contains(where)) {
                BMessage pick(kTabSwitcherPick);
                pick.AddInt64("id", fCards[i].id);
                fOwner.SendMessage(&pick);
                return;
            }
    }
private:
    BMessenger fOwner;
    std::vector<SwitcherCard> fCards;
    int64 fSelected = 0;
    size_t fColumns = 1;
};

TabSwitcherWindow::TabSwitcherWindow(BWindow* owner)
    : BWindow(BRect(0, 0, 99, 99), "Tab switcher", B_NO_BORDER_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL, kPopupFlags | B_AVOID_FOCUS)
{
    AddToSubset(owner);
    fView = new CardsView(owner);
    AddChild(fView);
    Hide();
    Show();
}

void TabSwitcherWindow::ShowCards(std::vector<SwitcherCard> cards, int64 selected, BRect over)
{
    if (cards.empty()) { HideCards(); return; }
    const float stepX = fView->CardWidth() + fView->Gap(), stepY = fView->CardHeight() + fView->Gap();
    const BRect screen = BScreen(this).Frame();
    over = over & screen;
    const int most = std::clamp(int((over.Width() - fView->Gap()) / stepX), 1, 6);
    const int columns = std::min<int>(most, int(cards.size()));
    const int rows = std::clamp(int((over.Height() - fView->Gap()) / stepY), 1, 3);
    // The part of a long list that has the selected tab, whole rows.
    if (const size_t fit = size_t(columns * rows); cards.size() > fit) {
        size_t index = 0;
        while (index < cards.size() && cards[index].id != selected) ++index;
        const size_t row = index / columns, first = row < size_t(rows) ? 0 : (row - rows + 1) * columns;
        cards.erase(cards.begin(), cards.begin() + long(first));
        if (cards.size() > fit) cards.resize(fit);
    }
    const int used = (int(cards.size()) + columns - 1) / columns;
    const float width = fView->Gap() + columns * stepX, height = fView->Gap() + used * stepY;
    fView->SetCards(std::move(cards), selected, columns);
    ResizeTo(width - 1, height - 1);
    MoveTo(std::floor((over.left + over.right - width) / 2), std::floor((over.top + over.bottom - height) / 2));
    if (IsHidden()) Show();
}

void TabSwitcherWindow::HideCards()
{
    if (!IsHidden()) Hide();
    fView->SetCards({}, 0, 1);
}
}
#endif
