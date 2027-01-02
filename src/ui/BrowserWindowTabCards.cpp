// The card of the tab under the pointer (#713), the cards shown while
// Ctrl+Tab is held (#714) and the small pictures of pages both show;
// docs/browser-ui.md.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "TabCards.h"
#include "TaskManagerWindow.h"
#include "core/Address.h"
#include <MessageRunner.h>
#include <StringView.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace summit {
namespace {
constexpr bigtime_t kHoverDelay = 450000, kHoverPoll = 200000, kSwitcherDelay = 180000, kPictureDelay = 700000;
// Identifiers of TakePicture: the tab's, marked as ours.
constexpr uint64 kPictureMark = 0x7061ULL << 48;
// Pictures of one window, in bytes (about 40 pictures).
constexpr int64 kPictureBudget = 8 * 1024 * 1024;
}

// ---- Pictures ---------------------------------------------------------------

bool BrowserWindow::WantsTabPictures() const
{
    return !fPrivate && !fMobile && !fPopup && fWebApp.empty() && (fTabPrefs.hoverCards || fTabPrefs.switcherCards || fTabPrefs.shareAcrossWindows);
}

void BrowserWindow::RequestTabPicture(int64 id)
{
    auto* tab = FindTabByID(id);
    if (!WantsTabPictures() || !tab || !tab->view || tab->offTheRecord || !tab->deferredURL.empty() || tab->loading || tab->url.empty()
        || tab->processExited || tab->errorView || tab->crashView || tab->safetyView || tab->id == fPreview.page) return;
    tab->pictureAsked = tab->url;
#ifdef B_WEBKIT_HAS_PAGE_PICTURE
    tab->view->TakePicture(kTabPictureWidth, kTabPictureHeight, kPictureMark | uint64(id));
#endif
}

// The page just left, once the new one has had time to show: leaving a tab
// must not make the next one wait, and quick steps through tabs take none.
void BrowserWindow::TabLeft(int64 id)
{
    if (!WantsTabPictures() || fClosingWindow || fRestoringSession) return;
    fPictureLeft = id;
    fPictureLeftAt = system_time();
    // One timer at a time: making one asks the registrar, which every step
    // through the tabs would wait for.
    if (fPictureRunner) return;
    BMessage take(kTakeLeftPicture);
    fPictureRunner = std::make_unique<BMessageRunner>(BMessenger(this), &take, kPictureDelay, 1);
}

void BrowserWindow::TabPictureTaken(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if ((identifier & (0xffffULL << 48)) != kPictureMark) return;
    auto* tab = FindTabByID(int64(identifier & ~(0xffffULL << 48)));
    const void* pixels = nullptr;
    ssize_t size = 0;
    const int32 width = message.GetInt32("width", 0), height = message.GetInt32("height", 0);
    // The page went elsewhere meanwhile, or the setting was turned off.
    if (!tab || tab->pictureAsked != tab->url || !WantsTabPictures() || message.FindData("pixels", B_RAW_TYPE, &pixels, &size) != B_OK
        || width <= 0 || height <= 0 || size != ssize_t(width) * height * 4) return;
    auto picture = std::make_shared<BBitmap>(BRect(0, 0, width - 1, height - 1), B_RGB32);
    if (picture->InitCheck() != B_OK) return;
    for (int32 row = 0; row < height; ++row)
        std::memcpy(static_cast<uint8*>(picture->Bits()) + row * picture->BytesPerRow(), static_cast<const uint8*>(pixels) + row * width * 4, width * 4);
    tab->picture = std::move(picture);
    tab->pictureURL = tab->url;
    PublishSharedTabs();
    tab->pictureOrder = ++fPictureOrder;
    int64 bytes = 0;
    for (const auto& page : fTabs) if (page.picture) bytes += page.picture->BitsLength();
    while (bytes > kPictureBudget) {
        Tab* oldest = nullptr;
        for (auto& page : fTabs) if (page.picture && (!oldest || page.pictureOrder < oldest->pictureOrder)) oldest = &page;
        bytes -= oldest->picture->BitsLength();
        oldest->picture.reset();
        oldest->pictureURL.clear();
    }
    if (fCardTab == tab->id) ShowTabCard(tab->id, fCardFocused);
    if (fSwitcherShown) ShowTabSwitcher();
}

std::shared_ptr<const BBitmap> BrowserWindow::TabPicture(const Tab& tab) const
{
    return tab.picture && tab.pictureURL == tab.ShownURL() && WantsTabPictures() ? tab.picture : nullptr;
}

void BrowserWindow::ForgetTabPictures()
{
    for (auto& tab : fTabs) {
        tab.picture.reset();
        tab.pictureURL.clear();
    }
}

// ---- The card of a tab (#713) -------------------------------------------------

// The tab on the screen, clear of the whole strip: its card covers no other
// tab either.
BRect BrowserWindow::TabCardAnchor(int64 id) const
{
    BRect frame = fTabStrip->TabFrame(id);
    if (!frame.IsValid()) frame = fTabStrip->Bounds();
    if (fTabStrip->Vertical()) {
        frame.left = 0;
        frame.right = fTabStrip->Bounds().right;
    }
    else frame.bottom = fTabStrip->Bounds().bottom;
    return fTabStrip->ConvertToScreen(frame);
}

void BrowserWindow::ShowTabCard(int64 id, bool focus)
{
    const auto* tab = FindListedTab(id);
    if (!tab || IsClosing() || fLocked || fMobile || id == fPreview.page) { CloseTabCard(); return; }
    TabCardInfo info;
    info.id = id;
    info.title = TabListTitle(*tab);
    info.address = DisplayURL(tab->ShownURL());
    if (info.title.empty()) info.title = info.address.empty() ? "New tab" : info.address;
    // The page itself is on the screen: no picture of it.
    if (!TabOnScreen(id)) {
        info.picture = TabPicture(*tab);
        if (!info.picture && tab->view && tab->pictureAsked != tab->url) RequestTabPicture(id);
    }
    info.pinned = tab->pinned;
    info.muted = tab->audioMuted;
    info.canPin = !tab->offTheRecord && !tab->hidden && !fPopup && fWebApp.empty();
    info.media = tab->view && tab->deferredURL.empty() && !tab->processExited && (tab->mediaVolume >= 0 || tab->playingAudio);
    info.playing = !tab->mediaPaused;
    info.seekable = tab->mediaSeekable;
    info.generation = tab->loadGeneration;
    info.time = tab->mediaPosition;
    info.duration = tab->mediaDuration;
    std::vector<std::string> state;
    if (!tab->deferredURL.empty()) state.push_back("Unloaded");
    if (tab->capturingCamera || tab->capturingMicrophone || tab->capturingScreen)
        state.push_back(tab->capturingCamera ? "Uses the camera" : tab->capturingMicrophone ? "Uses the microphone" : "Shares the screen");
    if (tab->playingAudio) state.push_back(tab->audioMuted ? "Playing, muted" : "Playing sound");
    else if (tab->audioMuted) state.push_back("Muted");
    if (tab->deferredURL.empty() && tab->processID > 0) {
        if (const int64 bytes = ResidentBytes(tab->processID)) {
            std::string memory = std::to_string(std::max<int64>(1, bytes / (1024 * 1024))) + " MB";
            const auto sharing = std::count_if(fTabs.begin(), fTabs.end(), [&](const Tab& other) {
                return other.id != id && other.deferredURL.empty() && other.processID == tab->processID; });
            if (sharing) memory += " with " + std::to_string(sharing) + (sharing == 1 ? " other tab" : " other tabs");
            state.push_back("Memory: " + memory);
        }
    }
    for (const auto& part : state) info.state += (info.state.empty() ? "" : " · ") + part;
    const bool beside = fTabStrip->Vertical();
    const BRect frame = TabCardAnchor(id);
    if (!fTabCard) fTabCard = new TabCardWindow(this);
    if (!fTabCard->Lock()) return;
    fTabCard->ShowTab(info, frame, beside, focus && fCardTab != id, fTabStrip->Right());
    fTabCard->Unlock();
    // Its position (MediaCardResult), then each second.
    if (fCardTab != id && info.media) ReadMedia(*FindTabByID(id));
    fCardTab = id;
    fCardFocused = focus;
    fCardAnchor = frame;
    if ((!focus || info.media) && !fCardRunner) {
        BMessage look(kTabCardTimer);
        look.AddInt32("serial", ++fCardSerial);
        fCardRunner = std::make_unique<BMessageRunner>(BMessenger(this), &look, kHoverPoll);
    }
    if (focus && !info.media) fCardRunner.reset();
}

void BrowserWindow::CloseTabCard()
{
    ++fCardSerial;
    fCardRunner.reset();
    fHoverTab = 0;
    if (!fCardTab) return;
    fCardTab = 0;
    fCardFocused = false;
    if (!fTabCard || !fTabCard->Lock()) return;
    fTabCard->HideCard();
    fTabCard->Unlock();
}

void BrowserWindow::TabHovered(int64 id)
{
    if (id == fHoverTab || fCardFocused) return;
    fHoverTab = id;
    if (!id || !fTabPrefs.hoverCards || !IsActive()) {
        // A card that shows goes when its timer finds the pointer elsewhere.
        if (!fCardTab) { ++fCardSerial; fCardRunner.reset(); }
        return;
    }
    // From card to card at once.
    if (fCardTab) { ShowTabCard(id, false); return; }
    BMessage open(kTabCardTimer);
    open.AddInt32("serial", ++fCardSerial);
    fCardRunner = std::make_unique<BMessageRunner>(BMessenger(this), &open, kHoverDelay, 1);
}

// The rest over a tab is over, or a look at where the pointer is.
void BrowserWindow::TabCardTimer(const BMessage& message)
{
    if (message.GetInt32("serial", 0) != fCardSerial) return;
    const auto refresh = [this] {
        if (system_time() - fCardDrawn <= 1000000) return;
        fCardDrawn = system_time();
        if (auto* tab = FindTabByID(fCardTab); tab && tab->view && tab->deferredURL.empty() && (tab->playingAudio || tab->mediaVolume >= 0)) ReadMedia(*tab);
        ShowTabCard(fCardTab, fCardFocused);
    };
    if (fCardFocused) { refresh(); return; }
    BPoint where;
    uint32 buttons = 0;
    if (get_mouse(&where, &buttons) != B_OK) return;
    if (!fCardTab) {
        fCardRunner.reset();
        const BRect strip = fTabStrip->ConvertToScreen(fTabStrip->Bounds());
        if (fHoverTab && !buttons && IsActive() && strip.Contains(where) && !fTabStrip->Dragging()) ShowTabCard(fHoverTab, false);
        return;
    }
    // The tab went elsewhere: scrolled away, unpinned or moved.
    if (TabCardAnchor(fCardTab) != fCardAnchor) { CloseTabCard(); return; }
    // Over the tab, the card, or on the way from one to the other.
    BRect card;
    if (fTabCard && fTabCard->Lock()) {
        card = fTabCard->Frame();
        fTabCard->Unlock();
    }
    const BRect strip = fTabStrip->ConvertToScreen(fTabStrip->Bounds());
    const bool overTab = fHoverTab == fCardTab && strip.Contains(where);
    if (!FindListedTab(fCardTab) || (!overTab && !card.InsetByCopy(-8, -8).Contains(where)) || (buttons && strip.Contains(where))) CloseTabCard();
    // Its memory, sound and picture as they are now.
    else refresh();
}

// ---- Cards while Ctrl+Tab is held (#714) ----------------------------------------

// The strip's order from the selected tab on.
std::vector<int64> BrowserWindow::CycleTabIDs()
{
    if (fShared->Read([](const Profile& profile) { return profile.recentTabOrder; })) return RecentTabIDs();
    std::vector<int64> ids;
    for (const auto* tab : ListedTabs(true))
        if (!tab->closeQueued && !tab->closeRequested) ids.push_back(tab->id);
    if (auto current = std::find(ids.begin(), ids.end(), SelectedTabID()); current != ids.end()) std::rotate(ids.begin(), current, ids.end());
    return ids;
}

void BrowserWindow::TabCycleStepped()
{
    CloseTabCard();
    if (!fTabPrefs.switcherCards || fMobile) return;
    if (fSwitcherShown) { ShowTabSwitcher(); return; }
    if (!fSwitcherRunner) {
        // A quick press shows none.
        BMessage show(kTabSwitcherTimer);
        fSwitcherRunner = std::make_unique<BMessageRunner>(BMessenger(this), &show, kSwitcherDelay, 1);
    }
}

void BrowserWindow::ShowTabSwitcher()
{
    if (!fTabCycle.Active() || fLocked) { HideTabSwitcher(); return; }
    std::vector<SwitcherCard> cards;
    for (const int64 id : fTabCycle.Order()) {
        const auto* tab = FindTabByID(id);
        if (!tab) continue;
        std::string title = TabListTitle(*tab);
        if (title.empty()) title = tab->ShownURL().empty() ? "New tab" : DisplayURL(tab->ShownURL());
        cards.push_back({ id, std::move(title), tab->ShownURL().starts_with("file:") ? "File" : AddressHost(tab->ShownURL()), TabListIcon(*tab), TabPicture(*tab) });
        // The page on the screen, and pages opened behind it, have none yet.
        if (!cards.back().picture && cards.size() <= 18 && tab->pictureAsked != tab->url) RequestTabPicture(id);
    }
    if (!fTabSwitcher) fTabSwitcher = new TabSwitcherWindow(this);
    if (!fTabSwitcher->Lock()) return;
    fTabSwitcher->ShowCards(std::move(cards), fTabCycle.Current(), Frame());
    fTabSwitcher->Unlock();
    fSwitcherShown = true;
}

void BrowserWindow::HideTabSwitcher()
{
    fSwitcherRunner.reset();
    if (!fSwitcherShown) return;
    fSwitcherShown = false;
    if (!fTabSwitcher || !fTabSwitcher->Lock()) return;
    fTabSwitcher->HideCards();
    fTabSwitcher->Unlock();
}

void BrowserWindow::QuitTabCards()
{
    fPictureRunner.reset();
    fCardRunner.reset();
    fSwitcherRunner.reset();
    fCardTab = 0;
    fSwitcherShown = false;
    if (auto* card = std::exchange(fTabCard, nullptr); card && card->Lock()) card->Quit();
    if (auto* switcher = std::exchange(fTabSwitcher, nullptr); switcher && switcher->Lock()) switcher->Quit();
}

bool BrowserWindow::TabCardMessage(const BMessage& message)
{
    switch (message.what) {
    case kTabHover:
        TabHovered(message.GetInt64("id", 0));
        GroupHovered(message.GetInt64("group", 0), message.GetInt64("folder", 0));
        return true;
    case kTabCardTimer: TabCardTimer(message); return true;
    case kTabCardClosed: CloseTabCard(); return true;
    case kTabCardRefresh:
        // Pinned or unpinned with its own button: the tab went elsewhere.
        if (fCardTab && !fCardFocused && TabCardAnchor(fCardTab) != fCardAnchor) CloseTabCard();
        else if (fCardTab) ShowTabCard(fCardTab, fCardFocused);
        return true;
    case kShowTabCard: {
        CloseTabCard();
        ShowTabCard(message.GetInt64("id", 0) ? message.GetInt64("id", 0) : SelectedTabID(), true);
        return true;
    }
    case kTabSwitcherTimer: fSwitcherRunner.reset(); ShowTabSwitcher(); return true;
    case kTabSwitcherPick: {
        const int64 id = message.GetInt64("id", 0);
        fTabCycle.Cancel();
        HideTabSwitcher();
        fStatus->SetText("");
        if (FindTabByID(id)) SelectTab(id);
        return true;
    }
    case kTakeLeftPicture: {
        fPictureRunner.reset();
        if (const bigtime_t rest = fPictureLeftAt + kPictureDelay - system_time(); rest > 50000) {
            // Another tab was left since: once that one has rested.
            BMessage take(kTakeLeftPicture);
            fPictureRunner = std::make_unique<BMessageRunner>(BMessenger(this), &take, rest, 1);
        } else if (const int64 id = std::exchange(fPictureLeft, 0); id && !TabOnScreen(id)) RequestTabPicture(id);
        return true;
    }
    case kPagePicture: TabPictureTaken(message); return true;
    }
    return false;
}
}
#endif
