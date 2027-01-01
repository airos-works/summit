// The small window (#716): one page with its address and no tabs, for a
// quick look or search. Its page moves into a main window's tab as it is.
#include "BrowserWindow.h"
#include "Chrome.h"
#if SUMMIT_MODERN_WEBKIT
#include "FeatureMessages.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Spaces.h"
#include "core/TabHygiene.h"
#include <Application.h>
#include <Button.h>
#include <Menu.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Roster.h>
#include <Screen.h>
#include <mutex>
#include <vector>

namespace summit {

BRect SmallWindowFrame()
{
    const BRect screen = BScreen().Frame();
    BRect frame(0, 0, std::min(759.0f, screen.Width() - 40), std::min(619.0f, screen.Height() - 80));
    // A little above the middle, each one beside the last.
    static int32 count = 0;
    const float step = 24 * float(atomic_add(&count, 1) % 6);
    frame.OffsetTo(std::floor((screen.Width() - frame.Width()) / 2) + step, std::floor((screen.Height() - frame.Height()) / 3) + step);
    return frame;
}

void BrowserWindow::OpenSmallWindow(const std::string& url)
{
    BMessage request(kNewWindow);
    if (!url.empty()) request.AddString("url", url.c_str());
    request.AddBool("private", fPrivate);
    request.AddBool("tor", fTor);
    request.AddBool("small", true);
    be_app->PostMessage(&request);
}

void BrowserWindow::SmallWindowCommand(const std::string& space)
{
    auto* tab = ActiveTab();
    if (!fSmall) {
        // The start page has nothing to look at: an empty one, to type in.
        const std::string url = tab ? tab->ShownURL() : std::string();
        OpenSmallWindow(url.starts_with("summit:") ? std::string() : url);
        return;
    }
    if (!tab || tab->offTheRecord) return;
    BMessage transfer(kTransferTab);
    transfer.AddMessenger("window", BMessenger(this));
    transfer.AddInt64("id", tab->id);
    transfer.AddBool("private", fPrivate);
    transfer.AddBool("tor", fTor);
    transfer.AddBool("main", true);
    if (!space.empty()) transfer.AddString("space", space.c_str());
    be_app->PostMessage(&transfer);
}

// Open in Main Window, in one of the spaces.
void BrowserWindow::FillSmallWindowSpaces(BMenu* menu)
{
    menu->RemoveItems(0, menu->CountItems(), true);
    for (const auto& entry : fShared->Read([](const Profile& profile) { return OrderedSpaces(profile.spaces, profile.spaceContainers); })) {
        auto* message = new BMessage(kSmallWindow);
        message->AddString("space", entry.id.empty() ? kDefaultSpaceID : entry.id.c_str());
        menu->AddItem(new BMenuItem((SpaceMark(entry.space) + "  " + entry.space.name).c_str(), message));
    }
    menu->SetTargetForItems(this);
}

// An ordinary small window offers them, in its menu and beside its button.
void BrowserWindow::RefreshSmallWindowSpaces()
{
    if (!fOpenInSpaceMenu) return;
    FillSmallWindowSpaces(fOpenInSpaceMenu);
    const bool several = fOpenInSpaceMenu->CountItems() > 1;
    fOpenInSpaceMenu->SetEnabled(several);
    fOpenInMainButton->SetBehavior(several ? BButton::B_POP_UP_BEHAVIOR : BButton::B_BUTTON_BEHAVIOR);
    fOpenInMainButton->SetPopUpMessage(several ? new BMessage(kSmallWindowSpaces) : nullptr);
    fOpenInMainButton->InvalidateLayout();
    fOpenInMainButton->Invalidate();
}

void BrowserWindow::LookAtSmallWindow()
{
    fSmallRunner.reset();
    const int64 now = TabUseNow();
    const int hours = SmallWindowHours(fShared->Read([](const Profile& profile) { return profile.smallWindowHours; }));
    // The time it last had the focus; the one in front is in use.
    if (IsActive() || !fSmallUsed) fSmallUsed = now;
    const auto* tab = ActiveTab();
    if (!hours || IsActive() || !tab || fClosingWindow) return;
    HygieneTab window;
    window.record = MayRecord(*tab);
    window.id = 1;
    window.lastUsed = fSmallUsed;
    window.audible = tab->playingAudio;
    window.capturing = tab->capturingCamera || tab->capturingMicrophone || tab->capturingScreen;
    window.shown = tab->closeQueued || tab->closeRequested || tab->closeApproved;
    if (!SmallWindowsToClose({ window }, now, hours).empty()) {
        // Recently Cleaned takes no private page.
        if (const auto page = ListedPage(*tab); page && !page->url.starts_with("summit:"))
            fShared->Change([&](Profile& profile) {
                std::vector<CleanedTab> pages;
                pages.emplace_back(page->url, page->title, tab->space, tab->container, window.record);
                profile.RecordCleanedTabs(std::move(pages), now);
                return SharedProfile::kClosedSessionsChanged;
            });
        BeginWindowClose();
        return;
    }
    // One that plays is looked at again in an hour.
    const auto due = NextSmallWindowClose({ window }, hours);
    BMessage look(kSmallWindowIdle);
    fSmallRunner = std::make_unique<BMessageRunner>(BMessenger(this), &look,
        bigtime_t(due > now ? CleanUpDelay(due, now) : 3600) * 1000000, 1);
}

bool BrowserWindow::OpenInMainWindow(const std::string& url, bool background, uint32 container)
{
    if (!fSmall) return false;
    BMessage open(kOpenInMainWindow);
    open.AddString("url", url.c_str());
    open.AddBool("private", fPrivate);
    open.AddBool("tor", fTor);
    open.AddBool("background", background);
    open.AddUInt32("container", container);
    be_app->PostMessage(&open);
    return true;
}

// ---- Keep Above Other Windows (#841)

namespace {
std::mutex sKeptAboveLock;
std::vector<BMessenger> sKeptAbove;
}

void KeptAboveWindowsLook()
{
    std::lock_guard lock(sKeptAboveLock);
    std::erase_if(sKeptAbove, [](const BMessenger& window) { return !window.IsValid(); });
    for (auto& window : sKeptAbove) {
        // After the window that comes to the front has come.
        BMessage look(kLookAbove);
        BMessageRunner::StartSending(window, &look, 50000, 1);
    }
}

void BrowserWindow::SetKeptAbove(bool above)
{
    if (!fSmall || above == fKeptAbove) return;
    fKeptAbove = above;
    fKeepAboveButton->SetIcon(above ? Icon::PinFilled : Icon::Pin);
    fKeepAboveButton->SetToolTip(above ? "Don’t keep above other windows" : "Keep above other windows");
    {
        std::lock_guard lock(sKeptAboveLock);
        const BMessenger self(this);
        std::erase(sKeptAbove, self);
        if (above) sKeptAbove.push_back(self);
    }
    if (above) {
        KeptAboveWindowsLook();
        return;
    }
    SetFeel(B_NORMAL_WINDOW_FEEL);
    // The other feel had put it on every workspace.
    SetWorkspaces(B_CURRENT_WORKSPACE);
}

// Above the others, but for what it opens itself: the system's order has a
// window that floats above all in front of an application's alerts, panels and
// lists. So it is an ordinary window while it is in front, or a window of
// Summit's is that shows no pages of its own.
void BrowserWindow::LookAbove()
{
    if (!fKeptAbove) return;
    bool ordinary = IsActive(), found = ordinary;
    for (int32 i = 0; !found; ++i) {
        BWindow* window = be_app->WindowAt(i);
        if (!window) break;
        if (window == this || window->LockWithTimeout(20000) != B_OK) continue;
        if (window->IsActive()) {
            found = true;
            auto* browser = dynamic_cast<BrowserWindow*>(window);
            ordinary = !browser || browser->fExtensionPopup;
            if (ordinary && Feel() != B_NORMAL_WINDOW_FEEL) {
                // That alone leaves it where it is, in front of that window.
                SetFeel(B_NORMAL_WINDOW_FEEL);
                SendBehind(window);
            }
        }
        window->Unlock();
    }
    if (const auto feel = ordinary ? B_NORMAL_WINDOW_FEEL : B_FLOATING_ALL_WINDOW_FEEL; Feel() != feel) SetFeel(feel);
    // One that opens, such as Preferences, does not know yet that it is the
    // active one, or is busy: look again, for five seconds at most.
    app_info active;
    if (found || be_roster->GetActiveAppInfo(&active) != B_OK || active.team != be_app->Team()) fLooksAgain = 0;
    else if (++fLooksAgain < 50) {
        BMessage look(kLookAbove);
        BMessageRunner::StartSending(BMessenger(this), &look, 100000, 1);
    }
}

} // namespace summit
#endif
