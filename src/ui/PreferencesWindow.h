#pragma once
#include "BrowsingPreferences.h"
#include <Messenger.h>
#include <Window.h>
#include <filesystem>
#include <memory>
#include <string>
#include <optional>
#include <tuple>
#include <vector>

class BButton;
class BMessageRunner;
class BPopUpMenu;
class BColumnListView;
class BCardLayout;
class BCheckBox;
class BMenuField;
class BRadioButton;
class BStringView;
class BTextControl;
class BTextView;

namespace summit {
class AutoFillPreferences;
class FingerprintingPreferences;
class ForgettingPreferences;
class LinkPrivacyPreferences;
class TorPreferences;
class NetworkPreferences;
class SharedProfile;
// What the Preferences window starts with.
struct PreferencesState {
    std::string homeURL;
    bool showBookmarksBar = true;
    bool verticalTabs = false;
    std::string interfaceStyle;
    std::string searchEngine;
    size_t historyCount = 0;
    // The profile's WebKit folder, whose Cache folder's size is shown.
    std::filesystem::path webKitDirectory;
    // Certificates the user chose to trust although they failed verification.
    size_t trustedCertificates = 0;
    // Preferences › Developer: the built-in debugging server (McpService.h).
    bool mcpEnabled = false;
    int mcpPort = 7790;
    bool mcpLocalOnly = true;
    // Preferences › General › Updates (UpdateChecker.h).
    bool checkForUpdates = true;
    int64 lastUpdateCheck = 0;
    // Preferences › Browsing (BrowsingPreferences.h).
    std::string autoplay = "block-audio";
    bool spellChecking = true;
    bool savePasswords = true;
    // The dictionary chosen (empty: the system's language) and those installed.
    std::string spellingLanguage;
    std::vector<std::string> dictionaries;
    // Installed web apps: name and start address, by identifier.
    std::vector<std::tuple<std::string, std::string, std::string>> webApps;
    std::string userAgent = "default";
    // Preferences › Browsing › Accessibility and Memory.
    BrowsingAids aids;
    // Preferences › AutoFill (#149) reads and changes the saved addresses.
    std::shared_ptr<SharedProfile> profile;
    // Keep running without windows for push messages (#148).
    bool backgroundNotifications = true;
    bool recentTabOrder = false;
    // Tabs (#632, #633, #645): Profile::TabPreferences.
    bool shareAcrossWindows = false;
    bool newTabsNextToCurrent = false, returnToOpener = false, unreadBadges = true, hoverCards = true, switcherCards = true;
    int closeUnusedHours = 0;
    std::string pinnedClose = "reset", linkPreviewClick = "shift", switchToOpen = "off";
    // Preferences › Developer (#488): the MCP server in private and Tor
    // windows; WebDriver may drive this profile.
    bool mcpPrivateWindows = false;
    bool mcpAskClients = false;
    int32 mcpApprovedClients = 0;
    bool automationAllowed = false;
    // Install extension packages no store signed (#443).
    bool extensionDeveloperMode = false;
};
// Edit › Preferences…. One window for the application; changes apply to every
// browser window as they are made and are saved in the profile.
class PreferencesWindow final : public BWindow {
public:
    PreferencesWindow(BMessenger owner, const PreferencesState& state);
    void MessageReceived(BMessage*) override;
    void DispatchMessage(BMessage*, BHandler*) override;
    bool QuitRequested() override;
private:
    class ShortcutsPreferences* fShortcuts = nullptr;
    void ShowHomeHint();
    void ShowHistoryCount(size_t count);
    void ShowTrustedCertificates(size_t count);
    void ShowLastUpdateCheck(int64 when);
    // Measures the cache on another thread; kCacheMeasured brings the result.
    void MeasureCache();
    struct SiteEntry {
        std::string permission, origin;
        bool allowed = false;
        // When it lapses (#344), seconds since 1970; 0 for never.
        int64 until = 0;
    };
    void ShowSitePermissions(const std::vector<SiteEntry>&);
    void ShowProtocolHandlers(const std::vector<std::pair<std::string, std::string>>&);
    // Preferences › Privacy (#141).
    void ShowCrossSiteCookieSites(const std::vector<std::string>&);
    void AddCrossSiteCookieSite();
    BCheckBox* fPreventTracking = nullptr;
    BTextView* fExtensionControls = nullptr;
    BCheckBox* fHttpsFirst = nullptr;
    BCheckBox* fHttpsOnly = nullptr;
    BPopUpMenu* fHardened = nullptr;
    BCheckBox* fPreloadPages = nullptr;
    BCheckBox* fDeviceAccess = nullptr;
    BPopUpMenu* fWebRTCPolicy = nullptr;
    BCheckBox* fVpnLock = nullptr;
    BCheckBox* fShowPrivacyStats = nullptr;
    // Summit's own connections (#625).
    void ShowOwnConnections(bool enabled, const BMessage& state);
    BCheckBox* fOwnConnectionsEnabled = nullptr;
    std::vector<std::pair<std::string, BCheckBox*>> fOwnConnectionBoxes;
    BView* fOwnPendingRow = nullptr;
    BStringView* fOwnPending = nullptr;
    BButton* fOwnAllow = nullptr;
    BButton* fOwnKeepOff = nullptr;
    BColumnListView* fCookieSites = nullptr;
    BrowsingPreferences* fBrowsing = nullptr;
    AutoFillPreferences* fAutoFill = nullptr;
    FingerprintingPreferences* fFingerprinting = nullptr;
    LinkPrivacyPreferences* fLinkPrivacy = nullptr;
    TorPreferences* fTor = nullptr;
    NetworkPreferences* fNetwork = nullptr;
    ForgettingPreferences* fForgetting = nullptr;
    BTextControl* fCookieSiteInput = nullptr;
    class EntryProblem* fCookieSiteProblem = nullptr;
    BButton* fCookieSiteAdd = nullptr;
    BButton* fCookieSiteRemove = nullptr;
    std::vector<std::string> fCookieSiteEntries;
    void SendMcpPort();
    BCheckBox* fMcpEnabled;
    BCheckBox* fMcpLocalOnly;
    BCheckBox* fMcpPrivateWindows;
    BCheckBox* fMcpAskClients = nullptr;
    BButton* fMcpForgetClients = nullptr;
    BCheckBox* fAutomationAllowed;
    BCheckBox* fExtensionDeveloperMode;
    BTextControl* fMcpPort;
    BStringView* fMcpStatus;
    BStringView* fMcpEndpoint;
    BButton* fMcpCopy;
    BButton* fMcpNewToken;
    std::string fMcpConfiguration;
    std::unique_ptr<BMessageRunner> fMcpRefresh;
    BColumnListView* fProtocols;
    BButton* fProtocolRemove;
    std::vector<std::pair<std::string, std::string>> fProtocolEntries;
    void AddSection(const char* id, BView* content);
    // Sizes the window to show the section without scrolling, as far as the
    // screen allows.
    void FitSection(int32 index);
    // Search in Preferences (#727), SettingsSearch.h.
    class SettingsSearch* fSearch = nullptr;
    // The setting or the command it goes to.
    std::string fRevealing, fRevealingCommand;
    std::unique_ptr<BMessageRunner> fRevealRunner;
    void SearchMessage(BMessage*);
    void ShowSearchEngines();
    BPopUpMenu* fSections;
    BCardLayout* fPages;
    // Each section's settings, by index, and the window around them.
    std::vector<BView*> fSectionContents;
    BSize fSectionChrome;
    BColumnListView* fSites;
    // Preferences › History and Data › Site data: sites and their sizes.
    BColumnListView* fSiteData;
    BStringView* fSiteDataTotal;
    BButton* fSiteDataRemove;
    void RequestSiteData();
    BButton* fSiteAllow;
    BButton* fSiteBlock;
    BButton* fSiteRemove;
    // How long Allow and Block last (#344): 24 hours, a week or always;
    // choosing one changes the selected answer's time.
    BPopUpMenu* fSiteDurations = nullptr;
    int64 SiteDurationUntil() const;
    // The rows of fSites, in order.
    std::vector<SiteEntry> fSiteEntries;
    BMessenger fOwner;
    BStringView* fDefaultInfo;
    BButton* fMakeDefault;
    BTextControl* fHome;
    // What the Home page field last told the browser, until that answers with it.
    std::optional<std::string> fHomeSent;
    std::string fFormsSynced; // SharedProfile::FormsSyncedText()
    std::shared_ptr<SharedProfile> fProfile;
    // Which history Clear history takes, while a container has its own
    // (#1318): "container" in the marked item's message, none for all.
    void ShowHistories();
    std::optional<uint32> HistoryToClear() const;
    BMenuField* fClearWhich = nullptr;
    std::vector<std::pair<std::optional<uint32>, std::string>> fHistories;
    bool fHomeAsked = false;    // Use Current Page, until the text changes
    BStringView* fHint;
    BMenuField* fSearchEngine;
    // #624: !bangs, AI answer bangs, and private windows' engine.
    BCheckBox* fBangs;
    BCheckBox* fBangsAI;
    BMenuField* fPrivateSearchEngine;
    BCheckBox* fRecentTabOrder;
    // Tabs (#632, #633, #645).
    BCheckBox* fShareTabs = nullptr;
    BCheckBox* fTabsNextToCurrent = nullptr;
    BCheckBox* fReturnToOpener = nullptr;
    BCheckBox* fUnreadBadges = nullptr;
    BPopUpMenu* fCloseUnused = nullptr;
    BPopUpMenu* fPinnedClose = nullptr;
    BPopUpMenu* fPreviewClick = nullptr;
    BPopUpMenu* fSwitchToOpen = nullptr;
    BCheckBox* fHoverCards = nullptr;
    BCheckBox* fSwitcherCards = nullptr;
    void SendTabPreferences();
    void ShowTabPreferences(const BMessage&);
    BCheckBox* fBackgroundNotifications;
    BCheckBox* fCheckForUpdates;
    BStringView* fUpdateInfo;
    BCheckBox* fBookmarksBar;
    BCheckBox* fVerticalTabs;
    BCheckBox* fAddressInSidebar = nullptr;
    BMenuField* fSidebarSide = nullptr;
    BCheckBox* fVpnButton = nullptr;
    BCheckBox* fWebsiteColors = nullptr;
    BRadioButton* fHaikuStyle;
    BRadioButton* fSafariStyle;
    BStringView* fHistoryInfo;
    BStringView* fCertificatesInfo;
    BButton* fForgetCertificates;
    BStringView* fCacheInfo;
    BStringView* fDataStatus;
    // What the three Clear buttons take: the last this many seconds, 0 all time.
    BMenuField* fClearRange;
    BCheckBox* fClearUsedBefore; // For a time range (#1007).
    int64 ClearSince() const;
    std::string ClearRangeText() const;
    std::filesystem::path fWebKitDirectory;
};
}
