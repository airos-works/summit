// Locked spaces (#1377): what belongs to one is in no list of the window, and
// a window that shows one has no tab selected, so that no command finds its
// page. A view with the button to unlock it stands in the page's place. The
// rules are in core/SpaceLock.h.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "PageCover.h"
#include "ProtocolHandlers.h"
#include "SecretVault.h"
#include "SharedProfile.h"
#include "core/SpaceLock.h"
#include <Alert.h>
#include <Button.h>
#include <CardLayout.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <OS.h>
#include <StringView.h>
#include <algorithm>
#include <atomic>
#include <ctime>
#include <mutex>

namespace summit {
namespace {
std::atomic<bool> sAnyShut { false };
// The views of the pages that don't show now, by window.
std::mutex sHiddenViewsLock;
std::map<uint64, std::vector<BMessenger>> sHiddenViews;

class LockedSpaceView final : public BView, public PageCover {
public:
    LockedSpaceView()
        : BView("locked-space", B_WILL_DRAW)
    {
        SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        fTitle = Line("locked-space-title");
        BFont font(be_bold_font);
        font.SetSize(font.Size() * 1.4f);
        fTitle->SetFont(&font);
        auto* text = Line("locked-space-text");
        text->SetText("Unlock it to see its tabs.");
        fUnlock = new BButton("unlock-space", "Unlock…", nullptr);
        fUnlock->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .AddGlue(1).Add(fTitle).Add(text).Add(fUnlock).AddGlue(2)
            .SetInsets(B_USE_WINDOW_SPACING);
        SetExplicitMinSize(BSize(160, 100));
        SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    }
    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        fUnlock->SetTarget(Window());
    }
    void SetSpace(const std::string& id, const std::string& name)
    {
        fTitle->SetText(("“" + name + "” is locked").c_str());
        auto* unlock = new BMessage(kSpaceAction);
        unlock->AddString("space", id.c_str());
        unlock->AddString("action", "unlock");
        fUnlock->SetMessage(unlock);
    }
    void FocusButton() override { fUnlock->MakeFocus(); }

private:
    static BStringView* Line(const char* name)
    {
        auto* view = new BStringView(name, "");
        view->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
        view->SetAlignment(B_ALIGN_CENTER);
        view->SetTruncation(B_TRUNCATE_END);
        view->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
        view->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        return view;
    }
    BStringView* fTitle;
    BButton* fUnlock;
};

// The default space is saved as "home" once it is changed.
std::string SavedSpace(const std::string& id) { return id.empty() ? kDefaultSpaceID : id; }
}

bool AnySpaceShut() { return sAnyShut; }

bool InLockedSpace(const BMessenger& view)
{
    std::lock_guard lock(sHiddenViewsLock);
    return std::any_of(sHiddenViews.begin(), sHiddenViews.end(), [&](const auto& window) {
        return std::find(window.second.begin(), window.second.end(), view) != window.second.end();
    });
}

bool BrowserWindow::SpaceShut(const std::string& space) const
{
    // As spacelock::MayShow, from what the window knows: this is asked in the
    // middle of changes to the profile too.
    return !fShutSpaces.empty() && space != kFavorites
        && (fShutSpaces.contains(SavedSpace(space)) || fShutSpaces.contains(SavedSpace(ResolveSpace(fSpaceList, space).id)));
}

// A private window, a web app and a small window are in no space. A pop-up is
// in that of the page that opened it.
bool BrowserWindow::MayShow(const Tab& tab) const
{
    if (fOwnerSpace) return !SpaceShut(*fOwnerSpace);
    return !SpacesKept() || !SpaceShut(tab.space);
}

bool BrowserWindow::ReadSpaceLocks()
{
    auto locks = fShared->Read([](const Profile& profile) { return profile.spaceLocks; });
    std::set<std::string> shut;
    for (const auto& id : locks.spaces) if (!locks.open.contains(id)) shut.insert(id);
    sAnyShut = !shut.empty();
    if (shut == fShutSpaces && locks.spaces == fLockableSpaces) return false;
    fShutSpaces = std::move(shut);
    fLockableSpaces = std::move(locks.spaces);
    return true;
}

// After any change of the settings.
void BrowserWindow::SpaceLocksChanged()
{
    const auto before = fShutSpaces;
    if (!ReadSpaceLocks()) {
        // The space on show can have been deleted on another device.
        const auto* active = ActiveTab();
        if (fOwnerSpace || !SpacesKept() || (active ? MayShow(*active) : !fSpaceCover || SpaceShut(ActiveSpace().id))) return;
    }
    const bool more = !std::includes(before.begin(), before.end(), fShutSpaces.begin(), fShutSpaces.end());
    if (fOwnerSpace) {
        SetLocked(SpaceShut(*fOwnerSpace));
        return;
    }
    if (!SpacesKept()) return;
    if (more) {
        // What shows or plays a page outside of the strip.
        fTabCycle.Cancel();
        HideTabSwitcher();
        CloseTabCard();
        CloseGroupPanel();
        HideSuggestions();
        if (fMediaPanel.IsValid()) fMediaPanel.SendMessage(B_QUIT_REQUESTED);
        if (const auto* source = fPreviewPage ? FindTabByID(fPreview.source) : nullptr; source && !MayShow(*source))
            FinishLinkPreview(fPreview.page, false, false);
        bool any = false;
        for (auto& tab : fTabs) {
            if (MayShow(tab)) continue;
            any = true;
            if (fFullScreenTab == tab.id) ExitPageFullScreen();
            if (fPictureInPictureTab == tab.id) EndPictureInPicture();
            if (tab.view && tab.deferredURL.empty() && !tab.processExited) tab.view->SendMediaCommand("pause");
            CloseDeveloperTools(tab, false);
        }
        // Undo would bring back tabs that were moved into it.
        if (any) ClearTabChanges();
    }
    if (const auto* active = ActiveTab(); active && !MayShow(*active)) {
        if (SpaceShut(ActiveSpace().id)) {
            fCoveredTab = active->id;
            CoverLockedSpace();
        } else ShowTabOfSpace();
    } else if (!fSelected && !SpaceShut(ActiveSpace().id)) {
        // Unlocked: the tab that was on show, else the one used last.
        const auto* covered = FindTabByID(std::exchange(fCoveredTab, 0));
        if (covered && MayShow(*covered)) SelectTab(covered->id);
        else ShowTabOfSpace();
    } else if (!fSelected) CoverLockedSpace();
    RefreshSpacesMenu();
    UpdateMediaCards();
    RefreshChrome();
}

// In the page's place, with no tab selected.
void BrowserWindow::CoverLockedSpace()
{
    if (const int64 left = std::exchange(fSelected, 0)) {
        if (auto* tab = FindTabByID(left)) {
            UpdateSessionState(*tab);
            if (!fRestoringSession) tab->lastUsed = TabUseNow();
        }
        DropFormQuestion(left);
        fProtocolHandlers->TabLeft(left);
    }
    ++fSelectionGeneration;
    for (auto& tab : fTabs) tab.highlighted = false;
    CloseTabCard();
    fHoveredLink.clear();
    ReplacePageChanged();
    PageToolsLeavePage();
    LeaveSiteSearch();
    HideSuggestions();
    if (!fSpaceCover) fCards->AddView(fSpaceCover = new LockedSpaceView());
    const auto& space = ActiveSpace();
    static_cast<LockedSpaceView*>(fSpaceCover)->SetSpace(SavedSpace(space.id), space.space.name);
    ApplyTiling();
    UpdateTabFreezing();
    PutAwaySheets();
    ClosePasskeyAutofill();
    CloseAutoFill();
    fAddressOfPage.clear();
    fAddress->SetText("");
    fStatus->SetText("");
    fStatus->SetToolTip(static_cast<const char*>(nullptr));
    if (!StripKeepsFocus()) static_cast<LockedSpaceView*>(fSpaceCover)->FocusButton();
    PlaceDockedDeveloperTools();
    ShowResponsiveDesign();
    SyncBrowserWindow();
    RefreshNoticeBar();
    UpdateKeepScreenAwake();
    RefreshChrome();
}

void BrowserWindow::RemoveSpaceCover()
{
    if (auto* cover = std::exchange(fSpaceCover, nullptr)) {
        cover->RemoveSelf();
        delete cover;
    }
}

// For the notifications of their pages.
void BrowserWindow::PublishHiddenViews()
{
    std::vector<BMessenger> hidden;
    if (!fShutSpaces.empty() && !fClosingWindow)
        for (const auto& tab : fTabs) if (tab.view && !MayShow(tab)) hidden.push_back(BMessenger(tab.view));
    std::lock_guard lock(sHiddenViewsLock);
    if (hidden.empty()) sHiddenViews.erase(fKey);
    else sHiddenViews[fKey] = std::move(hidden);
}

// Sent again once the space is unlocked; nothing happens otherwise.
void BrowserWindow::AskForSpace(const std::string& space, const BMessage& then)
{
    if (fAskedSpace == space && fSpaceQuestion.IsValid()) {
        fAfterUnlock.push_back(then);
        fSpaceQuestion.SendMessage(vault::kShowQuestion);
        return;
    }
    const auto& entry = ResolveSpace(fSpaceList, space);
    const bool gone = std::none_of(fSpaceList.begin(), fSpaceList.end(), [&](const SpaceEntry& each) { return SavedSpace(each.id) == space; });
    fSpaceQuestion.SendMessage(B_QUIT_REQUESTED);
    fAskedSpace = space;
    fAfterUnlock = { then };
    BMessage allowed(kSpaceUnlocked);
    allowed.AddInt32("question", ++fSpaceQuestionNumber);
    fSpaceQuestion = vault::AskForUser(BMessenger(this), allowed, gone ? std::string("unlock a deleted space")
        : "unlock the space “" + entry.space.name + "”");
    if (fSpaceQuestion.IsValid()) return;
    fAfterUnlock.clear();
    AskForPrimaryPassword("Summit can’t ask for your password",
        "No primary password is set, so the space can’t be unlocked. Set one in Settings › Passwords first.");
}

void BrowserWindow::AskForPrimaryPassword(const char* title, const char* text)
{
    auto* alert = new BAlert(title, text, "Cancel", "Set primary password…");
    alert->SetShortcut(0, B_ESCAPE);
    alert->Go(new BInvoker(new BMessage(kSetPrimaryPassword), this));
}

void BrowserWindow::SpaceUnlocked(const BMessage& message)
{
    if (message.IsSourceRemote() || message.GetInt32("question", 0) != fSpaceQuestionNumber || fAfterUnlock.empty()) return;
    const auto then = std::exchange(fAfterUnlock, {});
    fShared->Change([&](Profile& profile) -> uint32 {
        spacelock::Unlock(profile, fAskedSpace, std::time(nullptr));
        return SharedProfile::kSettingsChanged;
    });
    // After the change has arrived.
    for (const auto& each : then) if (each.what) PostMessage(const_cast<BMessage*>(&each));
}

void BrowserWindow::LockSpaceNow(const std::string& space)
{
    fShared->Change([&](Profile& profile) -> uint32 {
        return (space.empty() ? spacelock::LockAll(profile) : spacelock::Lock(profile, space)) ? SharedProfile::kSettingsChanged : 0;
    });
}

// "Lock this space…": says what it does and what it doesn't.
void BrowserWindow::AskToLockSpace(const std::string& space)
{
    if (!vault::HasPrimaryPassword()) {
        AskForPrimaryPassword("Set a primary password first",
            "Set a primary password first\n\nA locked space is unlocked with your primary password, or with the fingerprint reader.");
        return;
    }
    const std::string text = "Lock “" + ResolveSpace(fSpaceList, space).space.name + "”?\n\n"
        "Its tabs, pinned tabs and pages show only after your fingerprint or primary password. It locks when you choose so, "
        "after a time without input, with the screen saver and whenever Summit starts.\n\n"
        "This hides the space and encrypts nothing. Its pages stay in the history, unless the space’s container has a history "
        "of its own. Your other devices show its synced tabs and pinned tabs without the lock. Extensions with access to tabs still see them.";
    auto* alert = new BAlert("Lock space", text.c_str(), "Cancel", "Lock");
    alert->SetShortcut(0, B_ESCAPE);
    auto* lock = new BMessage(kSpaceAction);
    lock->AddString("space", space.c_str());
    lock->AddString("action", "add-lock");
    alert->Go(new BInvoker(lock, this));
}

// True when the action was about the lock, or has to wait for the password.
bool BrowserWindow::SpaceLockAction(const BMessage& message, const std::string& space, const std::string& action)
{
    const bool shut = SpaceShut(space);
    if (action == "lock") {
        if (fLockableSpaces.contains(space)) LockSpaceNow(space);
        else AskToLockSpace(space);
        return true;
    }
    if (action == "add-lock") {
        // The dialog's answer. Not in the meantime without a password.
        if (message.GetInt32("which", 0) != 1 || !vault::HasPrimaryPassword()) return true;
        fShared->Change([&](Profile& profile) -> uint32 {
            // The default space becomes a real one when it is changed.
            if (space == kDefaultSpaceID && profile.spaces.empty())
                profile.spaces[kDefaultSpaceID] = Space { kDefaultSpaceName, "", "", 0 };
            return spacelock::AddLock(profile, space) ? SharedProfile::kSettingsChanged : 0;
        });
        return true;
    }
    if (action == "unlock") {
        if (shut) AskForSpace(space, BMessage());
        return true;
    }
    const bool removes = action == "remove-lock";
    if (shut && (removes || action == "delete" || action == "clear" || action == "copy-links")) {
        AskForSpace(space, message);
        return true;
    }
    if (removes)
        fShared->Change([&](Profile& profile) -> uint32 { return spacelock::RemoveLock(profile, space) ? SharedProfile::kSettingsChanged : 0; });
    return removes;
}

void BrowserWindow::AddSpaceLockItems(BMenu* menu, const std::string& space)
{
    const auto action = [&](const char* label, const char* name) {
        auto* message = new BMessage(kSpaceAction);
        message->AddString("space", space.c_str());
        message->AddString("action", name);
        menu->AddItem(new BMenuItem(label, message));
    };
    if (!fLockableSpaces.contains(space)) { action("Lock this space…", "lock"); return; }
    if (SpaceShut(space)) action("Unlock…", "unlock");
    else action("Lock now", "lock");
    action(SpaceShut(space) ? "Turn off the lock…" : "Turn off the lock", "remove-lock");
}

// What another device deleted stays hidden here until its lock is gone.
void BrowserWindow::AddGoneSpaceItems(BMenu* menu)
{
    const auto gone = fShared->Read([](const Profile& profile) { return spacelock::GoneSpaces(profile); });
    for (const auto& id : gone) {
        auto* message = new BMessage(kSpaceAction);
        message->AddString("space", id.c_str());
        message->AddString("action", "remove-lock");
        menu->AddItem(new BMenuItem("Show the tabs of a deleted space…", message));
    }
}
}
#endif
