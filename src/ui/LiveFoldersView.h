#pragma once
// Live folders (#737, core/LiveFolders.h) below the vertical tabs: each a
// folder of pull requests, issues or a feed's posts, a click away from a tab. One place asks
// for the lists for every window of the profile.
#include "core/LiveFolders.h"
#include <GroupView.h>
#include <MessageRunner.h>
#include <Messenger.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class BScrollView;
class BWebKitView;

namespace summit {
class SharedProfile;
class LiveFolderList;

// To the window. "action": "open" ("url"), "new", "edit", "remove",
// "refresh", "page" ("folder": its id).
constexpr uint32 kLiveFolderCommand = 'lvfc';

class LiveFoldersView final : public BGroupView {
public:
    // page: a page of the ordinary cookie store, null for none (asked on
    // the window's thread).
    LiveFoldersView(std::shared_ptr<SharedProfile> profile, std::function<BWebKitView*()> page);
    ~LiveFoldersView() override;
    void AttachedToWindow() override;
    void AllAttached() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;
    // The window can show them (vertical tabs, expanded, not private), and
    // the space it is in. The view hides itself without a folder.
    void SetPlace(bool shown, const std::string& space);
    // Also after the window was resized.
    void FitHeight();
    void Command(const std::string& action, const std::string& folder);

private:
    void Refresh();
    void Ask(bool manual = false, const std::string& only = {});
    void ShowFolderMenu(BPoint screen, const std::string& folder);
    friend class LiveFolderList;
    std::shared_ptr<SharedProfile> fProfile;
    std::function<BWebKitView*()> fPage;
    LiveFolderList* fList;
    BScrollView* fScroll;
    std::vector<live::Folder> fFolders;
    std::string fShownKey, fSpace, fNew;
    std::unique_ptr<BMessageRunner> fTick;
    float fHeight = -1;
    bool fPlace = false, fFilling = false;
    bool fFeeds = false; // listens to the feeds
};

// The form for a folder; a new one has no id. space: the window's, for
// "only in this space" (empty: not offered).
void EditLiveFolder(std::shared_ptr<SharedProfile> profile, BRect over, live::Folder folder, const std::string& space);
}
