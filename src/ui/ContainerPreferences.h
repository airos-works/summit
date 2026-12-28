#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <SupportDefs.h>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

class BButton;
class BCheckBox;
class BColumnListView;
class BMenuField;
class BPopUpMenu;
class BStringView;
class BTextControl;

namespace summit {
class SharedProfile;

// Preferences › Containers (#634, #635): the containers without an extension
// (create, rename, colour, icon, delete), the sites that always open in each
// (website rules), the website data each keeps (with Clear), whether it has a
// history of its own (#1318, SharedProfile), and the container new tabs open in. Changes go to the application as
// kManageContainers; ShowState() takes the list back from kPreferencesState
// ("container" messages: "id", "name", "color", "icon", "rgb", "temporary",
// "site"; "new_tab_container"), and kContainerDataSizes the data sizes.
class ContainerPreferences final : public BGroupView {
public:
    ContainerPreferences(BMessenger owner, std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void MessageReceived(BMessage*) override;
    void ShowState(const BMessage& state);
    // Asks how much data each container keeps now; the list shows it.
    void MeasureData();

private:
    struct Entry {
        uint32 id = 0;
        std::string name, color, icon;
        uint32 rgb = 0;
        bool temporary = false;
        std::vector<std::string> sites;
    };
    const Entry* Selected() const;
    void ShowSelected();
    void ShowList();
    void ShowNewTabs();
    void Send(const char* action, BMessage&& fields);
    void HistorySwitched();
    BMessenger fOwner;
    std::shared_ptr<SharedProfile> fProfile;
    std::vector<Entry> fEntries;
    std::map<uint32, uint64> fSizes;
    bool fSizesKnown = false;
    int64 fNewTabs = 0;
    uint32 fSelected = 0;
    BColumnListView* fList = nullptr;
    // The selected container as the fields show it: what is changed there and
    // not saved yet stays when the list comes again.
    std::tuple<uint32, std::string, std::string, std::string> fShown;
    BTextControl* fName = nullptr;
    BPopUpMenu* fColors = nullptr;
    BPopUpMenu* fIcons = nullptr;
    BButton* fSave = nullptr;
    BButton* fCreate = nullptr;
    BButton* fDelete = nullptr;
    BButton* fClear = nullptr;
    BStringView* fData = nullptr;
    BStringView* fWaiting = nullptr;
    BCheckBox* fHistory = nullptr;
    BStringView* fHistoryHint = nullptr;
    BColumnListView* fSites = nullptr;
    BTextControl* fSite = nullptr;
    BButton* fAddSite = nullptr;
    BButton* fRemoveSite = nullptr;
    BPopUpMenu* fNewTabsMenu = nullptr;
    class EntryProblem* fSiteProblem = nullptr;
};

} // namespace summit
