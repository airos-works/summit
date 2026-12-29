#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <string>
#include <vector>

class BButton;
class BCheckBox;
class BColumnListView;
class BMenuField;
class BStringView;
class BTextControl;

namespace summit {

// Preferences › History and Data › Forgetting (#328): what is cleared when
// Summit quits ("clear_on_quit": "history", "cache", "cookies",
// "downloads"; and "clear_forms_on_quit"), forgetting sites when their tabs close
// ("forget_sites_on_close") and the sites kept signed in, which neither
// removes (kSitePermissionChange "forget-on-close" 0 to keep, -1 default),
// and when private and Tor windows lock ("lock_private_windows", minutes
// without input, 0 never; "lock_private_on_saver") or close
// ("close_private_windows", minutes without input, 0 never; #430).
class ForgettingPreferences : public BGroupView {
public:
    explicit ForgettingPreferences(BMessenger owner);
    void AttachedToWindow() override;
    void MessageReceived(BMessage*) override;
    void ShowState(const BMessage& state);

private:
    void SendQuit();
    void Keep(const std::string& site, bool keep);
    BMessenger fOwner;
    BCheckBox* fHistory = nullptr;
    BCheckBox* fForms = nullptr;
    BStringView* fFormsSynced = nullptr;
    BCheckBox* fCache = nullptr;
    BCheckBox* fCookies = nullptr;
    BCheckBox* fDownloads = nullptr;
    BCheckBox* fOnClose = nullptr;
    BColumnListView* fKept = nullptr;
    BTextControl* fKeepInput = nullptr;
    class EntryProblem* fKeepProblem = nullptr;
    BButton* fKeepAdd = nullptr;
    BButton* fKeepRemove = nullptr;
    BMenuField* fLock = nullptr;
    BCheckBox* fLockOnSaver = nullptr;
    BMenuField* fClose = nullptr;
    std::vector<std::string> fKeptSites;
};

} // namespace summit
