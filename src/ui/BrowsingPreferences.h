#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

class BCheckBox;
class BColumnListView;
class BFilePanel;
class BMenuField;
class BButton;
class BStringView;
class BTextControl;

namespace summit {
// Preferences › Browsing › Accessibility (#118; the first three are also in
// the View menu) and Memory (#116, #617).
struct BrowsingAids {
    bool caretBrowsing = false, reduceMotion = false, increaseContrast = false;
    int minimumFontSize = 0;
    bool unloadWhenMemoryIsLow = true;
    bool overrideColors = false;
    bool recordDownloadOrigin = true;
    bool shiftContextMenu = true;
    // Energy Saver (#626) and busy-tab warnings (#640).
    std::string energySaver = "battery";
    int unloadUnusedMinutes = 30;
    std::vector<std::string> keepAwakeSites;
    bool busyTabWarnings = true;
    bool freezeHiddenTabs = true;
    // Memory Saver (#735).
    std::string memorySaver = "balanced";
    // Where downloads go (#954); empty: the usual folder.
    std::string downloadFolder;
    bool askDownloadPlace = false;
};

// Preferences › Browsing (#66, #67, #70): media that play by themselves,
// spell checking, and saved passwords (PasswordStore.h) with import and
// export, and Summit's passkeys (#111), which can be removed. Changes go to the application as kPreferencesChanged.
class BrowsingPreferences : public BGroupView {
public:
    // spellingLanguage: the dictionary chosen, empty for the system's
    // language; dictionaries: those installed.
    BrowsingPreferences(BMessenger owner, bool spellChecking, const std::string& spellingLanguage,
        const std::vector<std::string>& dictionaries, bool savePasswords,
        const std::vector<std::tuple<std::string, std::string, std::string>>& webApps, const BrowsingAids& aids);
    ~BrowsingPreferences() override;
    // The application's kPreferencesState: settings changed elsewhere (View menu).
    void ShowState(const BMessage& state);
    void ShowAccounts();
    void AttachedToWindow() override;
    void MessageReceived(BMessage* message) override;
private:
    void Send(const char* name, bool value);
    BMessenger fOwner;
    BCheckBox* fSpelling;
    BMenuField* fSpellingLanguage;
    BStringView* fSpellingInfo;
    BCheckBox* fSavePasswords;
    BColumnListView* fAccounts;
    BButton* fShow;
    BButton* fRemove;
    BColumnListView* fApps;
    BButton* fRemoveApp;
    BCheckBox* fCaretBrowsing;
    BCheckBox* fReduceMotion;
    BCheckBox* fIncreaseContrast;
    BCheckBox* fOverrideColors;
    BCheckBox* fShiftContextMenu;
    BMenuField* fMinimumFontSize;
    BCheckBox* fUnload;
    BMenuField* fEnergySaver;
    BMenuField* fMemorySaver;
    BStringView* fMemorySaverHint;
    BMenuField* fUnloadUnused;
    BTextControl* fKeepAwake;
    class EntryProblem* fKeepAwakeProblem;
    BCheckBox* fBusyTabs;
    BCheckBox* fFreeze;
    BCheckBox* fDownloadOrigin = nullptr;
    void ShowDownloadFolder(const std::string& folder);
    BStringView* fDownloadFolder = nullptr;
    BButton* fUsualFolder = nullptr;
    class EntryProblem* fFolderProblem = nullptr;
    BCheckBox* fAskDownload = nullptr;
    std::string fFolder;
    std::vector<std::string> fAppIDs;
    // The list's passkey rows (PasskeyStore): row, site and credential.
    struct PasskeyRow {
        const void* row;
        std::string site, credential, account;
    };
    std::vector<PasskeyRow> fPasskeyRows;
    std::unique_ptr<BFilePanel> fPanel;
};
}
