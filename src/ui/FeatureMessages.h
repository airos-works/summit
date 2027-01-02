#pragma once
#include <SupportDefs.h>

// Messages of the October 2026 features (issues #64-#75): tabs that can be
// pinned, muted and dragged between windows, printing, Picture in Picture,
// pop-ups, spelling, passwords and web apps. The older ones are in
// Messages.h.
namespace summit {
// Tab strip to its window. kToggleTabMute: mute or unmute tab "id".
// kPinTab: "id", "pinned" (bool). kMoveTab: put tab "id" at "index" (a drag
// along the strip). kTabDragOut: tab "id" was dropped at "where" (a screen
// point) outside the strip.
constexpr uint32 kToggleTabMute = 'tmut';
// Every tab of the tab's site, now and later (#730).
constexpr uint32 kToggleSiteMute = 'smut';
// The tab menu's media controls (#144): "id", "command" (as
// BWebKitView::SendMediaCommand takes it).
constexpr uint32 kTabMediaCommand = 'tmed';
// Unload tab "id" until it is selected again (#116).
constexpr uint32 kDiscardTab = 'tdsc';
// Every 30 s: unload a long-unseen tab when memory is low (#116).
constexpr uint32 kCheckMemory = 'tmem';
// Every 10 s from the application (#626, #640): Energy Saver's unloading of
// long-unused tabs and the busy-tab check (BrowserWindowEnergy.cpp).
constexpr uint32 kEnergyTick = 'tenr';
// To a window: Memory Saver unloads its tab "id" (#735).
constexpr uint32 kMemorySaverUnload = 'tmsu';
// The busy-tab notice's buttons (#640): "action" "keep", "always" or "unload".
constexpr uint32 kBusyNoticeAnswer = 'tbsy';
// Window › Task Manager (#640), to the application; kTaskManagerTabs asks a
// window for its tabs (the reply's "tabs": JSON, BrowserWindow::TaskManagerTabs).
constexpr uint32 kShowTaskManager = 'ttmg';
constexpr uint32 kTaskManagerTabs = 'ttmt';
// The task manager's actions to a window: "action" "unload" or "reload", tab "id".
constexpr uint32 kTaskManagerAction = 'ttma';
// Freeze or wake tabs now (#617, TabFreezing.h): a tab's time came, or
// Preferences › Browsing changed.
constexpr uint32 kCheckFreezing = 'tfrz';
// Other windows began or stopped covering the window entirely (#619), and its
// one-shot recheck.
constexpr uint32 kCheckCoverage = 'tcov';
constexpr uint32 kCoverageSettled = 'tcvs';
// Composited desktops: look which windows cover this one (one-shot).
constexpr uint32 kLookForCover = 'tcvl';
// The page's context menu went ("serial" names it).
constexpr uint32 kPageMenuClosed = 'pgmc';
constexpr uint32 kPageMenuOpened = 'pgmo';
constexpr uint32 kPinTab = 'tpin';
// The profile's pins (#1030): "action" with the tab or folder "id", and where
// it goes ("folder", "space") or its new "title" (BrowserWindowPinCommands.cpp).
constexpr uint32 kPinCommand = 'pinc';
// A command of BrowserWindowTabCommands.cpp: "action" (its id in core/Commands.cpp).
constexpr uint32 kTabCommand = 'tbcm';
constexpr uint32 kMoveTab = 'tmov';
constexpr uint32 kTabDragOut = 'tdro';
// A tab dragged out of the strip (#336): "id", "where" (a screen point) while
// it moves, "end" (bool) when the drag is over; the window shows where it
// would tile.
constexpr uint32 kTabDragHover = 'tdrh';
// Tab tiling (#336), "action": "with" (tab "id" beside tab "anchor", "side"
// 0-3 as TileSide), "previous" (the selected tab with the one before it),
// "group" (tab group "group"), "untile" ("id"), "arrange" ("id",
// "arrangement" name), "follower" ("id", "on"), "next-tile",
// "previous-tile", "link" ("url", "follower": Open Link in Tiled Tab).
constexpr uint32 kTileCommand = 'tile';
constexpr uint32 kShowDeviceTabs = 'shdt';
constexpr uint32 kCloseTabsToRight = 'ctrt';
// Tab groups. kAddTabToGroup: tab "id" into "group" (0: a new group).
// kRemoveTabFromGroup: tab "id" out of its group. kTabGroupAction: "group"
// and "action": "title" (with "title"), "color" (with "color", a Chrome
// colour name), "rename" (asks for the title), "collapse", "newtab",
// "ungroup", "close", "put" (into the group "into", 0: to the top),
// "sort-site", "sort-title", "list" (its tabs in a panel).
constexpr uint32 kAddTabToGroup = 'tgad';
constexpr uint32 kRemoveTabFromGroup = 'tgrm';
constexpr uint32 kTabGroupAction = 'tgac';
// Folders of pinned tabs (#736). kPinFolderAction: "action" is "new" and
// "add" (pin "id" into a new folder, into "folder"), "take" (pin "id" out of
// its folder), "rename", "title" (with "title"), "list" and "remove" (of
// "folder"). kGroupPanelPick: the tab "id" chosen in the panel that lists a
// closed group's or a folder's tabs.
constexpr uint32 kPinFolderAction = 'pfac';
constexpr uint32 kGroupPanelTimer = 'gptm';
constexpr uint32 kGroupPanelClosed = 'gpcl';
constexpr uint32 kGroupPanelPick = 'gppk';
// Moving a live tab to another window. kTransferTab, to the application:
// "window" (the messenger of the window that has it), "id", and "where" (a
// screen point: the window under it gets the tab, else a new window there)
// or "target" (that window). kDetachTab, to the window with the tab:
// "id", "target" (the window it goes to). kAdoptTab, to that window: "tab"
// (a pointer to the detached tab, which it then owns) and "index".
constexpr uint32 kShareTabs = 'shTb';
constexpr uint32 kTransferTab = 'ttrn';
constexpr uint32 kDetachTab = 'tdet';
// Open in Small Window, and in one Open in Main Window (#716); kTransferTab's
// "main" takes the frontmost ordinary window. kOpenInMainWindow, to the
// application: "url", "private", "tor", "background", "container".
constexpr uint32 kSmallWindow = 'tsmw';
constexpr uint32 kNewSmallWindow = 'tnsm'; // empty, to type in
// Keep Above Other Windows (#841): the button, and a look at which window is
// in front (KeptAboveWindowsLook).
constexpr uint32 kKeepAbove = 'tkab';
constexpr uint32 kLookAbove = 'tlab';
// The search engine's suggestions (#825): the pause after a key is over
// ("request"), and an answer is there ("request", "status", "body", "retry").
constexpr uint32 kAskSearchSuggestions = 'sgak';
constexpr uint32 kSearchSuggestionsAnswer = 'sgan';
constexpr uint32 kOpenInMainWindow = 'tomw';
// To the application: a link followed in a page, "url", that a rule sends
// elsewhere (#715).
constexpr uint32 kRouteLink = 'trlk';
constexpr uint32 kAdoptTab = 'tadp';
// To the window that gave the tab ("from" in kAdoptTab), once the other has it;
// "late": it was given up waiting for.
constexpr uint32 kTabTaken = 'ttkn';
// File › Print… and Save as PDF…; the print job's pages come back as
// B_WEBKIT_PRINT_PAGES.
constexpr uint32 kPrint = 'prnt';
constexpr uint32 kSaveAsPDF = 'spdf';
constexpr uint32 kSaveAsPDFChosen = 'spdc';
constexpr uint32 kPDFPaperTimeout = 'spdt';
constexpr uint32 kPageSetup = 'pstp';
// File › Save Page As… (#152): the panel's Format menu ("format", a
// B_WEBKIT_PAGE_* value) and the file chosen ("tab"); the engine answers
// with B_WEBKIT_PAGE_CONTENTS.
constexpr uint32 kSavePage = 'svpg';
constexpr uint32 kSavePageFormat = 'svpf';
constexpr uint32 kSavePageChosen = 'svpc';
// Web Share (#153): File › Share… and the page menu's Share… for the
// current page, and what was chosen from a share menu ("serial", "action":
// "link", "text", "email", "files"; none when it was dismissed).
constexpr uint32 kSharePage = 'shpg';
constexpr uint32 kShareChosen = 'shch';
// Picture in Picture of the current tab's video ("token" when the page or a
// context menu chose one; otherwise the largest playing video).
constexpr uint32 kPictureInPicture = 'pipt';
// The Picture in Picture window's controls and its closing, to the window
// that opened it: "tab", "session", "command" ("toggle", "seek:<s>",
// "skip:<s>", "volume:<0-1>", "mute", "unmute", "back", "size", "closed").
constexpr uint32 kPictureInPictureCommand = 'pipc';
// Pop-ups the current page tried to open: open the last one ("tab"), or
// always allow the page's site.
constexpr uint32 kOpenBlockedPopup = 'pbop';
// The notice that the page wants DRM-protected media (#194) is closed.
constexpr uint32 kDismissDrmNotice = 'drmx';
constexpr uint32 kAllowSitePopups = 'pbal';
// A page that stopped responding: wait, or end its process ("tab").
constexpr uint32 kWaitForPage = 'wtpg';
constexpr uint32 kStopPage = 'stpg';
// The context menu's spelling items: "command" (B_WEBKIT_SPELLING_*),
// "word"; and Check Spelling While Typing.
constexpr uint32 kSpellingCommand = 'splc';
constexpr uint32 kToggleSpellChecking = 'spck';
// Edit › Speech › Start Speaking / Stop Speaking, and the context menu's
// Speak: read the selection (or the page's article) aloud with the page's
// speechSynthesis (eSpeak, #145), as Safari's Edit › Speech does.
constexpr uint32 kStartSpeaking = 'spkS';
constexpr uint32 kStopSpeaking = 'spkX';
// View › Zoom Text Only (Profile::zoomTextOnly).
constexpr uint32 kToggleZoomTextOnly = 'ztxt';
// View › Caret Browsing (F7), Reduce Motion and Increase Contrast: the
// toggles of the profile's settings, which every window then applies.
constexpr uint32 kToggleCaretBrowsing = 'crbt';
constexpr uint32 kToggleReducedMotion = 'rdmt';
constexpr uint32 kToggleIncreasedContrast = 'incn';
constexpr uint32 kToggleOverrideColors = 'ovcl';
// View › Sidebar: show an extension's sidebar ("identifier", "url",
// "title"; the one shown again closes it), close it, and the application's
// part, which makes the extension's view ("window" too).
constexpr uint32 kToggleSidebar = 'sbtg';
constexpr uint32 kCloseSidebar = 'sbcl';
constexpr uint32 kOpenSidebarOnApp = 'sboa';
// The password bar's answers: "tab", "which" (0 save, 1 never for the site,
// 2 not now).
constexpr uint32 kPasswordBarAnswer = 'pwba';
// #415: the answer to the notice about a form that an https page would send
// over http ("tab", "send" bool), and to the one about an http download an
// https page started ("tab", "download" bool).
constexpr uint32 kInsecureFormAnswer = 'pifa';
constexpr uint32 kInsecureDownloadAnswer = 'pida';
// The held automatic downloads' bar (#436): "tab", "allow" (bool).
constexpr uint32 kAutomaticDownloadsAnswer = 'pada';
// The look-alike site notice (#423): "tab", "go" (bool).
constexpr uint32 kLookAlikeAnswer = 'plaa';
// File › Install as App… for the current page; a web app window asks to
// open a link outside its scope in an ordinary window ("url").
constexpr uint32 kInstallWebApp = 'iwap';
constexpr uint32 kOpenInBrowser = 'oibr';
}
namespace summit {
// A print job (PrintJob.h) to its window: draw pages of tab "tab" with these
// settings ("identifier", "paper" BSize, "margins" BRect, "first", "count",
// "scale" pixels a point) and answer "reply" with B_WEBKIT_PRINT_PAGES.
constexpr uint32 kPrintPagesRequest = 'prpr';
}
namespace summit {
// The key store answered, off the window's thread (PasswordStore can wait
// for the user to allow Summit or unlock the keyring). kPasswordChecked:
// a sign-in on "origin" ("tab", "username", "password") is new ("update":
// another password was saved for the account) or already saved ("same").
// kPasswordSaved: "error" when saving failed.
constexpr uint32 kPasswordChecked = 'pwck';
constexpr uint32 kPasswordSaved = 'pwsv';
// The key store asks the user something and a call waits for the answer
// (#870); "asks" false: no longer.
constexpr uint32 kKeyStoreAsks = 'ksas';
}
namespace summit {
// A page that could not be loaded (#89): its error page's Try Again ("tab"),
// and the window's look at whether the network is back.
constexpr uint32 kRetryFailedLoad = 'lerr';
// HTTPS-Only's error page (#343): go on to the site's http page ("tab", "url").
constexpr uint32 kContinueOverHttp = 'lhtp';
constexpr uint32 kCheckNetwork = 'lenc';
// The error page of a proxy script that cannot be loaded, to the application:
// load it again, or go on "without" the "script", in normal or "private"
// windows. The application answers those windows with kProxyScriptAgain once
// the sessions know, and they load the pages that failed for it.
constexpr uint32 kProxyScriptChoice = 'lpsc';
constexpr uint32 kProxyScriptAgain = 'lpsa';
// The application to a window: show "text" in the notice bar until the user
// dismisses it (kDismissWindowNotice). A damaged profile was restored (#93).
// Instead of OK, up to three "button" labels with their "reply" messages: a
// button dismisses the notice and sends its reply to the application (the
// regional filter list offer, #320).
constexpr uint32 kWindowNotice = 'wntc';
constexpr uint32 kDismissWindowNotice = 'wntd';
// The own connections notice's Allow or Keep Off (#625), to the application:
// "allow" bool.
constexpr uint32 kOwnConnectionsAnswer = 'ocan';
constexpr uint32 kDismissSoftwareRenderingNotice = 'srnd';
// Extensions whose blocking rules do not work yet (#1213): "text", empty for none.
constexpr uint32 kBlockingNotice = 'blkn';
}
namespace summit {
// Web apps (#75). kWebAppInstalled, to the window that installed it: the
// new app's "id", "name", "start_url", "scope", "launcher", or "error".
// kOpenWebApp, to the application: open app "id" (in its window, if open).
// kRemoveWebApp, to the application: uninstall app "id".
constexpr uint32 kWebAppInstalled = 'wapi';
constexpr uint32 kOpenWebApp = 'wapo';
constexpr uint32 kRemoveWebApp = 'wapr';
}
namespace summit {
// Alt+1 to Alt+8 select those tabs, Alt+9 the last one ("number").
constexpr uint32 kSelectTabNumber = 'stnb';
}
namespace summit {
// The tab menu's Bookmark All Tabs: a new folder in Other Bookmarks.
// Locked spaces (#1377): the person was asked; no password is set yet.
constexpr uint32 kSpaceUnlocked = 'spul';
constexpr uint32 kSetPrimaryPassword = 'sppw';
// Watched pages (#1376): to a window with an "action", to the application with a
// clicked notification's "name", or without one when there may be a new page.
constexpr uint32 kPageWatch = 'pwac';
constexpr uint32 kBookmarkAllTabs = 'bkat';
}
namespace summit {
// AutoFill (#149, BrowserWindowAutoFill.cpp). kAutoFillCardsRead: the key
// store's cards for the list a field asked for ("serial", rows as "label",
// "detail" and "values", "field" BRect, "width"). kAutoFillChosen: the list
// to its window, row "index" of offer "serial" was clicked. kAutoFillSelect:
// the window to its list, highlight row "index" (the arrow keys).
// kAutoFillCardChecked: a sent card is new or changed ("tab", "id", "name",
// "number", "month", "year", "update"). kAutoFillBarAnswer: the save bar's
// "tab" and "which" (0 save, 1 not now). kAutoFillSaved: "error", or none.
constexpr uint32 kAutoFillCardsRead = 'afcr';
constexpr uint32 kAutoFillChosen = 'afch';
constexpr uint32 kAutoFillSelect = 'afsl';
constexpr uint32 kAutoFillCardChecked = 'afck';
constexpr uint32 kAutoFillBarAnswer = 'afba';
// A card or a locked password was chosen and the user confirmed (#421):
// "serial", "entry" (an index into the offer's entries). kAutoFillSecretRead:
// its values read back from the key store ("serial", "values"; none when it
// could not be read).
constexpr uint32 kAutoFillAllowed = 'afal';
// The capture bar's buttons (#439): "tab", "action" (stop, pause, resume,
// show).
constexpr uint32 kCaptureControl = 'cpct';
// An address field capture icon was clicked (#439): "kind" (BWebKitView::
// CAPTURE_*); the window shows its menu (pause, stop, always ask). The
// capture bar and that menu send kCaptureControl, with "kinds" (uint32) to
// act on some of the tab's captures only and action "forget" to forget the
// site's answer for them.
constexpr uint32 kCaptureIcon = 'cpic';
constexpr uint32 kAutoFillSecretRead = 'afsr';
constexpr uint32 kAutoFillSaved = 'afsv';
// To the list window: its rows now ("label" and "detail", repeated), as
// typing filters them.
constexpr uint32 kAutoFillRows = 'afrw';
}
namespace summit {
// Reading List (#156, BrowserWindowReadingList.cpp). kAddToReadingList: the
// current page, or "url" (with "title") from a link's menu.
// kOpenReadingListItem: item "id" in the current tab (marked read; its saved
// copy when offline, or with "offline" true). kMarkReadingListItem: "id",
// "read" (bool). kRemoveReadingListItem: "id". kShowReadingList: the
// summit:reading-list page. kLoadLivePage: the page whose offline copy tab
// "tab" shows.
constexpr uint32 kAddToReadingList = 'rlad';
constexpr uint32 kOpenReadingListItem = 'rlop';
constexpr uint32 kMarkReadingListItem = 'rlmk';
constexpr uint32 kRemoveReadingListItem = 'rlrm';
constexpr uint32 kShowReadingList = 'rlsh';
constexpr uint32 kReaderLook = 'rdlk', kReaderLookMenu = 'rdlm'; // how Reader looks: "theme", "font", "size" or "width"; its menu, at "where" (#1366)
constexpr uint32 kShowArchive = 'arsh', kClearArchive = 'arcl'; // Recently Cleaned as a page (#1355)
constexpr uint32 kLoadLivePage = 'rllv';
// A tab restored without its page (#728): its Load Page button ("tab").
constexpr uint32 kLoadHeldPage = 'ldhp';
// The questions before closing (#729; CloseQuestionWindow.h).
constexpr uint32 kCloseGroupAnswer = 'cqga';
constexpr uint32 kCloseWindowAnswer = 'cqwa';
}
