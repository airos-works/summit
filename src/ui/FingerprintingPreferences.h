#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <string>
#include <vector>

class BButton;
class BCheckBox;
class BColumnListView;
class BMessage;
class BTextControl;

namespace summit {

// Preferences › Privacy › Fingerprinting protection (#322, #323): the switch
// and the sites it is off for. Changes go to the application as
// kPreferencesChanged "fingerprinting_protection" and kSitePermissionChange
// "fingerprinting" (0 off for a site, -1 on again); ShowState() takes them
// back from kPreferencesState.
class FingerprintingPreferences : public BGroupView {
public:
    explicit FingerprintingPreferences(BMessenger owner);
    void AttachedToWindow() override;
    void MessageReceived(BMessage*) override;
    void ShowState(const BMessage& state);

private:
    void AddSite();
    BMessenger fOwner;
    BCheckBox* fEnabled = nullptr;
    BCheckBox* fBlendIn = nullptr;
    BColumnListView* fSites = nullptr;
    BTextControl* fSiteInput = nullptr;
    class EntryProblem* fSiteProblem = nullptr;
    BButton* fSiteAdd = nullptr;
    BButton* fSiteRemove = nullptr;
    std::vector<std::string> fSiteEntries;
};

} // namespace summit
