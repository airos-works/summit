#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Bitmap.h>
#include <Messenger.h>
#include <Window.h>
#include <memory>
#include <string>
#include <vector>

class BListView;
class BScrollView;
class BStringView;
class BTextControl;

namespace summit {
// The panel that lists the tabs of a closed group or of a folder of pinned
// tabs, with a filter (#736); docs/tabs-and-links.md. It belongs to one
// browser window, which decides when it shows (BrowserWindowNesting.cpp).
struct GroupPanelTab {
    int64 id = 0;
    std::string title, url;
    std::shared_ptr<const BBitmap> icon;
    bool unloaded = false;
};

class GroupPanelWindow final : public BWindow {
public:
    explicit GroupPanelWindow(BWindow* owner);
    // The window is locked. from: the frame on the screen of the label or
    // tile it is for; beside: to its right (a sidebar), else below it.
    // focus: with the keyboard in the filter.
    void ShowTabs(const std::string& title, std::vector<GroupPanelTab> tabs, int64 selected, BRect from, bool beside, bool focus, bool left = false);
    void HidePanel();
    void MessageReceived(BMessage*) override;
    void DispatchMessage(BMessage*, BHandler*) override;
    void WindowActivated(bool) override;
    bool QuitRequested() override;
private:
    void Fill();
    void Pick();
    BMessenger fOwner;
    std::vector<GroupPanelTab> fTabs;
    int64 fSelected = 0;
    BStringView* fTitle;
    BTextControl* fFilter;
    BListView* fList;
    BScrollView* fScroll;
};
}
#endif
