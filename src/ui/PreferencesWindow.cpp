#include "PreferencesWindow.h"
#include "FontSize.h"
#include "core/EntryProblems.h"
#include "EntryProblem.h"
#if SUMMIT_MODERN_WEBKIT
#include "BrowsingPreferences.h"
#include "Location.h"
// Preferences › AutoFill (#149).
#include "AutoFillPreferences.h"
#include "LanguagePreferences.h"
// Preferences › Profiles (#157).
#include "LossAlert.h"
#include "Profiles.h"
#include "SyncPreferences.h"
#endif
#include "Messages.h"
#include "McpService.h"
#include "SafeBrowsingService.h"
#include "ContentBlockerPreferences.h"
#include "core/ContentBlockerService.h"
#include "FingerprintingPreferences.h"
#include "ForgettingPreferences.h"
#include "NeverSuggestPreferences.h"
#include "PageWatchPreferences.h"
#include "SpaceLockPreferences.h"
#include "TorPreferences.h"
#include "TorService.h"
#include "LinkPrivacyPreferences.h"
#include "SinceLastVisitPreferencesView.h"
#include "ShortcutsPreferences.h"
#include "ProfileCheckBox.h"
#include "StartupPreferences.h"
#include "SiteDefaultsPreferences.h"
#include "LinkRulesPreferences.h"
#include "NetworkPreferences.h"
#include "ContainerPreferences.h"
#include "Containers.h"
#include "SharedProfile.h"
#include "ForgettingPreferences.h"
#include "LinkPrivacyPreferences.h"
#include "NetworkPreferences.h"
#include "ScrollingPanel.h"
#include "SearchEnginePreferences.h"
#include "SettingsSearch.h"
#include "core/SettingsIndex.h"
#include "core/Address.h"
#include "core/OwnConnections.h"
#include "core/Profile.h"
#include "core/TabHygiene.h"
#include "core/UserAgent.h"
#if SUMMIT_MODERN_WEBKIT
#include <WebKit/WebKitEmbedding.h>
#endif
#include <Alert.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <GroupView.h>
#include <CardLayout.h>
#include <CardView.h>
#include <Button.h>
#include <CheckBox.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <RadioButton.h>
#include <Screen.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <Clipboard.h>
#include <MessageRunner.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <ctime>
#include <cstring>
#include <tuple>
#include <thread>

namespace summit {
namespace {
constexpr uint32 vpnButtonToggled = 'pvpn';
constexpr uint32 hardenedToggled = 'phrd';
constexpr uint32 httpsOnlyToggled = 'phto', preloadPagesToggled = 'pprl', vpnLockToggled = 'pvlk', deviceAccessToggled = 'pdev',
    webrtcPolicyChosen = 'pwrt';
constexpr uint32 homeEdited = 'phed', useStartPage = 'phsp', bookmarksBarToggled = 'pbar', styleChosen = 'psty',
    verticalTabsToggled = 'pvtb',
    websiteColorsToggled = 'pwcl',
    searchChosen = 'psrc', userAgentChosen = 'puac', clearHistory = 'pchi', clearHistoryConfirmed = 'pchc', clearCache = 'pcca',
    clearSiteData = 'pcsd', clearSiteDataConfirmed = 'pcsc', cacheMeasured = 'pcms',
    forgetCertificates = 'pfce', forgetCertificatesConfirmed = 'pfcc', siteSelected = 'psse', siteAllow = 'pssa',
    bangsToggled = 'pbng', bangsAIToggled = 'pbai', privateSearchChosen = 'ppsx',
    tabPreferenceChanged = 'ptab', recentTabOrderToggled = 'prto', backgroundNotificationsToggled = 'prbn', mcpToggled = 'pmcp', mcpLocalToggled = 'pmcl', mcpPrivateToggled = 'pmcv', mcpAskToggled = 'pmca', mcpForgetClients = 'pmcf', automationToggled = 'paut', extensionDeveloperToggled = 'pexd', mcpPortEdited = 'pmpe',
    mcpCopy = 'pmcc', mcpNewToken = 'pmnt', mcpNewTokenConfirmed = 'pmnc', checkForUpdatesToggled = 'pupd',
    siteBlock = 'pssb', siteRemove = 'pssr', siteDurationChosen = 'pssd', protocolSelected = 'ppse', protocolRemove = 'pprm',
    preventTrackingToggled = 'pptr', httpsFirstToggled = 'phtf', cookieSiteSelected = 'pcss', cookieSiteAdd = 'pcsa', cookieSiteRemove = 'pcsr',
    cookieSiteEdited = 'pcse', privacyStatsToggled = 'ppst';
// Summit's own connections (#625): the master switch, one connection's switch
// ("id"), and the consent's Allow or Keep Off ("allow").
constexpr uint32 ownConnectionsToggled = 'pocm', ownConnectionToggled = 'poc1', ownConnectionsAnswered = 'poca';
enum SiteColumn { kSiteColumn, kPermissionColumn, kSettingColumn };

std::string SizeLabel(uintmax_t bytes)
{
    char text[32];
    if (bytes < 1024) std::snprintf(text, sizeof(text), "%ju bytes", bytes);
    else if (bytes < 1024 * 1024) std::snprintf(text, sizeof(text), "%.0f KiB", bytes / 1024.0);
    else if (bytes < 1024ull * 1024 * 1024) std::snprintf(text, sizeof(text), "%.1f MiB", bytes / 1048576.0);
    else std::snprintf(text, sizeof(text), "%.2f GiB", bytes / 1073741824.0);
    return text;
}

BStringView* SectionTitle(const char* name, const char* text)
{
    auto* title = new BStringView(name, text);
    title->SetFont(be_bold_font);
    return title;
}
}

PreferencesWindow::PreferencesWindow(BMessenger owner, const PreferencesState& state)
    : BWindow(BRect(180, 150, 940, 730), "Settings — Summit", B_TITLED_WINDOW,
        B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fOwner(owner)
    , fWebKitDirectory(state.webKitDirectory)
{
    fDefaultInfo = new BStringView("default-browser-info", "Default browser: checking…");
    fMakeDefault = new BButton("make-default-browser", "Make Summit the default browser", new BMessage(kMakeDefaultBrowser));
    fMakeDefault->SetEnabled(false);
    fHome = new BTextControl("home-url", "Home page:", state.homeURL.c_str(), nullptr);
    fHome->SetModificationMessage(new BMessage(homeEdited));
    fHome->SetExplicitMinSize(BSize(Scaled(380), B_SIZE_UNSET));
    fHint = new BStringView("home-hint", "");
    fHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    auto* engines = new BPopUpMenu("search-engines");
    for (const auto& engine : SearchEngines()) {
        auto* message = new BMessage(searchChosen);
        message->AddString("search_engine", engine.id.c_str());
        auto* item = new BMenuItem(engine.name.c_str(), message);
        item->SetMarked(CurrentSearchEngine().id == engine.id);
        engines->AddItem(item);
    }
    fSearchEngine = new BMenuField("search-engine", "Search engine:", engines);
    auto* searchHint = new BStringView("search-hint", "Used for text typed in the address field that is not an address.");
    searchHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    // Private windows' own engine (#624): built-in engines only.
    auto* privateEngines = new BPopUpMenu("private-search-engines");
    auto addPrivateEngine = [&](const char* label, const std::string& id) {
        auto* message = new BMessage(privateSearchChosen);
        message->AddString("private_search_engine", id.c_str());
        privateEngines->AddItem(new BMenuItem(label, message));
    };
    addPrivateEngine("Same as above", "");
    for (const auto& engine : SearchEngines())
        if (!engine.id.starts_with("extension:")) addPrivateEngine(engine.name.c_str(), engine.id);
    privateEngines->ItemAt(0)->SetMarked(true);
    fPrivateSearchEngine = new BMenuField("private-search-engine", "Private windows:", privateEngines);
    // !bangs (#624): "!w summit" goes straight to Wikipedia.
    fBangs = new BCheckBox("bangs", "Go straight to sites with !bangs, such as !w or !gh", new BMessage(bangsToggled));
    fBangs->SetValue(B_CONTROL_ON);
    fBangsAI = new BCheckBox("bangs-ai", "Include AI answer services, such as !chatgpt", new BMessage(bangsAIToggled));
    fBangsAI->SetValue(B_CONTROL_ON);
    auto* bangsHint = new BStringView("bangs-hint", "Kagi's list of bangs comes with Summit: no search engine sees them.");
    bangsHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fRecentTabOrder = new BCheckBox("recent-tabs", "Cycle through recently used tabs with Ctrl+Tab",
        new BMessage(recentTabOrderToggled));
    fRecentTabOrder->SetValue(state.recentTabOrder ? B_CONTROL_ON : B_CONTROL_OFF);
    // Tabs (#632, #633, #645).
    fShareTabs = new BCheckBox("tabs-shared", "Show the same tabs in every window", new BMessage(tabPreferenceChanged));
    fShareTabs->SetValue(state.shareAcrossWindows ? B_CONTROL_ON : B_CONTROL_OFF);
    fReturnToOpener = new BCheckBox("tabs-opener", "Closing a tab goes back to the tab that opened it",
        new BMessage(tabPreferenceChanged));
    fReturnToOpener->SetValue(state.returnToOpener ? B_CONTROL_ON : B_CONTROL_OFF);
    fUnreadBadges = new BCheckBox("tabs-unread", "Show unread counts from pinned tabs' titles", new BMessage(tabPreferenceChanged));
    fUnreadBadges->SetValue(state.unreadBadges ? B_CONTROL_ON : B_CONTROL_OFF);
    auto choices = [](const char* name, std::initializer_list<std::pair<const char*, const char*>> items, const std::string& current) {
        auto* menu = new BPopUpMenu(name);
        for (const auto& [label, value] : items) {
            auto* message = new BMessage(tabPreferenceChanged);
            message->AddString("value", value);
            auto* item = new BMenuItem(label, message);
            item->SetMarked(current == value);
            menu->AddItem(item);
        }
        if (!menu->FindMarked()) menu->ItemAt(0)->SetMarked(true);
        return menu;
    };
    fCloseUnused = choices("close-unused", {{"Never", "0"}, {"8 hours", "8"}, {"12 hours", "12"}, {"1 day", "24"}, {"7 days", "168"}, {"30 days", "720"}},
        std::to_string(state.closeUnusedHours));
    fPinnedClose = choices("pinned-close", {{"Unloads it and goes back to its page", "reset"}, {"Unloads it", "unload"},
        {"Closes it", "close"}}, state.pinnedClose);
    fPreviewClick = choices("preview-click", {{"Shift-click", "shift"}, {"Option-click", "alt"}, {"Off", "off"}}, state.linkPreviewClick);
    // Cards of tabs (#713, #714).
    fSwitcherCards = new BCheckBox("tab-switcher", "Show cards of the tabs while Ctrl+Tab is held", new BMessage(tabPreferenceChanged));
    fSwitcherCards->SetValue(state.switcherCards ? B_CONTROL_ON : B_CONTROL_OFF);
    fHoverCards = new BCheckBox("tab-cards", "Show a card with the page when pointing at a tab", new BMessage(tabPreferenceChanged));
    fHoverCards->SetValue(state.hoverCards ? B_CONTROL_ON : B_CONTROL_OFF);
    // Switch to the open tab (#731).
    fSwitchToOpen = choices("switch-open", {{"Open it in a new tab", "off"}, {"Switch to its tab in this window", "window"},
        {"Switch to its tab in any window", "all"}}, state.switchToOpen);
    auto* switchToOpenField = new BMenuField("switch-open-field", "A link to a page that is open:", fSwitchToOpen);
    auto* closeUnusedField = new BMenuField("close-unused-field", "Close tabs not used for:", fCloseUnused);
    auto* pinnedCloseField = new BMenuField("pinned-close-field", "Closing a pinned tab:", fPinnedClose);
    auto* previewClickField = new BMenuField("preview-click-field", "Preview a link with:", fPreviewClick);
    auto* tabsHint = new BStringView("tabs-hint", "Pinned, grouped, tiled and playing tabs stay. History › Recently cleaned "
        "has the tabs closed.");
    tabsHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    // Push messages (#148) arrive only while Summit runs.
    fBackgroundNotifications = new BCheckBox("background-notifications",
        "Keep running after the last window closes, for notifications from sites", new BMessage(backgroundNotificationsToggled));
    fBackgroundNotifications->SetValue(state.backgroundNotifications ? B_CONTROL_ON : B_CONTROL_OFF);
    auto* backgroundHint = new BStringView("background-hint", "Only while a site may show notifications. Summit stays in "
        "the Deskbar; starting it opens its windows again, and File › Quit quits.");
    backgroundHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fCheckForUpdates = new BCheckBox("check-for-updates", "Check for a new build of Summit once a day",
        new BMessage(checkForUpdatesToggled));
    fCheckForUpdates->SetValue(state.checkForUpdates ? B_CONTROL_ON : B_CONTROL_OFF);
    auto* updatesHint = new BStringView("updates-hint", "Summit asks GitHub for its latest release and says when there "
        "is a newer one; nothing is installed without asking.");
    updatesHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fUpdateInfo = new BStringView("updates-info", "");
    fUpdateInfo->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    ShowLastUpdateCheck(state.lastUpdateCheck);
    fVerticalTabs = new BCheckBox("vertical-tabs", "Show vertical tabs in a sidebar", new BMessage(verticalTabsToggled));
    fVerticalTabs->SetValue(state.verticalTabs ? B_CONTROL_ON : B_CONTROL_OFF);
    fBookmarksBar = new BCheckBox("show-bookmarks-bar", "Show the bookmarks bar under the toolbar",
        new BMessage(bookmarksBarToggled));
    fBookmarksBar->SetValue(state.showBookmarksBar ? B_CONTROL_ON : B_CONTROL_OFF);
#if SUMMIT_MODERN_WEBKIT
    // The toolbar's VPN button (#333); its menu's Hide VPN Button clears it.
    fVpnButton = new BCheckBox("show-vpn-button", "Show the VPN button in the toolbar (Proton VPN)",
        new BMessage(vpnButtonToggled));
    fVpnButton->SetValue(B_CONTROL_ON);
    // The network lock (#419).
    fVpnLock = new BCheckBox("vpn-network-lock", "Stop loading pages when Proton VPN disconnects",
        new BMessage(vpnLockToggled));
#endif
    auto styleMessage = [](const char* style) {
        auto* message = new BMessage(styleChosen);
        message->AddString("interface_style", style);
        return message;
    };
    // Website colours (#643): off by default, keeping the Haiku look.
    fWebsiteColors = new BCheckBox("website-colors", "Use website colors for the toolbar and the selected tab",
        new BMessage(websiteColorsToggled));
    fHaikuStyle = new BRadioButton("style-haiku", "Haiku: buttons and tabs like other Haiku applications", styleMessage("haiku"));
    fSafariStyle = new BRadioButton("style-safari", "Safari-like: a flat toolbar with the tabs underneath", styleMessage("safari"));
    (state.interfaceStyle == "safari" ? fSafariStyle : fHaikuStyle)->SetValue(B_CONTROL_ON);
    fHistoryInfo = new BStringView("history-info", "");
    fCacheInfo = new BStringView("cache-info", "Cache: measuring…");
    auto* dataInfo = new BStringView("site-data-info", "Cookies and site data");
    auto* dataHint = new BStringView("site-data-hint", "Clearing them signs you out of websites. Extensions keep their own data.");
    dataHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fDataStatus = new BStringView("data-status", "");
    fDataStatus->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    auto* ranges = new BPopUpMenu("clear-range");
    for (const auto& [seconds, label] : std::initializer_list<std::pair<int64, const char*>> {
            {3600, "The last hour"}, {86400, "The last 24 hours"}, {7 * 86400, "The last 7 days"},
            {28 * 86400, "The last 4 weeks"}, {0, "All time"}}) {
        auto* message = new BMessage('pcrg');
        message->AddInt64("seconds", seconds);
        auto* item = new BMenuItem(label, message);
        item->SetMarked(seconds == 0);
        ranges->AddItem(item);
    }
    fClearRange = new BMenuField("clear-range", "Clear what was saved in:", ranges);
    fClearUsedBefore = new BCheckBox("clear-used-before", "Also for sites you already used before", nullptr);
    fClearUsedBefore->SetEnabled(false);
    fProfile = state.profile;
    fClearWhich = new BMenuField("clear-which", "History to clear:", new BPopUpMenu("clear-which"));
    fSiteData = new BColumnListView("site-data", B_NAVIGABLE, B_FANCY_BORDER, true);
    fSiteData->AddColumn(new BStringColumn("Site", Scaled(300), Scaled(80), Scaled(600), B_TRUNCATE_MIDDLE), 0);
    fSiteData->AddColumn(new BSizeColumn("Size", Scaled(100), Scaled(60), Scaled(200)), 1);
    fSiteData->SetSelectionMode(B_MULTIPLE_SELECTION_LIST);
    fSiteData->SetSelectionMessage(new BMessage('psdl'));
    fSiteData->SetSortColumn(fSiteData->ColumnAt(1), false, false);
    fSiteData->SetExplicitMinSize(ScaledListSize(420, 120));
    fSiteDataTotal = new BStringView("site-data-total", "Site data: measuring…");
    fSiteDataRemove = new BButton("site-data-remove", "Remove", new BMessage('psdr'));
    fSiteDataRemove->SetEnabled(false);
    ShowHistoryCount(state.historyCount);
    fCertificatesInfo = new BStringView("certificates-info", "");
    // The three buttons share one width, so they line up in their column.
    auto clearButton = [](const char* name, const char* label, uint32 what) {
        auto* button = new BButton(name, label, new BMessage(what));
        button->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        return button;
    };
    // Site Permissions: what sites asked for and were answered.
    fSites = new BColumnListView("site-permissions", B_NAVIGABLE, B_FANCY_BORDER, true);
    fSites->AddColumn(new BStringColumn("Site", Scaled(240), Scaled(80), Scaled(600), B_TRUNCATE_MIDDLE), kSiteColumn);
    fSites->AddColumn(new BStringColumn("Permission", Scaled(120), Scaled(60), Scaled(300), B_TRUNCATE_END), kPermissionColumn);
    fSites->AddColumn(new BStringColumn("Setting", Scaled(200), Scaled(50), Scaled(300), B_TRUNCATE_END), kSettingColumn);
    fSites->SetSelectionMessage(new BMessage(siteSelected));
    fSites->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    // Rows stay in fSiteEntries' order, which the buttons rely on.
    fSites->SetSortingEnabled(false);
    fSites->SetExplicitMinSize(ScaledListSize(470, 170));
    fSiteAllow = new BButton("site-allow", "Allow", new BMessage(siteAllow));
    fSiteBlock = new BButton("site-block", "Block", new BMessage(siteBlock));
    fSiteRemove = new BButton("site-remove", "Remove", new BMessage(siteRemove));
    fSiteDurations = new BPopUpMenu("site-duration");
    for (const char* label : {"For 24 hours", "For a week", "Always"})
        fSiteDurations->AddItem(new BMenuItem(label, new BMessage(siteDurationChosen)));
    fSiteDurations->ItemAt(2)->SetMarked(true);
    auto* siteDuration = new BMenuField("site-duration", nullptr, fSiteDurations);
    auto* sitesIntro = new BStringView("sites-intro", "Sites you have allowed or blocked. Other sites ask first.");
    auto* sitesRemoveHint = new BStringView("sites-remove-hint", "A removed site asks again the next time it wants to.");
    sitesRemoveHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    // Web Push (#148): a site allowed to notify may subscribe to push
    // messages, which Mozilla's push service relays.
    auto* pushHint = new BStringView("push-hint", "Sites allowed to show notifications can send them while their pages "
        "are closed, through Mozilla's push service. Blocking or removing a site stops them.");
    pushHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    auto* locationHint = new BStringView("location-hint", HasSystemLocationService()
        ? "Your location comes from the system's location service: the place set in its settings, or one found from "
          "the Wi-Fi networks nearby and your network address."
        : "Your location comes from BeaconDB (beacondb.net), from the Wi-Fi networks nearby and your network address.");
    locationHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    ShowSitePermissions({ });

#if SUMMIT_MODERN_WEBKIT
    // How Reader shows articles (#1366).
    auto readerLook = [&](const char* name, const char* label, const std::vector<ProfileMenuField::Choice>& choices, std::string ReaderLook::*part) {
        return new ProfileMenuField(name, label, choices, state.profile, [part](const Profile& profile) { return profile.readerLook.*part; },
            [part](Profile& profile, const std::string& value) { profile.readerLook.*part = value; });
    };
#endif
    auto* general = new BGroupView("General", B_VERTICAL, 10);
    BLayoutBuilder::Group<>(general)
        .SetInsets(18)
        .Add(SectionTitle("general-title", "General"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fDefaultInfo)
                .AddGlue()
                .Add(fMakeDefault)
            .End()
            .AddStrut(4)
            .Add(fHome)
            .AddGroup(B_HORIZONTAL, 8)
                .AddGlue()
                .Add(new BButton("use-current", "Use current page", new BMessage(kPreferencesUseCurrentPage)))
                .Add(new BButton("use-start", "Use start page", new BMessage(useStartPage)))
            .End()
            .Add(fHint)
            .AddStrut(4)
            .AddGroup(B_HORIZONTAL, 0)
                .Add(fSearchEngine)
                .AddGlue()
            .End()
            .Add(searchHint)
            .AddGroup(B_HORIZONTAL, 0)
                .Add(fPrivateSearchEngine)
                .AddGlue()
            .End()
            .Add(fBangs)
            .AddGroup(B_VERTICAL, 0).SetInsets(20, 0, 0, 0)
                .Add(fBangsAI)
            .End()
            .Add(bangsHint)
#if SUMMIT_MODERN_WEBKIT
            .Add(new ProfileCheckBox("selection-search", "Show a Search button at selected text", state.profile,
                [](const Profile& profile) { return profile.selectionSearchButton; },
                [](Profile& profile, bool on) { profile.selectionSearchButton = on; }))
            .Add(new SearchEnginePreferences(state.profile))
#endif
            .AddStrut(4)
            .Add(fBackgroundNotifications)
            .Add(backgroundHint)
        .End()
        .AddStrut(6)
        .Add(SectionTitle("startup-title", "Starting and closing"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(new StartupPreferences(state.profile))
        .End()
        .AddStrut(6)
        .Add(SectionTitle("bookmarks-title", "Bookmarks"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fBookmarksBar)
        .End()
        .AddStrut(6)
        .Add(SectionTitle("tabs-title", "Tabs"))
        .AddGroup(B_VERTICAL, 4).SetInsets(12, 0, 0, 0)
            .Add(fRecentTabOrder)
            .Add(fHoverCards)
            .Add(fSwitcherCards)
            .Add(fShareTabs)
            .Add(fReturnToOpener)
#if SUMMIT_MODERN_WEBKIT
            .Add(new ProfileCheckBox("auto-picture", "Move playing videos to picture in picture when leaving their tab", state.profile,
                [](const Profile& profile) { return profile.autoPictureInPicture.enabled; },
                [](Profile& profile, bool on) { profile.autoPictureInPicture.enabled = on; }))
            .Add(new ProfileCheckBox("pop-ups-tabs", "Open pop-up windows as tabs", state.profile,
                [](const Profile& profile) { return profile.PopUpsAsTabs(false); },
                [](Profile& profile, bool on) { profile.popUps = on ? "tabs" : "windows"; }))
            .Add(new ProfileCheckBox("small-windows-above", "Keep small windows above other windows", state.profile,
                [](const Profile& profile) { return profile.smallWindowsAbove; },
                [](Profile& profile, bool on) { profile.smallWindowsAbove = on; }))
#endif
            .Add(new ProfileCheckBox("new-tabs-in-group", "Open new tabs in the group of the current tab", state.profile,
                [](const Profile& profile) { return profile.tabPreferences.newTabsInGroup; },
                [](Profile& profile, bool on) { profile.tabPreferences.newTabsInGroup = on; }))
            .AddGroup(B_HORIZONTAL, 0)
                .Add(new ProfileMenuField("new-tab-place", "Where new tabs open:", {{"At the end", "end"}, {"Next to the current tab", "next"}, {"At the top, below the pins", "top"}},
                    state.profile,
                    [](const Profile& profile) -> std::string {
                        using Place = Profile::TabPreferences::Place;
                        const auto place = profile.tabPreferences.NewTabPlace();
                        return place == Place::Next ? "next" : place == Place::Top ? "top" : "end";
                    },
                    [](Profile& profile, const std::string& place) {
                        using Place = Profile::TabPreferences::Place;
                        profile.tabPreferences.SetNewTabPlace(place == "next" ? Place::Next : place == "top" ? Place::Top : Place::End);
                    }))
                .AddGlue()
            .End()
            .AddGroup(B_HORIZONTAL, 0)
                .Add(switchToOpenField)
                .AddGlue()
            .End()
            .AddGroup(B_HORIZONTAL, 0)
                .Add(closeUnusedField)
                .AddGlue()
            .End()
            .Add(tabsHint)
            .AddGroup(B_HORIZONTAL, 0)
                .Add(new ProfileMenuField("small-window-hours", "Close small windows not used for:", {{"Never", "0"}, {"6 hours", "6"}, {"12 hours", "12"}, {"1 day", "24"}},
                    state.profile,
                    [](const Profile& profile) { return std::to_string(SmallWindowHours(profile.smallWindowHours)); },
                    [](Profile& profile, const std::string& hours) { profile.smallWindowHours = atoi(hours.c_str()); }))
                .AddGlue()
            .End()
            .AddGroup(B_HORIZONTAL, 0)
                .Add(pinnedCloseField)
                .AddGlue()
            .End()
            .Add(fUnreadBadges)
            .AddGroup(B_HORIZONTAL, 0)
                .Add(previewClickField)
                .AddGlue()
            .End()
        .End()
        .AddStrut(6)
        .Add(SectionTitle("page-watches-title", "Pages you hear about when they change"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(new PageWatchPreferences(state.profile))
        .End()
        .AddStrut(6)
        .Add(SectionTitle("appearance-title", "Appearance"))
        .AddGroup(B_VERTICAL, 4).SetInsets(12, 0, 0, 0)
            .Add(fHaikuStyle)
            .Add(fSafariStyle)
            .Add(fVerticalTabs)
#if SUMMIT_MODERN_WEBKIT
            .AddGroup(B_HORIZONTAL, 0).SetInsets(B_USE_BIG_INSETS, 0, 0, 0)
                .Add(fSidebarSide = new ProfileMenuField("sidebar-side", "Side of the sidebar:", {{"Left", "left"}, {"Right", "right"}}, state.profile,
                    [](const Profile& profile) { return profile.sidebarSide; },
                    [](Profile& profile, const std::string& side) { profile.sidebarSide = side; }))
                .AddGlue()
            .End()
            .AddGroup(B_HORIZONTAL, 0).SetInsets(B_USE_BIG_INSETS, 0, 0, 0)
                .Add(fAddressInSidebar = new ProfileCheckBox("address-in-sidebar", "Show the address field in the sidebar", state.profile,
                    [](const Profile& profile) { return profile.addressInSidebar; },
                    [](Profile& profile, bool on) { profile.addressInSidebar = on; }))
                .AddGlue()
            .End()
#endif
            .Add(fWebsiteColors)
#if SUMMIT_MODERN_WEBKIT
            .Add(new ProfileCheckBox("dark-pages", "Show light pages dark in the dark appearance", state.profile,
                [](const Profile& profile) { return profile.darkPages.enabled; },
                [](Profile& profile, bool on) { profile.darkPages.enabled = on; }))
            .Add(new ProfileCheckBox("scroll-toolbar", "Hide the toolbar while scrolling down", state.profile,
                [](const Profile& profile) { return profile.hideToolbarWhileScrolling; },
                [](Profile& profile, bool on) { profile.hideToolbarWhileScrolling = on; }))
            .AddStrut(2)
            .Add(new BStringView("reader-look", "Reader appearance:"))
            .AddGroup(B_HORIZONTAL, 0).AddGrid(B_USE_SMALL_SPACING, B_USE_SMALL_SPACING).SetInsets(B_USE_BIG_INSETS, 0, 0, 0)
                .AddMenuField(readerLook("reader-theme", "Colors:", {{"Same as system", "auto"}, {"Light", "light"}, {"Sepia", "sepia"}, {"Gray", "gray"}, {"Dark", "dark"}}, &ReaderLook::theme), 0, 0)
                .AddMenuField(readerLook("reader-font", "Font:", {{"Serif", "serif"}, {"Sans serif", "sans"}, {"System font", "system"}}, &ReaderLook::font), 0, 1)
                .AddMenuField(new ProfileMenuField("reader-size", "Text size:", {{"70 %", "70"}, {"80 %", "80"}, {"90 %", "90"}, {"100 %", "100"},
                        {"110 %", "110"}, {"125 %", "125"}, {"150 %", "150"}, {"175 %", "175"}, {"200 %", "200"}, {"250 %", "250"}}, state.profile,
                    [](const Profile& profile) { return std::to_string(profile.readerLook.size); },
                    [](Profile& profile, const std::string& size) { profile.readerLook.size = atoi(size.c_str()); }), 0, 2)
                .AddMenuField(readerLook("reader-width", "Lines:", {{"Narrow", "narrow"}, {"Normal", "normal"}, {"Wide", "wide"}}, &ReaderLook::width), 0, 3)
            .End().AddGlue().End()
            .AddStrut(2)
            .Add(fVpnButton)
            .Add(fVpnLock)
#endif
        .End()
        .AddStrut(6)
        .Add(SectionTitle("updates-title", "Updates"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fCheckForUpdates)
                .AddGlue()
                .Add(new BButton("check-updates-now", "Check now", new BMessage(kCheckForUpdates)))
            .End()
            .Add(updatesHint)
            .Add(fUpdateInfo)
        .End()
        .AddGlue();
#if SUMMIT_MODERN_WEBKIT
    // It has a place there only with vertical tabs.
    fAddressInSidebar->SetEnabled(state.verticalTabs);
    fSidebarSide->SetEnabled(state.verticalTabs);
#endif
    auto* data = new BGroupView("History and data", B_VERTICAL, 10);
    BLayoutBuilder::Group<>(data)
        .SetInsets(18)
        .Add(SectionTitle("data-title", "History and data"))
        .AddGroup(B_HORIZONTAL, 0).SetInsets(12, 0, 0, 0).Add(fClearRange).AddGlue().End()
        .AddGroup(B_HORIZONTAL, 0).SetInsets(12, 0, 0, 0).Add(fClearUsedBefore).AddGlue().End()
        .AddGrid(10, 6).SetInsets(12, 0, 0, 0)
            .Add(fHistoryInfo, 0, 0)
            .Add(clearButton("clear-history", "Clear history…", clearHistory), 1, 0)
            .Add(fClearWhich, 0, 1, 2, 1)
            .Add(fCacheInfo, 0, 2)
            .Add(clearButton("clear-cache", "Clear cache", clearCache), 1, 2)
            .Add(dataInfo, 0, 3)
            .Add(clearButton("clear-site-data", "Clear cookies and site data…", clearSiteData), 1, 3)
            .Add(dataHint, 0, 4, 2, 1)
            .Add(fCertificatesInfo, 0, 5)
            .Add(fForgetCertificates = clearButton("forget-certificates", "Forget trusted certificates…",
                forgetCertificates), 1, 5)
            .Add(fDataStatus, 0, 6, 2, 1)
        .End()
        .AddStrut(6)
        // Forgetting sites (#328).
        .Add(SectionTitle("forgetting-title", "Forgetting"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fForgetting = new ForgettingPreferences(fOwner))
        .End()
        .AddStrut(6)
        .Add(SectionTitle("site-data-title", "Site data"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fSiteData)
            .AddGroup(B_HORIZONTAL, 8).Add(fSiteDataTotal).AddGlue().Add(fSiteDataRemove).End()
        .End()
        .AddGlue();
    auto* sites = new BGroupView("Site permissions", B_VERTICAL, 8);
    BLayoutBuilder::Group<>(sites)
        .SetInsets(18)
        .Add(SectionTitle("site-defaults-title", "For all sites"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(new SiteDefaultsPreferences(fOwner, state.profile))
        .End()
        .AddStrut(6)
        .Add(SectionTitle("sites-title", "Site permissions"))
        .Add(sitesIntro)
        .Add(fSites)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(sitesRemoveHint)
            .AddGlue()
            .Add(siteDuration)
            .Add(fSiteAllow)
            .Add(fSiteBlock)
            .Add(fSiteRemove)
        .End()
        .Add(pushHint)
        .Add(locationHint);
    fProtocols = new BColumnListView("link-handlers", B_NAVIGABLE, B_FANCY_BORDER, true);
    fProtocols->AddColumn(new BStringColumn("Link scheme", Scaled(120), Scaled(80), Scaled(200), B_TRUNCATE_END), 0);
    fProtocols->AddColumn(new BStringColumn("Opens with", Scaled(350), Scaled(100), Scaled(800), B_TRUNCATE_MIDDLE), 1);
    fProtocols->SetSelectionMessage(new BMessage(protocolSelected));
    fProtocols->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fProtocols->SetSortingEnabled(false);
    fProtocols->SetExplicitMinSize(ScaledListSize(470, 170));
    fProtocolRemove = new BButton("link-handler-remove", "Remove", new BMessage(protocolRemove));
    ShowProtocolHandlers({});
    auto* protocols = new BGroupView("Link handlers", B_VERTICAL, 8);
    BLayoutBuilder::Group<>(protocols).SetInsets(18)
        .Add(new LinkRulesPreferences(state.profile))
        .Add(SectionTitle("link-handlers-title", "Link handlers"))
        .Add(new BStringView("link-handlers-intro", "Applications and websites chosen to open links."))
        .Add(fProtocols)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(new BStringView("link-handlers-hint", "Remove a choice to be asked again."))
            .AddGlue().Add(fProtocolRemove)
        .End();
    // Developer: Summit's own debugging server.
    fMcpEnabled = new BCheckBox("mcp-enabled", "Let debugging tools connect to Summit (MCP server)", new BMessage(mcpToggled));
    fMcpEnabled->SetValue(state.mcpEnabled ? B_CONTROL_ON : B_CONTROL_OFF);
    auto* mcpHint = new BStringView("mcp-hint", "An MCP client such as Claude Code can then look inside Summit: pages, "
        "processes, memory, rendering, media and extensions.");
    mcpHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    auto* mcpWarning = new BStringView("mcp-warning", "Whoever has the access token can read your pages and act in them.");
    mcpWarning->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fMcpPort = new BTextControl("mcp-port", "Port:", std::to_string(state.mcpPort).c_str(), new BMessage(mcpPortEdited));
    fMcpPort->SetExplicitMaxSize(BSize(140, B_SIZE_UNSET));
    for (int32 c = 0; c < 256; ++c) if (c < '0' || c > '9') fMcpPort->TextView()->DisallowChar(c);
    fMcpPort->TextView()->SetMaxBytes(5);
    fMcpLocalOnly = new BCheckBox("mcp-local", "Only from this computer", new BMessage(mcpLocalToggled));
    fMcpLocalOnly->SetValue(state.mcpLocalOnly ? B_CONTROL_ON : B_CONTROL_OFF);
    fMcpPrivateWindows = new BCheckBox("mcp-private", "Also in private and Tor windows", new BMessage(mcpPrivateToggled));
    fMcpPrivateWindows->SetValue(state.mcpPrivateWindows ? B_CONTROL_ON : B_CONTROL_OFF);
    // Client approval (#648).
    fMcpAskClients = new BCheckBox("mcp-ask", "Ask before a new client acts (clients from other computers are always asked)",
        new BMessage(mcpAskToggled));
    fMcpAskClients->SetValue(state.mcpAskClients ? B_CONTROL_ON : B_CONTROL_OFF);
    fMcpForgetClients = new BButton("mcp-forget", "Forget allowed clients", new BMessage(mcpForgetClients));
    fMcpForgetClients->SetEnabled(state.mcpApprovedClients > 0);
    fAutomationAllowed = new BCheckBox("automation-allowed", "Allow remote automation (WebDriver) of this profile",
        new BMessage(automationToggled));
    fAutomationAllowed->SetValue(state.automationAllowed ? B_CONTROL_ON : B_CONTROL_OFF);
    auto* automationHint = new BStringView("automation-hint", "Without it, only a Summit started with --profile and "
        "another folder can be automated. Its windows are marked.");
    automationHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fExtensionDeveloperMode = new BCheckBox("extension-developer-mode", "Extension developer mode: install extensions no store has signed",
        new BMessage(extensionDeveloperToggled));
    fExtensionDeveloperMode->SetValue(state.extensionDeveloperMode ? B_CONTROL_ON : B_CONTROL_OFF);
    auto* extensionDeveloperHint = new BStringView("extension-developer-hint", "Folders, ZIP files and packages from outside the "
        "Chrome Web Store and Firefox Add-ons can claim another extension's identity. Turn this on only to develop or test one.");
    extensionDeveloperHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fMcpStatus = new BStringView("mcp-status", "Status: off");
    fMcpEndpoint = new BStringView("mcp-endpoint", "");
    fMcpEndpoint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fMcpCopy = new BButton("mcp-copy", "Copy client configuration", new BMessage(mcpCopy));
    fMcpNewToken = new BButton("mcp-new-token", "New access token…", new BMessage(mcpNewToken));
    auto* developer = new BGroupView("Developer", B_VERTICAL, 8);
    BLayoutBuilder::Group<>(developer).SetInsets(18)
        .Add(SectionTitle("mcp-title", "Debugging server"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fMcpEnabled)
            .Add(mcpHint)
            .Add(mcpWarning)
            .AddStrut(4)
            .AddGroup(B_HORIZONTAL, 12)
                .Add(fMcpPort)
                .Add(fMcpLocalOnly)
                .Add(fMcpPrivateWindows)
                .AddGlue()
            .End()
            .AddGroup(B_HORIZONTAL, 12)
                .Add(fMcpAskClients)
                .AddGlue()
                .Add(fMcpForgetClients)
            .End()
            .AddStrut(4)
            .Add(fMcpStatus)
            .Add(fMcpEndpoint)
            .AddGroup(B_HORIZONTAL, 8)
                .AddGlue()
                .Add(fMcpNewToken)
                .Add(fMcpCopy)
            .End()
        .End()
        .Add(SectionTitle("automation-title", "Automation"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fAutomationAllowed)
            .Add(automationHint)
        .End()
        .Add(SectionTitle("extension-developer-title", "Extensions"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fExtensionDeveloperMode)
            .Add(extensionDeveloperHint)
        .End()
        .AddGlue();
    fSections = new BPopUpMenu("preference-sections");
    auto* pages = new BCardView("preference-pages");
    fPages = pages->CardLayout();
    AddSection("general", general);
#if SUMMIT_MODERN_WEBKIT
    // Preferences › Profiles (#157).
    AddSection("profiles", new ProfilesPreferences());
    AddSection("sync", MakeSyncPreferences(state.profile));
    AddSection("browsing", fBrowsing = new BrowsingPreferences(fOwner, state.spellChecking, state.spellingLanguage, state.dictionaries,
        state.savePasswords, state.webApps, state.aids));
    // Preferences › AutoFill (#149).
    AddSection("autofill", fAutoFill = new AutoFillPreferences(state.profile));
    // Preferences › Languages (#334).
    AddSection("languages", new LanguagePreferences(state.profile));
    // Since Last Visit (docs/since-last-visit.md).
    AddSection("since-last-visit", new SinceLastVisitPreferencesView(state.profile));
    // Keyboard shortcuts (#642).
    AddSection("shortcuts", fShortcuts = new ShortcutsPreferences(fOwner, state.profile));
    auto* compatibility = new BGroupView("Compatibility", B_VERTICAL, 10);
    auto* agents = new BPopUpMenu("user-agents");
    for (const auto& preset : UserAgentPresets()) {
        auto* message = new BMessage(userAgentChosen);
        message->AddString("user_agent", preset.id);
        auto* item = new BMenuItem(preset.name, message);
        item->SetMarked(std::string_view(FindUserAgentPreset(state.userAgent).id) == preset.id);
        agents->AddItem(item);
    }
    BLayoutBuilder::Group<>(compatibility)
        .SetInsets(18)
        .Add(SectionTitle("compatibility-title", "Website compatibility"))
        .AddGroup(B_VERTICAL, 8).SetInsets(12, 0, 0, 0)
            .Add(new BStringView("user-agent-hint", "Choose how Summit identifies itself to websites."))
            .AddGroup(B_HORIZONTAL, 0)
                .Add(new BMenuField("user-agent", "User agent:", agents)).AddGlue()
            .End()
            .Add(new BStringView("user-agent-scope", "Applies to all windows, including private windows, and is saved for next time."))
            .Add(new BStringView("user-agent-reload", "Reload open pages to use the new identity."))
            .Add(new BStringView("user-agent-engine", "Sites still run in WebKit. Try Summit (default) if a site stops working."))
        .End()
        .AddGlue();
    AddSection("compatibility", compatibility);
    // Privacy (#141): Safari's cross-site tracking prevention, and the sites
    // where it is relaxed so that a sign-in that needs cookies works.
    fPreventTracking = new BCheckBox("prevent-tracking", "Prevent cross-site tracking", new BMessage(preventTrackingToggled));
    fPreventTracking->SetValue(B_CONTROL_ON);
    auto* trackingHint = new BStringView("prevent-tracking-hint", "Content from other sites in a page (ads, buttons, "
        "embedded frames) gets no cookies, so it cannot follow you from site to site.");
    trackingHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    auto* trackingAsk = new BStringView("prevent-tracking-ask", "A frame you click in can ask for its cookies; "
        "your answers are under Site permissions.");
    trackingAsk->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fHttpsFirst = new BCheckBox("https-first", "Load pages over HTTPS when the site supports it", new BMessage(httpsFirstToggled));
    fHttpsFirst->SetValue(B_CONTROL_ON);
    auto* httpsHint = new BStringView("https-first-hint", "http:// addresses are tried over https first; a site without "
        "HTTPS loads as before (#160).");
    httpsHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    // HTTPS-Only (#343) and one switch for loading ahead (#416).
    fHttpsOnly = new BCheckBox("https-only", "Always use HTTPS: warn before loading a page over http", new BMessage(httpsOnlyToggled));
    // Hardened mode (#456), as Safari's Lockdown Mode.
    fHardened = new BPopUpMenu("hardened-mode");
    for (const char* label : { "Only sites I choose", "Unfamiliar sites", "Every site" }) {
        auto* choice = new BMessage(hardenedToggled);
        choice->AddInt32("mode", fHardened->CountItems());
        fHardened->AddItem(new BMenuItem(label, choice));
    }
    fHardened->ItemAt(0)->SetMarked(true);
    fHardened->SetToolTip("Limits scripts, graphics and fonts. Private windows treat all sites as unfamiliar. "
        "Use the shield for individual sites. Changes apply on the next load.");
    auto* hardenedHint = new BStringView("hardened-hint", "Bookmark a site or visit it on two days to make it familiar.");
    hardenedHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fPreloadPages = new BCheckBox("preload-pages", "Preload pages and connect to sites ahead of time", new BMessage(preloadPagesToggled));
    fPreloadPages->SetValue(B_CONTROL_ON);
    auto* preloadHint = new BStringView("preload-pages-hint", "Faster pages; sites may see a connection for a page you "
        "never open. Always off in private windows and with Strict blocking.");
    // WebUSB, Web Serial, WebHID and Web Bluetooth (#470).
    fDeviceAccess = new BCheckBox("device-access", "Let websites ask to use USB, serial, HID and Bluetooth devices", new BMessage(deviceAccessToggled));
    fDeviceAccess->SetValue(B_CONTROL_ON);
    auto* deviceHint = new BStringView("device-access-hint", "For keyboards, headsets (WebHID) and device tools; a site "
        "asks for each device. Always off in private and Tor windows.");
    deviceHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    // WebRTC IP handling policy (#339).
    fWebRTCPolicy = new BPopUpMenu("webrtc-ip-policy");
    for (const auto& [id, name] : std::initializer_list<std::pair<const char*, const char*>> {
             {"default", "Every network connection"},
             {"default_public_and_private_interfaces", "The main connection (recommended)"},
             {"default_public_interface_only", "Only the public address"},
             {"disable_non_proxied_udp", "Only through relay servers"}}) {
        auto* choice = new BMessage(webrtcPolicyChosen);
        choice->AddString("webrtc_ip_policy", id);
        auto* item = new BMenuItem(name, choice);
        item->SetMarked(!std::strcmp(id, "default_public_and_private_interfaces"));
        fWebRTCPolicy->AddItem(item);
    }
    auto* webrtcHint = new BStringView("webrtc-ip-policy-hint", "Calls and other WebRTC connections: which of this "
        "computer's addresses sites and the other side may learn. With a proxy, relay servers only.");
    webrtcHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    preloadHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    // The start page's privacy statistics (#342); its Hide link turns this off.
    fShowPrivacyStats = new BCheckBox("show-privacy-stats", "Show privacy statistics on the start page",
        new BMessage(privacyStatsToggled));
    fShowPrivacyStats->SetValue(B_CONTROL_ON);
    auto* statsHint = new BStringView("show-privacy-stats-hint", "Trackers and ads blocked in the last 30 days; "
        "History › Show privacy report has the details.");
    statsHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fCookieSites = new BColumnListView("cross-site-cookie-sites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fCookieSites->AddColumn(new BStringColumn("Site", Scaled(440), Scaled(80), Scaled(800), B_TRUNCATE_MIDDLE), 0);
    fCookieSites->SetSelectionMessage(new BMessage(cookieSiteSelected));
    fCookieSites->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fCookieSites->SetSortingEnabled(false);
    fCookieSites->SetExplicitMinSize(ScaledListSize(470, 110));
    fCookieSiteInput = new BTextControl("cross-site-cookie-site", "Site:", "", new BMessage(cookieSiteAdd));
    fCookieSiteInput->SetModificationMessage(new BMessage(cookieSiteEdited));
    fCookieSiteAdd = new BButton("cross-site-cookie-add", "Add", new BMessage(cookieSiteAdd));
    fCookieSiteAdd->SetEnabled(false);
    fCookieSiteRemove = new BButton("cross-site-cookie-remove", "Remove", new BMessage(cookieSiteRemove));
    fCookieSiteRemove->SetEnabled(false);
    auto* sitesHint = new BStringView("cross-site-cookie-hint", "On these sites, content from other sites keeps its "
        "cookies: add a site whose sign-in stops working.");
    sitesHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fFingerprinting = new FingerprintingPreferences(fOwner);
    // Which protections an extension's value overrides (#449), as Chrome and
    // Firefox name the controlling extension beside the setting.
    fExtensionControls = new BTextView("extension-privacy-controls");
    fExtensionControls->MakeEditable(false);
    fExtensionControls->MakeSelectable(false);
    fExtensionControls->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    fExtensionControls->SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
    {
        const rgb_color warning = tint_color(ui_color(B_PANEL_TEXT_COLOR), B_DARKEN_1_TINT);
        fExtensionControls->SetFontAndColor(be_bold_font, B_FONT_ALL, &warning);
    }
    fExtensionControls->Hide();
    // The requests Summit makes by itself (#417), as the website's privacy
    // page lists them: where each goes, how often, what turns it off; with
    // the master switch and a switch for each (#625).
    auto* ownConnections = new BGroupView("own-connections", B_VERTICAL, 4);
    {
        auto wrapped = [](const std::string& name, const std::string& text) {
            auto* view = new BTextView(name.c_str());
            view->MakeEditable(false);
            view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
            view->SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
            const rgb_color color = tint_color(ui_color(B_PANEL_TEXT_COLOR), B_DARKEN_2_TINT);
            view->SetFontAndColor(be_plain_font, B_FONT_ALL, &color);
            view->SetText(text.c_str());
            return view;
        };
        fOwnConnectionsEnabled = new BCheckBox("own-connections-enabled", "Let Summit make its own connections",
            new BMessage(ownConnectionsToggled));
        fOwnConnectionsEnabled->SetValue(B_CONTROL_ON);
        fOwnPending = new BStringView("own-connections-pending", "");
        fOwnPending->SetFont(be_bold_font);
        fOwnAllow = new BButton("own-connections-allow", "Allow", new BMessage(ownConnectionsAnswered));
        fOwnAllow->Message()->AddBool("allow", true);
        fOwnKeepOff = new BButton("own-connections-keep-off", "Keep off", new BMessage(ownConnectionsAnswered));
        fOwnKeepOff->Message()->AddBool("allow", false);
        fOwnPendingRow = BLayoutBuilder::Group<>(B_HORIZONTAL, 8).Add(fOwnPending).AddGlue().Add(fOwnKeepOff).Add(fOwnAllow).View();
        fOwnPendingRow->Hide();
        BLayoutBuilder::Group<>(ownConnections)
            .Add(fOwnConnectionsEnabled)
            .Add(wrapped("own-connections-master-hint", "Off: Summit contacts nothing by itself, only the sites you open, "
                "and the connections you set up below (secure DNS, Sync, Tor)."))
            .Add(fOwnPendingRow)
            .AddStrut(4);
        for (const auto& connection : kOwnConnections) {
            std::string text = std::string("To: ") + connection.destination + ".\nWhen: " + connection.when + ".";
            if (connection.switchable) {
                auto* message = new BMessage(ownConnectionToggled);
                message->AddString("id", connection.id);
                auto* box = new BCheckBox((std::string("own-connection-") + connection.id).c_str(), connection.name, message);
                box->SetValue(B_CONTROL_ON);
                fOwnConnectionBoxes.emplace_back(connection.id, box);
                text += std::string("\nOff: ") + connection.whenOff + ".";
                if (*connection.control) text += std::string("\nAlso turned off by: ") + connection.control + ".";
                ownConnections->AddChild(box);
            } else {
                auto* name = new BStringView((std::string("own-connection-") + connection.id).c_str(), connection.name);
                name->SetFont(be_bold_font);
                text += std::string("\nTurned off by: ") + connection.control + ".";
                ownConnections->AddChild(name);
            }
            auto* hint = wrapped(std::string("own-connection-hint-") + connection.id, text);
            hint->SetExplicitMinSize(BSize(Scaled(400), B_SIZE_UNSET));
            BLayoutBuilder::Group<>(ownConnections).AddGroup(B_VERTICAL, 0).SetInsets(24, 0, 0, 4).Add(hint).End();
        }
    }
    auto* ownConnectionsHint = new BStringView("own-connections-hint", "Requests Summit makes by itself, not for a page "
        "you opened. None carries an install id or usage data; all use a generic user agent and your proxy.");
    ownConnectionsHint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    auto* privacy = new BGroupView("Privacy", B_VERTICAL, 8);
    BLayoutBuilder::Group<>(privacy).SetInsets(18)
        // The built-in ad and tracker blocker (#318).
        .Add(SectionTitle("content-blocking-title", "Trackers and ads"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(new ContentBlockerPreferences(fOwner))
        .End()
        .AddStrut(6)
        .Add(SectionTitle("privacy-title", "Privacy"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fExtensionControls)
            .Add(fPreventTracking)
            .Add(trackingHint)
            .Add(trackingAsk)
            .Add(fHttpsFirst)
            .Add(httpsHint)
            .Add(fHttpsOnly)
            .AddGroup(B_HORIZONTAL, 0)
                .Add(new BMenuField("hardened-field", "Hardened mode:", fHardened)).AddGlue()
            .End()
            .Add(hardenedHint)
            .Add(fPreloadPages)
            .Add(preloadHint)
            .Add(fDeviceAccess)
            .Add(deviceHint)
            .AddGroup(B_HORIZONTAL, 0)
                .Add(new BMenuField("webrtc-ip-policy-field", "WebRTC may use:", fWebRTCPolicy)).AddGlue()
            .End()
            .Add(webrtcHint)
            .Add(fShowPrivacyStats)
            .Add(statsHint)
        .End()
        .AddStrut(6)
        // Links and the network (#324-#327).
        .Add(SectionTitle("link-privacy-title", "Links and network"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fLinkPrivacy = new LinkPrivacyPreferences(fOwner))
        .End()
        .AddStrut(6)
        // Tor windows and bridges (#330-#332).
        .Add(SectionTitle("tor-title", "Tor"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fTor = new TorPreferences(fOwner))
        .End()
        .AddStrut(6)
        // Fingerprinting protection (#322, #323).
        .Add(SectionTitle("fingerprinting-title", "Fingerprinting"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fFingerprinting)
        .End()
        .AddStrut(6)
        .Add(SectionTitle("cross-site-cookie-title", "Sites allowed cross-site cookies"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fCookieSites)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fCookieSiteInput)
                .Add(fCookieSiteAdd)
                .Add(fCookieSiteRemove)
            .End()
            .Add(fCookieSiteProblem = new EntryProblem("cross-site-cookie-problem"))
            .Add(sitesHint)
        .End()
        .AddStrut(6)
        .Add(SectionTitle("never-suggest-title", "Sites never suggested"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(new NeverSuggestPreferences(state.profile))
        .End()
        .AddStrut(6)
        .Add(SectionTitle("space-locks-title", "Locked spaces"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(new SpaceLockPreferences(state.profile))
        .End()
        .AddStrut(6)
        .Add(SectionTitle("own-connections-title", "Summit's own connections"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(ownConnectionsHint)
            .Add(ownConnections)
        .End()
        .AddGlue();
    AddSection("privacy", privacy);
    // Fraudulent and malicious website warnings (#150).
    AddSection("security", new SecurityPreferences());
    // Proxy and secure DNS (#329, #338).
    AddSection("network", fNetwork = new NetworkPreferences(fOwner));
    // Containers without an extension (#634, #635).
    AddSection("containers", new ContainerPreferences(fOwner, state.profile));
#endif
    AddSection("data", data);
    AddSection("sites", sites);
    AddSection("links", protocols);
    AddSection("developer", developer);
#if SUMMIT_MODERN_WEBKIT
    auto* experimental = new BGroupView("Experimental", B_VERTICAL, B_USE_DEFAULT_SPACING);
    BLayoutBuilder::Group<>(experimental).SetInsets(B_USE_WINDOW_SPACING)
        .Add(SectionTitle("experimental-title", "Experimental"))
        .Add(new ProfileCheckBox("page-minimap", "Show a page minimap while scrolling", state.profile,
            [](const Profile& profile) { return profile.pageMinimap; },
            [](Profile& profile, bool on) { profile.pageMinimap = on; }))
        .AddGlue();
    AddSection("experimental", experimental);
#endif
    fSections->ItemAt(0)->SetMarked(true);
    fSearch = new SettingsSearch(state.profile);
    pages->AddChild(fSearch);
    AddShortcut('F', B_COMMAND_KEY, new BMessage(kSettingsSearchFocus));
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
        .AddGroup(B_HORIZONTAL)
            .SetInsets(B_USE_WINDOW_SPACING, B_USE_SMALL_SPACING, B_USE_WINDOW_SPACING, 0)
            .Add(new BMenuField("section", "Section:", fSections))
            .AddGlue()
            .Add(fSearch->Field())
        .End()
        .Add(pages);
    // What the window adds around a section: the section menu, the insets
    // and the scroll bars.
    Layout(true);
    if (auto* scroll = dynamic_cast<BScrollView*>(fPages->VisibleItem()->View())) {
        const BRect visible = scroll->Target()->Bounds();
        fSectionChrome = BSize(Bounds().Width() - visible.Width(), Bounds().Height() - visible.Height());
    }
    FitSection(0);
    ShowTrustedCertificates(state.trustedCertificates);
    ShowHomeHint();
    MeasureCache();
    RequestSiteData();
    fMcpCopy->SetEnabled(false);
    fMcpNewToken->SetEnabled(state.mcpEnabled);
    // The server's status (requests answered, the last client) changes by
    // itself; ask the application for it now and then.
    BMessage refresh(kMcpStatus);
    fMcpRefresh = std::make_unique<BMessageRunner>(fOwner, &refresh, 3000000);
}

// Summit's own connections (#625) as the application says: the master
// switch, the connections off ("own_connection_off") and those waiting for
// the user's answer ("own_connection_pending", off until then).
void PreferencesWindow::ShowOwnConnections(bool enabled, const BMessage& state)
{
    fOwnConnectionsEnabled->SetValue(enabled ? B_CONTROL_ON : B_CONTROL_OFF);
    auto listed = [&](const char* field, const std::string& id) {
        const char* value = nullptr;
        for (int32 i = 0; state.FindString(field, i, &value) == B_OK; ++i)
            if (id == value) return true;
        return false;
    };
    std::string pending;
    for (const auto& [id, box] : fOwnConnectionBoxes) {
        const bool waiting = listed("own_connection_pending", id);
        box->SetValue(!waiting && !listed("own_connection_off", id) ? B_CONTROL_ON : B_CONTROL_OFF);
        box->SetEnabled(enabled);
        if (waiting) pending += std::string(pending.empty() ? "" : ", ") + box->Label();
    }
    fOwnPending->SetText(("New, waiting for your answer: " + pending).c_str());
    if (pending.empty() != fOwnPendingRow->IsHidden()) {
        if (pending.empty()) fOwnPendingRow->Hide();
        else fOwnPendingRow->Show();
    }
}

void PreferencesWindow::AddSection(const char* id, BView* content)
{
    auto* show = new BMessage(kShowPreferences);
    show->AddString("tab", id);
    fSections->AddItem(new BMenuItem(content->Name(), show));
    fPages->AddView(MakeScrollingPanel(content));
    fSectionContents.push_back(content);
}

void PreferencesWindow::FitSection(int32 index)
{
    if (index < 0 || static_cast<size_t>(index) >= fSectionContents.size()) return;
    BView* content = fSectionContents[index];
    // The window keeps a width the person gave it; the height follows the
    // section, so a short one does not leave a large empty window.
    const BRect frame = Frame();
    const BSize minimum = content->MinSize(), preferred = content->PreferredSize();
    float width = std::max({frame.Width() - fSectionChrome.width, minimum.width, preferred.width});
    float height = std::max(minimum.height, preferred.height);
    if (content->HasHeightForWidth()) {
        float minHeight = 0, preferredHeight = 0;
        content->GetHeightForWidth(width, &minHeight, nullptr, &preferredHeight);
        height = std::max(minHeight, preferredHeight);
    }
    // Within the screen, frame and tab included; the section scrolls there.
    const BRect screen = BScreen(this).Frame();
    const BRect decorated = DecoratorFrame();
    const float left = frame.left - decorated.left, top = frame.top - decorated.top;
    const float right = decorated.right - frame.right, bottom = decorated.bottom - frame.bottom;
    const float margin = std::round(be_plain_font->Size());
    const float maxWidth = screen.Width() - left - right - 2 * margin;
    const float maxHeight = screen.Height() - top - bottom - 2 * margin;
    float minWidth = 0, minHeight = 0, maxLimitWidth = 0, maxLimitHeight = 0;
    GetSizeLimits(&minWidth, &maxLimitWidth, &minHeight, &maxLimitHeight);
    width = std::clamp(std::ceil(width + fSectionChrome.width), minWidth, std::max(minWidth, maxWidth));
    // Not shorter than about twenty lines, so that switching between short
    // and long sections does not make the window jump much.
    const float shortest = std::min(maxHeight, std::ceil(20 * (be_plain_font->Size() * 1.6f)));
    height = std::clamp(std::ceil(height + fSectionChrome.height), std::max(minHeight, shortest),
        std::max(minHeight, maxHeight));
    if (width == frame.Width() && height == frame.Height()) return;
    // Grow about the middle and down, then keep the window on the screen.
    BPoint where(std::round(frame.left - (width - frame.Width()) / 2), frame.top);
    where.x = std::clamp(where.x, screen.left + left, std::max(screen.left + left, screen.right - right - width));
    where.y = std::clamp(where.y, screen.top + top, std::max(screen.top + top, screen.bottom - bottom - height));
    ResizeTo(width, height);
    MoveTo(where);
}

void PreferencesWindow::SendMcpPort()
{
    const long port = std::strtol(fMcpPort->Text(), nullptr, 10);
    if (port <= 0 || port > 65535) {
        fMcpStatus->SetText("Status: the port must be between 1 and 65535");
        AnnounceText("The port must be between 1 and 65535.");
        return;
    }
    BMessage changed(kPreferencesChanged);
    changed.AddInt32("mcp_port", static_cast<int32>(port));
    fOwner.SendMessage(&changed);
}

void PreferencesWindow::ShowHomeHint()
{
    const auto text = Trim(fHome->Text());
    if (text.empty()) {
        fHint->SetText("The Home button opens the Summit start page.");
        return;
    }
    const auto address = ResolveAddress(text);
    if (!address.error.empty()) fHint->SetText(address.error.c_str());
    else if (address.search) fHint->SetText("This is not an address, so Home will search for it.");
    else fHint->SetText(("The Home button opens " + address.url).c_str());
}

void PreferencesWindow::ShowTrustedCertificates(size_t count)
{
    // Sites whose certificate failed verification but which the user chose to
    // visit anyway (a router's self-signed certificate, for example).
    fCertificatesInfo->SetText(count == 0 ? "No untrusted certificates accepted"
        : count == 1 ? "1 untrusted certificate accepted"
        : (std::to_string(count) + " untrusted certificates accepted").c_str());
    fForgetCertificates->SetEnabled(count > 0);
}

void PreferencesWindow::ShowLastUpdateCheck(int64 when)
{
    static const char* const months[] = {"January", "February", "March", "April", "May", "June", "July", "August",
        "September", "October", "November", "December"};
    const time_t time = static_cast<time_t>(when);
    struct tm local {};
    if (when <= 0 || !localtime_r(&time, &local)) {
        fUpdateInfo->SetText("Not checked yet.");
        return;
    }
    char text[96];
    std::snprintf(text, sizeof(text), "Last checked %d %s %d, %02d:%02d.", local.tm_mday, months[local.tm_mon],
        local.tm_year + 1900, local.tm_hour, local.tm_min);
    fUpdateInfo->SetText(text);
}

void PreferencesWindow::ShowSitePermissions(const std::vector<SiteEntry>& entries)
{
    // Keep the selection on the same site and permission across updates.
    std::string selectedOrigin, selectedPermission;
    if (auto* row = fSites->CurrentSelection(); row) {
        const auto index = fSites->IndexOf(row);
        if (index >= 0 && static_cast<size_t>(index) < fSiteEntries.size()) {
            selectedOrigin = fSiteEntries[index].origin;
            selectedPermission = fSiteEntries[index].permission;
        }
    }
    fSites->Clear();
    fSiteEntries = entries;
    std::sort(fSiteEntries.begin(), fSiteEntries.end(), [](const SiteEntry& a, const SiteEntry& b) {
        return std::tie(a.origin, a.permission) < std::tie(b.origin, b.permission);
    });
    BRow* selected = nullptr;
    for (const auto& entry : fSiteEntries) {
        auto* row = new BRow();
        // https is the rule and goes without saying; http is shown. Storage
        // access is for a frame of one site on the pages of another.
        std::string site = entry.origin.rfind("https://", 0) == 0 ? entry.origin.substr(8) : entry.origin;
        if (const size_t space = site.find(' '); entry.permission == "storage-access" && space != std::string::npos)
            site = site.substr(space + 1) + " on " + site.substr(0, space);
        row->SetField(new BStringField(site.c_str()), kSiteColumn);
        row->SetField(new BStringField(entry.permission == "notifications" ? "Notifications"
            : entry.permission == "geolocation" ? "Location"
            : entry.permission == "camera" ? "Camera"
            : entry.permission == "microphone" ? "Microphone"
            : entry.permission == "popups" ? "Pop-ups"
            : entry.permission == "autoplay" ? "Autoplay"
            : entry.permission == "sound" ? "Sound"
            : entry.permission == "storage-access" ? "Cross-site cookies"
            : entry.permission == "local-network" ? "Local network devices"
            : entry.permission == "loopback-network" ? "Programs on this computer"
            : entry.permission == "protected-media" ? "Protected video and audio"
            : entry.permission.starts_with("open-links:") ? ("Opens " + entry.permission.substr(11) + ": links in their application").c_str()
            : entry.permission.c_str()), kPermissionColumn);
        std::string setting = entry.allowed ? "Allowed" : entry.permission == "sound" ? "Muted" : "Blocked";
        if (entry.until > 0) {
            // A timed answer (#344): when it lapses.
            static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
            const time_t until = static_cast<time_t>(entry.until);
            struct tm local = {};
            localtime_r(&until, &local);
            char text[64];
            std::snprintf(text, sizeof(text), " until %d %s, %02d:%02d", local.tm_mday, months[local.tm_mon], local.tm_hour, local.tm_min);
            setting += text;
        }
        row->SetField(new BStringField(setting.c_str()), kSettingColumn);
        fSites->AddRow(row);
        if (entry.origin == selectedOrigin && entry.permission == selectedPermission) selected = row;
    }
    if (selected) fSites->SetFocusRow(selected, true);
    const bool hasSelection = fSites->CurrentSelection() != nullptr;
    fSiteAllow->SetEnabled(hasSelection);
    fSiteBlock->SetEnabled(hasSelection);
    fSiteRemove->SetEnabled(hasSelection);
}

int64 PreferencesWindow::SiteDurationUntil() const
{
    BMenuItem* marked = fSiteDurations->FindMarked();
    const int32 index = marked ? fSiteDurations->IndexOf(marked) : 2;
    const int64 now = std::time(nullptr);
    return index == 0 ? now + 24 * 3600 : index == 1 ? now + 7 * 24 * 3600 : 0;
}

void PreferencesWindow::ShowCrossSiteCookieSites(const std::vector<std::string>& sites)
{
    fCookieSites->Clear();
    fCookieSiteEntries = sites;
    std::sort(fCookieSiteEntries.begin(), fCookieSiteEntries.end());
    for (const auto& site : fCookieSiteEntries) {
        auto* row = new BRow();
        row->SetField(new BStringField(site.c_str()), 0);
        fCookieSites->AddRow(row);
    }
    fCookieSiteRemove->SetEnabled(false);
}

void PreferencesWindow::AddCrossSiteCookieSite()
{
    const std::string site = CrossSiteCookieSite(fCookieSiteInput->Text());
    if (*fCookieSiteInput->Text() && fCookieSiteProblem->Refuse(fCookieSiteInput, site.empty() ? desktop::kNotASite : "")) return;
    if (site.empty()) return;
    BMessage change(kSitePermissionChange);
    change.AddString("permission", "cross-site-cookies");
    change.AddString("origin", site.c_str());
    change.AddInt32("state", 1);
    fOwner.SendMessage(&change);
    fCookieSiteInput->SetText("");
    fCookieSiteAdd->SetEnabled(false);
}

void PreferencesWindow::ShowProtocolHandlers(const std::vector<std::pair<std::string, std::string>>& entries)
{
    std::string selection;
    if (auto* row = fProtocols->CurrentSelection()) {
        const auto index = fProtocols->IndexOf(row);
        if (index >= 0 && static_cast<size_t>(index) < fProtocolEntries.size()) selection = fProtocolEntries[index].first;
    }
    fProtocols->Clear();
    fProtocolEntries = entries;
    std::sort(fProtocolEntries.begin(), fProtocolEntries.end());
    for (const auto& [scheme, target] : fProtocolEntries) {
        auto* row = new BRow();
        row->SetField(new BStringField((scheme + ":").c_str()), 0);
        row->SetField(new BStringField(target.c_str()), 1);
        fProtocols->AddRow(row);
        if (selection == scheme) fProtocols->SetFocusRow(row, true);
    }
    fProtocolRemove->SetEnabled(fProtocols->CurrentSelection() != nullptr);
}

void PreferencesWindow::ShowHistoryCount(size_t count)
{
    std::string text = count == 0 ? "History is empty"
        : "History: " + std::to_string(count) + (count == 1 ? " page" : " pages");
    ShowHistories();
    // Without the choice of all of them.
    if (count && !fHistories.empty()) text += " in " + std::to_string(fHistories.size() - 1) + " histories";
    fHistoryInfo->SetText(text.c_str());
}

void PreferencesWindow::ShowHistories()
{
    auto histories = fProfile ? fProfile->ClearHistoryChoices() : decltype(fHistories)();
    if (fHistories != histories || !fClearWhich->Menu()->CountItems()) {
        const auto chosen = HistoryToClear();
        auto* menu = fClearWhich->Menu();
        while (menu->CountItems()) delete menu->RemoveItem(int32(0));
        for (const auto& [container, label] : histories) {
            auto* message = new BMessage('pcwh');
            if (container) message->AddUInt32("container", *container);
            auto* item = new BMenuItem(label.c_str(), message);
            item->SetMarked(container == chosen);
            menu->AddItem(item);
        }
        if (!menu->FindMarked() && menu->ItemAt(0)) menu->ItemAt(0)->SetMarked(true);
        fHistories = std::move(histories);
    }
    if (fClearWhich->IsHidden(fClearWhich) != fHistories.empty()) fHistories.empty() ? fClearWhich->Hide() : fClearWhich->Show();
}

std::optional<uint32> PreferencesWindow::HistoryToClear() const
{
    const BMenuItem* item = fClearWhich->Menu()->FindMarked();
    uint32 container = 0;
    if (!item || !item->Message() || item->Message()->FindUInt32("container", &container) != B_OK) return std::nullopt;
    return container;
}

void PreferencesWindow::RequestSiteData()
{
    BMessage request(kSiteDataSizesRequest);
    request.AddMessenger("reply", BMessenger(this));
    fOwner.SendMessage(&request);
}

void PreferencesWindow::MeasureCache()
{
    // Walking a few thousand cache files takes a moment; the window stays usable.
    std::thread([directory = fWebKitDirectory / "Cache", window = BMessenger(this)] {
        uintmax_t total = 0;
        std::error_code error;
        for (auto entry = std::filesystem::recursive_directory_iterator(directory,
                 std::filesystem::directory_options::skip_permission_denied, error);
            !error && entry != std::filesystem::recursive_directory_iterator(); entry.increment(error)) {
            std::error_code ignored;
            if (entry->is_regular_file(ignored)) total += entry->file_size(ignored);
        }
        BMessage measured(cacheMeasured);
        measured.AddUInt64("bytes", total);
        window.SendMessage(&measured);
    }).detach();
}

int64 PreferencesWindow::ClearSince() const
{
    const BMenuItem* item = fClearRange->Menu()->FindMarked();
    const int64 seconds = item && item->Message() ? item->Message()->GetInt64("seconds", 0) : 0;
    return seconds > 0 ? static_cast<int64>(std::time(nullptr)) - seconds : 0;
}

std::string PreferencesWindow::ClearRangeText() const
{
    const BMenuItem* item = fClearRange->Menu()->FindMarked();
    std::string text = item ? item->Label() : "All time";
    if (!text.empty()) text[0] = std::tolower(static_cast<unsigned char>(text[0]));
    return text;
}

void PreferencesWindow::MessageReceived(BMessage* message)
{
    switch (message->what) {
        case userAgentChosen: {
            BMessage changed(kPreferencesChanged);
            changed.AddString("user_agent", FindUserAgentPreset(message->GetString("user_agent", "default")).id);
            fOwner.SendMessage(&changed);
            break;
        }
        case homeEdited: {
            fHomeAsked = false;
            ShowHomeHint();
            const auto text = Trim(fHome->Text());
            if (!text.empty() && !ResolveAddress(text).error.empty()) break;
            BMessage changed(kPreferencesChanged);
            changed.AddString("home_url", text.c_str());
            if (fOwner.SendMessage(&changed) == B_OK) fHomeSent = text;
            break;
        }
        case useStartPage:
            fHome->SetText("");
            PostMessage(homeEdited);
            break;
        case webrtcPolicyChosen: {
            BMessage changed(kPreferencesChanged);
            changed.AddString("webrtc_ip_policy", message->GetString("webrtc_ip_policy", "default_public_and_private_interfaces"));
            fOwner.SendMessage(&changed);
            break;
        }
        case hardenedToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("hardened_everywhere", message->GetInt32("mode", 0) == 2);
            changed.AddBool("harden_unfamiliar", message->GetInt32("mode", 0) == 1);
            fOwner.SendMessage(&changed);
            break;
        }
        case httpsOnlyToggled: case preloadPagesToggled: case vpnLockToggled: case deviceAccessToggled: {
            BMessage changed(kPreferencesChanged);
            if (message->what == httpsOnlyToggled) changed.AddBool("https_only", fHttpsOnly->Value() == B_CONTROL_ON);
            if (message->what == preloadPagesToggled) changed.AddBool("preload_pages", fPreloadPages->Value() == B_CONTROL_ON);
            if (message->what == deviceAccessToggled) changed.AddBool("device_access", fDeviceAccess->Value() == B_CONTROL_ON);
            if (message->what == vpnLockToggled && fVpnLock) changed.AddBool("vpn_network_lock", fVpnLock->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case httpsFirstToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("https_first", fHttpsFirst->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case ownConnectionsToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("own_connections_enabled", fOwnConnectionsEnabled->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case ownConnectionToggled: {
            const char* id = message->GetString("id", "");
            for (const auto& [name, box] : fOwnConnectionBoxes)
                if (name == id) {
                    BMessage changed(kPreferencesChanged);
                    changed.AddString("own_connection", id);
                    changed.AddBool("own_connection_on", box->Value() == B_CONTROL_ON);
                    fOwner.SendMessage(&changed);
                }
            break;
        }
        case ownConnectionsAnswered: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("own_connections_answer", message->GetBool("allow", false));
            fOwner.SendMessage(&changed);
            break;
        }
        case privacyStatsToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("show_privacy_stats", fShowPrivacyStats->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case preventTrackingToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("prevent_cross_site_tracking", fPreventTracking->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case cookieSiteEdited:
            fCookieSiteProblem->Clear(fCookieSiteInput);
            fCookieSiteAdd->SetEnabled(*fCookieSiteInput->Text());
            break;
        case cookieSiteAdd:
            AddCrossSiteCookieSite();
            break;
        case cookieSiteSelected:
            fCookieSiteRemove->SetEnabled(fCookieSites->CurrentSelection() != nullptr);
            break;
        case cookieSiteRemove: {
            auto* row = fCookieSites->CurrentSelection();
            const auto index = row ? fCookieSites->IndexOf(row) : -1;
            if (index < 0 || static_cast<size_t>(index) >= fCookieSiteEntries.size()) break;
            BMessage change(kSitePermissionChange);
            change.AddString("permission", "cross-site-cookies");
            change.AddString("origin", fCookieSiteEntries[index].c_str());
            change.AddInt32("state", -1);
            fOwner.SendMessage(&change);
            break;
        }
        case tabPreferenceChanged: SendTabPreferences(); break;
        case recentTabOrderToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("recent_tab_order", fRecentTabOrder->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case backgroundNotificationsToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("background_notifications", fBackgroundNotifications->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case checkForUpdatesToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("check_for_updates", fCheckForUpdates->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case kCheckForUpdates:
            fOwner.SendMessage(kCheckForUpdates);
            break;
        case mcpToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("mcp_enabled", fMcpEnabled->Value() == B_CONTROL_ON);
            // A port typed but not entered counts.
            const long port = std::strtol(fMcpPort->Text(), nullptr, 10);
            if (port > 0 && port <= 65535) changed.AddInt32("mcp_port", static_cast<int32>(port));
            fOwner.SendMessage(&changed);
            break;
        }
        case mcpLocalToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("mcp_local_only", fMcpLocalOnly->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case mcpPrivateToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("mcp_private_windows", fMcpPrivateWindows->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case mcpAskToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("mcp_ask_clients", fMcpAskClients->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case mcpForgetClients: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("mcp_forget_clients", true);
            fOwner.SendMessage(&changed);
            fMcpForgetClients->SetEnabled(false);
            break;
        }
        case automationToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("automation_allowed", fAutomationAllowed->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case extensionDeveloperToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("extension_developer_mode", fExtensionDeveloperMode->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case mcpPortEdited:
            SendMcpPort();
            break;
        case mcpCopy:
            if (!fMcpConfiguration.empty() && be_clipboard->Lock()) {
                be_clipboard->Clear();
                be_clipboard->Data()->AddData("text/plain", B_MIME_TYPE, fMcpConfiguration.data(), fMcpConfiguration.size());
                be_clipboard->Commit();
                be_clipboard->Unlock();
                fMcpEndpoint->SetText("Copied: the server's address and access token, for an MCP client.");
            }
            break;
        case mcpNewToken: {
            auto* alert = LossAlert("New access token", "Make a new access token?\n\nClients that use the old one can "
                "no longer connect until they are given the new one.", "New token");
            alert->Go(new BInvoker(new BMessage(mcpNewTokenConfirmed), this));
            break;
        }
        case mcpNewTokenConfirmed:
            if (message->GetInt32("which", 0) != 1) break;
            {
                BMessage changed(kPreferencesChanged);
                changed.AddBool("mcp_new_token", true);
                fOwner.SendMessage(&changed);
            }
            break;
        case vpnButtonToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("show_vpn_button", fVpnButton && fVpnButton->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case bookmarksBarToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("show_bookmarks_bar", fBookmarksBar->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case websiteColorsToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("website_colors", fWebsiteColors->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case verticalTabsToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("vertical_tabs", fVerticalTabs->Value() == B_CONTROL_ON);
#if SUMMIT_MODERN_WEBKIT
            fAddressInSidebar->SetEnabled(fVerticalTabs->Value() == B_CONTROL_ON);
            fSidebarSide->SetEnabled(fVerticalTabs->Value() == B_CONTROL_ON);
#endif
            fOwner.SendMessage(&changed);
            break;
        }
        case styleChosen: {
            BMessage changed(kPreferencesChanged);
            changed.AddString("interface_style", message->GetString("interface_style", "haiku"));
            fOwner.SendMessage(&changed);
            break;
        }
        case bangsToggled:
        case bangsAIToggled: {
            BMessage changed(kPreferencesChanged);
            changed.AddBool("bangs", fBangs->Value() == B_CONTROL_ON);
            changed.AddBool("bangs_ai", fBangsAI->Value() == B_CONTROL_ON);
            fBangsAI->SetEnabled(fBangs->Value() == B_CONTROL_ON);
            fOwner.SendMessage(&changed);
            break;
        }
        case privateSearchChosen: {
            BMessage changed(kPreferencesChanged);
            changed.AddString("private_search_engine", message->GetString("private_search_engine", ""));
            fOwner.SendMessage(&changed);
            break;
        }
        case searchChosen: {
            BMessage changed(kPreferencesChanged);
            changed.AddString("search_engine", message->GetString("search_engine", "duckduckgo"));
            fOwner.SendMessage(&changed);
            // The home page hint may now search elsewhere.
            ShowHomeHint();
            break;
        }
        case 'psdl':
            fSiteDataRemove->SetEnabled(fSiteData->CurrentSelection() != nullptr);
            break;
        case 'psdr': {
            BMessage request(kClearSiteDataRequest);
            for (BRow* row = fSiteData->CurrentSelection(); row; row = fSiteData->CurrentSelection(row))
                if (auto* field = static_cast<BStringField*>(row->GetField(0))) request.AddString("site", field->String());
            if (!request.HasString("site")) break;
            fDataStatus->SetText("Removing the selected sites' data…");
            fOwner.SendMessage(&request);
            break;
        }
#if SUMMIT_MODERN_WEBKIT
        case B_WEBKIT_WEBSITE_DATA_SIZES: {
            fSiteData->Clear();
            uint64 total = 0;
            const char* site = nullptr;
            for (int32 i = 0; message->FindString("site", i, &site) == B_OK; ++i) {
                const uint64 size = message->GetUInt64("size", i, 0);
                total += size;
                auto* row = new BRow();
                row->SetField(new BStringField(site), 0);
                row->SetField(new BSizeField(size), 1);
                fSiteData->AddRow(row);
            }
            fSiteDataRemove->SetEnabled(false);
            const int32 count = fSiteData->CountRows();
            fSiteDataTotal->SetText(count ? (std::to_string(count) + (count == 1 ? " site, " : " sites, ") + SizeLabel(total)).c_str()
                : "No site keeps data.");
            break;
        }
#endif
        case 'pcrg':
            // The menu marks its own choice. Only a time range spares sites.
            fClearUsedBefore->SetEnabled(ClearSince() > 0);
            break;
        case 'pcwh':
            break;
        case clearHistory: {
            std::string text = ClearSince() ? "Clear your history of " + ClearRangeText() + "?\n\nThe pages you visited "
                "then are forgotten, what you typed in forms then and the privacy statistics of those days. Bookmarks and open "
                "tabs are kept." : std::string("Clear your history?\n\nEvery page you have visited is forgotten, with the icons "
                "of sites you have not bookmarked, what you typed in forms and the privacy statistics. Bookmarks and open tabs "
                "are kept.");
            const auto which = HistoryToClear();
            const auto name = which.value_or(0) ? ContainerNameOf(*which) : std::string();
            if (which.value_or(0))
                text = "Clear the history of “" + name + (ClearSince() ? "” of " + ClearRangeText() : "”") + "?\n\nThe pages visited in "
                    "the container's tabs" + (ClearSince() ? " then" : "") + " are forgotten, and what was typed into forms there. Other "
                    "histories, bookmarks and open tabs are kept.";
            else if (which) text += "\n\nOnly the shared history is cleared. Containers with a history of their own keep it.";
            else if (const auto all = fProfile ? fProfile->ClearsHistoriesText() : std::string(); !all.empty()) text += "\n\n" + all;
            if (!which.value_or(0)) text += " Back and Forward lists in open tabs are cleared.";
            if (!fFormsSynced.empty() && !which.value_or(0)) text += "\n\n" + fFormsSynced;
            auto* alert = LossAlert("Clear history", text.c_str(),
                "Clear history");
            auto* confirmed = new BMessage(clearHistoryConfirmed);
            if (which) confirmed->AddUInt32("container", *which);
            alert->Go(new BInvoker(confirmed, this));
            break;
        }
        case clearHistoryConfirmed:
            if (message->GetInt32("which", 0) != 1) break;
            fDataStatus->SetText("Clearing history…");
            {
                BMessage request(kClearHistoryRequest);
                request.AddInt64("since", ClearSince());
                if (message->HasUInt32("container")) request.AddUInt32("container", message->GetUInt32("container", 0));
                fOwner.SendMessage(&request);
            }
            break;
        case clearCache: {
            fDataStatus->SetText("Clearing the cache…");
            BMessage request(kClearCacheRequest);
            request.AddInt64("since", ClearSince());
            fOwner.SendMessage(&request);
            break;
        }
        case clearSiteData: {
            const std::string text = ClearSince() ? "Clear the cookies and site data of " + ClearRangeText() + "?\n\n"
                + (fClearUsedBefore->Value() == B_CONTROL_ON
                    ? "Sites you used during this time lose their cookies, data and permissions, even if you used them earlier."
                    : "Only sites you first used during this time lose their cookies, data and permissions.")
                + " Sites you chose to keep signed in and extensions keep their data." : std::string("Clear cookies and site data?\n\nYou will be signed "
                "out of websites, and the data they keep on this computer is deleted. Extensions "
                "keep their own data.");
            auto* alert = LossAlert("Clear cookies and site data", text.c_str(),
                "Clear");
            alert->Go(new BInvoker(new BMessage(clearSiteDataConfirmed), this));
            break;
        }
        case clearSiteDataConfirmed:
            if (message->GetInt32("which", 0) != 1) break;
            fDataStatus->SetText("Clearing cookies and site data…");
            {
                BMessage request(kClearSiteDataRequest);
                request.AddInt64("since", ClearSince());
                request.AddBool("used_before", fClearUsedBefore->Value() == B_CONTROL_ON);
                fOwner.SendMessage(&request);
            }
            break;
        case forgetCertificates: {
            auto* alert = LossAlert("Forget trusted certificates", "Forget the certificates you chose to trust?\n\n"
                "Sites whose certificate Summit cannot verify, such as a router's own, will show the warning again.",
                "Forget");
            alert->Go(new BInvoker(new BMessage(forgetCertificatesConfirmed), this));
            break;
        }
        case forgetCertificatesConfirmed:
            if (message->GetInt32("which", 0) != 1) break;
            fOwner.SendMessage(kForgetCertificatesRequest);
            break;
        case kDataCleared: {
            const char* error = nullptr;
            const uint32 kind = message->GetInt32("kind", 0);
            if (message->FindString("error", &error) == B_OK && error)
                fDataStatus->SetText((std::string("Could not clear: ") + error).c_str());
            else fDataStatus->SetText(kind == kClearHistoryRequest ? "History cleared."
                : kind == kClearCacheRequest ? "Cache cleared."
                : kind == kForgetCertificatesRequest ? "Trusted certificates forgotten." : "Cookies and site data cleared.");
            if (kind == kClearCacheRequest) MeasureCache();
            if (kind == kClearSiteDataRequest || kind == kClearCacheRequest) RequestSiteData();
            break;
        }
        case cacheMeasured:
            fCacheInfo->SetText(("Cache: " + SizeLabel(message->GetUInt64("bytes", 0))).c_str());
            break;
        case kPreferencesUseCurrentPage:
            fHomeSent.reset();
            fHomeAsked = true;
            fOwner.SendMessage(kPreferencesUseCurrentPage);
            break;
        case kPreferencesState: {
            if (message->GetBool("has_protocol_handlers", false)) {
                std::vector<std::pair<std::string, std::string>> entries;
                const char* scheme = nullptr;
                const char* target = nullptr;
                for (int32 i = 0; message->FindString("protocol_scheme", i, &scheme) == B_OK
                    && message->FindString("protocol_target", i, &target) == B_OK; ++i) entries.emplace_back(scheme, target);
                ShowProtocolHandlers(entries);
            }
#if SUMMIT_MODERN_WEBKIT
            if (fBrowsing) fBrowsing->ShowState(*message);
            // The sites with their own protection choices (#319).
            if (auto* blocker = dynamic_cast<ContentBlockerPreferences*>(FindView("content-blocker"))) blocker->ShowState(*message);
            if (auto* containers = dynamic_cast<ContainerPreferences*>(FindView("Containers"))) containers->ShowState(*message);
#endif
            // The browser changed a setting (the current page, or View › Bookmarks Bar).
            const char* home = nullptr;
            if (message->FindString("home_url", &home) == B_OK && home) {
                // While somebody types here only a click on Use Current Page
                // replaces the text; an answer to what was typed a moment
                // ago never does (#1100).
                const bool typing = fHome->TextView()->IsFocus() && !fHomeAsked;
                const bool older = fHomeSent && *fHomeSent != home;
                if (!older) fHomeSent.reset();
                if (!older && !typing && Trim(fHome->Text()) != home) {
                    fHome->SetText(home);
                    ShowHomeHint();
                }
            }
            bool mcp = false;
            if (message->FindBool("mcp_enabled", &mcp) == B_OK) {
                fMcpEnabled->SetValue(mcp ? B_CONTROL_ON : B_CONTROL_OFF);
                fMcpNewToken->SetEnabled(mcp);
            }
            if (message->FindBool("mcp_local_only", &mcp) == B_OK) fMcpLocalOnly->SetValue(mcp ? B_CONTROL_ON : B_CONTROL_OFF);
            if (message->FindBool("mcp_private_windows", &mcp) == B_OK) fMcpPrivateWindows->SetValue(mcp ? B_CONTROL_ON : B_CONTROL_OFF);
            if (message->FindBool("mcp_ask_clients", &mcp) == B_OK) fMcpAskClients->SetValue(mcp ? B_CONTROL_ON : B_CONTROL_OFF);
            if (int32 approved = 0; message->FindInt32("mcp_approved_clients", &approved) == B_OK) fMcpForgetClients->SetEnabled(approved > 0);
            if (message->FindBool("automation_allowed", &mcp) == B_OK) fAutomationAllowed->SetValue(mcp ? B_CONTROL_ON : B_CONTROL_OFF);
            if (message->FindBool("extension_developer_mode", &mcp) == B_OK)
                fExtensionDeveloperMode->SetValue(mcp ? B_CONTROL_ON : B_CONTROL_OFF);
            if (int32 port = 0; message->FindInt32("mcp_port", &port) == B_OK && !fMcpPort->TextView()->IsFocus())
                fMcpPort->SetText(std::to_string(port).c_str());
            if (const char* status = nullptr; message->FindString("mcp_status", &status) == B_OK) {
                std::string text = std::string("Status: ") + status;
                if (message->GetBool("mcp_environment", false)) text += " (set by SUMMIT_MCP in the environment)";
                fMcpStatus->SetText(text.c_str());
                const bool running = std::string(status).rfind("Listening", 0) == 0;
                const char* endpoint = message->GetString("mcp_endpoint", "");
                if (std::string(fMcpEndpoint->Text()).rfind("Copied", 0) != 0 || !running)
                    fMcpEndpoint->SetText(running ? (std::string("Clients connect to ") + endpoint).c_str() : "");
                fMcpConfiguration = running ? message->GetString("mcp_configuration", "") : "";
                fMcpCopy->SetEnabled(running);
            }
            if (bool website = false; message->FindBool("website_colors", &website) == B_OK)
                fWebsiteColors->SetValue(website ? B_CONTROL_ON : B_CONTROL_OFF);
            bool vertical = false;
            if (message->FindBool("vertical_tabs", &vertical) == B_OK) {
                fVerticalTabs->SetValue(vertical ? B_CONTROL_ON : B_CONTROL_OFF);
#if SUMMIT_MODERN_WEBKIT
                fAddressInSidebar->SetEnabled(vertical);
                fSidebarSide->SetEnabled(vertical);
#endif
            }
            bool bar = false;
            if (message->FindBool("show_bookmarks_bar", &bar) == B_OK)
                fBookmarksBar->SetValue(bar ? B_CONTROL_ON : B_CONTROL_OFF);
            bool vpn = true;
            if (fVpnButton && message->FindBool("show_vpn_button", &vpn) == B_OK)
                fVpnButton->SetValue(vpn ? B_CONTROL_ON : B_CONTROL_OFF);
            if (message->HasBool("recent_tab_order"))
                fRecentTabOrder->SetValue(message->GetBool("recent_tab_order", false) ? B_CONTROL_ON : B_CONTROL_OFF);
            ShowTabPreferences(*message);
            bool background = true;
            if (message->FindBool("background_notifications", &background) == B_OK)
                fBackgroundNotifications->SetValue(background ? B_CONTROL_ON : B_CONTROL_OFF);
            bool updates = true;
            if (message->FindBool("check_for_updates", &updates) == B_OK)
                fCheckForUpdates->SetValue(updates ? B_CONTROL_ON : B_CONTROL_OFF);
            if (int64 checked = 0; message->FindInt64("last_update_check", &checked) == B_OK) ShowLastUpdateCheck(checked);
            const char* style = nullptr;
            if (message->FindString("interface_style", &style) == B_OK && style)
                (std::string(style) == "safari" ? fSafariStyle : fHaikuStyle)->SetValue(B_CONTROL_ON);
            if (bool bangs = true; message->FindBool("bangs", &bangs) == B_OK) {
                fBangs->SetValue(bangs ? B_CONTROL_ON : B_CONTROL_OFF);
                fBangsAI->SetEnabled(bangs);
            }
            if (bool ai = true; message->FindBool("bangs_ai", &ai) == B_OK) fBangsAI->SetValue(ai ? B_CONTROL_ON : B_CONTROL_OFF);
            if (const char* id = nullptr; message->FindString("private_search_engine", &id) == B_OK && id)
                for (int32 i = 0; auto* item = fPrivateSearchEngine->Menu()->ItemAt(i); ++i)
                    item->SetMarked(item->Message() && std::string(item->Message()->GetString("private_search_engine", "")) == id);
            const char* engine = nullptr;
            if (message->FindString("search_engine", &engine) == B_OK && engine)
                for (int32 i = 0; auto* item = fSearchEngine->Menu()->ItemAt(i); ++i)
                    item->SetMarked(item->Message() && std::string(item->Message()->GetString("search_engine", "")) == engine);
            int32 count = 0;
            if (message->FindInt32("history_count", &count) == B_OK) ShowHistoryCount(count);
            if (message->FindInt32("trusted_certificates", &count) == B_OK) ShowTrustedCertificates(count);
            if (bool enabled = true; fOwnConnectionsEnabled && message->FindBool("own_connections_enabled", &enabled) == B_OK)
                ShowOwnConnections(enabled, *message);
            if (bool https = true; fHttpsFirst && message->FindBool("https_first", &https) == B_OK)
                fHttpsFirst->SetValue(https ? B_CONTROL_ON : B_CONTROL_OFF);
            if (bool only = false; fHttpsOnly && message->FindBool("https_only", &only) == B_OK)
                fHttpsOnly->SetValue(only ? B_CONTROL_ON : B_CONTROL_OFF);
            if (bool hardened = false; fHardened && message->FindBool("hardened_everywhere", &hardened) == B_OK)
                fHardened->ItemAt(hardened ? 2 : message->GetBool("harden_unfamiliar", false) ? 1 : 0)->SetMarked(true);
            if (bool preload = true; fPreloadPages && message->FindBool("preload_pages", &preload) == B_OK)
                fPreloadPages->SetValue(preload ? B_CONTROL_ON : B_CONTROL_OFF);
            if (bool devices = true; fDeviceAccess && message->FindBool("device_access", &devices) == B_OK)
                fDeviceAccess->SetValue(devices ? B_CONTROL_ON : B_CONTROL_OFF);
            if (const char* policy = nullptr; fWebRTCPolicy && message->FindString("webrtc_ip_policy", &policy) == B_OK)
                for (int32 i = 0; auto* item = fWebRTCPolicy->ItemAt(i); ++i)
                    item->SetMarked(!std::strcmp(item->Message()->GetString("webrtc_ip_policy", ""), policy));
            if (bool lock = false; fVpnLock && message->FindBool("vpn_network_lock", &lock) == B_OK)
                fVpnLock->SetValue(lock ? B_CONTROL_ON : B_CONTROL_OFF);
            if (bool prevent = true; fPreventTracking && message->FindBool("prevent_cross_site_tracking", &prevent) == B_OK)
                fPreventTracking->SetValue(prevent ? B_CONTROL_ON : B_CONTROL_OFF);
            if (const char* controls = nullptr; fExtensionControls && message->FindString("extension_privacy_controls", &controls) == B_OK) {
                // Settings an extension's value overrides (privacy API, #449).
                const std::string text = controls ? controls : "";
                fExtensionControls->SetText(text.empty() ? "" : (text + "\nDisable or remove the extension in Extensions to use your own choice again.").c_str());
                if (fExtensionControls->IsHidden() != text.empty()) {
                    if (text.empty()) fExtensionControls->Hide(); else fExtensionControls->Show();
                }
            }
            if (fFingerprinting) fFingerprinting->ShowState(*message);
            if (fLinkPrivacy) fLinkPrivacy->ShowState(*message);
            if (fNetwork) fNetwork->ShowState(*message);
            if (fForgetting) fForgetting->ShowState(*message);
            if (const char* synced = nullptr; message->FindString("forms_synced", &synced) == B_OK) fFormsSynced = synced;
            if (bool show = true; fShowPrivacyStats && message->FindBool("show_privacy_stats", &show) == B_OK)
                fShowPrivacyStats->SetValue(show ? B_CONTROL_ON : B_CONTROL_OFF);
            if (fCookieSites && message->GetBool("has_cross_site_cookie_sites", false)) {
                std::vector<std::string> sites;
                const char* site = nullptr;
                for (int32 i = 0; message->FindString("cross_site_cookie_site", i, &site) == B_OK; ++i) sites.emplace_back(site);
                ShowCrossSiteCookieSites(sites);
            }
            if (message->GetBool("has_site_permissions", false)) {
                std::vector<SiteEntry> entries;
                const char* permission = nullptr;
                const char* origin = nullptr;
                bool allowed = false;
                for (int32 i = 0; message->FindString("site_permission", i, &permission) == B_OK
                    && message->FindString("site_origin", i, &origin) == B_OK
                    && message->FindBool("site_allowed", i, &allowed) == B_OK; ++i) {
                    int64 until = 0;
                    message->FindInt64("site_until", i, &until);
                    entries.push_back({permission, origin, allowed, until});
                }
                ShowSitePermissions(entries);
            }
            break;
        }
        case kMakeDefaultBrowser:
            fMakeDefault->SetEnabled(false);
            fDefaultInfo->SetText("Making Summit the default browser…");
            fOwner.SendMessage(kMakeDefaultBrowser);
            break;
        case kDefaultBrowserState: {
            const bool isDefault = message->GetBool("is_default", false);
            const std::string current = message->GetString("current", "");
            const char* error = nullptr;
            if (message->FindString("error", &error) == B_OK && error && *error) fDefaultInfo->SetText(error);
            else if (isDefault) fDefaultInfo->SetText("Summit is your default browser.");
            else if (current.empty()) fDefaultInfo->SetText("No default browser is set.");
            else fDefaultInfo->SetText(("Your default browser is " + current + ".").c_str());
            fDefaultInfo->SetToolTip("Web links and pages you open from other applications, Tracker and the "
                "command line open in the default browser.");
            fMakeDefault->SetEnabled(!isDefault);
            break;
        }
#if SUMMIT_MODERN_WEBKIT
        case kTorStateChanged:
            if (fTor) fTor->ShowTorState(nlohmann::json::parse(message->GetString("state", "{}"), nullptr, false));
            break;
#endif
        case kSettingsSearchChanged: case kSettingsSearchChosen: case kSettingsSearchReveal: case kSettingsSearchSeen:
        case kSettingsSearchFocus:
            SearchMessage(message);
            break;
#if SUMMIT_MODERN_WEBKIT
        case kSearchEnginesChanged: ShowSearchEngines(); break;
#endif
        case kShowPreferences:
            Activate();
            if (const char* setting = nullptr; message->FindString("setting", &setting) == B_OK) {
                // One setting, as if chosen in the search.
                BMessage chosen(kSettingsSearchChosen);
                chosen.AddString("id", setting);
                SearchMessage(&chosen);
                break;
            }
            if (message->HasString("tab")) fSearch->Clear();
            if (const char* tab = nullptr; message->FindString("tab", &tab) == B_OK && tab) {
                if (std::strcmp(tab, "tor") == 0) tab = "privacy";
                int32 index = 0;
                for (int32 i = 0; auto* item = fSections->ItemAt(i); ++i) {
                    if (std::strcmp(item->Message()->GetString("tab", ""), tab) == 0) {
                        index = i;
                        break;
                    }
                }
                fSections->ItemAt(index)->SetMarked(true);
                fPages->SetVisibleItem(index);
                FitSection(index);
#if SUMMIT_MODERN_WEBKIT
                // All sections attach before Preferences is shown. An early
                // keyring prompt can end up behind the new window and block
                // Sync. Load the selected list here, including recent imports.
                if (fBrowsing && std::strcmp(tab, "browsing") == 0) fBrowsing->ShowAccounts();
                if (auto* containers = dynamic_cast<ContainerPreferences*>(fSectionContents[index])) containers->MeasureData();
                if (fAutoFill && std::strcmp(tab, "autofill") == 0) fAutoFill->ShowCards();
#endif
            }
            break;
        case protocolSelected:
            fProtocolRemove->SetEnabled(fProtocols->CurrentSelection() != nullptr);
            break;
        case protocolRemove: {
            auto* row = fProtocols->CurrentSelection();
            if (!row) break;
            const auto index = fProtocols->IndexOf(row);
            if (index < 0 || static_cast<size_t>(index) >= fProtocolEntries.size()) break;
            BMessage remove(kProtocolHandlerRemove);
            remove.AddString("scheme", fProtocolEntries[index].first.c_str());
            fOwner.SendMessage(&remove);
            break;
        }
        case siteSelected: {
            auto* row = fSites->CurrentSelection();
            // The menu shows the selected answer's time (#344).
            if (const auto index = row ? fSites->IndexOf(row) : -1; index >= 0 && static_cast<size_t>(index) < fSiteEntries.size()) {
                const int64 left = fSiteEntries[index].until - static_cast<int64>(std::time(nullptr));
                fSiteDurations->ItemAt(fSiteEntries[index].until <= 0 ? 2 : left <= 24 * 3600 ? 0 : 1)->SetMarked(true);
            }
            fSiteAllow->SetEnabled(row != nullptr);
            fSiteBlock->SetEnabled(row != nullptr);
            fSiteRemove->SetEnabled(row != nullptr);
            break;
        }
        case siteAllow:
        case siteBlock:
        case siteRemove:
        case siteDurationChosen: {
            auto* row = fSites->CurrentSelection();
            if (!row) break;
            const auto index = fSites->IndexOf(row);
            if (index < 0 || static_cast<size_t>(index) >= fSiteEntries.size()) break;
            const auto& entry = fSiteEntries[index];
            BMessage change(kSitePermissionChange);
            change.AddString("permission", entry.permission.c_str());
            change.AddString("origin", entry.origin.c_str());
            change.AddInt32("state", message->what == siteAllow ? 1 : message->what == siteBlock ? 0
                : message->what == siteDurationChosen ? (entry.allowed ? 1 : 0) : -1);
            change.AddInt64("until", SiteDurationUntil());
            fOwner.SendMessage(&change);
            break;
        }
        default: BWindow::MessageReceived(message); break;
    }
}

void PreferencesWindow::DispatchMessage(BMessage* message, BHandler* handler)
{
#if SUMMIT_MODERN_WEBKIT
    // Recording a shortcut (#642): every key press is a candidate, Command+W too.
    if (fShortcuts && fShortcuts->Capturing() && message
        && (message->what == B_KEY_DOWN || message->what == B_UNMAPPED_KEY_DOWN)) {
        if (message->what == B_KEY_DOWN) fShortcuts->Capture(*message);
        return;
    }
#endif
    const bool key = message && message->what == B_KEY_DOWN;
    if (key && fSearch && fSearch->KeyDown(*message)) return;
    const BView* focus = CurrentFocus();
    BWindow::DispatchMessage(message, handler);
    // Tab (or an arrow key in a group) may lead to a control outside the
    // visible part of its page.
    if (key && CurrentFocus() != focus) ShowInPanel(CurrentFocus());
}

// The menus of engines, after the person's own changed (#721).
void PreferencesWindow::ShowSearchEngines()
{
    auto fill = [](BMenu* menu, uint32 what, const char* field, bool usual) {
        const auto* marked = menu->FindMarked();
        std::string chosen = usual ? CurrentSearchEngine().id : marked ? marked->Message()->GetString(field, "") : "";
        while (auto* item = menu->RemoveItem(static_cast<int32>(0))) delete item;
        auto add = [&](const std::string& name, const std::string& id) {
            auto* message = new BMessage(what);
            message->AddString(field, id.c_str());
            auto* item = new BMenuItem(name.c_str(), message);
            menu->AddItem(item);
            if (id == chosen) item->SetMarked(true);
        };
        if (!usual) add("Same as above", "");
        for (const auto& engine : SearchEngines())
            if (usual || !engine.id.starts_with("extension:")) add(engine.name, engine.id);
        if (!menu->FindMarked() && menu->ItemAt(0)) menu->ItemAt(0)->SetMarked(true);
    };
    fill(fSearchEngine->Menu(), searchChosen, "search_engine", true);
    fill(fPrivateSearchEngine->Menu(), privateSearchChosen, "private_search_engine", false);
}

// Search in Preferences (#727).
void PreferencesWindow::SearchMessage(BMessage* message)
{
    auto sectionIndex = [this](std::string_view id) -> int32 {
        for (int32 i = 0; auto* item = fSections->ItemAt(i); ++i)
            if (id == item->Message()->GetString("tab", "")) return i;
        return -1;
    };
    switch (message->what) {
    case kSettingsSearchFocus:
        fSearch->Field()->MakeFocus();
        fSearch->Field()->TextView()->SelectAll();
        break;
    case kSettingsSearchChanged: {
        const int32 section = std::max<int32>(0, fSections->IndexOf(fSections->FindMarked()));
        if (fSearch->Active()) {
            std::vector<std::pair<std::string, BView*>> sections;
            for (int32 i = 0; auto* item = fSections->ItemAt(i); ++i)
                sections.emplace_back(item->Message()->GetString("tab", ""), fSectionContents[i]);
            fSearch->Update(sections);
            fPages->SetVisibleItem(fPages->IndexOfView(fSearch));
        } else if (fPages->VisibleIndex() != section) fPages->SetVisibleItem(section);
        break;
    }
    case kSettingsSearchChosen: {
        const std::string id = message->GetString("id", "");
        const std::string command = message->GetString("command", "");
        const auto* setting = settings::Find(id);
        if (!setting && command.empty()) {
            // From the list itself.
            if (id.empty()) fSearch->ChooseCurrent();
            break;
        }
        if (const auto* before = settings::Find(fRevealing); before)
            if (const int32 index = sectionIndex(settings::SectionOn(*before, settings::kAirOS)); index >= 0)
                HighlightInPanel(fSectionContents[index], nullptr);
        const std::string_view section = setting ? settings::SectionOn(*setting, settings::kAirOS) : "shortcuts";
        if (sectionIndex(section) < 0) break;
        BMessage show(kShowPreferences);
        show.AddString("tab", std::string(section).c_str());
        PostMessage(&show);
        // The window takes the section's size first.
        fRevealing = id;
        fRevealingCommand = command;
        BMessage reveal(kSettingsSearchReveal);
        fRevealRunner = std::make_unique<BMessageRunner>(BMessenger(this), &reveal, 150000, 1);
        break;
    }
    case kSettingsSearchReveal: case kSettingsSearchSeen: {
#if SUMMIT_MODERN_WEBKIT
        if (!fRevealingCommand.empty()) {
            if (fShortcuts) fShortcuts->ShowCommand(fRevealingCommand);
            fRevealingCommand.clear();
            break;
        }
#endif
        const auto* setting = settings::Find(fRevealing);
        const int32 index = setting ? sectionIndex(settings::SectionOn(*setting, settings::kAirOS)) : -1;
        if (index < 0) break;
        if (message->what == kSettingsSearchSeen) {
            HighlightInPanel(fSectionContents[index], nullptr);
            break;
        }
        SettingsSearch::Reveal(fSectionContents[index], fRevealing);
        BMessage seen(kSettingsSearchSeen);
        fRevealRunner = std::make_unique<BMessageRunner>(BMessenger(this), &seen, 2000000, 1);
        break;
    }
    }
}

bool PreferencesWindow::QuitRequested()
{
    BMessage closed(kPreferencesClosed);
    closed.AddMessenger("window", BMessenger(this));
    fOwner.SendMessage(&closed);
    return true;
}
}

namespace summit {
void PreferencesWindow::SendTabPreferences()
{
    auto marked = [](BPopUpMenu* menu) -> const char* {
        const auto* item = menu->FindMarked();
        return item && item->Message() ? item->Message()->GetString("value", "") : "";
    };
    BMessage changed(kPreferencesChanged);
    changed.AddBool("share_tabs", fShareTabs->Value() == B_CONTROL_ON);
    changed.AddBool("tabs_return_to_opener", fReturnToOpener->Value() == B_CONTROL_ON);
    changed.AddBool("tabs_unread_badges", fUnreadBadges->Value() == B_CONTROL_ON);
    changed.AddInt32("tabs_close_unused_hours", atoi(marked(fCloseUnused)));
    changed.AddString("tabs_pinned_close", marked(fPinnedClose));
    changed.AddString("tabs_preview_click", marked(fPreviewClick));
    changed.AddBool("tabs_hover_cards", fHoverCards->Value() == B_CONTROL_ON);
    changed.AddBool("tabs_switcher_cards", fSwitcherCards->Value() == B_CONTROL_ON);
    changed.AddString("tabs_switch_to_open", marked(fSwitchToOpen));
    fOwner.SendMessage(&changed);
}

void PreferencesWindow::ShowTabPreferences(const BMessage& message)
{
    auto mark = [](BPopUpMenu* menu, const std::string& value) {
        for (int32 i = 0; auto* item = menu->ItemAt(i); ++i)
            if (item->Message() && value == item->Message()->GetString("value", "")) item->SetMarked(true);
    };
    bool flag = false;
    if (message.FindBool("share_tabs", &flag) == B_OK) fShareTabs->SetValue(flag ? B_CONTROL_ON : B_CONTROL_OFF);
    if (message.FindBool("tabs_return_to_opener", &flag) == B_OK) fReturnToOpener->SetValue(flag ? B_CONTROL_ON : B_CONTROL_OFF);
    if (message.FindBool("tabs_unread_badges", &flag) == B_OK) fUnreadBadges->SetValue(flag ? B_CONTROL_ON : B_CONTROL_OFF);
    if (message.FindBool("tabs_hover_cards", &flag) == B_OK) fHoverCards->SetValue(flag ? B_CONTROL_ON : B_CONTROL_OFF);
    if (message.FindBool("tabs_switcher_cards", &flag) == B_OK) fSwitcherCards->SetValue(flag ? B_CONTROL_ON : B_CONTROL_OFF);
    if (int32 hours = 0; message.FindInt32("tabs_close_unused_hours", &hours) == B_OK) mark(fCloseUnused, std::to_string(hours));
    if (const char* text = nullptr; message.FindString("tabs_pinned_close", &text) == B_OK && text) mark(fPinnedClose, text);
    if (const char* text = nullptr; message.FindString("tabs_preview_click", &text) == B_OK && text) mark(fPreviewClick, text);
    if (const char* text = nullptr; message.FindString("tabs_switch_to_open", &text) == B_OK && text) mark(fSwitchToOpen, text);
}
}
