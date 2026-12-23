#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Window.h>
#include <Messenger.h>
#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>

class BBitmap;
class BButton;
class BCardView;
class BWebKitContext;
class BWebKitView;
class BCheckBox;
class BFilePanel;
class BGroupView;
class BListView;
class BMenuField;
class BStringView;
class BTextView;
class BTextControl;
namespace summit {
class ExtensionManager final : public BWindow {
public:
    ExtensionManager(BMessenger owner, std::shared_ptr<std::atomic<unsigned>> windows);
    ~ExtensionManager() override;
    bool ShowOptions(BWebKitContext&, const std::string& identifier, const std::string& name, const std::string& url);
    bool QuitRequested() override;
    void MessageReceived(BMessage*) override;
private:
    void CloseOptions();
    void Render();
    void Send(BMessage&);
    void Apply(const BMessage&);
    // Site access and user scripts of the selected extension (#446).
    void RequestSiteAccess(const std::string& changes);
    void ApplySiteAccess(const BMessage&);
    void RenderSiteAccess();
    BMessenger fOwner;
    std::shared_ptr<std::atomic<unsigned>> fWindows;
    std::unique_ptr<BFilePanel> fPanel;
    BCardView* fCards;
    BGroupView* fOptionsCard;
    BWebKitView* fOptionsPage = nullptr;
    BStringView* fOptionsTitle;
    std::string fOptionsIdentifier, fOptionsURL;
    BListView* fList;
    BStringView* fHeading;
    BTextView* fDetails;
    BTextView* fStatus;
    BButton *fAdd, *fToggle, *fRemove, *fInstall, *fCancel, *fOptions;
    // Keyboard Shortcuts…, Check for Updates, and Update (a waiting version
    // that asks for more access).
    BButton *fShortcuts, *fCheckUpdates, *fUpdate;
    BButton* fStoreInstall;
    BTextControl* fStoreURL;
    BCheckBox* fFiles;
    // Of the selected extension: its toolbar button, and private windows.
    BCheckBox* fPinned;
    BCheckBox* fPrivate;
    BCheckBox* fAutoUpdate;
    BGroupView* fApproval;
    // What can be set for an installed extension; not there while another is
    // reviewed, so that the access it asks for has the room.
    BGroupView* fManage;
    BMenuField* fSiteMode;
    BListView* fSites;
    BTextControl* fSiteHost;
    BCheckBox* fSiteOneDay;
    BButton *fSiteAllow, *fSiteRemove;
    BCheckBox* fUserScripts;
    BStringView* fSiteNote;
    // The engine's answer for fSiteFor: requested and granted patterns
    // (with expiry, ms), granted permissions.
    std::string fSiteFor, fSiteError;
    std::vector<std::string> fSiteRequested, fSiteGranted, fSitePermissions;
    std::vector<double> fSiteExpires;
    bool fSiteUserScriptsRequested = false;
    std::string fDraftName, fDraftBody, fStatusText;
    // Icons of the listed extensions, by identifier and package.
    std::map<std::string, std::shared_ptr<BBitmap>> fIcons;
    // An extension to select once the list has it (Manage Extension).
    std::string fSelect;
    uint64 fGeneration = 0;
    bool fBusy = false, fReady = false, fApprovalReady = false, fChecking = false;
};
}
#endif
