#pragma once

#include "Instance.h"
#include "core/ContainerHistory.h"
#include "core/HistorySwipe.h"
#include "Paint.h"
#include "TorService.h"
#include "../linux/common/Responsive.h"
#include "core/ExternalLinks.h"
#include "core/QuitClearing.h"
#include "core/SiteForgetting.h"
#include "core/Address.h"
#include "core/AddressField.h"
#include "core/ChangeStack.h"
#include "core/Connection.h"
#include "core/CloseQuestions.h"
#include "core/HttpsOnly.h"
#include "core/LinkPrivacy.h"
#include "core/LinkRouting.h"
#include "core/MouseGestures.h"
#include "core/TabSelection.h"
#include "core/Profile.h"
#include "core/PageProtections.h"
#include "core/Pins.h"
#include "core/ProfileWriter.h"
#include "WebApps.h"
#include "core/ChromeReveal.h"
#include "core/EnergySaver.h"
#include "core/FormResend.h"
#include "core/InternalPages.h"
#include "core/ScrollChrome.h"
#include "core/SelectionSearch.h"
#include "core/SidebarImport.h"
#include "core/Spaces.h"
#include "core/Suggest.h"
#include "core/TabFreezing.h"
#include "core/TabHygiene.h"
#include "core/TabStrip.h"
#include "core/SharedTabs.h"
#include "core/TabTiling.h"
#include <windows.h>
#include <WebKit/WKBase.h>
#include <WebKit/WKType.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKView.h>
#include <algorithm>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// engine/windows: the navigation goes ahead with Summit's policies.
extern "C" __declspec(dllimport) void WKSummitUsePolicy(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef);
// The same with policies of our own for the page (a site's autoplay answer).
extern "C" __declspec(dllimport) void WKSummitUsePolicyWith(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef, WKWebsitePoliciesRef);

namespace summit::safebrowsing { class Updater; }
namespace summit::win {
namespace fs = std::filesystem;
// Before the engine starts: files of older versions (EngineFolders.cpp).
// firstProfile: the one they were of.
void tidyEngineFolders(const fs::path& localAppData, const fs::path& data, bool firstProfile);

template<typename T> struct Release {
    void operator()(T ref) const { WKRelease(ref); }
};
template<typename T> using Owned = std::unique_ptr<std::remove_pointer_t<T>, Release<T>>;
template<typename T> Owned<T> adopt(T value) { return Owned<T>(value); }

std::wstring wide(std::string_view);
std::string utf8(std::wstring_view);
std::wstring string(WKStringRef);
std::string urlString(WKURLRef);
// Loads an address. A local file needs its drive named as what it may read.
void loadURL(WKPageRef, const std::string& url);
Owned<WKStringRef> wkString(std::wstring_view);
std::string fileURL(const fs::path&);
std::string externalURL(std::wstring_view);
std::wstring windowText(HWND);
std::wstring label(const PageRecord&);
struct Tab;
// What the strip, the lists of tabs and the window's title call a tab: the
// name it was given, a pin's own name, or its page's title.
std::wstring label(const Tab&);
// "container Work", or empty (ContainerMenus.cpp).
std::wstring containerWords(const Tab&);
std::wstring containerWords(uint32_t container);
bool update(HWND, bool automatic);
// The page-world scripts every window's pages get.
enum class PageKind;
void installPageScripts(WKUserContentControllerRef, PageKind);
void removeProtectedStores(); // of private windows (ProtectedMedia.cpp)
// Why a site's protected video may not play here (ProtectedMedia.cpp).
struct Window;
std::wstring protectedMediaNotice(const Window&, const std::string& site, const std::string& keySystem);
// Summit.exe --prepare-blocker (Setup, #599): compiles this version's default
// filter lists for new profiles.
bool prepareBlocker();

constexpr UINT closePage = WM_APP + 1;
constexpr UINT refreshPage = WM_APP + 2;
// A window timer: a covered window stops drawing once it has been covered this long (Freezing.cpp).
constexpr UINT_PTR coverageSettleTimer = 100;
enum Command : unsigned {
    Back = 100, Forward, Reload, Home, Star, Menu, NewTab, CloseTab, UndoClose,
    NewWindow, PrivateWindow, NextTab, PreviousTab, AddressBar, OpenFile,
    ZoomIn, ZoomOut, ZoomReset, Find, FindNext, FindPrev, EndFind, Fullscreen,
    BookmarksMenu, HistoryMenu, Downloads, ClearHistory, RestoreSession, AutoUpdate, BlockOff, BlockStandard, BlockAggressive,
    CheckUpdates, Inspect, About, Exit, DefaultBrowser, RefreshFromOrigin,
    AddressField, FindField, TabList, CloudSync, SavedSignIns, OwnConnections, ExtensionMenu, ManageExtensions,
    DismissNotice, StopCapture, ForgetCapture, TorWindow, TorMenu, TorNewCircuits, TorEndSession,
    MinimizeFrame, ZoomFrame, CloseFrame,
    // Tabs (Tabs.cpp, Strip.cpp; #743).
    UndoTabs = 180, RedoTabs, ScrollTop, ScrollBottom, CopyAddress, CopyCleanLink, CopyMarkdown, EmailPage, Preferences, AddEngine,
    SplitView = 220, NextPane, PreviousPane, ReaderView, ReaderAlways, PopVideo, MediaMenu, TranslateMenu, TranslatePage, TranslateText, RenameTab, TabIcon, TidyTabs, MuteSite, MergeWindows, TabToNewWindow, JumpToSelection, FindSelection,
    DuplicateTab, PinTab, MuteTab, GroupTab, MoveTabBack, MoveTabForward, CloseOtherTabs, CloseDuplicateTabs, SortBySite, SortByTitle,
    UnloadOtherTabs, VerticalTabs, SidebarCollapse, ToastAction, DismissToast, TabMenu, FocusStrip,
    TorBridges = 900, CloseUnused = 950, NoticeButton = 970, RemoteControl = 980, StopAgent,
    SearchProvider = 1000, AgentProvider = 1500,
    // Since Last Visit's menu items and settings (SinceLastVisit.cpp).
    SinceLastVisitToggle = 1700, SinceLastVisitStyle = 1710, SinceLastVisitKeep = 1730, SinceLastVisitStopAll = 1740,
    SinceLastVisitTrack = 1750, SinceLastVisitUntrack = 1751, SinceLastVisitPage = 1800, SinceLastVisitPageLimit = 150,
    // Tabs of other devices (DeviceTabs.cpp).
    OtherDevicesTabs = 300, SendToDevice = 1900, SendToDeviceLimit = 50,
    ImportBrowser = 301, // Import.cpp
    FindReplace = 306, // ReplaceBar.cpp
    CaptureVisible = 307, CapturePage = 308, CaptureArea = 309, // PageCaptures.cpp
    NewLiveFolder = 302, // LiveFolders.cpp
    DarkPages = 310, DarkPage = 311, AutoPicture = 312, // PageTools.cpp
    StopLoading = 313,
    SharePage = 314, // Share.cpp
    KeepAbove = 316, // Links.cpp
    SiteInfo = 317, // Connection.cpp
    SavePage = 318, // SavePage.cpp
    ViewSource = 327, // PageSource.cpp
    NewSpace = 390, NextSpace = 391, PreviousSpace = 392, // Spaces.cpp
    CopyHighlightLink = 328, ReadAloud = 329, // SmallCommands.cpp
    ShowTasks = 330, // TaskManager.cpp
    ShowPageTweaks = 334, // PageTweaks.cpp
    ResponsiveMode = 335, // ResponsiveDesign.cpp
    TorNewConnection = 336,
    CompactModeOn = 331, FocusModeOn = 332, // FocusMode.cpp
    LockPrivate = 333, // PrivateLock.cpp
    AddReading = 337, ShowReading = 338, ShowFeeds = 339, FeedButton = 340, ShowPrivacyReport = 341, RunSetup = 342, // OwnPages.h, FirstRun.cpp
    InstallApp = 343, RemoveApp = 344, // WebApps.cpp
    OffTheRecordMark = 345, GoOffTheRecord = 346, EndOffTheRecord = 347, // OffTheRecord.cpp
    CloseExtensionPanel = 348, ExtensionPanel = 350, ExtensionPanelLimit = 40, // ExtensionSidebar.cpp
    PrintPage = 319, SavePDF = 320, // Print.cpp
    ExportBookmarksFile = 315, // ExportBookmarks.cpp
    NewSmallWindow = 303, OpenInSmallWindow = 304, OpenInMainWindow = 305, // Links.cpp
    ShowBookmarks = 321, EditBookmark = 322, BookmarkTabs = 323, NewBookmarkFolder = 324, // Bookmarks.cpp
    BookmarksBar = 325, BarMore = 326, BarEntry = 400, BarEntryEnd = 800, // BookmarkBar.cpp
    GoToSpace = 810, MoveToSpace = 819, ClearSpace, FavoriteTab, NewPinFolderHere, BackToPin, ReturnPins, UnloadTab, PaneLeft, PaneRight, PaneUp, PaneDown, MuteAllTabs, PauseAllMedia, SidebarSide, LockSpace, LockSpaces, CopySpaceLinks, ExportSpaces, WatchPage, // TabCommands.cpp
    SpaceItem = 1520, // and the numbers after it: the menu Spaces (SpaceMenus.cpp)
    SpaceButton = 1660, MoreSpaces = 1692, AddSpaceButton = 1693, // the marks at the sidebar's foot (SpaceFoot.cpp)
    MediaCard = 1650, MediaCardPrevious, MediaCardPlay, MediaCardNext, MediaCardMute, MediaCardPicture, MediaCardClose, // SideMedia.cpp
    ContainerChip = 393, ContainerTab = 1950, ContainerTabLimit = 50, // ContainerMenus.cpp
    CleanedTab = 1600, CleanedTabLimit = 40, CleanedAll = 1640, CleanedClear = 1641, ShowCleaned, // RecentlyCleaned.cpp
    ChooseTab = 2000,
    ChoosePage = 10000
};
class BookmarkPages;
class ReadingList;
class CleanedPage;
class OfflineCopies;
class PrivacyReport;
class Feeds;
class WinSync;
class WinSinceLastVisit;
class PageWatches;
class WinExtensions;
class Containers;
class McpService;
class Palette;
class PopupMenu;
class PictureInPicture;
class MediaPanel;
class DownloadList;
class DownloadPanel;
class PagePictures;
class PageTools;
class BusyTabs;
struct Sharing;
class TabCard;
class GroupPanel;
class ReplaceBar;
class ResponsiveBar;
struct SideTheme;
class PageCaptures;
class SignIns;
class TabSwitcher;
class LiveFolders;
class LiveList;
class Translation;
struct Application;
struct Window;
struct SiteWarning;
struct OffTheRecordVisit;
struct RefusedCertificate;
struct Tab {
    Window& window;
    // Unique in the process and the same while the tab is open (answers that come later find it by this).
    const int64_t id;
    // A second window can show a picture of the page. The tab with its
    // WebKit view and all global callbacks lives in exactly one window.
    bool mirror = false;
    PageRecord record;
    // Seconds since the epoch (TabUseNow), and the tab a page opened it from.
    int64_t lastUsed = 0, opener = 0;
    // A pinned tab's own page and name (#632).
    std::string pinTarget, pinTitle;
    // Its space (Spaces.cpp), and the pin of the profile it belongs to.
    std::string space, pin;
    // An ordinary tab whose pin was removed: that pin's again when it is back.
    std::string lostPin;
    // Its container (Containers.h, #1032), 0 for none. placed: a rule or the
    // person put it there, so its first page, placedURL, stays. movedAt: when a
    // page of it last went to another.
    uint32_t container = 0;
    bool placed = false;
    std::string placedURL;
    int64_t movedAt = 0;
    bool audible = false, muted = false;
    // Mute Site (#730): the site last looked at, and whether it muted the tab.
    std::string muteSite;
    bool mutedBySite = false;
    void applySiteMute();
    // For Memory Saver, in seconds since the epoch: when it last played, was
    // unloaded and then loaded again, and was selected. postPage: the page
    // answered a form.
    int64_t audibleUntil = 0, unloadedAt = 0, reopened = 0;
    std::optional<COLORREF> siteColor; // its page's own (WebsiteColors.h), of colorHost
    std::string colorHost;
    int64_t editedUntil = 0; // its page has a changed form, asked again then (EnergySaver.cpp)
    std::vector<int64_t> selections;
    // Counts up over all tabs with each selection: the order of last use.
    uint64_t turn = 0;
    bool postPage = false, posting = false;
    // FormResend.cpp (#912): who wants the load that comes, until it is there,
    // and whether the person did not want a form sent again since.
    LoadStart loadStart = LoadStart::Page;
    bool formRefused = false;
    bool holdsForm(WKNavigationActionRef, WKFramePolicyListenerRef);
    void dropForm();
    void resendForm();
    // Not wanted by the person.
    void reloadByItself();
    // record.sessionState is older than the page's back list.
    bool sessionChanged = false;
    static int64_t newID();
    Owned<WKViewRef> view;
    WKPageRef page = nullptr;
    HWND child = nullptr;
    // On screen: the selected tab, a tile beside it, or the link preview.
    bool visible = false;
    // Its page is in the Picture in Picture window.
    bool popped = false;
    // The window that has the keyboard when the tab has it.
    HWND keys() const;
    // Gives it to that window.
    void focus() const;
    bool covered = false; // Nothing drawn yet: the window shows its own background.
    void uncover();
    // Counts the pages it has shown: an answer for an earlier one is dropped.
    unsigned visit = 0;
    // Reader view (Reader.cpp). readerShown: the page it was opened for.
    bool readerAvailable = false, readerActive = false, readerLoading = false;
    // The window's lastInput at the page's last download (Downloads.cpp).
    std::optional<ULONGLONG> downloadInput;
    std::string readerShown;
    void probeReader();
    void toggleReader();
    // What the page menu's own items do (PageMenu.cpp).
    std::vector<std::function<void(Tab&)>> menuActions;
    bool loading = false;
    bool waitingForExtensions = false;
    bool returning = false; // restored with its list, the page is not there yet
    int pendingHTTPStatus = 0, httpStatus = 0;
    PageRecord savedPage() const { return httpStatus >= 400 ? PageRecord { record.url, {} } : record; }
    bool failed = false, proxyScriptFailed = false;
    double progress = 0;
    std::string tweakError;
    uint64_t tweakRequest = 0;
    double zoom = 1, textFactor = 1; // the text's: its site's Page Tweaks
    // What the page's place says after a failed load (LoadErrors.cpp), and
    // that it is loaded again once there is a network.
    std::wstring errorTitle, error, errorDetail;
    bool offline = false;
    void explainFailure(const std::string& domain, int code, const std::string& url, const std::wstring& description);
    std::wstring failureText() const;
    std::string awaitingTitle;
    // Loaded again because its site was forgotten: no visit of the person.
    forgetting::LoadedByForgetting quiet;
    // The title of the page that is shown, and its address: the engine forgets
    // it for a load that then becomes a download or is stopped.
    std::string shownTitle, shownTitleURL;
    // A key system the page asked for (#608), "-" once the notice is closed.
    std::string drmKeySystem;
    // What a command on this page did (Since Last Visit's Track Changes), in
    // the notice bar until it is closed or the tab moves on.
    std::wstring status;
    // The page's player as the shared script last told it (MediaPanel.cpp).
    struct Media {
        bool known = false, paused = false, seekable = false, video = false;
        std::wstring title, artist;
        int volume = -1;
        double time = -1, duration = -1;
        ULONGLONG heard = 0; // When it last began to sound.
        // For the sidebar's card (SideMedia.cpp).
        ULONGLONG dismissed = 0; // `heard` when the person hid the card
        bool steered = false, next = false, previous = false;
    } media;
    // The import that brought it, until its page is made (SidebarFile.cpp).
    uint64_t imported = 0;
    // What the page captures (#606): WKMediaState's capture bits.
    uint32_t captureState = 0;
    // Answers to frames that asked for their cookies here (#758), by site
    // pair, that were not to be remembered: they last while the tab is open.
    std::map<std::string, bool> cookieAnswers;
    // Answers to the site's questions (SiteQuestions.h) that were not to be
    // remembered, by permission and origin, while the tab is open; and
    // questions that were only closed, or had a no for this page (#1278),
    // until the next page.
    std::map<std::string, bool> siteAnswers;
    std::set<std::string> siteDismissed;
    // What the blocker did on the page (SitePanel.cpp).
    PageProtections protections;
    // Freezing the page while the tab is hidden (#617, #692; Freezing.cpp).
    summit::TabFreezer freezer;
    explicit Tab(Window&, PageRecord, int64_t id = newID());
    ~Tab();
    // An address without a page: restored, unloaded or not yet shown.
    bool unloaded() const { return !mirror && !page && !failed && !record.url.empty() && record.url != "summit:home"; }
    // Its record's page, with its back list when that is known.
    void load();
    void restoreList(const PageRecord&);
    // For a tab that was shown before the extensions had started.
    void extensionsReady();
    // Ends the page and keeps the address and the back list.
    void unload();
    // Brings record.sessionState up to date.
    void keepSession();
    void applyMuted();
    void applyDark();
    // url: what the page is for; an extension's page is made for it (#946).
    void create(WKPageConfigurationRef popup = nullptr, const std::string& url = {});
    bool extensionPage = false;
    // PlaceholderPages.cpp (#1312): a page that stands for the tab to
    // extensions while it has none, and what they were told last.
    struct Placeholder {
        Owned<WKViewRef> view;
        WKPageRef page = nullptr;
        HWND child = nullptr;
    } placeholder;
    std::string toldUnloaded;
    void makePlaceholder();
    void dropPlaceholder();
    bool takePlaceholder();
    uint64_t extensionID() const; // 0: extensions don't know the tab
    // The page's callbacks, for this tab.
    void connect();
    // MoveTabs.cpp
    std::unique_ptr<Tab> moved(Window& to);
    void release();
    // `forPage`: the load is a page's own, sent another way by Summit.
    void navigate(std::string url, bool forPage = false);
    void show(bool);
    void resized(RECT);
    desktop::ResponsiveState responsive;
    RECT responsiveRect(RECT room) const;
    Tab* followerFor(WKNavigationActionRef) const;
    bool toOpenTab(WKNavigationActionRef);
    bool routed(WKNavigationActionRef);
    bool rewritten(WKNavigationActionRef);
    bool leavesPin(WKNavigationActionRef);
    bool toContainer(WKNavigationActionRef);
    bool withoutContainer();
    // A web page whose container is not in the list any more (#1382): the tab
    // shows a question in its place, and keeps the container's number until the
    // answer (SiteWarnings.cpp).
    bool containerMissing() const;
    void askAboutContainer();
    bool containerAgain(); // of its pin; also true when it opens without one
    void openWithoutContainer();
    void leaveQuestion();
    // HttpsOnly.cpp. HTTPS-Only: httpsSent is the https address that loads in
    // place of an http one, and since when. httpOffer: the http address that
    // the failure page lets a person go on to. typedHttp: that of a name typed
    // without a scheme whose host has had https (#1016).
    HttpsOnlyRounds httpsRounds;
    std::string httpsSent;
    ULONGLONG httpsSentAt = 0;
    std::string httpOffer, typedHttp;
    std::string overHttps(const std::string& url) const;
    void startFile(const std::string& url); // over https first
    bool sentOverHttps(WKNavigationActionRef);
    void offerHttp(const std::string& url);
    void explainHttpsOnly(const std::string& url);
    // Since when the page to come is on its way, 0 when none is.
    ULONGLONG provisional = 0;
    // What a person asked this tab to load, until it arrives, for the
    // address field. The record is that of the page that is shown.
    std::string asked;
    // A page opened it and may still say its size (Links.cpp).
    bool sizeWaits = false;
    void popUpSized(WKRect frame);
    // The address of the page that is shown.
    std::string arrivedURL() const;
    // Connection.cpp (#937). secure: the engine's word for the page that is
    // shown; unverified: the load failed over the site's certificate.
    bool secure = false, unverified = false;
    // SiteWarnings.cpp (#901): the warning that the tab shows.
    std::shared_ptr<const SiteWarning> warning;
    bool warned(WKNavigationActionRef, WKFramePolicyListenerRef);
    void warn(const SiteWarning&);
    void leaveWarning();
    // A warning, or a page that did not load: the one before it is still there.
    bool coversPage() const;
    bool canGoBack() const;
    // OffTheRecord.cpp (#902): the visit that the tab belongs to. apart: its
    // page is not of the ordinary session. unrecorded: nothing about it is
    // written down, not even that its site asks for such visits; whatever
    // keeps something of a tab asks this.
    std::shared_ptr<OffTheRecordVisit> offTheRecord;
    bool apart() const;
    BrowsingKind kind() const; // a visit counts as private
    bool unrecorded() const;
    // The last address here that its site answered, also before a restart. A
    // site can ask to be left out of the records as it answers: until then
    // nothing that is written down or sent has the address.
    std::string answeredURL;
    bool unanswered() const;
    // What the closed tabs and the other devices get, empty for nothing.
    PageRecord answeredPage() const;
    bool lockedAway() const; // SpaceLocks.cpp (#1377)
    summit::TabRecord mayRecord() const; // for the clean-up
    bool canGoOffTheRecord() const;
    void visitOffTheRecord(const std::string& url);
    void endVisit();
    void changeSession(std::shared_ptr<OffTheRecordVisit>);
    void joinVisit(const Tab& opener, const std::string& url, bool itsPage = false);
    bool leavesVisit(WKNavigationActionRef);
    // Certificates.cpp (#938): the certificate the load that failed ended over.
    std::shared_ptr<const RefusedCertificate> refusedCertificate;
    bool askedAboutCertificate(WKAuthenticationChallengeRef);
    void explainCertificate(const std::string& url);
    bool onAcceptedCertificate() const;
    bool asksOffTheRecord(WKURLResponseRef);
    void noteConnection();
    Connection connection() const;
    void addressChanged();
    // Reload, also of an address whose load ended before the tab had a page.
    void reload(bool fromOrigin = false, LoadStart = LoadStart::Person);
    // Stop, also of a load the engine does not have yet.
    void stop();
    void stopped();
    // Answers a navigation with no, and ends the load that was for it.
    void refuse(WKNavigationActionRef, WKFramePolicyListenerRef);
    void showNothing();
    void startOver();
    bool startsOver = false;
    // A name and password in an address are for the question of its server.
    bool signsInByAddress(WKNavigationActionRef);
    // A link for another program (ExternalLinks.cpp): no page loads for it.
    bool handsOn(WKNavigationActionRef);
    // The buttons of what Summit shows on a store's page (Extensions.cpp).
    bool storeOfferChosen(WKNavigationActionRef);
    bool storeOffer = false; // It is on this page.
    std::string storeOfferDismissed; // Closed on this address.
    void handOn(const std::string& url, externallinks::Request);
    // Its open question goes with the page that asked.
    void dropQuestion();
    bool asksProgram() const;
    ULONGLONG askedProgram = 0; // when this page asked, GetTickCount64
    void takeSignIn(std::string& url);
    void noteMethod(WKNavigationActionRef);
    void setZoom(double);
    void applyUserAgent();
    void changed();
    void committed();
    void finished();
    void fail(WKErrorRef);
    // The texts of LoadErrors.cpp in the page's place.
    void showFailure();
    void configureDialogs(WKPageUIClientV16&);
    void configureMenu();
    // Capture.cpp (#606).
    void configureCapture(WKPageUIClientV16&);
    void configureStorageAccess(WKPageUIClientV16&);
    void configureProtectedMedia(WKPageUIClientV16&); // #1059
    void configureSiteQuestions(WKPageUIClientV16&); // notifications (#942)
    uint32_t captureKinds() const;
    std::wstring captureNotice() const;
    void stopCapture();
    bool captureChoiceSaved() const;
    void forgetCaptureChoice();
    // WebKit reports a capture that ends in its first 3 s only when its own
    // timer fires; Window rechecks the tabs a little later (captureTimer).
    void refreshCaptureState();
    static constexpr UINT_PTR captureTimer = 2;
    // Keep a hidden tab awake and a covered window drawn (Freezing.cpp).
    bool playingAudio() const;
    bool capturing() const { return captureKinds(); }
};
// The line over a page about its translation: a text, and buttons with the
// command each gives (Translation.h).
struct TranslationNotice {
    std::string text;
    std::vector<std::pair<std::string, std::string>> buttons;
};
struct Button {
    unsigned id;
    RECT rect;
    const wchar_t* glyph;
    const wchar_t* help;
    bool enabled = true;
};
// A tab, a tab group's header, or in the sidebar a folder of pinned tabs.
struct StripItem {
    int64_t key; // the tab's id, or the group's or folder's negated
    RECT rect, close, audio;
    bool folder = false;
    int depth = 0; // groups around it, in the sidebar
    int pin = -1;  // one of the profile's: its number in Window::pinItems
    bool group() const { return key < 0 && !folder; }
};
// The strip before a change, for Undo (core/ChangeStack.h).
struct StripState {
    struct Entry {
        PageRecord record;
        std::string pinTarget, pinTitle;
        int64_t lastUsed = 0;
        bool muted = false;
        std::string space, pin;
        bool closing = false; // by the change itself
        std::string answeredURL;
        uint32_t container = 0;
    };
    TabStrip strip;
    std::vector<TabTiling> tilings;
    std::map<int64_t, Entry> tabs;
    int64_t selected = 0;
    std::vector<int64_t> gone; // closed when this state is taken back
    std::shared_ptr<PinChange> pins; // what the change did to the profile's pins
};
// What menus and drags do with the profile's pins (Pins.cpp).
struct PinCommand {
    enum class Do {
        Favorite, Unfavorite, Into, Out, NewFolder, FolderAround, FolderInside, Up, Down, Space, Name, Look, Ungroup, Delete,
        Place,   // dropped: in space (kFavorites, empty: here), into, before
        PlaceTab // dropped below the pins, before the tab beforeTab (0: last)
    } what = Do::Place;
    std::string pin;  // a pin or folder,
    int64_t tab = 0;  // or a tab, which is pinned first
    std::string into, before, space, text, color;
    int64_t beforeTab = 0;
};
struct Window {
    Application& app;
    // A Tor window (#609) is private too.
    const bool privateMode, tor;
    BrowsingKind kind() const { return BrowsingKindOf(privateMode, tor); }
    // One page and its address, without tabs (#716). Not in the session.
    const bool compact;
    // The empty tab of a window made for another, which takes its place.
    int64_t blankTab = 0;
    // The empty tab opened because all others were closed together, and one of
    // those: Undo closes it again unless it was used (#920).
    int64_t standIn = 0, standsFor = 0;
    bool standInTyped = false; // in the address field, and no command
    bool standInUnused() const;
    // A small window above other programs' windows (#841; Links.cpp).
    bool above = false;
    void setAbove(bool);
    void askSize(int width, int height); // of a small window's page
    const int64_t id = Tab::newID();
    HWND hwnd = nullptr, address = nullptr, find = nullptr, tip = nullptr;
    UINT dpi = 96;
    HFONT font = nullptr, smallFont = nullptr, boldFont = nullptr, largeFont = nullptr, icons = nullptr, tinyFont = nullptr, tinyIcons = nullptr;
    HBRUSH field = nullptr;
    bool dark = false, editing = false, finding = false, fullscreen = false;
    bool fillingFind = false; // its text comes from the page: no search yet
    Tab* fullscreenTab = nullptr;
    HWND fullscreenHint = nullptr;
    bool extensionRefresh = false;
    bool minimized = false, maximized = false, closing = false, pendingRefresh = false, filling = false;
    WINDOWPLACEMENT placement { sizeof(WINDOWPLACEMENT) };
    RECT siteRect {}, hintRect {}; // in the address field
    // Other windows cover all of this one (since coveredSince, GetTickCount64),
    // and whether its shown page is therefore not drawn (#619, #692;
    // Application::updateCoverage).
    bool covered = false, occluded = false;
    ULONGLONG coveredSince = 0;
    RECT pageRect {}, addressRect {}, tabRow {}, noticeRect {};
    int addressEnd = 0; // Where the buttons in the address field begin.
    // In the strip's order (follow()); active is the selected one's index.
    std::vector<std::unique_ptr<Tab>> tabs;
    TabStrip strip;
    size_t active = 0;
    ChangeStack<StripState> changes;
    OpenerReturn openerReturn;
    // The strip on screen (Strip.cpp). sideRect: the vertical tabs.
    std::vector<StripItem> stripItems;
    RECT stripRect {}, sideRect {}, liveLine {};
    int stripScroll = 0, stripLength = 0;
    struct {
        UINT32 id = 0;
        POINT start {};
        int scroll = 0;
        ULONGLONG time = 0;
        bool moved = false;
    } stripTouch;
    bool revealSelected = true;
    int64_t hoverItem = 0;
    // After a close by the mouse the tabs keep their width while the pointer is
    // over the row, so that the next cross comes under it (#930).
    struct { int width = 0, end = 0, room = 0; size_t count = 0, fewest = 0; } heldTabs;
    RECT toastRect {}, failureRect {};
    struct Drag {
        int64_t key = 0;
        POINT start {}, now {};
        bool moving = false, resizing = false;
        size_t index = 0;
        int64_t group = 0;
        RECT marker {};
        // Resting on another tab, or over a pane of the page: a split view.
        int64_t join = 0, tile = 0, before = 0;
        std::optional<PinCommand> pin; // what a drop does with a pin
        unsigned mark = 0; // the button of a space at the sidebar's foot (#1360)
        TileSide side = TileSide::Right;
    } drag;
    static constexpr UINT_PTR joinTimer = 5, dragScrollTimer = 15;
    // Held at an end of the sidebar's list while the profile has pins in it.
    void dragScroll(bool due);
    bool dragScrolling = false;
    // The button or tab with the keyboard focus while the page and the
    // address field have not (F6): a command id, or a strip item's key
    // when focusInStrip.
    int64_t focusKey = 0;
    // The one that had it when a dialog or another program took the focus.
    int64_t leftKey = 0;
    HWND leftControl = nullptr;
    bool focusInStrip = false;
    bool accessNamed = false; // a UI Automation client has asked
    // A message about something done to tabs, with a button (Undo).
    std::wstring toast, toastButton;
    std::function<void()> toastAction;
    static constexpr UINT_PTR toastTimer = 3, cleanUpTimer = 4;
    int64_t cleanUpDue = 0;
    // The last mouse button released over a page: a link opened within its
    // click opens as the click asked (Ctrl or the middle button: behind).
    struct Click {
        ULONGLONG time = 0;
        bool middle = false, ctrl = false, shift = false, alt = false;
    } lastClick;
    ULONGLONG lastInput = 0; // a key or a button, GetTickCount64; not typing in the window's own fields
    // What this action itself was clicked with, from the engine (Tab.cpp).
    Click clickOf(WKNavigationActionRef) const;
    bool backgroundClick(WKNavigationActionRef action) const
    {
        const auto click = clickOf(action);
        return (click.middle || click.ctrl) && !click.shift;
    }
    std::vector<Button> buttons;
    std::unique_ptr<Palette> palette;
    std::unique_ptr<LiveList> liveList; // below the vertical tabs
    // Media Controls (MediaPanel.cpp): open while it is there.
    std::unique_ptr<MediaPanel> media;
    // DownloadPanel.cpp: the downloads (Downloads.h) under the toolbar.
    std::unique_ptr<DownloadPanel> downloadPanel;
    void toggleDownloads(bool quiet = false);
    void downloadStarted();
    void downloadsChanged();
    void paintDownloads(const Painter&, const Colors&, const Button&) const;
    // TabCards.cpp: the card of the tab under the pointer (#713) and the
    // tabs while Ctrl+Tab is held (#714).
    static constexpr UINT_PTR cardTimer = 7, cycleTimer = 8;
    std::unique_ptr<TabCard> card;
    std::unique_ptr<TabSwitcher> switcher;
    RecentTabCycle<int64_t> cycle;
    // Mouse.cpp (#717, #740)
    struct Gesture {
        mouse::Recognizer strokes; // in screen pixels at 100 %
        HWND page = nullptr, trail = nullptr;
        MSG press {};
        bool swallow = false;
    } gesture;
    static constexpr UINT_PTR swipeTimer = 16;
    HistorySwipe historySwipe;
    HWND swipeLabel = nullptr;
    int64_t swipeTab = 0;
    void finishSwipe(bool commit);
    void wheelResult(Tab&, double, double, bool, bool, bool, bool);
    bool mouseKey(const MSG&);
    void endGesture();
    void paintTrail(HDC, const RECT& client);
    void jumpToSelection();
    void findSelection();
    void searchSelection();
    // The system's share dialog (Share.cpp, #816).
    void sharePage();
    void shareLink(const std::string& url, const std::string& title);
    void shareSelection();
    void exportBookmarks();
    // PlaceLinks.cpp (#1363)
    void exportSpaces();
    void copyLinks(const std::vector<BookmarkNode>&);
    void copySpaceLinks(const std::string& space);
    void openPinsIn(const std::string& folder);
    void saveLinksFile(const std::wstring& title, const std::wstring& name, std::function<std::string()> html, const std::wstring& saved);
    // Bookmarks.cpp (#936): the page of all bookmarks, and menus of folders.
    void showBookmarks();
    void bookmarkItems(HMENU, const BookmarkNode& folder);
    void openBookmark(const std::string& url, bool behind = false);
    void openBookmarkFolder(int64_t);
    // BookmarkBar.cpp (#931): the row under the toolbar, whose entries are
    // buttons of the window; the first barCount fit.
    RECT bookmarksRect {};
    std::vector<std::wstring> barTexts;
    size_t barCount = 0;
    struct BarDrag {
        int64_t id = 0; // the entry that is held
        POINT start {};
        bool moving = false;
        int64_t into = 0; // a folder, or before the child at index
        size_t index = size_t(-1);
        RECT marker {};
    } barDrag;
    int bookmarksRow() const; // its height, 0 when it is not shown
    void layoutBookmarks(const RECT& row, const std::function<void(Button)>& place);
    void paintBookmark(const Painter&, const Colors&, const Button&) const;
    void paintBarMark(const Painter&, const Colors&) const;
    void popBookmarks(const BookmarkNode& folder, RECT from);
    void openBarEntry(unsigned id, bool behind);
    void barMenu(int64_t id, POINT screen);
    bool barContextMenu(POINT client, bool keyboard);
    bool barPlace(POINT client);
    bool barMouse(UINT message, POINT client);
    void endBarDrag();
    bool dropOnBar(POINT client, const std::vector<PageRecord>&);
    void savePage();
    void viewSource();
    // SmallCommands.cpp (#948).
    void copyHighlightLink();
    void readAloud(); // or stops
    void print(WKFrameRef = nullptr); // frame: window.print(), and its script waits
    void savePDF();
    std::shared_ptr<Sharing> sharing;
    void searchFor(Tab& from, const std::string& terms);
    // PageTools.cpp. The bars above the page while it is scrolled down
    // (#732): lift is how far they are out of the window, slide on the way.
    scrollchrome::Toolbar scrolled { 88 };
    int lift = 0;
    struct Slide {
        int from = 0, to = 0;
        ULONGLONG start = 0;
    } slide;
    static constexpr UINT_PTR slideTimer = 10;
    int barsHeight() const;
    void invalidateBars();
    // The address field at the top of the sidebar (#1036, AddressInside.cpp).
    bool addressInside() const;
    using PlaceButton = std::function<void(unsigned id, int x, int y, const wchar_t* glyph, const wchar_t* help)>;
    struct PageButton { unsigned id; const wchar_t* glyph; const wchar_t* help; };
    int layoutInside(const PlaceButton& button);
    void fieldMarks(const PlaceButton& button);
    std::vector<PageButton> pageButtons();
    bool barsInUse() const;
    bool barsHeld() const; // for other reasons than the pointer
    bool pointerAtBars() const;
    void pageScrolled(const scrollchrome::Position&);
    void revealBars();
    void showBars();
    void placeBars(int up);
    void slideBars();
    void stepBars();
    void barsPointer(const MSG&);
    // FocusMode.cpp: Compact Mode and Focus Mode (#948).
    ChromeReveal reveal;
    bool compactMode = false, focusMode = false, modesTimed = false;
    static constexpr UINT_PTR modesTimer = 12;
    void setModes(bool compactMode, bool focusMode);
    void applyModes();
    void timeModes();
    void modesPointer();
    void modesTick();
    void needBars();
    bool tabsAway() const;
    // The Search button at selected text (#720).
    HWND searchButton = nullptr;
    std::string searchText;
    void showSearchButton(const selectionsearch::Selection&);
    void hideSearchButton();
    void pressSearchButton();
    // TranslateText.cpp; text, when given, is translated at once.
    void translateText(const std::string& text = {});
    void translateSelection();
    // What a search in this window goes to.
    std::wstring searchEngineName() const;
    void cardHover(int64_t key);
    void cardDue();
    void cardChanged(int64_t tab);
    void closeCard();

    // GroupPanel.cpp: the tabs of a closed group or a folder (#736).
    static constexpr UINT_PTR panelTimer = 9;
    std::unique_ptr<GroupPanel> panel;
    std::unique_ptr<ReplaceBar> replacing;
    // Responsive Design Mode (ResponsiveDesign.cpp); the last choices are a
    // new tab's.
    std::unique_ptr<ResponsiveBar> responsive;
    desktop::ResponsiveState lastResponsive;
    bool canBeResponsive() const;
    void toggleResponsive();
    void setResponsive(Tab&, desktop::ResponsiveState);
    void applyResponsive();
    void panelHover(int64_t key);
    void panelDue();
    void openPanel(int64_t key, bool focus);
    void closePanel();
    void showDetails(Tab&);
    std::vector<int64_t> cycleIDs() const;
    bool cycleKey(const MSG&);
    void cycleDue();
    void endCycle(bool cancel);
    void toggleMedia();
    // A tab has a player the panel can show.
    bool hasMedia() const;
    void mediaChanged();
    // SideMedia.cpp: the card of what plays behind the tab on show (#1044).
    Tab* sideMediaTab() const;
    int sideMediaHeight() const;
    void sideMediaAsk(Tab&, const char* command = "");
    std::wstring sideMediaLook() const;
    void sideMediaChanged();
    void sideMediaTick();
    void sideMediaWatch();
    void layoutSideMedia(RECT, const std::function<void(Button)>& place);
    void paintSideMedia(const Painter&, const Colors&);
    void sideMediaCommand(unsigned id);
    static constexpr UINT_PTR sideMediaTimer = 13;
    RECT sideMediaRect {};
    bool sideMediaTicks = false;
    std::wstring sideMediaShown;
    std::list<std::wstring> sideMediaTexts;
    // An APPCOMMAND_MEDIA_ command; false without a player.
    bool playPause(int command);
    std::vector<int64_t> menuTabs; // of the list of tabs, in its order
    std::vector<std::string> menuURLs; // or a bookmark folder to open: this and its id
    static constexpr std::string_view kBookmarkFolderScheme = "summit-folder:";
    unsigned hover = 0;
    Window(Application&, bool privateMode, bool tor = false, bool compact = false);
    // A private window's answers to its sites' questions (SiteQuestions.h).
    std::map<std::string, bool> siteAnswers;
    // WebApps.cpp (#947): the app that this small window is, if any.
    std::string webApp, webAppName, webAppScope;
    HICON appIcon = nullptr, appSmallIcon = nullptr;
    std::wstring appOutside() const;
    bool leavesApp(const std::string& url); // true when the link was opened elsewhere
    // Where what this window opens in a tab goes: itself, or for a small
    // window the browser window used last. itself when there can be none.
    Window& tabHome();
    void dropBlank();
    bool canBeSmall() const;
    ~Window();
    bool create(const WindowSession*);
    bool handle(MSG&);
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT message(UINT, WPARAM, LPARAM);
    int px(int n) const { return MulDiv(n, dpi, 96); }
    Tab* tab() const { return active < tabs.size() ? tabs[active].get() : nullptr; }
    void controls();
    void theme();
    void layout();
    void layoutAddress();
    // Connection.cpp: the connection's icon in the address field.
    Connection connectionShown = Connection::None;
    std::wstring connectionLabel, connectionName;
    Connection connectionNow() const;
    void connectionChanged();
    int placeConnection(const Painter&, int left, int right);
    // Containers (ContainerMenus.cpp, #1032): the name before the address, the
    // dot on a tab, and the menus.
    std::string containerShown;
    std::wstring containerName, containerHelp;
    std::vector<uint32_t> containersShown;
    uint32_t containerNow() const;
    std::string containerLook() const;
    int placeContainer(const Painter&, int left, int right);
    void paintContainer(const Painter&, const Colors&, const Button&) const;
    void paintContainerDot(const Painter&, uint32_t container, int x, int y, COLORREF back) const;
    void containerMenu(HMENU root);
    bool containerCommand(unsigned);
    bool containerButtonMenu(unsigned button);
    void paintConnection(const Painter&, const Colors&, const Button&) const;
    void showSiteInfo();
    void paint(HDC, RECT);
    void paintStart(HDC, const Colors&, Tab&, RECT area, POINT origin);
    RECT paintFailure(HDC, const Colors&, const Tab&, int top, int bottom, int width);
    void chrome();
    std::wstring notice() const;
    // The notice's own buttons (label, command), while it is a translation's.
    std::vector<std::pair<std::wstring, std::string>> noticeButtons;
    std::optional<TranslationNotice> translationNotice() const;
    std::optional<TranslationNotice> httpNotice() const;
    bool httpCommand(const std::string&);
    std::optional<TranslationNotice> warningNotice() const;
    bool warningCommand(const std::string&);
    std::optional<TranslationNotice> certificateNotice() const;
    bool certificateCommand(const std::string&);
    // The button and the notice's buttons, to tell whether they changed.
    std::wstring translationLook() const;
    void translationChanged(Tab&);
    std::wstring translationShown; // what layout() last made room for
    std::wstring feedsText; // of the button for the page's feeds (Feeds.cpp)
    static constexpr UINT_PTR noticeTimer = 6;
    std::wstring torStatus() const;
    void noticeChanged(Tab&);
    void invalidate();
    void fillAddress(const std::wstring&);
    // Scrolls the address, while nobody types in it, so that the end of the
    // site's name shows: it says whose site it is.
    void showSite();
    std::wstring addressShown; // what the field shows of the page, not what is typed
    std::pair<std::wstring, int> siteShown;
    // What the field draws in place of its text while that has no room, without the focus.
    std::wstring siteDrawn;
    void focusAddress();
    // The focus goes back to the page and the field shows its address.
    void leaveAddress();
    summit::Address resolve(const std::string&) const;
    // What loads for it; offer: Tab::typedHttp (HttpsOnly.cpp).
    std::string typedAddress(const summit::Address&, std::string& offer) const;
    void dismiss();
    void showHistory();
    void showFind(bool);
    void showReplace(bool);
    void capturePage(unsigned command);
    // Both bars, which are for the page shown.
    void closeFind();
    void findText(bool);
    void command(unsigned);
    // A button of the window: Reload is Stop while the tab loads. The command
    // and its keys always reload (#812).
    unsigned commandOf(unsigned button) { return button == Reload && tab() && tab()->loading ? unsigned(StopLoading) : button; }
    void menu(unsigned);
    // The pages before or after this one (#829): while Back or Forward is
    // held, or on a right click or the menu key. held: the button that is down.
    void stepsMenu(unsigned button);
    unsigned heldButton = 0;
    static constexpr UINT_PTR holdTimer = 11;
    void toggleFullscreen();
    bool pageFullscreen(Tab&, bool enter);
    void hideFullscreenHint();
    // container: otherwise that of a closed tab that comes back, or the opener's.
    Tab* open(PageRecord = {}, bool select = true, WKPageConfigurationRef = nullptr, Tab* opener = nullptr, std::optional<uint32_t> container = std::nullopt);
    void insertTab(std::unique_ptr<Tab>, Tab* opener);
    void select(size_t);
    void close(Tab*);
    void navigate(std::string);
    // Private, or the selected tab is off the record (#902).
    bool unrecorded() const;
    void offTheRecordMenu(POINT);
    WindowSession session() const;
    unsigned hit(POINT) const;
    Colors colors() const;
    Colors barColors() const; // of the toolbar and the selected tab
    // theme() reads it; in high contrast the window has the system's colours.
    bool highContrast = false;
    COLORREF accentShown = 0;

    // Tabs.cpp
    size_t indexOf(int64_t id) const; // tabs.size() when missing
    Tab* findTab(int64_t id) const;
    // Also a pin that has no tab yet, by its number (Pins.cpp).
    void selectTab(int64_t id);
    // For what comes from outside the window (another program, an extension, a
    // new page): a question that is up belongs to the page behind it, so the
    // tab waits until the question has its answer (#1236).
    void showTab(int64_t id);
    void questionOver(); // the window takes input again
    int64_t waitingTab = 0;
    void step(int by); // the next or previous tab, past collapsed groups
    // Puts tabs in the strip's order after it changed, and shows it.
    void follow();
    void changing(const char* what, const std::vector<int64_t>& closing = {});
    StripState snapshot(const std::vector<int64_t>& closing) const;
    void undoTabs(bool redo);
    // Ctrl+Z, Ctrl+Shift+Z or Ctrl+Y went to the page: its script says when
    // nothing there used it (Commands.cpp).
    struct UndoKey {
        ULONGLONG time = 0;
        bool redo = false;
    } undoKey;
    static void installUndoKeys(WKUserContentControllerRef);
    void apply(const StripState&, bool redo);
    // A person's close (Ctrl+W, the close box): a pinned tab unloads (#632).
    void closeByUser(Tab*);
    void unloadPinned(Tab&, bool reset);
    void remove(const std::vector<int64_t>&, bool record = true);
    std::shared_ptr<const ClosedPlace> closedPlace(const Tab&) const;
    void putBack(Tab&, size_t index);
    std::vector<Tab*> reopenSession(ClosedSession);
    std::vector<int64_t> undoable(std::vector<int64_t>) const;
    std::wstring closedTabs(const std::vector<int64_t>&) const;
    void closeTogether(const std::vector<int64_t>&, const std::wstring& message, bool cleaned = false, const char* change = "Close tabs");
    std::vector<HygieneTab> hygieneTabs() const;
    void closeDuplicates();
    void sort(TabSort);
    void unloadOthers(Tab& keep);
    void pin(Tab&, bool);
    void editPin(Tab&);
    void separateFromPin(Tab&);
    void duplicate(Tab&, bool show = true);
    bool openBeside(unsigned button, bool show);
    void group(Tab&, int64_t group = 0, int64_t parent = 0);
    void nameGroup(int64_t);
    std::wstring groupName(int64_t) const; // "Outer / Inner"
    std::wstring folderName(int64_t) const;
    void nameFolder(int64_t);
    void putInFolder(Tab&, int64_t folder);
    void closeGroup(int64_t);
    void unloadGroup(int64_t);
    // MoveTabs.cpp (#733, #734)
    bool takesTabsOf(const Window&) const;
    void moveMenu(PopupMenu&, Tab&);
    void dropOutside(int64_t tab, POINT screen);
    void acceptDrops();
    void dropMark(std::optional<POINT>);
    void dropped(POINT, const std::vector<fs::path>& files, const std::vector<std::string>& links);
    // Spaces.cpp (#1033). space: the one on show, by its id.
    std::string space;
    bool spacesOn() const; // not in private and small windows
    const SpaceEntry& activeSpace() const;
    uint32_t spaceContainer() const;
    std::string newTabSpace() const { return spacesOn() ? activeSpace().id : std::string(); }
    const SpaceEntry& spaceOf(const Tab&) const;
    bool inSpace(const Tab&, const std::string& id) const;
    // Whether the strip has it: the tabs of the space on show.
    bool inStrip(const Tab&) const;
    std::vector<Tab*> stripTabs() const;
    std::vector<int64_t> shownMembers(int64_t groupOrFolder) const;
    std::wstring spaceWords(const Tab&) const; // its space's name when that is not on show
    void followSpace();
    bool alignSpaces();
    void joinSpace(Tab&, const Tab& anchor);
    void selectSpace(const std::string& id);
    void switchSpace(int by);
    // The profile's pinned tabs (#1030, Pins.cpp), the same in every ordinary
    // window. In private, Tor,
    // web app and small windows, a window has pinned tabs of its own.
    bool pinsOn() const;
    // Whether the tab may make or change one of them: no other place decides.
    bool mayPin(const Tab&) const;
    struct PinRow {
        std::string id, parent, space;
        int64_t key = 0; // as StripItem's: its tab's, or a number of its own
        int depth = 0;
        bool folder = false, closed = false; // of folders
        bool unread = false;                 // something in a closed folder is
        size_t pages = 0;                    // in a folder and those in it
        Tab* tab = nullptr;                  // null until it is used here
        std::wstring title;
        std::string icon, color, url;
        uint32_t container = 0;              // of its pin
    };
    // The tiles that every space shows (a folder is one), and the rows of the
    // space on show with their folders open and closed as in this window.
    std::vector<PinRow> favorites() const;
    std::vector<PinRow> pinRows() const;
    // The pages in a folder and in those in it.
    std::vector<PinRow> pinsInFolder(const std::string& id) const;
    std::vector<PinRow> pinRowsOf(const std::string& space, const std::set<std::string>& closed, const std::string& selected) const;
    std::set<std::string> closedPins;
    void closePinFolder(const std::string& id, bool closed);
    int64_t pinKey(const std::string& id) const;
    std::string pinAt(int64_t key) const; // empty: no pin of the profile
    bool pinFolderAt(int64_t key) const;
    // The tabs that the strip steps through, also pins without a tab.
    std::vector<int64_t> listedKeys() const;
    // The pin's tab; made, not loaded, when it has none here.
    Tab* tabOfPin(const std::string& id) const;
    Tab* usePin(const std::string& id);
    Tab* makePinTab(const std::string& id);
    // The window's pinned tabs as the profile's pins are now.
    void refreshPins();
    // Tabs of pins that need none go, once nothing asks the person about one.
    void tidyPins();
    void dropPinTabs(const std::vector<int64_t>&);
    void leavePin(Tab&, bool remember);
    Tab* pinAfterClose(const Tab& closed);
    // Each one change for Undo.
    bool pinCommand(const PinCommand&);
    bool canPlacePin(const std::string& pin, const std::string& space, const std::string& into) const;
    bool changePins(const std::function<bool(PinMap&, const std::vector<SpaceEntry>&)>&);
    bool changePin(Tab&, const char* what, const std::string& url, const std::string* title, const std::string& pageTitle);
    bool pinTab(Tab&, bool on, const std::string& space = {});
    void titlePin(const Tab&);
    std::string pinOfClosed(const ClosedPlace&) const;
    mutable std::map<std::string, int64_t> pinNumbers; // of folders, and of pins without a tab
    // PinMenus.cpp
    void pinMenu(Tab&, POINT);
    void pinFolderMenu(const std::string& id, POINT);
    bool pinItemMenu(int64_t key, POINT);
    void pinPlacesMenu(PopupMenu&, const std::string& id);
    void namePinFolder(const std::string& id);
    void choosePinFolderIcon(const std::string& id);
    void newPinFolder(PinCommand);
    std::string askFolderName(const std::wstring& title, const std::wstring& accept, const std::string& now);
    // PinStrip.cpp: them on screen. In the strip across the top only so many
    // that the tabs have room: the others are behind one button.
    static constexpr int64_t morePins = -(int64_t(1) << 29);
    std::vector<PinRow> pinItems;
    std::vector<int64_t> pinsBehind;
    RECT pinLine {}; // between them and the tabs
    int layoutPins(int left, int right, int y, bool narrow);
    int layoutPinsAcross(int x, int room);
    int64_t pinItemOf(const std::string& pin) const;
    const PinRow* pinRowAt(int64_t key) const;
    bool pinPanel(int64_t key) const;
    bool hasPanel(int64_t key) const; // of these, or a folder of the window's own
    void chooseFolder(int64_t key);
    struct Listed {
        std::wstring title;
        std::string url;
        Tab* tab = nullptr; // null: a pin without one
        bool loaded = false;
        int64_t key = 0; // 0: there is none
    };
    Listed listed(int64_t key) const;
    HBITMAP listedIcon(const Listed&, int side) const;
    void paintPin(const Painter&, const Colors&, const StripItem&);
    void paintClose(const Painter&, const Colors&, const StripItem&);
    void fitPins();
    // SidebarFile.cpp (#1039).
    void openImported(const std::vector<importing::StoredSidebar::OpenTab>&, uint64_t mark);
    void closeImported(uint64_t mark);
    void pinTip(int64_t key);
    RECT backIcon(const StripItem&) const;
    void paintLeft(const Painter&, const Colors&, COLORREF behind, const RECT& icon);
    std::wstring pinTipText;
    bool dropPinPlace(POINT);
    std::shared_ptr<PinChange> pinChange; // of the change going on
    bool refreshingPins = false, tidyingPins = false;
    bool staysPut = false; // the tabs change, but the strip does not scroll to the selected one
    // SpaceFoot.cpp
    int spaceFoot() const; // the height of the marks' row
    bool overSpace(POINT); // a drag, in drag.mark
    void showMarkedSpace();
    bool dropOnSpace(int64_t key, unsigned mark);
    void layoutSpaces(RECT, bool narrow, const std::function<void(Button)>& place);
    void paintSpace(const Painter&, const Colors&, const Button&);
    // At the middle of `where`: a theme's colors differ from place to place.
    Colors sideColors(const RECT* where = nullptr) const;
    // SpaceThemes.cpp
    SideTheme* sideTheme() const;
    void paintSide(const Painter&, const RECT& area, POINT shift = {}) const;
    void themeSpace(const std::string& id);
    mutable std::shared_ptr<SideTheme> themeShown;
    void spaceButton(unsigned id);
    bool spaceContextMenu(POINT client, bool keyboard);
    bool swipeSpaces(int delta, POINT screen);
    std::list<std::wstring> spaceTexts;
    COLORREF listShade = CLR_INVALID; // the tint the live folders have
    // SpaceMenus.cpp
    void moveTabToSpace(Tab&, const std::string& id);
    void newSpace(int64_t moving = 0);
    void renameSpace(const std::string& id);
    void deleteSpace(const std::string& id);
    void spaceMenu(PopupMenu&, const std::string& id);
    void spacesMenu(PopupMenu&);
    void toSpaceMenu(PopupMenu&, Tab&);
    void spaceChoices(PopupMenu&, Tab&);
    void homeSpacesMenu(PopupMenu&); // of a small window (#1371)
    int64_t usedAt = 0;              // when it last had the focus
    // TabCommands.cpp: what the menus do, as commands (#1354).
    std::optional<bool> offersTabCommand(unsigned) const;
    bool tabCommand(unsigned);
    POINT menuPlace(int64_t key) const;
    std::vector<int64_t> otherTabs() const;
    int64_t paneBeside(unsigned command) const;
    bool leftPin(const Tab&) const; // its tab is at another page (#1357)
    void backToPin(Tab&);
    std::vector<int64_t> pinsAway(const std::string& space) const;
    void returnPins(const std::string& space);
    void recordCleaned(const std::vector<int64_t>&);
    std::vector<int64_t> clearable(const std::string& space) const;
    void clearSpace(const std::string& id);
    void showPlace(const std::string& id, bool folder);
    // Startup.cpp: the questions before closing (#729).
    bool asking = false;
    bool ask(Closing, const ClosingState&);
    bool askToClose();
    bool canMuteSite(const Tab&) const;
    void muteSite(Tab&);
    void collapse(int64_t group, bool);
    void moveBy(Tab&, int by);
    void mute(Tab&, bool);
    void copyAddress(Tab&);
    std::string copied(const std::string& url) const;
    // Names and icons of tabs (#712), and Tidy Tabs (#723): core/TabOrganizer.h.
    void renameTab(Tab&);
    void setTabName(Tab&, const std::string& name);
    // RowNames.cpp: a name that is typed in its row (#1359). nameRow is false
    // where the row has no room for it: a dialog asks then.
    HWND rowName = nullptr;
    int64_t rowNamed = 0;
    bool rowNameKeys = false; // from the keyboard, where the focus goes back to
    RECT nameRect(const StripItem&) const;
    bool nameRow(int64_t key, bool keyboard);
    bool rowNameKey(const MSG&);
    void placeRowName();
    void endRowName(bool keep);
    void setRowName(int64_t key, const std::wstring& typed);
    void chooseTabIcon(Tab&);
    void tidyTabs();
    void scheduleCleanUp();
    void cleanUp();
    // RecentlyCleaned.cpp (#1041)
    std::vector<std::string> cleanedShown; // ArchiveID
    void cleanedMenu(HMENU history);
    bool cleanedCommand(unsigned);
    bool openCleaned(PageRecord, bool select); // false: its container is gone
    void cleanedReturned(const std::string& url, uint32_t container);
    void showToast(const std::wstring& text, const std::wstring& button = {}, std::function<void()> action = {});
    void hideToast();
    void tabMenu(Tab&, POINT screen);
    void groupMenu(int64_t, POINT screen);
    void folderMenu(int64_t, POINT screen);
    void stripMenu(POINT screen);
    void itemMenu(int64_t key, POINT screen);

    // Split.cpp: tabs side by side (core/TabTiling.h).
    std::vector<TabTiling> tilings;
    int64_t nextTiling = 1;
    std::optional<TileSplitter> splitter; // being dragged
    float splitterGrip = 0;
    HWND dropPanel = nullptr;
    TabTiling* tilingOf(int64_t tab);
    const TabTiling* tilingOf(int64_t tab) const;
    const TabTiling* shownTiling() const;
    bool onScreen(const Tab&) const;
    TileRect tileArea() const;
    RECT frameOf(const Tab&) const;
    void showPages(); // the pages on screen, at their places
    void hideForLock(bool); // PrivateLock.cpp
    // SpaceLocks.cpp (#1377)
    void leaveLocked();
    void lockSpace(const std::string& id);
    void unlockSpace(const std::string& id, std::function<void(Window&)> then);
    void removeSpaceLock(const std::string& id);
    void unlockGone();
    void tilingsChanged();
    bool dropTile(int64_t);
    void tile(Tab&, Tab& anchor, TileSide);
    void join(Tab&, Tab& anchor); // dropped onto a tab in the strip
    void untile(Tab&);
    void endTiling(Tab&);
    void arrange(Tab&, TileArrangement);
    void setFollower(Tab& leader, bool);
    void stepTile(int by);
    void toggleSplit();
    void openBeside(Tab& source, const std::string& url);
    void splitMenu(PopupMenu&, Tab&);
    std::vector<WindowSession::Tiling> sessionTilings() const;
    void restoreTilings(const std::vector<WindowSession::Tiling>&);
    bool splitMouse(UINT, POINT);
    void endSplitter();
    void dragOverPage(POINT);
    void hideDropPanel();

    // Preview.cpp: the link preview (core/LinkPreview.h).
    struct Preview {
        int64_t source = 0;
        std::unique_ptr<Tab> tab;
        HWND shade = nullptr, frame = nullptr;
        HWND buttons[3] {};
    } preview;
    bool readerAlways() const;
    void setReaderAlways(bool);
    void readerMenu(POINT);
    bool previewClick(WKNavigationActionRef) const;
    bool previewLink(Tab& source, const std::string& url);
    RECT previewPage() const;
    void layoutPreview();
    void paintPreview();
    void closePreview();
    void keepPreview(bool split);
    bool previewKey(const MSG&);

    // Commands.cpp: the registry's commands (core/Commands.h).
    bool webPage() const;
    bool available(std::string_view command) const;
    void runCommand(std::string_view id);
    bool pageCommand(unsigned);
    void runScript(const char*);

    // Strip.cpp
    bool vertical() const;
    bool tabsInCaption() const { return !fullscreen && !compact && !vertical(); }
    bool captionPressed = false;
    std::wstring groupText(const TabStrip::Group&) const;
    int sideWidth() const;
    bool sideOnRight() const; // the vertical tabs (#1378)
    void setSideOnRight(bool);
    void layoutStrip();
    void holdTabs(const StripItem&);
    void releaseTabs();
    void paintStrip(const Painter&, const Colors&);
    void paintTab(const Painter&, const Colors&, const StripItem&, Tab&);
    void paintGroup(const Painter&, const Colors&, const StripItem&, const TabStrip::Group&);
    void paintFolder(const Painter&, const Colors&, const StripItem&);
    const StripItem* stripHit(POINT) const;
    int64_t stripKey(int64_t tab) const; // the item that shows it
    bool stripMouse(UINT, POINT);
    void dropPlace(POINT, bool rested = false);
    void endDrag(bool drop);
    bool scrollStrip(int delta, POINT screen);
    void scrollStripTo(int position);
    bool touchStrip(UINT, WPARAM, LPARAM);
    void setVertical(bool);

    // Mcp.cpp: while a debugging client uses Summit (docs/mcp.md), the texts of
    // the robot in the address field and of the Stop button, and the tabs a
    // client acts in.
    std::wstring remoteTip, agentTip;
    std::vector<int64_t> remoteTabs;
    std::pair<std::wstring, std::wstring> remoteTexts() const;
    bool remoteChanged();

    // Access.cpp: UI Automation and the keyboard focus in the chrome.
    LRESULT accessible(WPARAM, LPARAM);
    void accessChanged(int64_t selected);
    void accessCollapsed(int64_t group, bool on);
    void announce(const std::wstring&);
    void focusChrome(bool strip, int64_t key);
    void revealRow(int64_t key);
    bool chromeKey(unsigned key, bool shift);
    void paintFocus(const Painter&, const Colors&);
};
struct Application {
    static Application* shared;
    fs::path path;
    Profile profile;
    ProfileWriter writer;
    void savingTrouble(const std::string& reason); // empty: it works again
    std::vector<std::function<void(Profile&)>> scrubWhenSaved;
    bool writable = true, restoring = false;
    // The profile could not be read at the start and can be now (#817): a
    // notice offers to start again, since nothing of this run is saved.
    bool profileBack = false, startAgain = false;
    UINT_PTR profileTimer = 0;
    std::vector<std::unique_ptr<Window>> windows;
    SharedTabs sharedTabs;
    bool sharingTabs = false;
    void sharingChanged();
    void share(Window&, bool fresh = false);
    void publish(Window&);
    void repaintShared();
    bool takePage(Window&, int64_t);
    bool retainPages(Window&);
    Owned<WKContextRef> context;
    Owned<WKPreferencesRef> preferences, privatePreferences;
    Owned<WKWebsiteDataStoreRef> store, privateStore;
    // For pages without Sync's controller (private and Tor windows, a
    // read-only profile), by PageKind.
    Owned<WKUserContentControllerRef> pageScripts[3];
    std::unique_ptr<PageTools> tools;
    std::unique_ptr<CleanedPage> cleanedPage;
    std::unique_ptr<win::ReadingList> readingList; // OwnPages.h (#945)
    std::unique_ptr<OfflineCopies> offlineCopies;
    std::unique_ptr<PrivacyReport> privacyReport;
    std::unique_ptr<Feeds> feeds;
    std::unique_ptr<BookmarkPages> bookmarkPages; // goes first: it knows the three
    // The setup at the first start (FirstRun.cpp).
    bool firstRun = false;
    void startFirstRun(bool fresh);
    void runSetup(Window&);
    void showBookmarksBar(bool);
    void bookmarksChanged(); // by a person, an import or Sync
    // Pages that ask to reach the local network or this computer (LocalNetwork.cpp).
    void startLocalNetwork();
    // Notifications for websites (#942).
    void startWebNotifications();
    void startLocation();
    void syncNotificationSites();
    // The Tor session (#609): its own store, network process and preferences
    // while a Tor window is open, and the tor that Summit runs for it.
    Owned<WKWebsiteDataStoreRef> torStore;
    // Certificates accepted in private and in Tor windows, by host: in memory
    // only, until the last such window closes (#938).
    std::map<std::string, std::set<std::string>> privateCertificates, torCertificates;
    std::vector<std::string> acceptedCertificates(const Tab&, const std::string& host) const;
    Owned<WKPreferencesRef> torPreferences;
    std::string torSecret;
    std::map<std::string, int> torSites; // by site: how often it was given new circuits
    void newTorConnection(Tab&);
    HttpsOnly httpsOnly;
    std::unique_ptr<WinSinceLastVisit> sinceLastVisit;
    std::unique_ptr<PageWatches> pageWatches; // #1376
    std::unique_ptr<WinSync> sync;
    std::unique_ptr<WinExtensions> extensions;
    std::unique_ptr<Containers> containers; // null: the engine has none
    std::unique_ptr<McpService> mcp;
    UINT_PTR saveTimer = 0, updateTimer = 0, syncTimer = 0;
    bool removal = false; // the next save is of one (scheduleRemoval)
    UINT syncInterval = 0;
    std::unique_ptr<TorService> tor;
    std::unique_ptr<PictureInPicture> pip;
    std::unique_ptr<DownloadList> downloads;
    std::unique_ptr<Translation> translation;
    std::unique_ptr<LiveFolders> live; // LiveFolders.cpp (#737)
    // Where typed addresses lead (core/AddressField.h).
    TypedRedirectWatch typedWatch;
    Application();
    ~Application();
    WKWebsiteDataStoreRef dataStore(bool privateMode, bool torMode = false, uint32_t container = 0);
    // Every store that settings for ordinary windows go to: the main one and
    // those of the containers in use.
    std::vector<WKWebsiteDataStoreRef> ordinaryStores() const;
    // With those of containers that no tab was opened in since Summit started.
    std::vector<WKWebsiteDataStoreRef> storesForClearing();
    // store: that of an off-the-record visit, whose pages are as private ones.
    Owned<WKPageConfigurationRef> configuration(bool privateMode, bool torMode = false, WKWebsiteDataStoreRef store = nullptr, uint32_t container = 0);
    // OffTheRecord.cpp (#902). Hosts: the list's, and those visited normally
    // until Summit ends.
    std::set<std::string> offTheRecordHosts, offTheRecordNormally;
    std::vector<std::weak_ptr<OffTheRecordVisit>> visits;
    void loadOffTheRecordSites();
    bool asksForOffTheRecord(const std::string& url) const;
    std::vector<std::shared_ptr<OffTheRecordVisit>> openVisits() const;
    // A private window or a visit, not Tor's.
    bool privateSessionOpen() const;
    void privateSessionEnded();
    // The window in front is one that stays above others: what opens from it
    // has to as well, or it is behind it.
    bool frontIsAbove() const;
    Window* open(bool privateMode, const WindowSession* = nullptr, bool torMode = false, bool compact = false, const WebApp* = nullptr);
    std::unique_ptr<WebApps> webApps;
    bool torReady() const { return tor && tor->state().ready(); }
    void startTor();
    // Spaces.cpp
    const std::vector<SpaceEntry>& spaces() const;
    const SpaceEntry* spaceNamed(std::string_view) const; // upper or lower case; null for none
    const std::string* pinSpace(const std::string& pin) const;
    void refreshSpaces();
    bool editSpace(const std::string& id, const std::function<bool(const std::string& key)>&);
    mutable std::vector<SpaceEntry> spaceList;
    mutable std::optional<std::map<std::string, std::string>> pinSpaces;
    // Pins.cpp (#1030).
    const std::vector<PlacedPin>& placedPins() const;
    const PlacedPin* placeOfPin(const std::string& id) const;
    // They changed, here or by Sync: in all windows.
    void pinsChanged();
    mutable std::optional<std::vector<PlacedPin>> placed;
    PinMap pinsShown;
    std::vector<PlacedPin> placedShown;
    Window* windowForImport(int64_t asked); // SidebarFile.cpp
    void loadPins();
    // A lasting container's name, which pins keep, and its number here.
    std::string containerName(uint32_t id) const;
    uint32_t containerNumber(const std::string& name) const;
    uint32_t containerOfPin(const std::string& id) const; // kUnknownContainer: asks first
    void lightPins();
    void fitPins();
    // Startup.cpp (#728).
    // pages: with those to open at every start.
    void startWith(WindowSession&, bool pages);
    // Pages to open at every start that are pins open in these, in the window
    // that is there then; the first is selected when it was to be.
    std::vector<std::string> startPins;
    bool selectStartPin = false;
    std::string pinOfPage(const std::string& url) const;
    void openStartPins(Window&);
    std::string startPagesText() const;
    bool setStartPages(const std::string&);
    // Windows ends the session: nothing is asked.
    bool ending = false;
    // Links.cpp
    // here: the window a link from outside would open in. The tab's window,
    // null when none shows it.
    Window* switchToOpenTab(const std::string& url, Tab* source, const Window* here = nullptr);
    void openOutside(Window&, const std::string& url);
    // The rules for links (#715, core/LinkRouting.h): one of another
    // application, one followed in a tab to another site, and the address to
    // load instead, if any. True when the link was opened.
    bool routeOutside(const std::string& url);
    bool routeFollowed(Tab&, const std::string& url, bool select);
    bool openRouted(const std::string& url, const routing::Decision&, Tab* from, bool select);
    std::optional<std::string> rewrittenAddress(const std::string& url) const;
    Window* outsideWindow();
    // from: whose link it is.
    Window* openSmall(bool privateMode, const std::string& url = {}, Window* over = nullptr, Tab* from = nullptr, uint32_t container = 0);
    void moveToSmall(Tab&);
    void setSiteMuted(const std::string& url, bool);
    std::unique_ptr<PagePictures> pictures; // TabCards.cpp
    std::unique_ptr<PageCaptures> captures; // after the first one
    std::unique_ptr<BusyTabs> busyTabs;
    void applyBusyTabs();
    std::unique_ptr<SignIns> signIns; // the same
    // MemorySaver.cpp (#735)
    UINT_PTR memoryTimer = 0;
    int memoryPressure = 0;
    void startMemorySaver();
    void checkMemoryIn(unsigned delay);
    void checkMemory();
    // EnergySaver.cpp (#948)
    UINT_PTR energyTimer = 0;
    void updateEnergySaver();
    void unloadUnusedTabs();
    void unloadUnlessEdited(Tab&, int64_t idle);
    // Unloading by hand (Unloading.cpp, #919): asks before something in the
    // tabs' pages is lost, over the window given; done gets how many went.
    void unloadByUser(std::vector<int64_t> tabs, HWND over, std::function<void(size_t)> done = {});
    // For an extension: nothing is asked, and nothing for done when something
    // would be lost with the page.
    void unloadIfIdle(int64_t tab, std::function<void(Tab*)> done);
    // Only asks the page; null when something would be lost with it.
    void ifIdle(int64_t tab, std::function<void(Tab*)> done);
    energy::Tab energyTab(const Tab&) const;
    void setReaderLook(const std::function<void(ReaderLook&)>& change); // Reader.cpp
    std::map<std::string, std::vector<PageRecord>> openInSpaces() const; // PlaceLinks.cpp (#1363)
    // SpaceLocks.cpp (#1377)
    UINT_PTR spaceTimer = 0;
    std::string openSpace();
    std::string closedID() const;
    void lockSpaces(const std::string& id = {}); // without one: all
    void spacesLocked();
    void watchSpaceLocks();
    void checkSpaceLocks();
    bool confirmPerson(HWND over, const std::wstring& reason);
    // PrivateLock.cpp (#948)
    UINT_PTR privateTimer = 0;
    void lockPrivateWindows();
    void unlockPrivateWindows(bool close);
    bool unlockFirst() const; // true, and the lock is in front, while they are locked
    void watchPrivateWindows();
    void checkPrivateWindows();
    // MoveTabs.cpp
    Tab* transfer(Tab&, Window& to, size_t index, bool merging = false);
    void moveToWindow(Tab&, Window&, const std::string* space = nullptr);
    void muteAll(Window& from);
    void pauseAll(Window& from);
    std::set<int64_t> mutedTogether;
    // Small windows that nobody used for some hours close (#1371, Links.cpp).
    void watchSmallWindows();
    UINT_PTR smallTimer = 0;
    Window* moveToNewWindow(Tab&, const POINT* at = nullptr);
    size_t mergeWindows(Window& into);
    void torChanged();
    void setTorProxy();
    std::string torBridges() const;
    void setTorBridges(const std::string&);
    void newTorCircuits();
    void closed(Window*);
    void schedule();
    // Something was removed that the copy beside the file is not to keep.
    void scheduleRemoval();
    void setSyncTimer(UINT interval);
    void save();
    void check();
    void updateScheduledConnections();
    void answersEnd(BrowsingKind);
    void startBlocker();
    void startBlockerService();
    void setBlocker();
    void setBlockerFor(bool apart);
    int blockerLevel = -1; // what the engine has
    // SitePanel.cpp: a site's own choices (Profile::ShieldChoices). Changing
    // one loads the site's pages again; forgetting a site removes what it
    // keeps, its history and all that the profile has of it.
    void startSiteChoices();
    void applySiteChoices(const std::string& site);
    void changeShield(const std::string& site, const std::string& permission, int32_t state);
    void forgetSite(const std::string& site);
    void forgetSiteData(const std::string& site, std::function<void()> done);
    void forgetSiteRecords(const std::string& site);
    void reloadSite(const std::function<bool(const Tab&)>& which);
    // PreferencePages.cpp: a setting takes effect in the open windows.
    void applySearch();
    void applyPreferences();
    void applyZoom();
    void applyBlocker();
    void applyPageTools();
    void setBlockerOff(const std::string& site, bool off);
    void applyProxy();
    void takeProxy();
    // What a person typed for a proxy ("host:port") serves Summit's own
    // requests too, until it is refused (none). In memory only.
    void signedInAtProxy(const std::string& server, std::optional<std::pair<std::string, std::string>> account);
    std::optional<TranslationNotice> scriptNotice() const;
    void scriptCommand(Window&, const std::string& command);
    // Windows’ proxy may have changed while Summit follows it.
    void checkProxy();
    void watchProxy();
    network::ProxySettings proxyInForce() const;
    network::ProxySettings proxyApplied;
    network::ResolvedDNS dnsApplied;
    void applyTracking();
    void applyFingerprinting();
    bool blendInLanguage { false };
    void setFingerprintingOff(const std::string& site, bool off);
    bool fingerprintingScriptsGiven = false;
    void applyHardened();
    Profile::Hardening hardeningFor(const Tab&) const;
    std::map<std::string, int> hardenedChoices; // what the engine was told, by site
    std::map<uint32_t, std::map<std::string, int>> hardenedGiven; // with the familiar hosts; by container, 0 for the main store
    std::map<uint32_t, std::map<std::string, int>> fingerprintingGiven; // what each ordinary store was told, by site; as hardenedGiven
    void redrawWindows();
    // Asks from when on, then clears what sites keep and the cache, or the cache alone.
    void askToClearSiteData(HWND owner, bool everything);
    void clearSitesSince(int64_t since, int64_t until, bool usedBefore, forgetting::SiteUses, std::function<void()> done);
    // History, recently closed tabs and what goes with them, all or since a
    // time (seconds since 1970); false when that is not saved.
    // container: that one's own alone (0: the shared one); none: all.
    bool forgetHistory(int64_t since = 0, std::optional<uint32_t> container = std::nullopt);
    void forgetForms(int64_t since = 0, std::optional<uint32_t> container = std::nullopt);
    // Containers with a history of their own (#1318, ContainerHistory.cpp):
    // the one a tab's pages are looked up in, and the only way to change it.
    // Of a container only its history and typedRedirects are in the Profile.
    std::unique_ptr<ContainerHistories> ownHistories;
    void openOwnHistories();
    bool hasOwnHistory(uint32_t container) const;
    const Profile& historyOf(const Tab*) const;
    bool changeHistory(const Tab&, const std::function<bool(Profile&)>& change, bool removal = false);
    FormHistory* formsOf(const Tab*) const;
    size_t formValues() const;
    void flushForms();
    std::vector<HistorySource> historySources() const;
    forgetting::SiteUses siteUses() const;
    std::string giveOwnHistory(uint32_t container);
    std::string endOwnHistory(uint32_t container, bool merge);
    std::wstring ownHistoryText(uint32_t container) const;
    std::wstring endOwnHistoryText(uint32_t container) const;
    bool clearOwnHistories(int64_t since, std::optional<uint32_t> container = std::nullopt);
    // Back and Forward of the open tabs lead to no cleared page (#915). Call it
    // before the session is saved. site: only lists that lead to it.
    void clearTabLists(const std::string& site = {});
    // "When Summit quits, clear" (Clearing.cpp, #819). At a start: what the
    // last end left over; pages wait (holdNavigation) until it is gone.
    std::unique_ptr<quitclearing::Note> quitNote;
    bool clearing = false, picturesLeftOver = false, clearingGivenUp = false;
    // What was asked to be cleared and is not done; the next start does it.
    std::unique_ptr<quitclearing::Pending> pendingClears;
    int leftOverClears = 0;
    std::vector<std::string> forgottenAtStart;
    uint64_t noteClear(quitclearing::Pending::Clearing);
    void clearDone(uint64_t note) { if (pendingClears) pendingClears->Finished(note); }
    void leftOverCleared();
    void clearUnfinished();
    // Clears that the engine has not finished: the last window's end waits
    // for them, up to two seconds.
    void clearBegins() { ++clearsUnderWay; }
    void clearEnds();
    void whenCleared(std::function<void()> done);
    int clearsUnderWay = 0;
    std::function<void()> cleared;
    void clearLeftOver();
    void clearAtQuit(std::function<void()> done);
    // Navigations wait until the content blocker's lists are in use (#599).
    struct HeldNavigation {
        WKPageRef page;
        WKNavigationActionRef action;
        WKFramePolicyListenerRef listener;
    };
    std::vector<HeldNavigation> held;
    // Pages wait for the blocking rules of extensions (#1072, #1314).
    bool waitsForRules(WKPageRef, WKNavigationActionRef);
    bool rulesPending(bool inTimer) const;
    UINT_PTR heldTimer = 0;
    bool blockerStarted = false;
    bool holdNavigation(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef);
    void letNavigationGo(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef);
    // The lists of fraudulent and malicious sites (SiteWarnings.cpp, #901).
    std::unique_ptr<safebrowsing::Updater> siteWarnings;
    void startSiteWarnings();
    SiteWarning warningFor(const Tab&, const std::string& url) const;
    bool warned(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef);
    // HTTPS-Only in ordinary and private windows: Preferences, or the site's
    // own choice (HttpsOnly.cpp).
    bool siteHttpsOnly(const std::string& url) const;
    // Media that play by themselves on url's site (#730); nothing: the default.
    std::optional<bool> siteAutoplay(const std::string& url) const;
    void setSiteAutoplay(const std::string& url, std::optional<bool> allowed);
    bool dropNavigations(WKPageRef);
    void releaseNavigations();
    // What Window::notice says while pages load without the lists the
    // blocker should use (#802). Empty: they are in use, or not wanted.
    std::wstring unprotected;
    bool unprotectedClosed = false, protectionChecked = false;
    UINT_PTR protectionTimer = 0;
    void checkProtection();
    // Hidden tabs' pages are frozen after a while (#617, #692), and a covered
    // window's page is not drawn (#619, #692): Freezing.cpp.
    summit::FreezeTimings freezeTimings = summit::FreezeTimings::FromEnvironment();
    UINT_PTR freezeTimer = 0, coverageTimer = 0;
    int64_t freezeDue = 0;
    std::vector<HWINEVENTHOOK> coverageHooks;
    bool sessionLocked = false;
    void updateFreezing();
    bool freezeExempt(const Tab&) const;
    Tab* findTab(int64_t id) const;
    void watchCoverage();
    void stopTracking();
    void scheduleCoverage();
    void checkCoverage();
    void updateCoverage(Window&);
    // SUMMIT_STARTUP_TRACE: the first navigation's policy, and when it went ahead.
    void noteNavigation();
    void noteBlockerReady();
    int run(const LaunchRequest&);
    // A window a start asked for, with the page beside --private-window or --new-window.
    Window* openAsked(bool privateMode, const std::string& url);
    // Summit started with a private window only: the windows of last time are
    // still saved and open before the first ordinary one (#981).
    bool sessionWaits = false;
    // Safe Mode (Startup.cpp, #948): this run starts without extensions and
    // the last session, which stays saved until it is asked for.
    static inline bool safeMode = false;
    bool keepSession = false, safeNoticeClosed = false;
    std::optional<TranslationNotice> safeNotice() const;
    bool safeCommand(const std::string& chosen);
    Window* openLastSession(const WindowSession* beside);
};
// MemorySaver.cpp: a process's own memory in bytes, 0: unknown.
uint64_t processMemory(DWORD pid);
// Nothing of a window, or of an area of its inside, can be seen (Freezing.cpp).
bool coveredWindow(HWND, const RECT* area = nullptr);
// The tab with this id in any window (Script.cpp).
Tab* tabWithID(int64_t id);
// Icons.cpp: site icons, drawn by the page and kept per site. icon() gives a
// premultiplied bitmap of side pixels: the site's icon or its first letter.
void requestIcon(Tab&);
HBITMAP icon(Tab&, int side);
// A tab icon a person chose: an emoji in its colours, or letters on a square.
HBITMAP chosenIcon(const std::string&, int side);
// The site's icon of an address, or its first letter.
HBITMAP pageIcon(const std::string& url, int side, bool privateMode);
// The icon kept for an address's site, or none.
HBITMAP siteIcon(const std::string& url, int side, bool privateMode);
// The site's icon as a PNG file beside the others, for Windows; empty when
// there is none.
std::wstring siteIconFile(const std::string& url);
bool savePicture(HICON, HBITMAP, const std::wstring& path);
void endWebNotifications();
void endLocation();
void configureLocation(WKPageUIClientV16&);
void startIcons(const fs::path& directory);
void forgetIcons();
void forgetPrivateIcons();
// What a saved answer of a site is called (SitePanel.cpp).
std::wstring sitePermissionLabel(const std::string& permission);
// Commands.cpp
void startCommands();
unsigned commandNumber(std::string_view id);
std::string_view commandName(unsigned command);
std::wstring shortcutLabel(std::string_view keys);
std::wstring shortcutFor(std::string_view id);
std::wstring tryAgainWith(const wchar_t* words); // "Press Ctrl+R ", with the person's keys
// The keys of a WM_KEYDOWN as core/Shortcuts.h writes them, or "".
std::string pressedKeys(const MSG&);
// Whether Ctrl+Alt and this key type a character in the keyboard layout in
// use, as AltGr does (Windows takes one for the other): then it is typed, and
// is no shortcut.
bool typesCharacter(const MSG&);
void copyText(HWND owner, const std::wstring&);
std::wstring clipboardText(HWND owner);
// Data.rc: a file built into Summit.exe.
std::string builtIn(const wchar_t* name);
bool readsAloud(); // SmallCommands.cpp
void stopReadingPrivate();
void showOwnConnections(Window&); // FirstRun.cpp
void showTaskManager(Application&); // TaskManager.cpp
void closeTaskManager();
// The built-in lists for links with tracking and redirectors (Commands.cpp).
const linkprivacy::Rules& linkRules();
// Startup.cpp: Summit in Windows' list of start-up apps.
// What shortcuts and the person's start-up list start; it stays over updates.
fs::path launcher();
void writeJumpList();
bool opensAtLogin();
bool setOpenAtLogin(bool);
}
