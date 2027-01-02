// Live folders in the window (#737, LiveFoldersView.h).
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "LiveFoldersView.h"
#include "Messages.h"
#include "SharedProfile.h"

namespace summit {
BWebKitView* BrowserWindow::OrdinaryPage()
{
    if (fPrivate || fTor) return nullptr;
    for (auto& tab : fTabs)
        if (tab.view && !tab.container && !tab.offTheRecord) return tab.view;
    return nullptr;
}

void BrowserWindow::PlaceLiveFolders()
{
    if (!fLiveFolders) return;
    const bool shown = fTabSidebar && !fVerticalTabsCollapsed && !fMobile && !fPrivate && !fTor && fWebApp.empty() && !fPopup;
    fLiveFolders->SetPlace(shown, SpacesOn() ? ActiveSpace().id : std::string());
}

void BrowserWindow::LiveFolderCommand(const BMessage& message)
{
    if (!fLiveFolders || fPrivate || fTor || fPopup || !fWebApp.empty()) return;
    std::string action = message.GetString("action", "new");
    if (message.what == kNewLiveFolder) action = "new";
    if (action == "open") {
        const std::string url = message.GetString("url", "");
        if (const std::string feed = message.GetString("feed", ""); !feed.empty()) {
            fFeedsView = { "feed:" + feed, "" };
            ShowInternalPage(kFeedsPage);
            return;
        }
        if (url.empty() || GoToOpenTab(url, 0)) return;
        const int64 opener = SelectedTabID(), before = fNextID;
        CreateTab(url, true, nullptr, NewTabIndex());
        NoteOpener(before, opener);
        return;
    }
    // Live folders show in the vertical tabs: a new one turns them on. The
    // form comes after that, when the view knows the window's space.
    const bool hidden = !fTabSidebar || fVerticalTabsCollapsed;
    if (action == "new" && hidden && !message.HasBool("shown")) {
        PostMessage(!fTabSidebar ? kToggleVerticalTabs : kCollapseVerticalTabs);
        BMessage again(kNewLiveFolder);
        again.AddBool("shown", true);
        PostMessage(&again);
        return;
    }
    fLiveFolders->Command(action, message.GetString("folder", ""));
}
}
#endif
