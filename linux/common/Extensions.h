// Summit for Linux: WebExtensions, as the Android app has them
// (android/.../extensions/Extensions.kt): the engine's implementation, reached
// through webkit_summit_extensions_* (JSON requests and events, the messages
// air/OS's BWebKitContext documents), and the installed packages in the shared
// catalog (core/ExtensionCatalog, as air/OS keeps them). The browser answers
// the extensions' browser commands (tabs, windows, history, bookmarks, search)
// with its windows and the profile.
//
// The interfaces show the actions (toolbar buttons), their popups, the
// approval of a new extension's permissions and the list of extensions,
// through WindowDelegate (Browser.h).
#pragma once
#include "core/Address.h"
#include "core/BlockingRules.h"

#include "core/DownloadHistory.h"
#include "core/ExtensionCatalog.h"
#include "core/ExtensionPopup.h"
#include "core/ExtensionShortcut.h"

#include <nlohmann/json.hpp>
#include <wpe/webkit.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

// The engine supplies normalized sRGB colors as 0xRRGGBBAA.
struct ExtensionTheme {
    enum class Syntax { Gtk, Qt };
    std::map<std::string, uint32_t> colors;
    std::string frameImage;
    std::string rule(Syntax, const std::string& selector, const char* background, const char* foreground) const;
};

class Extensions {
public:
    // An installed extension, as the catalog records it, and whether it runs.
    struct Installed {
        std::string identifier, name, version, path;
        summit::InstalledExtension entry;
        std::optional<summit::SearchEngine> searchProvider;
        bool loaded = false;
        std::string error;
        // Its pages' address (chrome-extension://ID/ ...), once loaded.
        std::string baseURL, startupURL;
        // Its sidebar (Firefox's sidebar_action, Chrome's side_panel), as
        // the engine read it at load: the page and its title.
        std::string sidebarURL, sidebarTitle;
        void setBaseURL(std::string);
    };
    // An extension's toolbar action (browser_action, action, page_action) for
    // a window's shown tab. Icons are unpremultiplied BGRA, 16 and 32 pixels
    // square (empty when the extension has none); colors are 0xRRGGBBAA.
    struct Action {
        std::string extension, name, title, badge, area;
        uint64_t loadIdentifier = 0, page = 0;
        bool enabled = true, hasPopup = false;
        uint32_t badgeBackground = 0, badgeText = 0;
        std::vector<uint8_t> icon16, icon32;
    };
    // A package waiting for the person to approve its permissions.
    struct Pending {
        std::string token, name, version;
        std::vector<std::string> permissions, origins;
        nlohmann::json details;
        std::string package, source;
        uint64_t order = 0;
    };
    // An extension's item of a context menu: a separator, a submenu (items) or
    // an item to perform (token).
    struct MenuItem {
        std::string title;
        bool separator = false, enabled = true, checkable = false, checked = false;
        uint64_t token = 0;
        std::vector<MenuItem> items;
    };
    struct ExtensionMenu {
        std::string name;
        std::vector<MenuItem> items;
    };
    // An action's popup: the page the engine asked for, which an interface shows.
    struct Popup {
        std::string extension, context, title;
        WebKitWebView* view = nullptr; // owned
        Window* window = nullptr;
        extensionpopup::Fitting fit;
        std::string asked { }; // the size its page last asked for, see followPopup
        unsigned question = 0;
    };

    explicit Extensions(Browser&);
    ~Extensions();

    // Starts extensions for the browser's normal session; before its first page.
    void openAtStartup(std::function<void(const std::string&)>);
    void start(WebKitNetworkSession*, const std::filesystem::path& storage, const std::filesystem::path& catalog);
    bool ready() const { return fReady; }
    // Safe Mode (#628): before start, the installed extensions are not
    // loaded (nor updated) for this run; the host still starts (containers
    // need it). turnOnAfterSafeMode loads them as a start does.
    void setSafeMode(bool on) { fSafeModeOff = on; }
    // Whether an extension that may block has its rules not working yet: at a
    // start (#1072), after installing it, turning it on or an update (#1213).
    // inPrivate: only those private windows have.
    bool blockingRulesPending(bool inPrivate);
    // Whether pages wait for them after a start or turning one on, for a limited time
    // (summit::PagesWaitForRules). When that ends without rules, the log says so.
    bool pagesWaitForRules(bool inPrivate);
    // A line for the site panel while an extension's changed rules are being
    // compiled and the old ones still apply (#1072); empty otherwise. The
    // windows' blockingChange() is called until it is over.
    std::string blockingChangeText(bool inPrivate);
    // Why an extension's blocking rules are not in force (#1276): for its row
    // in the list; empty when they are.
    std::string blockingFaultReason(const std::string& identifier) const;
    // The person closed the windows' notice of it. For this run, until there
    // is another fault.
    void dismissBlockingFaults();
    // A page came: what the rules' state is now. An extension may have changed
    // them since; asked every few seconds at most.
    void lookForBlockingFaults();
    bool offForSafeMode() const { return fSafeModeOff; }
    void turnOnAfterSafeMode();
    // A synchronous request of the extension host (the browser's own
    // container changes, #634/#635: createContainer, updateContainer,
    // removeContainer); {} before start.
    nlohmann::json hostRequest(nlohmann::json request) { return call(std::move(request)); }
    // Compatibility mode (#628): no extension runs on site (a host name
    // covering its subdomains) while off; its pages get them back as they
    // load again.
    void setExtensionsOffForSite(const std::string& site, bool off);
    // The private windows' session was made: its pages get the extensions
    // allowed in private browsing (before its first page), and the proxy an
    // extension set for private windows. nullptr: it went with its windows.
    void privateSessionCreated(WebKitNetworkSession*);
    // A container's session (#528): the profile's extensions and proxy.
    void containerSessionCreated(WebKitNetworkSession*);
    // Whether an extension may run in private windows (the list's switch).
    // The extension list's on/off switch: one Summit turned off as malicious
    // (#447) and turned on again by the person stays on, as on air/OS.
    void setEnabledByPerson(const std::string& identifier, bool enabled);
    void setAllowedInPrivate(const std::string& identifier, bool allowed);
    // Whether a store extension installs its new versions by itself (the
    // list's "Update automatically", as air/OS's): off, it is updated only
    // by Check for Updates. One added from a file has no store to ask.
    void setAutoUpdate(const std::string& identifier, bool automatic);

    const ExtensionTheme& defaultTheme() const { return fDefaultTheme; }
    const std::vector<Installed>& installed() const { return fInstalled; }
    bool anyLoaded() const;
    // Looks for newer versions of the extensions from the Chrome Web Store and
    // Firefox Add-ons now (also done a few minutes after start, then daily).
    void checkForUpdates() { updateRound(true); }
    // A newer version that asks for more access than the person approved
    // waits for approveUpdate() (#481); access says what it adds, in words.
    struct WaitingUpdate {
        std::string identifier, name, version;
        std::vector<std::string> access;
        std::shared_ptr<summit::StagedExtensionPackage> staged;
        std::string fingerprint;
    };
    const std::vector<WaitingUpdate>& waitingUpdates() const { return fWaitingUpdates; }
    const WaitingUpdate* waitingUpdate(const std::string& identifier) const;
    void approveUpdate(const std::string& identifier);

    // Site access (#446), as air/OS's Extensions window: the sites an
    // extension asks for (requested), those it may read and change now
    // (granted: origin, expiry in ms since 1970 or 0 for always), and its
    // permissions (userScripts has a switch of its own, off at install).
    struct SiteAccess {
        std::vector<std::string> requested, permissions;
        std::vector<std::pair<std::string, double>> granted;
        // Permissions the person allowed later (#1055), beyond the installed ones.
        std::vector<std::string> added;
        bool userScriptsRequested = false;
        std::string error;
        // "click" (when the person clicks it), "sites" (the granted ones), "all".
        std::string mode() const;
    };
    // The last state the engine gave; nullptr until it answers (asked here
    // for a running extension). The interfaces hear extensionsChanged().
    const SiteAccess* siteAccess(const std::string& identifier);
    void setSiteAccessMode(const std::string& identifier, const std::string& mode);
    // A site the person typed (example.com, or an address): it may read and
    // change it, for a day or always.
    void allowSite(const std::string& identifier, const std::string& site, bool oneDay);
    void revokeSite(const std::string& identifier, const std::string& origin);
    void setUserScriptsAllowed(const std::string& identifier, bool allowed);
    // Takes one of SiteAccess::added back.
    void revokePermission(const std::string& identifier, const std::string& permission);
    // "Read and change bookmarks"; the name itself of one without words.
    static std::string permissionText(const std::string& permission);
    // The actions of a window's shown tab, as the engine last reported them.
    const std::vector<Action>& actions(const Window&) const;
    const std::optional<Pending>& pending() const { return fPending; }
    bool popupPreparingRules();
    const Popup* popup() const { return fPopup.get(); }

    // Extension sidebars (#389, as air/OS's): one a window, beside its pages
    // (View › Sidebar, sidebarAction, sidePanel); none in private and Tor
    // windows, pop-ups and web apps. The interface shows the view
    // WindowDelegate::sidebarChanged gives it.
    struct Sidebar {
        std::string extension, url, title;
    };
    std::vector<Sidebar> sidebars() const;
    bool sidebarAllowed(const Window&) const;
    // The extension's sidebar in the window: opened, or closed when shown.
    void toggleSidebar(Window&, const std::string& extension);
    void closeSidebar(Window&);
    std::string shownSidebar(const Window&) const;
    // The session's sidebar: the one shown, or one to restore once its
    // extension loads (air/OS's RestoreSidebar).
    std::string sessionSidebar(const Window&) const;
    void restoreSidebar(Window&, const std::string& extension);

    // Installing: a package file (.xpi, .crx, .zip), or the extension a store
    // page shows. The person then approves its permissions (approve()), in
    // the window given.
    void install(const std::filesystem::path& package, Window* from);
    // The same without the review, granting what it asks for (MCP
    // install_extension, SUMMIT_TEST_INSTALL); privateWindows: allowed there.
    void installWithoutReview(const std::filesystem::path& package, bool privateWindows);
    // Whether an extension is being added (read, checked or approved).
    bool installing() const { return fPending || fStaged; }
    void installFromStore(const std::string& pageUrl, Window* from);
    void approve(bool allow);
    void remove(const std::string& identifier);
    // What a package asks for, in words (one line each), for the approval.
    static std::vector<std::string> describeAccess(const Pending&);

    // Tabs, pages and navigation: the engine learns the windows' tabs soon
    // after they change (coalesced), or now.
    void syncTabsSoon();
    // first: a window told before the others. A window that has a page the
    // engine knows in another one comes before that one in any case: it sees
    // a move then, rather than a closed tab and a new one (#805).
    void syncTabs(Window* first = nullptr, Tab* moved = nullptr);
    // A tab got a page. The engine must know its tab before the page says
    // anything: a message of its content scripts has no sender.tab otherwise,
    // and Dark Reader then leaves the page as it is (#1045).
    void announcePageSoon();
    // A window went: its tabs and actions are forgotten.
    void windowClosed(Window&);
    uint64_t pageIdentifier(WebKitWebView*) const;
    // Names the URL the next page made will show; true when it is an
    // extension's page (made with its configuration).
    WebKitWebView* makeOptionsView(const std::string& extension, const std::string& url);
    bool preparePage(const std::string& url, bool popup = false, uint64_t openerCommand = 0, bool privateTab = false);
    // After a page loaded: the store card on an extension's store page.
    void updateStoreOffer(Tab&);
    void readerPageChanged(Tab&, bool finished);
    // Reader view (the toolbar's button, tabs.toggleReaderMode): extracts the
    // page's article and shows it, or goes back to the page from it. done
    // gets an error message, "" when it worked.
    void toggleReader(Tab&, std::function<void(const std::string&)> done);
    // A link of the store card (summit-extension:...); true when it was one.
    bool storeOfferChosen(Tab&, const std::string& url);
    void historyVisited(const std::string& url);
    void bookmarksChanged();
    // A tab was pinned or unpinned (Tab.pinned).
    void tabPinnedChanged(Tab&);
    // The recently closed tabs and windows changed (sessions.onChanged).
    void sessionsChanged();
    // A download of a normal window's page ("started", "progress",
    // "finished"), for chrome.downloads. id is the Downloads item's.
    void pageDownload(const char* event, uint64_t id, const summit::DownloadRecord&, bool isPrivate);
    // Whether an extension asked the browser to hide its own downloads UI
    // (downloads.setUiOptions): the panel does not open for new downloads.
    bool downloadUIHidden() const;

    // Actions and popups.
    void refreshActions();
    void activate(const Action&, Window&);
    // The person closed the popup, or it closed itself.
    void closePopup();
    // Runs an extension's keyboard command (commands API) in a window.
    void performCommand(const std::string& extension, const std::string& command, Window&);
    // The loaded extensions' commands and the keys each ended up with (none
    // when Summit or an earlier command has them).
    const std::vector<summit::ExtensionCommandBinding>& commands() const { return fCommands; }
    // Asks the engine for the commands again (after loading or unloading, and
    // when the keys of Summit's commands changed).
    void refreshCommands(std::function<void()> done = {});
    // Preferences › Shortcuts › Extensions (#952, ExtensionKeys.cpp). What of
    // Summit has the keys, or "".
    std::string keysUsedBy(const summit::ExtensionShortcutKeys&) const;
    static std::string keysLabel(const summit::ExtensionShortcutKeys&);
    // Whether this engine can keep other keys for a command: one from before
    // setCommandShortcut only lists them.
    bool canSetCommandKeys();
    // What went wrong, from the engine's answer; "" for nothing. Its fields
    // are lists of values, not the values.
    static std::string replyProblem(const nlohmann::json& reply);
    // New keys for a command ("" for none, nullopt for the extension's own).
    // done once commands() has them, or with what went wrong.
    void setCommandKeys(const std::string& extension, const std::string& command, const std::optional<std::string>& shortcut,
        std::function<void(const std::string& error)> done);
    // A key press in a window (Ctrl is ExtensionShortcutKeys::Command, Alt is
    // Control): runs the command it is the shortcut of; false for none.
    bool handleShortcut(const summit::ExtensionShortcutKeys&, Window&);
    bool hasShortcut(const summit::ExtensionShortcutKeys&) const;

    // Context menus: the extensions' items of the menu that just opened.
    std::vector<ExtensionMenu> contextMenuItems();
    void performContextMenuItem(uint64_t token);
    void contextMenuClosed();

    // chrome.idle: input (at most every 5 s) and the screen lock.
    void noteUserActivity();
    void setScreenLocked(bool);

    // Known-malicious extensions (#447): the list is fetched once a day; a
    // listed extension cannot be installed and an installed one is turned
    // off (its Installed::entry.blockReason says why).
    void checkBlocklist();
    // Both daily checks, if due: after they waited for a window (#831).
    void scheduledChecks()
    {
        checkBlocklist();
        updateRound(false);
    }
    // Status of the last installation or removal, for the interface.
    const std::string& status() const { return fStatus; }

    // Supply the user's choice for privacy.network.webRTCIPHandlingPolicy.
    void updateWebRTCPolicy();
    bool controlsProxy(bool isPrivate) const { return !proxyValue(isPrivate).empty(); }
    // proxy.settings of the extension that controls the proxy (JSON, "" for
    // none), of the normal windows or the private ones.
    const std::string& proxyValue(bool isPrivate) const { return isPrivate ? fProxyPrivate : fProxyRegular; }

private:
    using Reply = std::function<void(const nlohmann::json& fields)>;
    nlohmann::json call(nlohmann::json request, Reply = nullptr);
    void onEvent(const nlohmann::json&);
    void browserCommand(const nlohmann::json& fields);
    void reloadCatalog();
    void loadNextAtStartup();
    void nameTabsAtStartup();
    void listTabsToName();
    bool nameNextTabs();
    void nameTab(Tab&);
    void loadInstalled(const std::string& identifier, std::function<void()> done);
    void prepareStaged(const nlohmann::json& staged);
    void showPopup(const nlohmann::json& fields);
    void destroyPopup();
    // permissions.request() (#1055): a question over the window in use.
    void askPermissions(const nlohmann::json& fields);
    void dismissPermissionQuestion();
    void followPopup();
    void showNotification(const nlohmann::json& fields);
    void notificationAction(uint32_t id, const std::string& action);
    void notificationClosed(uint32_t id, uint32_t reason);
    void applyProxy(const nlohmann::json& fields);
    // Browser commands answered here: respond(status, data, error).
    using Respond = std::function<void(const char* status, const std::string& data, const std::string& error)>;
    // Updates (#481), as air/OS's ExtensionUpdater with core/ExtensionUpdateCheck.
    struct FoundUpdate {
        std::string identifier, name, version;
        std::shared_ptr<summit::StagedExtensionPackage> staged;
        // Approval is for the specific package the person reviewed.
        std::string approvedFingerprint;
    };
    void updateRound(bool manual, const std::string& only = { });
    void installNextUpdate();
    void answerUpdate(const std::string& identifier, const char* status, const std::string& version = { });
    void managementCommand(const nlohmann::json& fields, Respond);
    using TabCommandResponse = std::function<void(const char*, const std::vector<uint64_t>&, const std::string&, const std::string&)>;
    void sessionsCommand(const nlohmann::json& fields, const TabCommandResponse&);
    void browsingDataCommand(const nlohmann::json& fields, Respond);
    void downloadsUICommand(const nlohmann::json& fields, Respond);
    void tabsCommand(const nlohmann::json& fields, Respond);
    // tabs.group/ungroup and tabGroups.update/move, as air/OS's TabGroupsCommand.
    void tabGroupsCommand(const nlohmann::json& fields, Respond);
    nlohmann::json managementInfo(const Installed&) const;
    void setEnabled(std::string identifier, bool enabled, std::function<void(bool done)>);
    void reportExtensionChange(const char* event, const Installed&);
    void openDownload(const nlohmann::json& fields);
    void refreshActions(Window&);
    void watchScreenLock();
    void reportCatalog();
    void setStatus(const std::string&);
    void notifyChanged();
    void enforceBlocks();
    void notifyDesktop(const std::string& title, const std::string& body);
    void forwardBookmarkEvents(const nlohmann::json& events);
    void evaluateReader(Tab&, bool extract, std::function<void(const std::string&)> done = {});
    std::vector<summit::ExtensionCommandBinding> fCommands;
    void reportReader(Tab&, bool available, bool active);
    // An article found on a page whose site is always shown in Reader view
    // (#639): Reader view, once per page.
    void readerAlways(Tab&);
    Tab* tabForPage(uint64_t page) const;
    std::vector<Tab*> tabsNamed(const nlohmann::json& fields, const char* field) const;
    Window* windowById(uint64_t) const;
    Window* windowNamed(const nlohmann::json& fields, const char* field) const;
    // The window extensions act in when they name none: the focused normal one.
    Window* currentWindow() const;
    uint64_t pageOf(const Tab&) const;
    bool takesPage(const Window&) const;
    void reportTabs(Window* first, Tab* moved, bool placeholders);
    Installed* findInstalled(const std::string& identifier);
    nlohmann::json bookmarkEventsJson();

    static void sink(const char* json, void* self);

    Browser& fBrowser;
    ExtensionTheme fDefaultTheme;
    bool fReady = false;
    bool fSafeModeOff = false;
    std::string fWebRTCPolicy;
    std::map<uint64_t, std::vector<std::string>> fWindowCloseCommands;
    std::unique_ptr<summit::ExtensionCatalog> fCatalog;
    // The extensions folder (catalog's parent): the blocklist's copy (#447).
    std::filesystem::path fRoot;
    guint fBlocklistSource = 0;
    guint fUpdateSource = 0;
    bool fUpdating = false;
    std::vector<FoundUpdate> fUpdateQueue;
    std::vector<WaitingUpdate> fWaitingUpdates;
    // note: what the list says once the engine answered (else nothing).
    void changeSiteAccess(const std::string& identifier, const nlohmann::json& changes, const std::string& note = { });
    void forgetSiteAccess(const std::string& identifier);
    std::map<std::string, SiteAccess> fSiteAccess;
    std::map<std::string, bool> fSiteAccessAsked;
    std::map<std::string, std::vector<Respond>> fUpdateAnswers;
    std::map<std::string, int64_t> fUpdateRequested;
    bool fBlocklistFetching = false;
    // The package being added (the worker of a store download makes it).
    std::shared_ptr<summit::StagedExtensionPackage> fStaged;
    std::vector<Installed> fInstalled;
    std::map<uint64_t, std::vector<Action>> fActions; // by window
    std::optional<Pending> fPending;
    uint64_t fApprovalWindow = 0;
    std::map<uint64_t, uint64_t> fReportedActive; // window: its shown page, as last told
    std::map<uint64_t, uint64_t> fReportedWindows; // page: its window, as last told
    std::vector<uint64_t> fClosedWindows; // gone with a tab of theirs in another: told after it
    std::shared_ptr<std::atomic<bool>> fStoreCancelled = std::make_shared<std::atomic<bool>>(false);
    std::unique_ptr<Popup> fPopup;
    // Each window's sidebar: the extension shown and its view (a reference),
    // and what sidebarAction.setPanel / setTitle changed (by extension; the
    // tab panels while their tab is shown).
    struct WindowSidebar {
        std::string extension;
        WebKitWebView* view = nullptr;
        std::map<std::string, std::pair<std::string, std::string>> overrides;
        std::map<std::string, std::string> tabPanels;
        std::string restore;
    };
    std::map<uint64_t, WindowSidebar> fSidebars;
    std::pair<std::string, std::string> sidebarPage(const Window&, const std::string& extension, bool withTab = true) const;
    void openSidebar(Window&, const std::string& extension);
    void sidebarEvent(Window&, const std::string& extension, const char* event, const std::string& url);
    void pruneSidebars();
    void restoreSidebars();
    std::string fStatus;
    uint64_t fNextRequest = 1;
    std::map<uint64_t, Reply> fReplies;
    std::string fPermissionQuestion; // the engine's name for the open one
    std::function<void()> fClosePermissionQuestion;
    std::vector<std::string> fStartupQueue;
    struct PendingRules {
        gint64 since = 0;
        gint64 loaded = 0; // when it had loaded; 0 while it loads at a start
        int64_t waited = 0; // since then, in milliseconds, without the time in which the window was blocked
        summit::RulesClock clock { 0 };
        std::optional<bool> compiling; // whether the engine compiles them; nothing from an older one
        bool pagesWait = false; // expected before loading the extension
        gint64 lastTurn = 0; // when its time was over: what then waited for the main thread goes first
        summit::RulesProgress progress(gint64 now) const
        {
            return { (now - since) / 1000, loaded ? std::optional(waited) : std::nullopt, false, compiling };
        }
    };
    std::map<std::string, PendingRules> fRulesPending; // blockingRulesPending()
    // Earlier rules are in force, and what becomes of the newest is still to
    // come (#1276).
    std::set<std::string> fRulesFollowed;
    guint fRulesSource = 0, fRulesLastTurn = 0;
    guint fChangeSource = 0; // blockingChangeText()
    std::map<std::string, summit::BlockingFault> fBlockingFaults, fDismissedFaults, fShownFaults;
    gint64 fFaultsLooked = 0;
    // The engine's answer to "rulesInForce". True for a new state.
    bool noteBlockingFault(const Installed&, const nlohmann::json& answer);
    std::vector<summit::BlockingFault> blockingFaults(bool inPrivate, bool dismissed) const;
    void expectRules(const std::string& identifier, bool beforeLoad = false);
    void checkPendingRules();
    void followRules();
    void updateRulesNotice();
    int fStartupLoading = 0;
    // The tabs still without a placeholder at a start, the next one last, and
    // the extensions that load once each has one (#1311).
    std::vector<uint64_t> fTabsToName;
    bool fTabsListed = false;
    guint fNameSource = 0;
    std::map<std::string, std::function<void(bool wanted)>> fAfterTabs;
    std::function<void(const std::string&)> fOpenAtStartup;
    void finishStartup();
    void rememberActionArea(const std::string& identifier, const std::string& area);
    int64_t fLastActivityReport = 0;
    std::string fStoreOfferToken;
    std::map<std::string, std::optional<nlohmann::json>> fFirefoxItems;
    std::filesystem::path fTemporary;
    guint fSyncSource = 0;
    guint fAnnounceSource = 0;
    // Notifications shown through org.freedesktop.Notifications: their ids
    // and what they are (extension, notification).
    GDBusConnection* fBus = nullptr;
    std::map<uint32_t, std::pair<std::string, std::string>> fNotifications;
    std::vector<guint> fBusSignals;
    // proxy.settings: the controlling extensions' values (JSON, "" for none).
    std::string fProxyRegular, fProxyPrivate;
    WebKitNetworkSession* fPrivateSession = nullptr;
    // downloads.setUiOptions({enabled: false}), by extension.
    std::map<std::string, bool> fDownloadUIHidden;
    // SUMMIT_TEST_INSTALL: the package being added without asking.
    bool fTestInstall = false, fTestInstallPrivate = false;
    // SUMMIT_TEST_SITE_ACCESS: the change for the test-installed extension.
    std::pair<std::string, std::string> fTestSiteAccess;
    struct BookmarkReporter;
    std::unique_ptr<BookmarkReporter> fBookmarkReporter;
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};

} // namespace summit::desktop
