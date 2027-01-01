#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Bitmap.h>
#include <Messenger.h>
#include <Window.h>
#include <memory>
#include <string>
#include <vector>

class BButton;
class BStringView;

namespace summit {
class MediaSlider;
// The card of the tab under the pointer (#713) and the cards shown while
// Ctrl+Tab is held (#714); docs/browser-ui.md. Both belong to one browser
// window, which decides what they show and when they go away
// (BrowserWindowTabCards.cpp).

// The tab strip, to its window: the pointer is over another tab ("id", 0:
// none).
constexpr uint32 kTabHover = 'tbhv';
// A timer of the window's: "serial".
constexpr uint32 kTabCardTimer = 'tbct';
// Show Tab Details: the card for "id" (none: the selected tab), with the
// focus, for the keyboard.
constexpr uint32 kShowTabCard = 'tbcs';
// The card lost the focus it was opened with, or Escape closed it.
constexpr uint32 kTabCardClosed = 'tbcc';
// A button of the card was pressed: show the tab as it is now.
constexpr uint32 kTabCardRefresh = 'tbcr';
// The page left with Ctrl+Tab or a click: take its picture now. The engine's
// answer with a picture (B_WEBKIT_PAGE_PICTURE).
constexpr uint32 kTakeLeftPicture = 'tklp';
constexpr uint32 kPagePicture = 'wpic';
// Ctrl+Tab was held long enough to show the cards; a card was clicked ("id").
constexpr uint32 kTabSwitcherTimer = 'swtm';
constexpr uint32 kTabSwitcherPick = 'swpk';

// Pictures are this wide and at most this high, in pixels.
constexpr int32 kTabPictureWidth = 288, kTabPictureHeight = 180;

struct TabCardInfo {
    int64 id = 0;
    std::string title, address, state;
    std::shared_ptr<const BBitmap> picture;
    bool pinned = false, muted = false, canPin = true;
    // What it plays, or has paused: its page's generation, the position in
    // seconds (no duration: a live stream).
    bool media = false, playing = false, seekable = false;
    uint64 generation = 0;
    double time = -1, duration = -1;
};

class TabCardWindow final : public BWindow {
public:
    explicit TabCardWindow(BWindow* owner);
    // The window is locked. tab: its frame on the screen, which the card
    // never covers; beside: to its right (a sidebar), else below it.
    // left: beside it on the left, where there is room.
    void ShowTab(const TabCardInfo&, BRect tab, bool beside, bool focus, bool left = false);
    void HideCard();
    int64 Tab() const { return fInfo.id; }
    void MessageReceived(BMessage*) override;
    void WindowActivated(bool) override;
    bool QuitRequested() override;
private:
    class PictureView;
    BMessenger fOwner;
    TabCardInfo fInfo;
    PictureView* fPicture;
    BStringView* fTitle;
    BStringView* fAddress;
    BStringView* fState;
    BButton* fPin;
    BButton* fMute;
    BButton* fPlay;
    BStringView* fTime;
    MediaSlider* fSeek;
    BStringView* fDuration;
    bool fFocused = false;
};

struct SwitcherCard {
    int64 id = 0;
    // site: shown where there is no picture.
    std::string title, site;
    std::shared_ptr<const BBitmap> icon, picture;
};

class TabSwitcherWindow final : public BWindow {
public:
    explicit TabSwitcherWindow(BWindow* owner);
    // The window is locked: as many cards as fit in over (the browser
    // window's frame), with the selected one among them.
    void ShowCards(std::vector<SwitcherCard>, int64 selected, BRect over);
    void HideCards();
private:
    class CardsView;
    CardsView* fView;
};
}
#endif
