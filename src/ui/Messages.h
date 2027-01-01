#pragma once
#include <SupportDefs.h>
namespace summit {
constexpr uint32 kFinishHistorySwipe = 'swpe';
constexpr uint32 kNavigate = 'navi';
constexpr uint32 kNewTab = 'ntab';
constexpr uint32 kCreateTabOnApp = 'atap';
constexpr uint32 kCloseTab = 'ctab';
constexpr uint32 kRequestWindowClose = 'rwcl';
constexpr uint32 kWindowReadyToClose = 'wrcl';
constexpr uint32 kSelectTab = 'stab';
constexpr uint32 kBack = 'back';
constexpr uint32 kForward = 'frwd';
constexpr uint32 kScrollToTop = 'sctp', kScrollToBottom = 'scbt';
// The Back or Forward button's menu of the tab's history ("forward" bool,
// "where" screen point), and an entry chosen from it or from the History
// menu ("tab" int64, "item" uint64: BWebKitView::GoToBackForwardItem).
constexpr uint32 kBackForwardMenu = 'bfmn';
constexpr uint32 kGoToHistoryItem = 'gthi';
constexpr uint32 kReload = 'reld';
constexpr uint32 kStopLoading = 'rlst';
constexpr uint32 kReloadOrStop = 'rlos'; // the toolbar's button
constexpr uint32 kHome = 'home';
constexpr uint32 kFocusAddress = 'fadr';
// The keyboard goes back to the page (Escape in the tabs or the bookmarks bar).
constexpr uint32 kFocusPage = 'fcpg';
// The tab strip or the bookmarks bar has the keyboard on an item: its name
// ("text") for the status line; without it the keyboard left (#1049).
constexpr uint32 kStripItemFocused = 'sifc';
// The address field's text changed (BTextControl modification message).
constexpr uint32 kAddressModified = 'admo';
constexpr uint32 kAddressUndo = 'adun', kAddressRedo = 'adre';
// A row of the address field's suggestion list was clicked ("index", "url").
constexpr uint32 kSuggestionChosen = 'sgch';
// A secondary click on a page: "url", "where" and "removable". What its
// menu then sends: "url" and "never" (#1365).
constexpr uint32 kSuggestionMenu = 'sgmn', kRemoveSuggestion = 'sgrm';
// After a click: closes the suggestion list if the field lost the focus.
constexpr uint32 kAddressFocusCheck = 'adfc';
// Test input for the address field (needs SUMMIT_ENABLE_INPUT_SYNTHESIS=1):
// "text" is typed into the field as key presses, or "key" ("down", "up",
// "enter", "escape", "backspace") is pressed; "select_all" first selects the
// field's text. The reply describes the field and its suggestion list.
constexpr uint32 kTypeInAddress = 'tyad';
constexpr uint32 kBookmark = 'bkmk';
constexpr uint32 kShowBookmarks = 'sbkm';
constexpr uint32 kShowHistory = 'shis';
// History › Show Privacy Report (#342).
constexpr uint32 kShowPrivacyReport = 'sprv';
constexpr uint32 kOpenBookmark = 'obkm';
constexpr uint32 kAddToBookmarksBar = 'abkb';
constexpr uint32 kRemoveFromBookmarksBar = 'rbkb';
constexpr uint32 kRemoveBookmark = 'dbkm';
constexpr uint32 kBookmarkButton = 'bkbt';
constexpr uint32 kToggleBookmarksBar = 'tbkb';
constexpr uint32 kToggleVerticalTabs = 'tvtb';
// Toggles the tab sidebar's collapsed state; with "collapsed" (bool) sets it
// (the sidebar's edge was dragged past its minimum).
constexpr uint32 kCollapseVerticalTabs = 'tcvt';
// The tab sidebar's edge was let go: "width" (int32, points at 100 %).
constexpr uint32 kVerticalTabsWidth = 'tvtw';
// The sidebar to the "side" ("left" or "right"), or to the other one.
constexpr uint32 kSidebarSide = 'tsbs';
// A small window (#1371): the menu of the spaces for Open in Main Window, and
// the time to look whether it was left alone long enough to close.
constexpr uint32 kSmallWindowSpaces = 'tsws';
constexpr uint32 kSmallWindowIdle = 'tswi';
// View › Compact Mode and Focus Mode (#630); the timer of their edge
// rests and of their checks while the chrome is revealed.
constexpr uint32 kToggleCompactMode = 'cmpm';
constexpr uint32 kToggleFocusMode = 'fcsm';
constexpr uint32 kChromeTimer = 'cmck';
// Bookmarks and folders by "id" (int64, Bookmarks' node ids), to the window.
// Edit: opens the editor ("id"; without one the current page's bookmark).
constexpr uint32 kEditBookmark = 'edbk';
// The editor for a new folder in "folder" (default Other Bookmarks).
constexpr uint32 kNewBookmarkFolder = 'nbkf';
// The editor for bookmarking the current page in a folder of one's choice.
constexpr uint32 kAddBookmarkToFolder = 'abkf';
// Deletes "id"; a folder with bookmarks in it is confirmed first (the
// alert answers with kDeleteBookmarkReply, "which" and "id").
constexpr uint32 kDeleteBookmarkNode = 'dlbk';
constexpr uint32 kDeleteBookmarkReply = 'dlbr';
// The editor's answer: "mode" (BookmarkEditor::Mode), "id", "title", "url",
// "folder".
constexpr uint32 kBookmarkEdited = 'bked';
// Moves "id" into "folder" before its child at "index" (absent: at the end).
constexpr uint32 kMoveBookmark = 'mvbk';
// A page dropped on the bookmarks bar ("url", "title"): bookmarked in
// "folder" at "index", or moved there when it already is.
constexpr uint32 kDropBookmark = 'drbk';
// Opens every bookmark of folder "id" in new tabs.
constexpr uint32 kOpenBookmarkFolder = 'obkf';
// File › Import Bookmarks and History…, File › Export Bookmarks… (the save
// panel answers with kExportBookmarksChosen: "directory", "name").
constexpr uint32 kImportBookmarks = 'imbk';
constexpr uint32 kExportBookmarks = 'exbk';
constexpr uint32 kExportBookmarksChosen = 'exbc';
constexpr uint32 kExportSpaces = 'exsp', kExportSpacesChosen = 'exsc'; // the same for File › Export spaces… (#1363)
// The import window's worker is done: "message" (what to show), "error" (bool).
constexpr uint32 kBookmarkImportDone = 'imdn';
constexpr uint32 kClearHistory = 'clhi';
constexpr uint32 kClearHistoryReply = 'clhr';
constexpr uint32 kShowPreferences = 'pref';
constexpr uint32 kPreferencesChanged = 'prch';
constexpr uint32 kCheckProxyTimeZone = 'pzck';
constexpr uint32 kPreferencesUseCurrentPage = 'prcp';
constexpr uint32 kPreferencesState = 'prst';
constexpr uint32 kPreferencesClosed = 'prcl';
// Preferences › General › Default browser: make Summit the system's browser
// (to the application), and what the system uses now (to the Preferences
// window: "is_default", "current" the name of the browser in use, "error").
constexpr uint32 kMakeDefaultBrowser = 'dfbr';
constexpr uint32 kDefaultBrowserState = 'dfbs';
// Preferences › History and Data, sent to the application; it answers the
// window with kDataCleared ("kind": the request, "error" on failure).
constexpr uint32 kClearHistoryRequest = 'pclh';
constexpr uint32 kClearCacheRequest = 'pclc';
constexpr uint32 kClearSiteDataRequest = 'pcld';
// Forget This Site… (#328, shield panel and tab menu): "site", all of its
// data, history and choices; and a window's sites open in tabs ("site",
// "window" its messenger, "closed" when it goes) for Forget when closed.
constexpr uint32 kForgetSite = 'pfgs';
// Before the data goes the site's pages end (BrowserWindowSiteStopping.cpp).
// The application asks every normal window, "step" by step ("token", "site"),
// and each answers with kSiteStepDone ("token", "step").
constexpr uint32 kSiteStep = 'fgst';
constexpr uint32 kSiteStepDone = 'fgsd';
enum : int32 {
    kSiteProcesses, // answers "process" (int32): those with other sites' tabs
    kSiteStop, // "process": the ones of every window
    kSiteStart,
};
constexpr uint32 kOpenSites = 'opst';
// To the application: a window let go of pages (tabs closed or unloaded), so
// the engine's free memory is given back a few seconds later (#620).
constexpr uint32 kPagesReleased = 'pgrl';
// To the application: a tab's page (view) gave way to another one; what it
// asked is over (#1236).
constexpr uint32 kPageLeft = 'pglf';
// To the application: a tab went to another window; its page was "view" and is
// "to" now.
constexpr uint32 kPageMoved = 'pgmv';
// Edit › Copy Clean Link and the address field's (#324); the tab menu's Forget This Site… ("id").
constexpr uint32 kCopyCleanLink = 'cpcl';
// Edit › Copy Address, Copy as Markdown and Copy Link with Highlight (#644,
// BrowserWindowCopyLinks.cpp).
constexpr uint32 kCopyAddress = 'cpad';
constexpr uint32 kCopyMarkdown = 'cpmd';
constexpr uint32 kCopyLinkWithHighlight = 'cplh';
// The page menu's Track Changes and Stop Tracking Changes (Since Last Visit,
// BrowserWindowSinceLastVisit.cpp): "tab" (int64), "track" (bool). The
// outcome comes back as kSinceLastVisitStatus ("text").
constexpr uint32 kTrackChanges = 'slvT';
constexpr uint32 kSinceLastVisitStatus = 'slvS';
constexpr uint32 kPasteAndGo = 'pGo!';
constexpr uint32 kBackToPin = 'bpIn';
constexpr uint32 kUpdatePin = 'upIn';
constexpr uint32 kForgetSiteFromTab = 'fgtb';
// Preferences › Privacy › Update Lists (#324, #326).
constexpr uint32 kUpdateLinkPrivacyLists = 'lpul';
constexpr uint32 kDataCleared = 'pdcl';
// Preferences › History and Data › Site data, to the application: the sites
// that keep data and their sizes, answered to "reply" with
// B_WEBKIT_WEBSITE_DATA_SIZES. kClearSiteDataRequest with repeated "site"
// removes those sites' data only.
constexpr uint32 kSiteDataSizesRequest = 'psds';
// Preferences › History and Data › Forget Trusted Certificates, to the
// application; answered with kDataCleared like the requests above.
constexpr uint32 kForgetCertificatesRequest = 'pclt';
// Preferences › Site Permissions, to the application: "permission", "origin",
// "state" (1 allow, 0 block, -1 forget). Preferences › Privacy adds and
// removes cross-site cookie sites with "cross-site-cookies" (1 or -1).
constexpr uint32 kSitePermissionChange = 'pspc';
// The shield panel (#319), after its kSitePermissionChange to the application:
// "reply_to" (the window) and "tab" (its id). Handled after the change, it
// comes back to the window as it is, which then reloads the tab.
constexpr uint32 kShieldsApplied = 'sdap';
// Preferences › Link Handlers: forget the choice and denials for this scheme.
constexpr uint32 kProtocolHandlerRemove = 'pphr';
// To a browser window: select the tab showing "view" (a BWebKitView messenger)
// and come to the front (a click on that page's notification).
constexpr uint32 kShowTabOfView = 'shtv';
// The user chose to continue to a site whose certificate failed verification
// (a window to the application): "host", "sha256", "subject", "private". The
// application trusts it in every context and, unless private, saves it.
constexpr uint32 kTrustCertificate = 'trce';
// The answer of a window's certificate warning (its BAlert): "which", "tab",
// "generation".
constexpr uint32 kCertificateDecision = 'cedc';
constexpr uint32 kFind = 'find';
constexpr uint32 kFindNext = 'fnxt';
constexpr uint32 kFindPrevious = 'fprv';
constexpr uint32 kCloseFind = 'cfin';
// Find and Replace in the page's text fields (#710), and the small commands
// about the selection and the page's address (#740).
constexpr uint32 kFindReplace = 'frop', kCloseFindReplace = 'frcl', kReplaceEdited = 'fred', kReplaceNext = 'frnx',
    kReplacePrevious = 'frpv', kReplaceOne = 'fron', kReplaceAll = 'fral', kReplaceUndo = 'frun', kReplaceContinue = 'frco',
    kReplaceAnswer = 'fran';
// Dark Pages (#739): the setting, this site's exception, and a private
// window learned something. Automatic Picture in Picture on this site (#719).
constexpr uint32 kToggleDarkPages = 'tdkp', kToggleDarkSite = 'tdks', kDarkPagesLearned = 'dkpl', kToggleAutoPip = 'tapp';
// The Search button beside selected text (#720): "text".
constexpr uint32 kSearchSelection = 'srsl';
// Pictures of the page (#711): the commands; Cancel; "serial" of the capture
// for its next step, the engine's "bitmap" and the question's answer; "text"
// for the status line once the picture was copied or saved.
constexpr uint32 kCaptureVisible = 'pxvs', kCapturePage = 'pxpg', kCaptureArea = 'pxar', kCaptureCancel = 'pxcn',
    kCaptureContinue = 'pxco', kCaptureTaken = 'pxtk', kCaptureAnswer = 'pxan', kCaptureSaved = 'pxsv';
constexpr uint32 kFindSelection = 'fisl', kJumpToSelection = 'jpsl', kEmailPage = 'empg';
constexpr uint32 kZoomIn = 'zmin';
constexpr uint32 kZoomOut = 'zmot';
constexpr uint32 kZoomReset = 'zres';
// Answers an open permission prompt as its buttons would (summitctl
// permission): "which" 0 blocks, 1 is Not Now, 2 allows; for a screen,
// "device_index" picks the screen or window shared (the first by default).
// The reply's "answered" says whether a prompt was open.
constexpr uint32 kAnswerPermissionPrompt = 'apmp';
constexpr uint32 kSaveSession = 'sess';
constexpr uint32 kNextTab = 'next';
constexpr uint32 kPreviousTab = 'prev';
constexpr uint32 kReopenTab = 'rtab';
// To the application: the window closed last opens again with its tabs (#729).
constexpr uint32 kReopenClosedWindow = 'rclw';
constexpr uint32 kOpenFile = 'file';
// Opens the Downloads folder in Tracker.
constexpr uint32 kShowDownloads = 'down';
constexpr uint32 kDownloadSave = 'dsav';
constexpr uint32 kDownloadQuitReply = 'dqre';
// The answer to "EXTENSION wants to open FILE" (downloads.open, #445).
constexpr uint32 kExtensionOpenDownloadReply = 'dxor';
// The toolbar's downloads button and Window › Downloads: opens or closes the
// window's downloads panel.
constexpr uint32 kToggleDownloadsPanel = 'dpnl';
// From a downloads panel to its window when it closes ("deactivated": it
// closed because something else was clicked).
constexpr uint32 kDownloadsPanelClosed = 'dpcd';
// From a downloads panel: to the application, cancel, pause or resume the
// download "identifier" (DownloadList's; resume: "window", its panel's);
// to its window, download "url" again.
constexpr uint32 kDownloadCancel = 'dlcn';
constexpr uint32 kDownloadPause = 'dlps';
constexpr uint32 kDownloadResume = 'dlrs';
constexpr uint32 kDownloadRetry = 'dlrt';
constexpr uint32 kShowExtensions = 'exts';
constexpr uint32 kShowCertificate = 'cert';
constexpr uint32 kToggleReader = 'read';
constexpr uint32 kInspectExtension = 'exin';
constexpr uint32 kExtensionSelected = 'exsl';
constexpr uint32 kExtensionStoreInstall = 'exsi';
constexpr uint32 kBrowseExtensionStore = 'exbs';
constexpr uint32 kExtensionThemeChanged = 'exth';
constexpr uint32 kExtensionsState = 'exst';
constexpr uint32 kExtensionApprove = 'exap';
constexpr uint32 kExtensionCancel = 'exca';
constexpr uint32 kExtensionEnable = 'exen';
constexpr uint32 kExtensionRemove = 'exrm';
constexpr uint32 kExtensionManagerClosed = 'exmc';
constexpr uint32 kCloseExtensionManager = 'excl';
constexpr uint32 kActivateExtensionAction = 'exac';
// The pointer reached an action button: load its popup before the click.
constexpr uint32 kPreloadExtensionAction = 'expl';
constexpr uint32 kShowExtensionActions = 'exam';
// To the application ("extension_identifier" and "pinned" or "allowed"; from
// the Extensions window also "window"): whether the extension's action has a
// button on the toolbar, and whether the extension works in private windows.
constexpr uint32 kExtensionSetPinned = 'expn';
constexpr uint32 kExtensionSetPrivate = 'expv';
// A secondary click on an extension's toolbar button ("extension_identifier",
// "where": the screen point).
constexpr uint32 kExtensionActionMenu = 'exmn';
// From the application to every browser window: an extension's
// omnibox.setDefaultSuggestion or omnibox.suggest ("extension_identifier",
// "method", "arguments": JSON), for the address bar in its keyword mode.
constexpr uint32 kOmniboxUpdate = 'exom';
// An extension's debugger attached to or left a tab ("view", "extension_identifier",
// "extension_name", "attached"), and the notice's Stop ("tab") (#444).
constexpr uint32 kExtensionDebuggerNotice = 'exdn';
constexpr uint32 kStopExtensionDebugger = 'exds';
// Open an extension's options page ("extension_identifier"), or show its
// tab when it is open (runtime.openOptionsPage, #359).
constexpr uint32 kOpenExtensionOptions = 'exop';
// An extension's item in a toolbar, tab or tools menu ("token"), chosen.
constexpr uint32 kExtensionBrowserMenuItem = 'exmp';
// The toolbar, tab or tools menu with extension items closed.
constexpr uint32 kExtensionBrowserMenuClosed = 'exmr';
// From the Extensions window to the application ("window"): look for updates
// now; turn an extension's automatic updates on or off
// ("extension_identifier", "enabled"); install a waiting update that asks for
// more access ("extension_identifier"); open the keyboard shortcuts.
constexpr uint32 kExtensionCheckUpdates = 'excu';
constexpr uint32 kExtensionSetAutoUpdate = 'exau';
constexpr uint32 kExtensionApproveUpdate = 'exua';
constexpr uint32 kShowExtensionShortcuts = 'exks';
// The keyboard shortcuts window: its state from the application, and to the
// application a command's new keys ("extension_identifier", "command",
// "shortcut" in the engine's form, empty for none, absent for the
// manifest's), and that it closed.
constexpr uint32 kExtensionShortcutsState = 'exkt';
constexpr uint32 kExtensionSetShortcut = 'exsc';
constexpr uint32 kExtensionShortcutsClosed = 'exkc';
// Site access (#446): to the application, changes ("extension_identifier",
// "changes": BWebKitContext::SetExtensionHostAccess's JSON, "{}" to ask);
// to the Extensions window, the engine's answer ("extension_identifier",
// "json", "error" int32).
constexpr uint32 kExtensionSiteAccess = 'exsa';
constexpr uint32 kExtensionSiteAccessState = 'exss';
constexpr uint32 kBrowserState = 'stat';
// Windows. kNewWindow goes to the application ("url": repeated, optional;
// "new_page"/"new_page_url": a page opened by another page; "popup": bool;
// "frame": BRect). A window's close box asks the application with
// kCloseWindowRequest ("window"); the application answers with
// kRequestWindowClose ("quitting": bool) and the window reports
// kWindowReadyToClose or kWindowCloseCancelled.
constexpr uint32 kNewWindow = 'nwin';
// Deskbar's "New window" for an application with the B_SUPPORTS_NEW_WINDOW
// app flag (Summit.rdef): air/OS's B_NEW_WINDOW_REQUESTED (AppDefs.h),
// spelled out so Summit still builds against an SDK without it.
constexpr uint32 kSystemNewWindow = 'ANWN';
// A private window (kNewWindow with "private" true). Its pages use a separate,
// in-memory website data store and leave no history.
constexpr uint32 kNewPrivateWindow = 'npwn';
// A private window with Tor (#330): kNewWindow with "tor" (and "private") true.
constexpr uint32 kNewTorWindow = 'ntwn';
// File › New Tor Connection for This Site: the window asks the application
// for new circuits for its page's site ("site"), then reloads the page.
constexpr uint32 kNewTorCircuit = 'ntcc';
constexpr uint32 kNewTorCircuitOnApp = 'ntca';
// The application's tor started, connected or failed ("state": JSON of
// TorService::State), to the Tor windows. Also kTorStateChanged in TorService.h.
constexpr uint32 kTorPageAction = 'tpga';
// A Tor window's size settled after a resize: its page area is rounded again (#462).
constexpr uint32 kTorResized = 'tlbx';
// The address field's onion button (Onion-Location, #331).
constexpr uint32 kOpenOnionLocation = 'opol';
constexpr uint32 kCloseWindow = 'cwin';
constexpr uint32 kCloseWindowRequest = 'cwrq';
constexpr uint32 kWindowCloseCancelled = 'wccn';
constexpr uint32 kWindowActivated = 'wact';
constexpr uint32 kActivateWindow = 'awin';
constexpr uint32 kMoveTabToNewWindow = 'mtnw';
// Move Tab to Window: tab "id" (none: the selected one) into "target"; Move
// Tab to Profile: its address into the profile "profile" (#733).
constexpr uint32 kMoveTabToWindow = 'mtwn';
constexpr uint32 kMoveTabToProfile = 'mtpf';
// Merge All Windows, and to each of the others: all tabs into "target".
constexpr uint32 kMergeWindows = 'mgwn';
constexpr uint32 kMoveAllTabs = 'mgtb';
// Pages dropped on the window's strip or toolbar (#734): "url"s, before the
// tab "before" (0: at the end).
constexpr uint32 kDropPages = 'drpg';
// To the application: extension packages dropped on "window" ("refs").
constexpr uint32 kDropExtension = 'drex';
constexpr uint32 kDuplicateTab = 'dtab';
// A key chosen for a command without a menu item: "command", its id.
constexpr uint32 kRunCommand = 'rcmd';
constexpr uint32 kCloseOtherTabs = 'cotb';
constexpr uint32 kReloadTab = 'rtbx';
// A crashed web process's report (CrashReporter.h), from the reporter to the
// application, which passes it to every window: "team" (int32), "path" (the
// full report), "title" (for the issue), "heading" (its crash lines) and
// "frame" (the crashed thread's stack, one string per frame).
constexpr uint32 kCrashReportReady = 'crrd';
// The crash page's answer to "send this report?" (to the window: "path",
// "send" bool), then to every window from the application ("path"): the
// report is answered and no crash page asks about it any more.
constexpr uint32 kCrashReportAnswer = 'crra';
constexpr uint32 kCrashReportAnswered = 'crrz';
// The crash page's Show Report: opens "path".
constexpr uint32 kShowCrashReport = 'crsh';
constexpr uint32 kProfileChanged = 'prfc';
// File › Check for Updates… and Preferences › General › Check Now (to the
// application, which asks its UpdateChecker).
constexpr uint32 kCheckForUpdates = 'upck';
// The update window installed a new build (UpdateChecker.h): the application
// quits as it does for Quit and starts again, with the same profile and its
// windows and tabs.
constexpr uint32 kUpdateRestart = 'uprs';
// To the application: open "url" in a new tab of the front window.
constexpr uint32 kOpenPageInTab = 'optb';
// Page context menu commands ("url" names the link, image or media).
constexpr uint32 kOpenLink = 'olnk';
constexpr uint32 kPreviewLink = 'pLnk';
constexpr uint32 kCloseLinkPreview = 'pLCl';
constexpr uint32 kKeepLinkPreview = 'pLTb';
constexpr uint32 kOpenLinkInNewTab = 'olnt';
constexpr uint32 kOpenLinkInNewWindow = 'olnw';
constexpr uint32 kOpenLinkInNewPrivateWindow = 'olnp';
constexpr uint32 kOpenLinkInNewTorWindow = 'oltw';
constexpr uint32 kCopyText = 'cptx';
// A file was read or written in a thread (FileWork.h): "text" for the status
// line, or "error".
constexpr uint32 kFileWorkDone = 'fwdn';
// To the application: the profile could not be saved ("error"), or it was
// after that ("").
constexpr uint32 kSavingTrouble = 'svtr';
constexpr uint32 kDownloadLink = 'dlnk';
constexpr uint32 kSaveLinkAs = 'slas';
constexpr uint32 kSaveLinkAsChosen = 'slac';
constexpr uint32 kSearchFor = 'srch';
constexpr uint32 kBookmarkLink = 'bklk';
constexpr uint32 kInterfaceStyle = 'istl';
// An extension's item in a page context menu ("token").
constexpr uint32 kExtensionMenuItem = 'exmi';
// View › Developer Tools, for the window's current tab. Sent to an open
// Developer Tools window it brings that window forward ("panel": "network"
// or "console", optional). The tools tell the browser window when they close
// (kDeveloperToolsClosed: "tab", "window") and are told the page's title
// (kDeveloperToolsPage: "title").
constexpr uint32 kShowDeveloperTools = 'dvtl';
constexpr uint32 kDeveloperToolsClosed = 'dvtc';
constexpr uint32 kDeveloperToolsPage = 'dvtp';
// Docking: the tools ask their browser window to dock them under the page or
// to let them go (kDockDeveloperTools: "tab", "docked"); the window says
// where the dock is on screen and whether its tab is shown (kDeveloperToolsDock:
// "docked", "frame", "shown", "owner" a BWindow* for AddToSubset).
constexpr uint32 kDockDeveloperTools = 'dvdk';
constexpr uint32 kDeveloperToolsDock = 'dvdp';
// View › View Page Source: the current page's HTML as the server sent it.
constexpr uint32 kViewPageSource = 'vpsr';
// Drives a Developer Tools window as its controls do and reports what it
// shows, for tests ("action", "argument"; the reply has "json" or "error").
// Refused unless SUMMIT_ENABLE_INPUT_SYNTHESIS=1; see docs/developer-tools.md.
constexpr uint32 kDeveloperToolsCommand = 'dvcm';
// Extensions' developer tools (devtools_page, docs/webextensions-devtools.md).
// A browser window that opened tools asks the application to make the
// extensions' devtools pages on WebKit's application thread
// (kOpenDevToolsExtensionsOnApp: "window", "tab"); the window hands the views
// to the tools (kDevToolsExtensionPages: "view" pointers and "extension"
// strings, which the tools own). The tools ask the application for a panel's
// page (kCreateDevToolsPanelOnApp: "window" the tools, "panel", "title",
// "command" the browser command to answer).
constexpr uint32 kOpenDevToolsExtensionsOnApp = 'dvxo';
constexpr uint32 kDevToolsExtensionPages = 'dvxp';
constexpr uint32 kCreateDevToolsPanelOnApp = 'dvxc';
// Benchmark input synthesis, refused unless SUMMIT_ENABLE_INPUT_SYNTHESIS=1.
constexpr uint32 kSimulateScroll = 'sscr';
constexpr uint32 kScrollBurstCompleted = 'ssco';
constexpr uint32 kFrameStats = 'fsts';
// Containers (Containers.h): the application tells every window that one
// was created, changed or removed ("event", "container"); the windows redraw
// their tabs and close those of a removed container. kNewTab and
// kOpenLinkInNewTab take "container" (uint32) to open the tab in one.
constexpr uint32 kContainersChanged = 'cnch';
// Temporary containers (#634): a window asks the application for a new one
// ("then": the message to post back to "reply" with "container" added, such
// as kNewTab or kOpenLinkInNewTab); the application checks which temporary
// containers nothing holds any more (Containers::SetHeld) and removes them.
constexpr uint32 kNewTemporaryContainer = 'cntt';
constexpr uint32 kTemporaryContainersCheck = 'tcck';
// The New Tab button's menu ("where" screen point), from a secondary click.
constexpr uint32 kNewTabMenu = 'ntmn';
// The tab menu (#634, #635): Reopen in ▸ ("id", "container", 0 for none) and
// Always Open This Site in ▸ ("id", "container", 0 to forget the rule).
constexpr uint32 kReopenInContainer = 'ropc';
constexpr uint32 kAlwaysOpenSiteIn = 'aosi';
// The navigation filter moved a navigation into a container (#635): "view"
// (the tab's), "url", "container"; or could not (a form submission,
// "not_moved"): the window says so and offers to open the address there.
constexpr uint32 kRouteToContainer = 'rtcn';
// The navigation filter: a click or key press in the page starts a navigation ("view").
constexpr uint32 kPersonNavigates = 'pnav';
// Preferences › Containers (#634, #635), to the application: "action"
// "create" ("name", "color", "icon"), "update" ("container", "name",
// "color", "icon"), "remove" ("container"), "rule" ("host", "container",
// 0 removes), "new_tabs" ("value": kNewTabsNoContainer,
// kNewTabsTemporary or a container), "clear_data" ("container"), "sizes"
// (the data each container keeps: kContainerDataSizes to "reply").
constexpr uint32 kManageContainers = 'cnmg';
constexpr uint32 kContainerDataSizes = 'cnds';
// Safe Mode (#628): the notice's "Restore Last Session" and "Turn Extensions
// Back On", to the application.
constexpr uint32 kSafeModeRestore = 'sfrs';
constexpr uint32 kSafeModeExtensions = 'sfex';
// Locking private and Tor windows (#430): Window › Lock Private Windows asks
// the application (kLockPrivateWindows), which tells each such window to hide
// (kLockWindow: pages paused, a title that names nothing) and to show itself
// again once unlocked (kUnlockWindow).
constexpr uint32 kLockPrivateWindows = 'lkpr';
constexpr uint32 kLockWindow = 'lkwn';
constexpr uint32 kUnlockWindow = 'ulwn';
// Tab hygiene (#632, #633, #645; BrowserWindowTabHygiene.cpp): "action"
// (string) and "id" (the tab): "edit-pin", "pin-edited" ("title", "url"),
// "separate-pin", "unread" (the site's unread count on or off),
// "close-left", "close-duplicates", "sort-site", "sort-title",
// "unload-others", "copy-addresses", "clean-up" (the timer), "undo",
// "undo-expired" ("generation"), "restore-cleaned" ("index", -1: all),
// "split-preview" ("page").
constexpr uint32 kTabHygiene = 'thyg';
// Tab names and icons (#712), Tidy Tabs (#723) and Undo Tab Change (#724),
// BrowserWindowTabChanges.cpp. Rename and Change Icon take the tab's "id"
// (none: the selected one); kTabNamed is their window's answer ("id" and
// "name" or "icon").
constexpr uint32 kRenameTab = 'rntb';
constexpr uint32 kChangeTabIcon = 'ictb';
constexpr uint32 kTabNamed = 'tbnm';
constexpr uint32 kTidyTabs = 'tdtb';
constexpr uint32 kUndoTabChange = 'untb';
constexpr uint32 kRedoTabChange = 'retb';
// Switch to the open tab (#731): to the window that has it, "id" and "url"
// (opened there if the tab is gone).
constexpr uint32 kGoToOpenTab = 'gotb';
// First-run setup (#647, FirstRunWindow.h): a window shows the sheet
// (kShowFirstRun, "first": a new profile's), whose choices go to the
// application (kFirstRunDone: "recommended", or the choices; "window").
constexpr uint32 kShowFirstRun = 'frsh';
constexpr uint32 kFirstRunDone = 'frdn';
// Edit › Add Search Engine… (#721): the page's own (OpenSearch), or a form.
constexpr uint32 kAddSearchEngine = 'adse';
// Tabs of the other devices (#725, BrowserWindowSyncTabs.cpp). "action":
// "open", "send", "forget", "arrived", "show", "dismiss", "devices".
constexpr uint32 kSyncTabsCommand = 'sytb';
// File › New Live Folder… (#737).
constexpr uint32 kNewLiveFolder = 'nlvf';
// File › Import from Another Browser… (#726, BrowserImportWindow.h).
constexpr uint32 kImportFromBrowser = 'imfb';
// The answer to "Send the form again?" (#912).
constexpr uint32 kFormResendAnswer = 'frsa';
// Copy Image of a page's menu (#954).
constexpr uint32 kCopyImage = 'cpim';
}
