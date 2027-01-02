#pragma once
#include "core/BuildTarget.h"
#include "core/BrowsingKind.h"
#include "core/BeforeContact.h"
#include "core/AutoPictureInPicture.h"
#include "core/DarkPages.h"
#include "core/FindReplace.h"
#include "core/PageCapture.h"
#include "core/MouseGestures.h"
#include "core/HistorySwipe.h"
#include "core/PageProtections.h"
#include "core/ScrollChrome.h"
#include "core/SelectionSearch.h"
#include "core/Pins.h"
#include "core/Profile.h"
#include "core/FeedPages.h"
#include "core/TabTiling.h"
#include "core/TabFreezing.h"
#include "core/AddressField.h"
#include "core/SearchSuggest.h"
#include "core/SiteSearch.h"
#include "core/Suggest.h"
#include "core/Shortcuts.h"
#include "core/TabSelection.h"
#include "core/LinkPreview.h"
#include "core/TabGroups.h"
#include "core/FormResend.h"
#include "core/SiteForgetting.h"
#include "core/TabHygiene.h"
#include "core/ChangeStack.h"
#include "core/TabOrganizer.h"
#include "core/EnergySaver.h"
#if SUMMIT_MODERN_WEBKIT
#include <WebKit/WebKitView.h>
#include "AutoFillStore.h"
#include "core/AutoFill.h"
#include "Containers.h"
#include "OffTheRecord.h"
#include "ResponsiveDesign.h"
#include <DirectWindow.h>
#include <Window.h>
#else
#include <WebWindow.h>
#endif
#include <Messenger.h>
#include <Message.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class BButton;
class BCheckBox;
class BMenuBar;
class BCardLayout;
class BSplitView;
class BStringView;
class BFilePanel;
class BGroupLayout;
class BStatusBar;
class BGroupView;
class BMenu;
class BMenuItem;
class BMessageRunner;
class BStringView;
class BTextControl;
class BCardView;
class BBitmap;
namespace BMobileKit {
class MetalBar;
class MetalButton;
class SegmentedControl;
class CardGrid;
class TableView;
class TitleView;
class TabBar;
}
#if !SUMMIT_MODERN_WEBKIT
class BWebDownload;
#endif

namespace summit {
class SharedTabs;
class FrameHistory;
class FeedService;
class ToolButton;
class ExtensionActionButton;
class TabStripView;
enum class LoadFailure;
struct StripTab;
class ProgressLine;
class DownloadsButton;
class ShieldButton;
class VpnButton;
class ZoomButton;
class BookmarksBar;
class AddressSuggestions;
class TabCardWindow;
class TabSwitcherWindow;
struct SuggestionRow;
class FaviconCache;
class SharedProfile;
struct BrowserDataAnswer;
class ProtocolHandlers;
class PageTranslator;
struct ExtensionStoreItem;
// How a new window starts.
// Where a new small window (#716) goes.
BRect SmallWindowFrame();
// Another window of Summit's, or another program's, came to the front: the
// small windows kept above the others (#841) take their place. Any thread.
void KeptAboveWindowsLook();

struct BrowserWindowOptions {
    // The window's place in the saved session (windows are saved in key order).
    uint64 key = 0;
    // Pages to open; when empty, the saved tabs of session are restored.
    std::vector<std::string> urls;
    WindowSession session;
    // A page another page opened (B_WEBKIT_NEW_PAGE_REQUESTED), shown as the only tab.
    uint64 newPage = 0;
    std::string newPageURL;
    // Invalid: placed by the window itself.
    BRect frame;
    // Start without tabs; an extension's windows.create() fills the window.
    bool empty = false;
    // The session's tabs come back unloaded, the selected one too (#728).
    bool loadNone = false;
    // A private window: its context is the application's private one, and it
    // records no history, session or icons.
    bool privateBrowsing = false;
    // A private window with Tor (#330), privateBrowsing too: its context is
    // the application's Tor one, whose pages go through Summit's tor.
    bool tor = false;
    // A Tor window: tor's state when it opens (TorStateJSON), so that its
    // first pages know whether tor is connected before any message comes.
    std::string torState;
    // A web app's window (#75): the app's identifier (Profile::webApps).
    std::string webApp;
    // A pop-up a page opened with a size (window.open() with width and
    // height): it may be small, and has no bookmarks bar (#95).
    bool popup = false;
    // The space of the page that opened it (#1377).
    std::optional<std::string> ownerSpace;
    // The container (Containers.h) newPage's page is in, 0 for none.
    uint32 container = 0;
    // An extension's windows.create({type: "popup"}): popup, and without
    // the tab strip while it has one tab.
    bool extensionPopup = false;
    // The small window (#716): one page, its address and no tabs.
    bool smallWindow = false;
    // windows.create({focused: false}): it opens behind the active window.
    bool focused = true;
};
#if SUMMIT_MODERN_WEBKIT
// A direct window, so that on a GPU the engine can put pages straight into
// the screen (BWebKitView::WindowDirectConnected).
using BrowserWindowBase = BDirectWindow;
using BrowserWebView = BWebKitView;
#else
using BrowserWindowBase = BWebWindow;
using BrowserWebView = BWebView;
#endif
#if SUMMIT_MODERN_WEBKIT
// Whether a space is locked now, and whether a page's view belongs to one
// (#1377). From any thread.
bool AnySpaceShut();
bool InLockedSpace(const BMessenger& view);
#endif
// Whether Summit has the command (core/Commands.h) on this system.
bool HasCommand(std::string_view id);
// Text for a mailto: link's fields.
std::string MailtoEncode(const std::string& text);

class BrowserWindow : public BrowserWindowBase {
public:
#if SUMMIT_MODERN_WEBKIT
    // Command and the wheel zoom the page (#740). The window's thread.
    static void ShareTabs(SharedTabs&, const std::vector<BrowserWindow*>&, uint64 source, uint64 closing);
    bool WheelZooms() const { return fMouse.wheelZoom; }
    BrowserWindow(std::shared_ptr<SharedProfile> profile, std::string startURL, const BrowserWindowOptions& options,
        std::shared_ptr<BWebKitContext> context, bool extensionsEnabled = false);
#else
    BrowserWindow(std::shared_ptr<SharedProfile> profile, std::string startURL, const BrowserWindowOptions& options);
#endif
    uint64 Key() const { return fKey; }
    bool IsPrivate() const { return fPrivate; }
    bool IsTor() const { return fTor; }
#if SUMMIT_MODERN_WEBKIT
    rgb_color ExtensionColor(const char* key, rgb_color fallback) const;
    // The extension theme's colour alone, without the website's (#643).
    rgb_color ThemeColor(const char* key, rgb_color fallback) const;
    // As a view of the window draws it (ThemeColorFor): the website's
    // colour (#643) for the toolbar's views, and in the tab strip for the
    // selected tab only; the theme's otherwise.
    rgb_color ChromeColor(const BView* view, const char* key, rgb_color fallback) const;
#endif
    // Locked (#430): hidden, its pages' media paused, its title naming nothing.
    void SetLocked(bool);
#if SUMMIT_MODERN_WEBKIT
    // View › Sidebar: an extension's sidebar page beside the tabs. Called on
    // the application thread with the window locked (kOpenSidebarOnApp).
    void ShowSidebar(const std::string& extension, const std::string& url, const std::string& title);
    // Extensions' devtools pages for a tab's developer tools, made on the
    // application thread with the window locked (kOpenDevToolsExtensionsOnApp)
    // and handed to the tools window.
    void OpenDevToolsExtensionPages(int64 tab);
#endif
    // Closing, or quitting with Summit: no new menus.
    bool IsClosing() const
    {
#if SUMMIT_MODERN_WEBKIT
        return fClosingWindow;
#else
        return false;
#endif
    }
    // Browser windows that are open and not closing, across the application.
    static int32 CountOpenWindows();
    ~BrowserWindow() override;
    void MessageReceived(BMessage* message) override;
    // The "Icon" property: the site icon of the page shown, which the Deskbar
    // shows for the window in its window lists (see NoteWindowIcon()).
    BHandler* ResolveSpecifier(BMessage* message, int32 index, BMessage* specifier, int32 what,
        const char* property) override;
    status_t GetSupportedSuites(BMessage* data) override;
    bool QuitRequested() override;
    bool AddressCanUndo() const { return fAddressUndo.CanUndo(); }
    void AddressSet(const char* text) { fAddressUndo.Reset(text); }
    void MenusBeginning() override;
    void FrameMoved(BPoint where) override;
    void FrameResized(float width, float height) override;
    void Minimize(bool minimize) override;
    void Zoom(BPoint origin, float width, float height) override;
    using BrowserWindowBase::Zoom;
#if SUMMIT_MODERN_WEBKIT
    // index < 0 appends. A nonzero command is an extension's browser command
    // that is answered once this tab exists or could not be created.
    // A nonzero replaces closes that tab once the new one exists: extension pages and web
    // pages need different kinds of view, so moving a tab between them swaps its view.
    // A nonzero newPage shows the page of a B_WEBKIT_NEW_PAGE_REQUESTED
    // notification (url is then only what the tab shows until it loads).
    // A nonzero container opens the tab in that container (Containers.h): its
    // cookies and site storage are the container's.
    void CreateTab(const std::string& url, bool select = true, const char* extensionIdentifier = nullptr,
        int32 index = -1, uint64 command = 0, int64 replaces = 0, uint64 newPage = 0, uint32 container = 0,
        bool withOpener = false, int64 previewOf = 0);
    void WindowActivated(bool active) override;
    // The MCP server's requests (BrowserWindowMcp.cpp): JSON text in and out,
    // with the window locked (a kMcpRequest message, or McpService's lock).
    std::string McpRequest(const std::string& request);
    // Runs function with the page view of the tab (with the window locked);
    // false when the window has no such tab. tab 0: the selected one.
    bool McpWithView(int64 tab, const std::function<void(BWebKitView&)>& function);
    // The engine context of the window's pages (MCP tools for extension background pages).
    std::shared_ptr<BWebKitContext> McpWebKitContext() const { return fWebKitContext; }
#if SUMMIT_MODERN_WEBKIT
    void DirectConnected(direct_buffer_info* info) override;
    // Whether app_server killed the window's direct daemon thread, which it
    // does to a DirectConnected() over half a second: the pages then get no
    // word of the window moving or closing (BrowserWindow.cpp).
    bool DirectDaemonLost() const;
    // Until app_server's first DirectConnected() for the shown window has
    // returned, timeout at most; whether it has.
    bool WaitForDirectConnection(bigtime_t timeout) const;
#endif
#else
    void NavigationRequested(const BString& url, BWebView* view) override;
    void NewWindowRequested(const BString& url, bool primary) override;
    void NewPageCreated(BWebView* view, BRect frame, bool modal, bool resizable, bool activate) override;
    void CloseWindowRequested(BWebView* view) override;
    void LoadNegotiating(const BString& url, BWebView* view) override;
    void LoadCommitted(const BString& url, BWebView* view) override;
    void LoadProgress(float progress, BWebView* view) override;
    void LoadFailed(const BString& url, BWebView* view) override;
    void LoadFinished(const BString& url, BWebView* view) override;
    void MainDocumentError(const BString& url, const BString& error, BWebView* view) override;
    void TitleChanged(const BString& title, BWebView* view) override;
    void StatusChanged(const BString& status, BWebView* view) override;
    void NavigationCapabilitiesChanged(bool back, bool forward, bool stop, BWebView* view) override;
    void CreateTab(const std::string& url, bool select = true, BWebView* adopted = nullptr);
#endif
private:
#if SUMMIT_MODERN_WEBKIT
    struct CloseFocusState {
        int64 selected = 0;
        std::set<int64> highlighted;
        BMessenger focus;
        std::string address;
        int32 selectionStart = 0, selectionEnd = 0;
        uint64 generation = 0;
    };
#endif
    struct Tab {
        int64 id;
        BrowserWebView* view;
        std::string url, title;
        // The scripts of BrowserWindowPageTools.cpp its view has (bits).
        uint32 pageToolScripts = 0;
        bool loading = false, back = false, forward = false;
        // The page captures the camera, microphone or a screen.
        bool capturingCamera = false, capturingMicrophone = false, capturingScreen = false;
        // Paused from the capture bar (#439).
        bool cameraMuted = false, microphoneMuted = false, screenMuted = false, captureShown = false;
        // A JavaScript dialog is shown or waits for the tab (#432).
        bool dialogWaiting = false;
        bool highlighted = false;
        // An MCP client's lean tab (#648): its pages load no images.
        bool lean = false;
        // The page's colour for the chrome (#643, BrowserWindowWebsiteColors.cpp):
        // its theme-color, else the colour of its top or background; alpha
        // 0 for none.
        rgb_color pageColor = {0, 0, 0, 0};
        // Its background (alpha 0: unknown), for Page Tweaks' dark check.
        rgb_color pageBackground = {0, 0, 0, 0};
        // The media card (#646, BrowserWindowMediaCards.cpp): when the page
        // last started playing sound, and what its media are doing (read
        // from the page once a second while the card shows it playing).
        bigtime_t audibleSince = 0;
        int64 audibleOrder = 0;
        std::string mediaTitle, mediaArtist, mediaArtworkURL;
        std::shared_ptr<BBitmap> mediaArtwork;
        double mediaPosition = -1, mediaDuration = -1;
        bool mediaPaused = false, mediaSession = false, mediaVideo = false;
        int32 mediaVolume = -1;
        // Mute All Tabs muted it (BrowserWindowTabCommands.cpp).
        std::shared_ptr<int> mutedByAll;
        bool mediaSeekable = false;
        void ResetMedia();
        // Page Tweaks (#637): the host whose text size was put on the tab
        // and that size (1: none), and Edit Text on its page.
        std::string tweakTextHost;
        double tweakTextZoom = 1;
        // The load whose document Edit Text turned editable (-1: none).
        int64 editingGeneration = -1;
        std::string tweakError;
        float progress = 0;
        // For summit:history and summit:bookmarks, the page revision shown.
        uint64 pageRevision = 0;
        int64 bookmarkQuery = 0;
        unsigned bookmarkQuerySection = 0;
        // The site whose remembered zoom the page has (ZoomKey()).
        std::string zoomKey;
#if SUMMIT_MODERN_WEBKIT
        std::string extensionViewOrigin;
        bool RequiresNewView(std::string_view destination) const;
        BMessenger messenger { };
        // The engine's web process (team) showing the page and the page's
        // identifier in it, from the engine's state notifications.
        int32 processID = 0;
        uint64 pageIdentifier = 0;
        // When frames reached the view (FrameHistory.h); the view owns it.
        FrameHistory* frames = nullptr;
        bool processExited = false;
        // Summit ended its page to load it again (Forget This Site).
        bool endedForSite = false;
        std::string processError;
        std::string loadError { }, loadErrorDescription { }, loadErrorDomain { }, loadErrorURL { };
        // A notice the status line shows instead of "Ready" until noticeUntil
        // (system_time), such as a passkey request no extension answered.
        std::string notice { };
        bigtime_t noticeUntil = 0;
        int32 httpStatus = 0;
        std::string loadOutcome { "idle" };
        int32 loadErrorCode = 0;
        bool loadErrorProvisional = false;
        uint64 loadGeneration = 0, loadSuccessSequence = 0;
        // Whether the view shows a page yet, not only an address it will load
        // (#821), and the address the user asked for last while that is under
        // way (the generation it was asked in): what Reload loads.
        bool hasPage = false;
        // The last web page that its site answered with, also before a restart
        // (ListedPage).
        std::string answeredURL { }, answeredTitle { };
        // The address of the page on show; url is one that was entered at once.
        std::string shownPage { };
        const std::string& PageOnShow() const { return hasPage && !shownPage.empty() ? shownPage : url; }
        std::string askedURL { };
        // Typed without a scheme and loaded over https, because the host has had
        // it: the http address its error page offers (#1016).
        std::string httpOffer { };
        uint64 askedGeneration = 0;
        // The load whose page can have asked something (#1236).
        uint64 questionGeneration = 0;
        // Sending a form again (#912, BrowserWindowFormResend.cpp): who wanted
        // the load under way (until loads later than loadStartGeneration show
        // a page), whether the person said no, and the list of a tab that
        // returned without its page, for "Send the Form Again…".
        LoadStart loadStart = LoadStart::Page;
        // What forgetting its site loads is not recorded.
        forgetting::LoadedByForgetting byForgetting;
        uint64 loadStartGeneration = 0;
        bool formRefused = false;
        std::string unsentForm { };
        bool closeQueued = false;
        bool closeRequested = false;
        // Its page went on while it was asked to close; how often it was asked again.
        bool closeOvertaken = false;
        int32 closeRepeats = 0;
        bool closeApproved = false;
        std::optional<CloseFocusState> closeFocus { };
        double pageZoom = 1, textZoom = 1;
        // system_time() of the last load's start and end, for benchmarks.
        bigtime_t loadStartedAt = 0, loadFinishedAt = 0;
        // For a sign-in question of another tab (WaitsBehind): since when the
        // load waits, and whether it has asked itself.
        bigtime_t waitsSince = 0;
        bool askedToSignIn = false;
        // The card ShowCard last showed for it (its page, error, crash or
        // safety page), for laying it out as a tile (#336).
        BView* card = nullptr;
        // The page view follower mode's script was added to, and the one
        // that has its message handler while follower mode is on (#336).
        std::string standInChannel;
        BView* followerScriptView = nullptr;
        BView* followerHandlerView = nullptr;
        // A restored background tab loads this when it is first selected.
        std::string deferredURL;
        // Its back/forward list as the engine last gave it (#627), or as
        // saved for a tab that has not loaded since (restored, unloaded):
        // what the session and Reopen Closed Tab keep.
        std::string sessionState;
        // system_time() when the tab was last selected, for choosing which to unload.
        bigtime_t lastSelected = 0;
        // How the window started the tab's next navigation, as a Firefox visit
        // type for its history visit: 2 typed (the address field or a
        // suggestion), 3 a bookmark, 9 a reload; 0 a link (the page's own).
        uint32 nextTransition = 0;
        // The last visit recorded in the tab (microseconds), which a link
        // followed from it came from (history's referringVisitId).
        int64 lastVisit = 0;
        // The tab's Developer Tools window, while it is open, and whether it
        // is docked under the page.
        BMessenger devTools { };
        // The tools' identifier for extensions' devtools pages.
        uint64 devToolsIdentifier = 0;
        bool devToolsDocked = false;
        // 0 under the page, 1 beside it.
        int32 devToolsDockSide = 0;
        // The last load failed because the server's certificate failed
        // verification: what the warning shows and what Continue trusts.
        struct CertificateProblem {
            std::string url, host, sha256, subject, issuer, problem, names;
            double validFrom = 0, validUntil = 0;
            uint64 generation = 0;
            bool asked = false;
        };
        std::optional<CertificateProblem> certificate { };
        BMessage connectionCertificate;
        // The site's onion service (Onion-Location, #331): offered while the
        // tab shows onionPage.
        std::string onionPage, onionAddress;
        bool readerAvailable = false, readerActive = false, readerExtracting = false;
        // What extensions were last told (SetBrowserTabReader): available, active.
        std::pair<bool, bool> reportedReader { false, false };
        // Opened by tabs.create({openInReaderMode}): show Reader view when the
        // first page's article check succeeds (the tab shown by then).
        bool openInReader = false;
        // The page Reader view was last shown for: its site's "Always use
        // Reader" (#639) does not open it again when the tab comes back to
        // it (Back, or Reader view left), until another page. Set when the
        // article is shown, as a page that changes its address (Wikipedia's
        // replaceState) makes the first extraction stale.
        std::string readerAutoShown;
        uint64 readerProbedGeneration = 0, readerRequest = 0, readerGeneration = 0;
        std::string readerRequestURL, readerSource, readerURL, readerHTML;
        // Older in-memory previews reopen their original web page when the
        // tab's single cached article has been replaced.
        std::map<std::string, std::string> readerOriginals;
        struct TranslationState {
            bool localOnly = false;
            std::string phase, from, to, message, action, pendingIDs;
            // #618: the next batch, read while the translator works on the
            // one in pendingIDs; translations waiting for the tab's script
            // (values, their ids).
            std::string aheadGroups, aheadIDs;
            std::vector<std::pair<std::string, std::string>> results;
            uint64 probed = 0, generation = 0, request = 0, epoch = 0, job = 0;
            bigtime_t probeAfter = 0;
            unsigned probeAttempts = 0;
            bool active = false, dismissed = false, truncated = false;
        } translation;
        // The card on an extension store page: what was last put in the page
        // (empty: none), and the page whose card was closed.
        std::string storeOffer, storeOfferDismissed;
        // A small tab at the start of the strip (#68), whether the page plays
        // sound and whether it is muted (#70).
        bool pinned = false, playingAudio = false, audioMuted = false;
        std::string pinTarget;
        // Its own name from Edit Pin… (#632), empty for the page's title.
        std::string pinTitle;
        // Which of the profile's pins it is (#1030, Pins.h), empty for none.
        std::string pinID;
        // An ordinary tab whose pin went away elsewhere: it is that pin's tab
        // again when the pin comes back (Undo).
        std::string lostPin;
        // The folder of pinned tabs it is in (PinFolder::id, #736), 0 for none.
        int64 pinFolder = 0;
        // The name and icon the user gave it (#712), shown in place of the
        // page's title and the site's icon; saved with the session.
        std::string name, icon;
        // When it was last used (#633, summit::TabUseNow()): created,
        // selected, left, restored; saved with the session.
        int64 lastUsed = 0;
        uint64 selectionOrder = 0;
        // navigator.mediaSession.metadata of a tab that plays sound (#144):
        // "Title — Artist", for the tab menu's media controls.
        std::string nowPlaying;
        // The tab group it is in (TabGroup::id), 0 for none.
        int64 group = 0;
        // Its space (#629, Spaces.h): an id of the profile's spaces; empty
        // or gone means the first. Pinned tabs keep theirs for when they
        // are unpinned but show by their container (TabInSpace).
        std::string space;
        // Extensions (BrowserWindowExtensionTabs.cpp): Firefox's tabs.hide()
        // (not in the strip), whether the browser may unload it by itself,
        // the tab selected when it closes while shown (0: the next one),
        // its zoom settings (per tab: not the site's; disabled: always
        // 100 %), the values extensions keep with it (JSON {extension:
        // {key: value JSON}}), and what extensions were last told.
        bool hidden = false, autoDiscardable = true, zoomPerTab = false, zoomDisabled = false;
        int64 successor = 0;
        std::string sessionValues;
        bool reportedHidden = false;
        int64 reportedSplitView = -1;
        // Freezing while hidden (#617).
        summit::TabFreezer freezer;
        bool softwareRendering = false;
        // The page asks for the screen to stay on: a video with sound plays,
        // or it holds a screen wake lock (#88).
        bool keepScreenAwake = false;
        // Energy Saver (#626): the page answers a form that was sent (the
        // engine's "postPage"); when it was last seen on screen (the energy
        // check's sampling); until when it is known to have a form with
        // changes not sent.
        bool postPage = false;
        bigtime_t lastOnScreen = 0, editedFormUntil = 0;
        // Memory Saver (#735): when it last played, when it was unloaded and
        // asked about its form, when it was needed again soon after that,
        // and when it was selected lately.
        bigtime_t audibleAt = 0, savedAt = 0, saveAsked = 0, reopenedAt = 0;
        // The import that brought it (#1039), until it is loaded; below 0
        // while its Undo closes the tab, which is out of the strip already.
        int64 imported = 0;
        std::vector<bigtime_t> selections;
        // Why the page's process ended ("crash", "memory"...), the view that
        // says so in place of the page, and whether that happened while the
        // tab was in the background (it then reloads when selected) (#71).
        std::string exitReason;
        BView* crashView = nullptr;
        bool exitedInBackground = false;
        // The report of its process's crash that the crash page offers to
        // send (CrashReporter.h), until the user answers: the full report's
        // file (empty: none), the issue's title, crash lines and stack.
        struct CrashReport {
            std::string path, title, heading;
            std::vector<std::string> frames;
        } crashReport;
        // The page stopped answering input (#71).
        bool unresponsive = false, waitedForPage = false;
        // Mobile view: a picture of the page for the tab switcher, taken when
        // the tab was last on show, and whether the page asked for the
        // desktop site (the desktop user agent) rather than the mobile one.
        int64 sharedID = 0;
        bool mirror = false;
        BView* sharedPicture = nullptr;
        std::shared_ptr<BBitmap> picture;
        std::string pictureURL;
        // The address a picture was last asked for (desktop, TabCards.h).
        std::string pictureAsked;
        uint64_t pictureOrder = 0;
        bool desktopSite = false;
        // The page area says why the last page could not be loaded (#89):
        // the view, the address that failed and what the page and tab are
        // called, the load it is for, whether Back returns to the page
        // behind it and whether the network was down (it then loads again
        // by itself when the network is back).
        BView* errorView = nullptr;
        std::string errorURL, errorTitle;
        uint64 errorGeneration = 0;
        bool errorBack = false, errorOffline = false;
        // The tab a captive portal's sign-in page opened in (#343): plain
        // http, never stopped by HTTPS-Only.
        bool captivePortal = false;
        // The load whose media document took over (#95), recorded in history once.
        uint64 mediaGeneration = 0;
        // The warning shown in place of a page on a block list (#150,
        // BrowserWindowSafeBrowsing.cpp): the view, the listed address, the
        // list ("phishing", "malware"), its title, the load it is for and
        // whether a page is behind it.
        BView* safetyView = nullptr;
        // The tab was restored without its page (BrowserWindowUnloadedPage.cpp).
        BView* unloadedView = nullptr;
        // Whether its site is muted (#730), and for which page and view that
        // was last looked up.
        bool siteMuted = false;
        std::string siteMuteURL;
        BView* siteMuteView = nullptr;
        std::string safetyURL, safetyReason, safetyTitle;
        uint64 safetyGeneration = 0;
        bool safetyBack = false;
        // The address field shows the address that failed, except while
        // another load is on its way.
        const std::string& ShownURL() const
        {
            if (safetyView) return safetyURL;
            return errorView && (errorGeneration == loadGeneration || !loading) ? errorURL : url;
        }
        const std::string& ShownTitle() const { return safetyView ? safetyTitle : errorView ? errorTitle : title; }
        // The last pop-up the page tried to open without a click, and how
        // many (#73).
        std::string blockedPopup, blockedPopupOrigin;
        // #415: a form of this https page that would go to an http address
        // (the page script's reply token and the address's host), and an
        // http download it started, which Summit stopped.
        uint64 insecureFormToken = 0;
        std::string insecureFormHost, insecureDownloadURL, insecureDownloadName, insecureDownloadAllowed;
        // Automatic downloads (#436): how many the page started since the
        // user last clicked or typed in it; the later ones it started without
        // that are held (their addresses) until the user allows the site.
        int downloadsSinceInput = 0;
        // The site this one looks like (#423), while its notice shows.
        std::string lookAlike, lookAlikeSite;
        // The host last checked for a look-alike: a tab that opens on its
        // address (a link from another program, the session's first page)
        // is checked when that page arrives too (#423).
        std::string lookAlikeCheckedHost;
        std::vector<std::string> heldDownloads;
        std::set<std::string> releasedDownloads;
        int32 blockedPopups = 0;
        // The page asked for a DRM key system Summit cannot use (#194).
        std::string drmKeySystem;
        // A sign-in the page just submitted, waiting for Save or Never (#67).
        struct PendingPassword { std::string origin, username, password; bool update = false; };
        std::optional<PendingPassword> pendingPassword;
        // Extensions whose debugger is attached to the page (chrome.debugger,
        // #444): identifier and name, shown in the notice bar with Stop.
        std::map<std::string, std::string> debuggers;
        // An address or card a form just sent that AutoFill has not saved,
        // waiting for Save or Not Now (#149).
        struct PendingAutoFill {
            std::optional<AutoFillAddress> address;
            std::optional<AutoFillCard> card;
            bool cardUpdate = false;
        };
        std::optional<PendingAutoFill> pendingAutoFill;
        // The video a context menu or the page chose for Picture in Picture (#74).
        std::string pipToken;
        // Firefox's container the page is in (Containers.h), 0 for none.
        uint32 container = 0;
        // The tab's history for the Back and Forward menus (#151): the last
        // B_WEBKIT_BACK_FORWARD_LIST, asked for again whenever the address,
        // title, loading or Back and Forward change (backForwardKey).
        BMessage backForward;
        std::string backForwardKey;
        // The address and title last written to history for this page (#217).
        std::string historyTitleKey;
        // Responsive Design Mode (#155, BrowserWindowResponsive.cpp), and the
        // user agent it last gave the page (empty: the normal one).
        ResponsiveState responsive;
        std::string responsiveAgent;
        // What Summit's protections did on the page (#319): the shield
        // button's count and its panel. From a new page's load on; the
        // events of the page it left (protectionsLeft, until the load
        // finishes) are not counted.
        PageProtections protections;
        std::string protectionsLeft;
        // What the navigation filter did on the way to the next page
        // (#324, #326): kind and detail, counted once it starts loading.
        std::vector<std::pair<std::string, std::string>> linkPrivacyPending;
        bigtime_t linkPrivacyPendingAt = 0;
        // An off-the-record visit (#345, BrowserWindowOffTheRecord.cpp): the
        // tab's pages are in a session of their own (shared with the tabs it
        // opened), recorded nowhere, forgotten when the last of its tabs
        // leaves its site or closes. Null for an ordinary tab.
        std::shared_ptr<OffTheRecordVisit> offTheRecord;
        // The address that will open off the record once the application
        // has made the visit's session.
        std::string offTheRecordPending;
#endif
    };
#if SUMMIT_MODERN_WEBKIT
    // The visit the next CreateTab's tab joins (#345), taken by it.
    std::shared_ptr<OffTheRecordVisit> fNewTabVisit;
    // The next new tab loads nothing: its page follows at once, and a blank
    // one before it would be a step back.
    bool fNewTabWaits = false;
#endif
    // Whether nothing of a tab's pages may be kept or told to extensions:
    // a private window's tab, or an off-the-record visit (#345). Recorders
    // (history, icons on disk, suggestions, session, downloads list, site
    // settings, link privacy statistics) ask this, not fPrivate.
#if SUMMIT_MODERN_WEBKIT
    bool Unrecorded(const Tab& tab) const { return fPrivate || tab.offTheRecord; }
    bool Unrecorded(const Tab* tab) const { return fPrivate || (tab && tab->offTheRecord); }
    // The session and the lists of closed tabs get nothing of a tab off the
    // record, nor the address of one that asks or is on its way there.
    // (A private window's stay in the window, all of them.)
    bool LeavesNoRecord(const Tab& tab) const;
    // What the lists of closed tabs and the other devices get of a tab. An https
    // site can ask for no record when it answers: until then it is the page
    // that answered before in the tab, or nothing.
    std::optional<PageRecord> ListedPage(const Tab& tab) const;
    // Nothing: and the clean-up leaves such a tab open.
    bool Unanswered(const Tab& tab) const { return !ListedPage(tab); }
    // For the clean-up. With the question open, over an earlier page too, the
    // tab stays.
    TabRecord MayRecord(const Tab& tab) const;
#else
    bool LeavesNoRecord(const Tab&) const { return false; }
    std::optional<PageRecord> ListedPage(const Tab& tab) const { return PageRecord { tab.url, tab.title }; }
    bool Unanswered(const Tab&) const { return false; }
    bool Unrecorded(const Tab&) const { return fPrivate; }
    bool Unrecorded(const Tab*) const { return fPrivate; }
#endif
    // Whose history a tab's pages are (SharedProfile::ReadFor(), #1318), and
    // the active tab's.
#if SUMMIT_MODERN_WEBKIT
    static uint32 HistoryContainer(const Tab& tab) { return tab.container; }
#else
    static uint32 HistoryContainer(const Tab&) { return 0; }
#endif
    uint32 HistoryContainer() { const auto* tab = ActiveTab(); return tab ? HistoryContainer(*tab) : 0; }
    // Clear History's question: what goes.
    std::string ClearHistoryQuestion() const;
    // Whose answers count for the tab (a warning passed over, for instance).
    BrowsingKind KindOf(const Tab& tab) const { return BrowsingKindOf(Unrecorded(tab), fTor); }
#if SUMMIT_MODERN_WEBKIT
    Tab* FindTab(const BMessenger& view);
    void WebKitStateChanged(const BMessage& message);
    void ShowTabStatus(const Tab&);
    // Asks whether to continue to a site whose certificate is not trusted.
    void AskAboutCertificate(Tab&);
    void CertificateDecision(const BMessage&);
    void ShowCertificate();
    void ProbeReader(Tab&);
    void ToggleReader();
    void FillReaderLookMenu(BMenu* menu);
    void ReaderLookMessage(const BMessage& message);
    void ReadReaderLook();
    ReaderLook fReaderLook;
    BMenu* fReaderLookMenu = nullptr;
    void ReaderResult(const BMessage&);
    void ReaderResource(const BMessage&);
    uint64 fReaderRequest = 0;
    void ProbeTranslation(Tab&, bool manual = false);
    void StartTranslation(Tab&, bool localOnly = false);
    void RestoreTranslation(Tab&);
    void SettleTranslation(Tab&);
    void CancelTranslation(Tab&, bool invalidated = true);
    void PrepareTranslation(Tab&);
    void TranslationScript(Tab&, const char* action, const std::string& expression, bool library = false);
    bool TranslationResult(const BMessage&);
    void TranslationStatus(const BMessage&);
    void TranslationTick();
    bool ApplyTranslation(Tab&);
    void ScheduleTranslationTick();
    bool TranslationNotice(Tab&);
    // The address field's translate button and its menu (#334).
    void RefreshTranslateButton();
    void SetTranslateButton(bool visible, bool active, const std::string& tip);
    // On screen; invalid while it is hidden.
    BRect TranslateButtonFrame();
    void ShowTranslateMenu();
    void TranslateMenuCommand(const BMessage&);
    std::unique_ptr<PageTranslator> fTranslator;
    std::unique_ptr<BMessageRunner> fTranslationTimer;
    int64 fTranslationTab = 0;
    // Block Element… (#320, BrowserWindowElementPicker.cpp): the picker in
    // a tab's page, looked at until an element is picked, then the
    // BlockElementWindow that makes the rule.
    struct ElementPicker {
        int64 tab = 0;
        uint64 generation = 0, session = 0;
        // The evaluation on its way ("start", "state", "preview").
        uint64 request = 0;
        std::string action, previewing;
        uint32 ticks = 0;
        BMessenger window;
    };
    ElementPicker fPicker;
    std::unique_ptr<BMessageRunner> fPickerTimer;
    void StartElementPicker(Tab&, BPoint where);
    void PickerScript(Tab&, const char* action, const std::string& source);
    // keep: a selector whose elements stay hidden on the page (Create).
    void StopElementPicker(bool finishInPage, const std::string& keep = { });
    void ElementPickerCommand(const BMessage&);
    bool ElementPickerResult(const BMessage&);
    void WebKitFindResult(const BMessage& message);
    void WebKitCloseResult(const BMessage& message);
    void WebKitClosePrompt(const BMessage& message);
    void WebKitCloseCommitted(const BMessage& message);
    void CommitTabCloses(const std::vector<int64>&, bool wholeWindow);
    bool PrepareNavigation();
    void InvalidateWindowClose();
    bool AskCloseAgain(Tab& tab);
    void FinishCloseTab(int64 id);
    void StartCloseRequest(Tab&);
    void ContinueTabCloses();
    void BeginWindowClose();
    void ContinueWindowClose();
    void CancelWindowClose();
    CloseFocusState CaptureCloseFocus() const;
    void RestoreCloseFocus(const CloseFocusState&);
    std::shared_ptr<BWebKitContext> fWebKitContext;
    bool fClosingWindow = false;
    // Set while a saved session's tabs are created; see CreateTab().
    bool fRestoringSession = false;
    // While a window restored without loading its tabs selects one (#728).
    bool fHoldPages = false;
    // The question before closing a tab group (#729).
    BMessenger fCloseQuestion;
    std::string fRestoringTitle;
    bool fWindowCloseInvalidated = false;
    bool fWindowCloseQueued = false;
    bool fCloseCommitPending = false;
    bool fCommitWholeWindow = false;
    uint64 fCloseCommitIdentifier = 0;
    std::vector<int64> fCommitTabs;
    uint64 fSelectionGeneration = 0;
    int64 fClosePromptTab = 0;
    std::optional<CloseFocusState> fWindowCloseFocus;
    std::set<uint64> fDownloads;
    // Sites allowed or refused automatic downloads in this session (#436).
    std::set<std::string> fAutomaticDownloadsAllowed, fAutomaticDownloadsBlocked;
    // Look-alike sites (#423): the sites the user visits often, by
    // registrable domain, read from the history now and then.
    void CheckLookAlike(Tab& tab);
    // By container, for those with a history of their own (#1318; else 0).
    struct FrequentSites {
        std::vector<std::string> sites;
        bigtime_t read = 0;
    };
    std::map<uint32, FrequentSites> fFrequentSites;
    // A download's page, for its SUMMIT:referrer attribute (#436).
    std::map<uint64, std::string> fDownloadPages;
    // Downloads held as automatic (#436) and cancelled: a blob: or data:
    // one may have finished before the cancel; its file is removed then.
    std::set<uint64> fHeldDownloads;
    // Where those would have been saved (by address), for Allow.
    std::map<std::string, std::string> fHeldDownloadPaths;
    // The toolbar's downloads button and its panel (DownloadsPanel.h).
    void ToggleDownloadsPanel(bool open = false);
    void RefreshDownloadsButton();
    // wait: until the panel is gone (a window being destroyed must not
    // leave it in its subset).
    void CloseDownloadsPanel(bool wait = false);
    DownloadsButton* fDownloadsButton = nullptr;
    BMessenger fDownloadsPanel;
    std::shared_ptr<std::atomic<bool>> fDownloadsPanelMenus;
    // When the panel closed because the button was clicked: that click
    // closes it, and does not open it again.
    bigtime_t fDownloadsPanelClosedAt = 0;
    // Opened by a download, without the keyboard.
    bool fDownloadsPanelByItself = false;
    // The shield button in the address field and its panel (#319,
    // BrowserWindowShields.cpp, ShieldPanel.h). ShieldMessage takes the
    // engine's protection events and the panel's messages (false for
    // others); RefreshShield shows the active tab's count and choices.
    bool ShieldMessage(BMessage& message);
    // #643 website colours, #637 Page Tweaks and #646 media cards
    // (BrowserWindowWebsiteColors.cpp, BrowserWindowPageTweaks.cpp,
    // BrowserWindowMediaCards.cpp): their messages (false for others), what
    // a state notification tells them, and the chrome refreshed.
    bool LookMessage(BMessage& message);
    bool PageTweaksMessage(BMessage& message);
    bool MediaCardsMessage(BMessage& message);
    void LookStateChanged(Tab& tab, const BMessage& message, bool wasPlaying);
    void RefreshLook();
    // Website colours: the tint shown (alpha 0: none), animated towards
    // the selected tab's colour on a switch.
    bool WebsiteColor(const char* key, rgb_color& color) const;
    void PageColorsChanged(Tab& tab, const BMessage& message);
    void UpdateWebsiteTint(bool animate);
    void ReadLookPreferences();
    bool fUseWebsiteColors = false;
    rgb_color fWebsiteTint = {0, 0, 0, 0}, fTintFrom = {0, 0, 0, 0}, fTintTo = {0, 0, 0, 0};
    bigtime_t fTintStarted = 0;
    std::unique_ptr<BMessageRunner> fTintRunner;
    // Page Tweaks: the panel, the style sheets and scripts put on the
    // pages (by host), and the active tab's text size.
    void TogglePageTweaksPanel();
    void SendPageTweaksState();
    void ApplyPageTweaks(BWebKitView* view);
    void ApplyTweakTextSize(Tab& tab);
    void RunSiteScript(Tab&);
    void PageTweakChange(const BMessage& message);
    void ExportPageTweaks(const std::string& host);
    void PageTweaksFileMessage(const BMessage& message);
    std::unique_ptr<BFilePanel> fTweaksExport, fTweaksImport;
    BMessenger fTweaksPanel;
    BButton* fTweaksButton = nullptr;
    int64 fTweaksPanelTab = 0;
    // What Reset Site removed, by its site, for Undo Reset.
    std::optional<std::pair<std::string, PageTweak>> fResetTweak;
    bigtime_t fTweaksPanelClosedAt = 0;
    std::map<std::string, std::pair<std::string, std::string>> fAppliedTweaks;
    std::map<std::string, std::pair<std::string, std::string>> WantedPageTweaks() const;
    std::string fTweakCounts;
    uint64 fTweakCountsGeneration = 0;
    // Media cards: the tab of the media card (0 none) and its dismissal,
    // the card's poll and the one-second wait before a card shows.
    void UpdateMediaCards();
    void MediaCardCommand(const BMessage& message);
    void PollMediaCard(bool discover = false);
    void ReadMedia(Tab& tab, const std::string& command = {}, int32 value = 0);
    void SendMediaPanelState();
    BMessenger fMediaPanel;
    void MediaCardResult(const BMessage& message);
    void ToggleMediaPanel();
    int64 fMediaCardTab = 0, fMediaCardDismissed = 0, fAudibleOrder = 0;
    std::unique_ptr<BMessageRunner> fMediaPoll, fMediaWait;
    BButton* fMediaButton = nullptr;
    void ProtectionsNewPage(Tab& tab, const std::string& left, const std::string& next);
    // The sites open in this window's tabs, for Forget when closed (#328).
    void ReportOpenSites(bool closing = false);
    // Forget This Site… (#328), from the shield panel or the tab menu.
    void AskToForgetSite(const std::string& site);
    static constexpr uint32 kForgetSiteConfirmed = 'fgsc';
    // BrowserWindowSiteStopping.cpp: the site's pages end, and load again
    // once its data is gone.
    bool SiteStoppingMessage(BMessage& message);
    bool ShowsSite(const Tab& tab, const std::string& site) const;
    void StopSite(const BMessage& message);
    void CheckSiteStopping();
    void StartSite();
    static constexpr uint32 kSiteStoppingCheck = 'fgck';
    struct SiteStopping {
        std::string site;
        uint64 token = 0;
        // Tabs whose page, or whose frames of the site, are being emptied.
        std::set<int64> emptying, asked;
        // The tabs that load again, and those with frames that do.
        std::map<int64, std::string> emptied;
        std::set<int64> ended, framed;
        bigtime_t until = 0;
        std::unique_ptr<BMessageRunner> timer;
    };
    std::unique_ptr<SiteStopping> fSiteStopping;
    std::set<std::string> fReportedSites;
    bool fSitesReported = false;
    BMessenger fSitesMessenger;
    void RefreshShield();
    void SetAddressShield(bool visible, size_t count, bool down);
    // Where the panel goes: under the button, or in the mobile view under
    // the top bar as wide as the window (width).
    BRect ShieldPanelAnchor(float& width);
    void ToggleShieldPanel();
    void CloseShieldPanel(bool wait = false);
    void SendShieldPanelState();
    // The site of a tab's page whose protections the panel changes (empty
    // for pages that are not on the web), its choices there, and what the
    // panel and the debugging server (page_protections) show.
    std::string ShieldSite(const Tab& tab) const;
    // unrecorded: a private window's or off-the-record visit's tab (#345).
    SiteShieldChoices ShieldChoicesFor(const std::string& site, bool unrecorded = false) const;
    BMessage ShieldState(const Tab& tab) const;
    std::string ProtectionsJSON(const Tab& tab) const;
    ShieldButton* fShieldButton = nullptr;
    // Live folders (#737, LiveFoldersView.h) below the vertical tabs.
    class LiveFoldersView* fLiveFolders = nullptr;
    void PlaceLiveFolders();
    void LiveFolderCommand(const BMessage&);
    // A tab whose page uses the ordinary cookie store: no container, no
    // off-the-record visit; null in private and Tor windows.
    BWebKitView* OrdinaryPage();
    // Tabs of the other devices and Send to Device (#725,
    // BrowserWindowSyncTabs.cpp); only with Open tabs on in Sync, never in
    // private and Tor windows.
    bool SyncsTabs() const;
    std::string SyncTabsKey() const;
    void FillDeviceTabsMenu(BMenu*);
    void ShowDeviceTabs();
    void FillSendPageMenu();
    // Null while there is nothing to offer.
    BMenu* SendToDeviceMenu(const char* label, const std::string& url, const std::string& title);
    void SyncTabsCommand(const BMessage&);
    // The devices, or one's tabs, as a sheet (BrowserWindowMobile.cpp).
    void ShowMobileDevices(const std::string& device);
    bool SentTabNotice();
    BMenu* fDeviceTabsMenu = nullptr;
    BMenu* fSendPageMenu = nullptr;
    std::string fSentTabNotice;
    int64 fSentTab = 0;
    // The VPN button (#333, BrowserWindowVpn.cpp, Vpn.h): none in pop-ups
    // and web apps; shown while the profile's showVpnButton is set, and then
    // listening to VpnService. fVpnNotice: the VPN came up or went down.
    void SetUpVpnButton();
    void VpnChanged(const BMessage&);
    void ShowVpnMenu(const BMessage&);
    void VpnCommand(const BMessage&);
    bool VpnNotice();
    VpnButton* fVpnButton = nullptr;
    bool fVpnButtonShown = false;
    std::string fVpnNotice;
    BMessenger fShieldPanel;
    int64 fShieldPanelTab = 0;
    bigtime_t fShieldPanelClosedAt = 0;
    bool fShieldPanelUpdatePending = false;
    // The card Summit puts on extension store pages (core/StoreOffer.h):
    // Install Extension, or Manage Extension when it is installed.
    void UpdateStoreOffer(Tab&);
    // Whether a request of the application's own (AppNetwork: the profile's
    // proxy and DNS) goes the way the tab's own requests go: not in a Tor or
    // private window, nor for a container with a proxy of its own. Requests
    // made for a page without the user asking are made only then.
    bool AppNetworkMatches(const Tab&) const;
    // ZoomKey(), apart for a Tor window (SharedProfile::kTorZoomPrefix).
    std::string WindowZoomKey(const std::string& url) const;
    // A click on one of the card's links; true when url was one.
    bool StoreOfferChosen(Tab&, const std::string& url);
    void StoreItemResolved(const BMessage&);
    // The identifier an installed copy of the store page's extension has;
    // empty while (or when) that is not known.
    std::string StoreItemIdentifier(const ExtensionStoreItem&);
    // The secret the card's links carry.
    std::string fStoreOfferToken;
    // Firefox Add-ons pages name an extension by its slug; installed
    // extensions are known by their add-on ID, which Mozilla's API gives.
    struct StoreItemIdentity {
        bool asked = false, resolved = false;
        // Not a theme or a dictionary, which Summit cannot install.
        bool extension = true;
        std::string identifier, name;
    };
    std::map<std::string, StoreItemIdentity> fStoreItems;
#else
    Tab* FindTab(BWebView* view);
#endif
    Tab* ActiveTab();
    Tab* FindTabByID(int64 id);
    void ProfileChanged(const BMessage&);
    void ApplyInterfaceStyle();
    void RequestNewWindow(const std::vector<std::string>& urls, bool privateWindow, bool tor = false);
    // Gives the tab its site's remembered zoom when its site changed.
    void ApplySiteZoom(Tab&);
    // Zooms the current page one step in (> 0) or out (< 0), or back to 100% (0).
    // Zooms the tab and remembers the zoom for its site (its other tabs follow).
    void SetTabZoom(Tab& tab, double zoom);
    // Moves/resizes the window to a browser command's left/top/width/height.
    void ApplyCommandFrame(const BMessage& message);
    void ChangeZoom(int direction);
    void ShowZoom();
    void ShowSearchEngine();
    std::string fSearchEngineShown;
    std::string SearchEngineName();
    // items: the extensions' "tab" menu items (B_WEBKIT_EXTENSION_MENU), or null.
    void ShowTabMenu(const BMessage&, const BMessage* items = nullptr);
    // List All Tabs (the tab strip's chevron): every tab of the window.
    void ShowTabListMenu(const BMessage&);
#if SUMMIT_MODERN_WEBKIT
    // The Back or Forward button's menu of the tab's earlier or later pages,
    // nearest first (kBackForwardMenu), and the same entries for a menu.
    void ShowBackForwardMenu(const BMessage&);
    void AddBackForwardItems(BMenu* menu, const Tab& tab, bool forward);
    void OpenBeside(const Tab& tab, uint32 what, bool front);
    // Web Share (#153): a menu at the pointer for what a page shares with
    // navigator.share() (B_WEBKIT_SHARE_REQUESTED, answered when the menu
    // closes) or for the current page (kSharePage): copy the link or the
    // text, e-mail them, save shared files to Downloads.
    void ShareRequested(const BMessage& message);
    void SharePage();
    void ShowShareMenu(BMessage share);
    void ShareChosen(const BMessage& message);
    bool SaveSharedFiles(const BMessage& share);
    std::map<uint64, BMessage> fShares;
    uint64 fShareSerial = 0;
#endif
    void UpdateWindowList();
#if SUMMIT_MODERN_WEBKIT
    void ShowPageContextMenu(const BMessage&);
    // The menus API's items at the end of a page menu, refreshed while it is
    // open (menus.refresh), and the menu's closing (menus.onHidden).
    static void AddExtensionMenuItems(BMenu* menu, const BMessage& message, BHandler* target);
    void RefreshPageMenuExtensions(const BMessage& message);
    void PageMenuOpened(const BMessage& message);
    void PageMenuClosed(const BMessage& message);
    BMessenger fPageMenu;
    bool fPageMenuShowing = false;
    BMessage fPendingMenuRefresh;
    int64 fPageMenuTab = 0;
    uint64 fPageMenuSerial = 0;
    // Opens the current tab's Developer Tools, or brings them forward;
    // panel ("elements", "network"...) chooses what they show. request's
    // "pick" starts the element picker, its "inspect" (a point of the page
    // view) selects the element there.
    void ShowDeveloperTools(const char* panel = nullptr, const BMessage* request = nullptr);
    // View › View Page Source: the current page's HTML as the server sent it.
    void ShowPageSource();
    // wait: until the window is gone, which a window that is being destroyed
    // owes the engine (the tools' connection ends on the WebKit thread).
    void CloseDeveloperTools(Tab&, bool wait = false);
    void NewPageRequested(const BMessage&);
    void LinkOpenRequested(const BMessage&);
    void LinkHovered(const BMessage&);
    void SaveLinkAs(const std::string& url, const std::string& filename);
    void DownloadFinishedForSave(const BMessage&);
    void RecordDownloadOrigin(const BMessage& finished, const std::string& page);
    // Save panels waiting for a chosen place, and downloads to move there.
    std::map<std::string, std::string> fSaveAsTargets;
    std::map<uint64, std::string> fSaveAsDownloads;
    std::unique_ptr<BFilePanel> fSavePanel;
    std::string fSavePanelURL;
#if SUMMIT_MODERN_WEBKIT
    std::weak_ptr<BWebKitContext> fSavePanelSession;
#endif
    std::string fHoveredLink;
    // Background tabs opened from the current tab go after it, in order.
    int32 fBackgroundInsert = -1;
    int32 BackgroundTabIndex();
    bool fQuittingApp = false;
    uint64 fCloseWindowCommand = 0;
    // When the window was last activated (the MCP server's "front window").
    bigtime_t fActivatedAt = 0;
#endif
    // Benchmark input synthesis: posts a paced burst of mouse wheel or key
    // events to the active page, so scrolling can be measured the way a person
    // produces it. Refused unless SUMMIT_ENABLE_INPUT_SYNTHESIS=1 (see
    // docs/performance.md); nothing in the browser sends this by itself.
    void SimulateScroll(const BMessage&, BMessage& reply);
    struct ScrollBurst {
        BMessenger view;
        BMessenger window;
        BMessage event;
        int32 count = 0;
        bigtime_t interval = 16666;
        // A touchpad gesture instead of wheel notches: each step's time after
        // the one before and its precise deltas (began, changed..., ended).
        struct GestureStep {
            bigtime_t delay;
            float dx;
            float dy;
        };
        std::vector<GestureStep> gesture;
    };
    bool fScrollBurstActive = false;
    int32 fScrollBurstRequested = 0;
    int32 fScrollBurstSent = 0;
    bigtime_t fScrollBurstDuration = 0;
    status_t fScrollBurstStatus = B_OK;
#if SUMMIT_MODERN_WEBKIT
    BMessage fScrollBurstCompletionFrameStats;
    bool fScrollBurstCompletionFrameStatsAvailable = false;
#endif
    static status_t RunScrollBurst(void* burst);
    // The frame the page area gives a card (a tab's page, its error or crash
    // page), at least the page view's smallest size.
    BRect PageCardFrame();
    // Shows a card already at that frame. BCardLayout shows a card where it
    // was last laid out and lays it out afterwards, and a tab that was never
    // shown (unloaded, restored, opened behind) had its page drawn at 320x200
    // in the window's corner first.
    void ShowCard(BView* view);
    void SelectAfterRemoval(int64 fallback);
    void SelectTab(int64 id, bool forClose = false, const std::set<int64>& highlighted = {});
    void CloseTab(int64 id);
#if SUMMIT_MODERN_WEBKIT
    void ReplaceTabView(const Tab& tab, const std::string& url);
    // Gives tab a page view: its filters, scheme handler, scripts and agent.
    void AttachPageView(Tab& tab, BWebKitView* webView, bool extensionPage);
    // Unloads a background tab into a new view that loads its address when
    // the tab is selected (tabs.discard, Unload Tab). The reason it cannot,
    // or empty.
    // force (a pinned tab's close, #632): also a tab that plays sound,
    // captures, keeps the screen on or shows Reader view.
    std::string DiscardTab(int64 id, bool force = false);
    // #627: reads a loaded tab's back/forward list into its sessionState;
    // loads a deferred tab, from its saved list when it has one.
    void UpdateSessionState(Tab&);
    // Clear History (#915): Back and Forward of the open tabs lead nowhere,
    // here and in the saved session.
    void ForgetWaysBack();
    void LoadDeferredTab(Tab&);
    bool HoldPage(Tab&);
    void ShowUnloadedPage(Tab&);
    void RemoveUnloadedPage(Tab&);
    void LoadHeldPage(int64 id, bool withoutContainer = false);
    // Before a load in a tab whose container is missing: another address is a
    // page of no container; false for its own, which has its question.
    bool LeaveMissingContainer(Tab&, const std::string& url);
    void NoteHeldPageLoad(Tab&);
    // The engine context for a tab of container (0: the window's own); null
    // when that container is gone.
    std::shared_ptr<BWebKitContext> ContainerContext(uint32 container) const;
    // Of a container that has been removed: a closed tab of it does not open again outside it.
    bool GoneContainer(uint32 container) const;
    // Where the pin opens (ContainerOfPin): kUnknownContainer asks first.
    uint32 PinContainer(const std::string& pin) const;
    void KeepPinAnswer(const std::string& pin, bool without);
    void DropOfGoneContainers(std::vector<PageRecord>& pages);
    // kContainersChanged: tabs of a removed container close, the rest redraw.
    void ContainersChanged(const BMessage&);
    // A "New Container Tab" style submenu of the containers, each item
    // sending what with "container" (and url when given); temporary adds
    // New Temporary Container first (#634), which asks the application for
    // one and then sends what with it.
    BMenu* ContainerMenu(const char* label, uint32 what, const std::string& url = std::string(), bool temporary = true) const;
    // Temporary containers (#634): what to send to ask the application for
    // one, then is sent to this window with "container" added.
    BMessage* NewTemporaryContainerMessage(const BMessage& then) const;
    // The containers this window's tabs and Reopen Closed Tab list hold,
    // for Containers::SetHeld; the closed tabs of a temporary container are
    // kept for kClosedTemporaryTabLifetime.
    void ReportHeldContainers();
    void ExpireClosedTemporaryTabs();
    // The New Tab button's menu (kNewTabMenu), the tab menu's Reopen in ▸
    // and Always Open This Site in ▸ (#635), and a navigation a website rule
    // sent to another container (kRouteToContainer).
    void ShowNewTabMenu(const BMessage&);
    void ReopenInContainer(int64 id, uint32 container);
    void AlwaysOpenSiteIn(int64 id, uint32 container);
    void RouteToContainer(const BMessage&);
    // The container new tabs open in (Preferences › Containers): kNewTab
    // without an address or container asks for it; false when it is none.
    bool OpenNewTabInDefaultContainer(const BMessage&);
#if SUMMIT_MODERN_WEBKIT
    void CloseSidebar();
    // An extension's sidebarAction call (B_WEBKIT_BROWSER_SIDEBAR).
    void SidebarCommand(const BMessage& message, uint64 identifier);
    // The panel and title an extension's sidebar has here: its manifest's,
    // or what sidebarAction.setPanel and setTitle made them in this window.
    // withTab: the shown tab's own panel (setPanel with a tabId) wins.
    std::pair<std::string, std::string> SidebarPage(const std::string& extension, bool withTab = true) const;
    std::map<std::string, std::pair<std::string, std::string>> fSidebarOverrides;
    // The panel the engine set for the shown tab (sidePanel.setOptions and
    // sidebarAction.setPanel with a tabId, #389), apart from the window's.
    std::map<std::string, std::string> fSidebarTabPanels;
    // The sidebar beside fSideSplit: the pages and the side dock beside them.
    BSplitView* fTabSplit = nullptr;
    BSplitView* fContentSplit = nullptr;
    BSplitView* fSideSplit = nullptr;
    // Docked Developer Tools: the slot under the pages they are placed over.
    BSplitView* fPageSplit = nullptr;
    BView* fDock = nullptr;
    BView* fSideDock = nullptr;
    float fSplitterSize = 0;
    void UpdateSplitters();
    void PlaceDockedDeveloperTools();
    BGroupView* fSidebar = nullptr;
    BStringView* fSidebarTitle = nullptr;
    BWebKitView* fSidebarView = nullptr;
    std::string fSidebarExtension;
#endif
    Tab* LeastRecentlyUsedTab();
    // Unloads the longest-unseen background tab when the system is short of memory.
    void UnloadTabsIfMemoryIsLow();
public:
    // The application's check every 5 s, for all windows (#621): whether
    // memory is low or tight, when its windows are sent kCheckMemory.
    static bool MemoryIsShort();
private:
    void UnloadBloatedTabsIfMemoryIsTight(int64 available, int64 total, const std::function<int64(const char*, int64)>& setting);
    void UnloadTabsBeforeMemoryRunsOut(int64 missing, const std::function<int64(const char*, int64)>& setting);
    bigtime_t fLastBloatedTabCheck = 0, fLastCriticalUnload = 0;
    // Energy Saver (#626) and busy background tabs (#640;
    // BrowserWindowEnergy.cpp): the application's kEnergyTick every 10 s.
    void EnergyTick();
    bigtime_t LastUsed(const Tab&) const;
    bool OnScreenNow(const Tab&) const;
    void CheckBusyTabs(bigtime_t now);
    void UnloadUnusedTabs(bigtime_t now);
    bool EnergyFormResult(const BMessage&);
    std::vector<energy::Tab> EnergyTabs(bigtime_t now) const;
    void PublishTabsToMemorySaver(bigtime_t now);
    void MemorySaverUnload(int64 id);
    bool MemorySaverFormResult(const BMessage&);
    void UnloadTabGroup(int64 group);
    // The small window (#716). OpenInMainWindow: false when this is no small
    // window and the page may open here.
    void SetKeptAbove(bool above);
    void LookAbove();
    void OpenSmallWindow(const std::string& url);
    bool OpenInMainWindow(const std::string& url, bool background, uint32 container);
    void SmallWindowCommand(const std::string& space);
    void FillSmallWindowSpaces(BMenu*);
    void RefreshSmallWindowSpaces();
    // Closes a small window that nobody used for the hours of the setting.
    void LookAtSmallWindow();
    BButton* fOpenInMainButton = nullptr;
    BMenu* fOpenInSpaceMenu = nullptr;
    int64 fSmallUsed = 0;
    std::unique_ptr<BMessageRunner> fSmallRunner;
    // Dark Pages (#739) and automatic Picture in Picture (#719).
    darkpages::Verdicts DarkVerdicts() const;
    void CountPrivateWindow(bool opened);
    void RefreshDarkPages();
    void ApplyDarkPages(Tab&);
    void DarkPageMessage(Tab&, const char* body);
    void DarkPagesCommand(uint32 what);
    void RefreshPageToolItems();
    void AutoPictureInPictureLeft(int64 id, int64 shown);
    void AutoPictureInPictureShown(int64 id);
    void ToggleAutoPictureInPictureSite();
    bool fDarkPages = false, fAutoPip = false;
    // The URL patterns that every page of the window has the dark sheet for.
    std::string fDarkPatterns;
    autopip::Controller fAutoPipControl;
    BMenuItem *fDarkPagesItem = nullptr, *fDarkSiteItem = nullptr, *fAutoPipItem = nullptr;
    // The Search button beside selected text (#720) and the toolbar that goes while scrolling down (#732).
    void AddPageToolScripts(Tab&);
    void ReadPageToolPreferences();
    void ApplyPageMinimap(Tab&);
    bool fPageMinimap = false;
    bool PageToolMessage(Tab*, const std::string& name, const BMessage&);
    void ShowSearchButton(Tab&, const selectionsearch::Selection&);
    void HideSearchButton();
    void SearchSelection(const std::string& text);
    void ShowScrolledToolbar();
    void PageToolsLeavePage();
    void QuitSearchButton();
    bool fSelectionSearch = false, fScrollHides = false, fSearchButtonShown = false;
    BWindow* fSearchButton = nullptr;
    scrollchrome::Toolbar fScrollToolbar { 40 };
    // Find and Replace in the page's text fields (#710), and the commands
    // about the selection and the page's address (#740).
    BView* BuildReplaceBar();
    bool ReplaceBarShown() const;
    void StartReplace();
    void ReplacePageChanged();
    void ReplaceStep(findreplace::Action);
    void ShowReplaceState(bool usable, const std::string& text);
    bool ReplaceResult(const BMessage&);
    void FindReplaceCommand(BMessage&);
    void SelectionCommand(uint32 what);
    bool SelectionResult(const BMessage&);
    // Pictures of the page (#711, BrowserWindowCapture.cpp).
    struct Capture {
        enum class Step { None, Preparing, Hiding, Measuring, Asking, Taking, Picking } step = Step::None;
        uint32 what = 0;            // the command
        int64 tab = 0;
        uint64 generation = 0;
        uint32 serial = 0;          // tells late answers apart
        bool picking = false;       // the area's overlay is there
        pagecapture::Area area;
        pagecapture::Plan plan;
        size_t next = 0;            // tile
        std::unique_ptr<BBitmap> picture;
        BWindow* progress = nullptr;
        BMessenger question;
    } fCapture;
    void CaptureCommand(uint32 what);
    Tab* CaptureTab();
    void CaptureStep(Capture::Step, const char* script);
    void StopCapture(const std::string& said = {});
    bool CaptureResult(const BMessage&);
    void CaptureTiles();
    void CaptureTaken(std::unique_ptr<BBitmap>);
    void CaptureMessage(BMessage&);
    void EmailPageAddress();
    struct {
        BGroupView* view = nullptr;
        BTextControl *find = nullptr, *with = nullptr;
        BCheckBox *matchCase = nullptr, *wholeWords = nullptr;
        BStringView* count = nullptr;
        BButton *previous = nullptr, *next = nullptr, *one = nullptr, *all = nullptr, *undo = nullptr;
        // The page the bar works on; serial tells late messages apart.
        int64 tab = 0;
        uint64 generation = 0;
        uint32 serial = 0;
        findreplace::Action action = findreplace::Action::Start;
        std::optional<findreplace::Action> queued;
        bool waiting = false, going = false, withoutUndo = false;
        int replaced = 0;
    } fReplace;
    // Mouse gestures and extra buttons (#717). GestureMouse: true when the
    // message was a gesture's and goes no further.
    bool GestureMouse(BMessage&, BHandler*);
    void DrawGesture(bool more);
    void WheelResult(const BMessage&);
    void FinishSwipe(bool commit);
    HistorySwipe fHistorySwipe;
    int64 fSwipeOwner = 0;
    uint64 fSwipeSerial = 0;
    BWindow* fSwipeLabel = nullptr;
    void CancelGesture();
    void QuitGestureLabel();
    void ReadMousePreferences();
    mouse::Settings fMouse;
    void ApplyAutoscroll(BWebKitView* view);
    // Files dropped on a page that does not take them come here (#1069).
    void TakeDroppedFiles(BWebKitView* view);
    void OpenFilesNotTaken(const BMessage& message);
    mouse::Recognizer fGesture;
    int64 fGestureTab = 0;
    BMessage fGesturePress;
    std::string fGestureShown;
    bigtime_t fGestureDrawn = 0;
    // What is left of a press that was no click of the page's.
    bool fGestureOver = false;
    bool fPointerLocked = false;
    BWindow* fGestureLabel = nullptr;
    void BusyNoticeAnswer(const BMessage&);
    bool BusyNotice();
    energy::BusyMonitor fBusy;
    struct BusyWarning {
        std::string site;
        std::vector<int64> tabs;
        double cores = 0;
    };
    std::optional<BusyWarning> fBusyWarning;
    // The tab whose page is being asked about changed forms, and since when.
    int64 fEnergyFormCheck = 0;
    bigtime_t fEnergyFormCheckAt = 0;
    // Running downloads and the tab each came from.
    std::map<uint64, int64> fDownloadTabs;
public:
    // The task manager (#640): this window's tabs, as kTaskManagerTabs answers.
    nlohmann::json TaskManagerTabs() const;
private:
    // Freezing tabs hidden for a while (#617, TabFreezing.h): asks the engine
    // to freeze or wake tabs whose time came, and sets a runner (kCheckFreezing)
    // for the next one. Called on selection, the engine's answers and the runner.
    void UpdateTabFreezing();
    bool FreezeExempt(const Tab& tab) const;
    summit::FreezeTimings fFreezeTimings = summit::FreezeTimings::FromEnvironment();
    std::unique_ptr<BMessageRunner> fFreezeRunner;
    int64 fFreezeDue = 0;
    // Windows that cover this one entirely (#619). DirectConnected (the
    // direct daemon thread) sets fCoveredByOthers from app_server's clip
    // list and tells the window; a second later UpdateCoverage treats its
    // pages as not shown (BWebKitView::SetOccluded) unless something needs
    // them drawn. Shown again at once when any part of it is uncovered.
    void UpdateCoverage();
    std::atomic<bool> fCoveredByOthers { false };
    bool fOccluded = false;
    bigtime_t fCoveredSince = 0;
    bigtime_t fLastMcpRequest = 0;
    std::unique_ptr<BMessageRunner> fCoverageRunner;
#if SUMMIT_AIROS
    // The same on a composited desktop (BrowserWindowCoverage.cpp), where
    // nothing tells the window.
    void LookForCover();
    std::unique_ptr<BMessageRunner> fLookRunner;
    uint64_t fFramesAtLook = 0;
#endif
#endif
    void Navigate(const std::string& text, bool resolved = false);
    std::vector<OpenTab> SuggestibleTabs();
    bool ChooseAddressAction(int32 index);
    // The command palette (#631, BrowserWindowCommands.cpp, core/Commands.h):
    // the calculator's row goes first in rows, the commands' after the first
    // row (first when chosen for this text before); running one runs its
    // menu item, so it does what the menu does.
    std::vector<Suggestion> CommandRows(const std::string& typed);
    bool RunCommand(const std::string& id, const std::string& typed);
    // The command itself, as from its menu item.
    bool PerformCommand(const std::string& id);
    BMenuItem* CommandMenuItem(std::string_view id) const;
    std::string CommandShortcut(std::string_view id) const;
    // Preferences › Shortcuts (#642, core/Shortcuts.h): the profile's keys
    // on the menu items, the registry command a key press would run, and
    // "press again" after the page used a command's keys.
    void ApplyShortcutSettings();
    void SetCommandKeys(BMenuItem*, const std::string& id, char key, uint32 modifiers);
    std::string CommandForKey(const BMessage& keyDown) const;
    bool ShortcutReserved(const BMessage& keyDown, const std::string& command);
    // An "ask" command's keys went to the page, which answers that it used
    // them (B_WEBKIT_KEY_HANDLED) or not (B_WEBKIT_KEY_NOT_HANDLED).
    void MakeTabLean(Tab& tab);
    void GaveKeyToPage(const BMessage& keyDown, const std::string& command);
    void PageKeyReturned(const BMessage& keyDown);
    void PageKeyUsed(const BMessage& keyDown);
    struct { std::string command, keys; } fAskPending;
    Profile::ShortcutSettings fShortcutSettings;
    bool fShortcutsApplied = false;
    std::map<std::string, std::pair<char, uint32>, std::less<>> fMenuShortcutDefaults;
    std::map<std::string, std::pair<char, uint32>, std::less<>> fWindowShortcuts;   // of commands without a menu item
    shortcuts::PressAgain fPressAgain;
    // Edit › Copy Address, Copy as Markdown and Copy Link with Highlight
    // (#644, BrowserWindowCopyLinks.cpp): the tab's address to copy or share,
    // or "". Each copied address follows one rule (#822): without tracking
    // parameters where links lose them, and in private windows.
    std::string SharingAddress(const Tab& tab) const;
    std::string CopiedAddress(const std::string& url, const Tab* tab) const;
    bool RemovesTrackingParameters() const;
    // A link's or the page's copy items in the page menu, with Copy Clean
    // Link or Copy Original Link where that is another address.
    void AddCopyAddressItems(BMenu* menu, const Tab& tab, const std::string& url, bool link);
    void CopyPageLink(uint32 what);
    void CopyLinkWithHighlight();
    bool HighlightLinkResult(const BMessage& message);
#if SUMMIT_MODERN_WEBKIT
    std::vector<int64> RecentTabIDs();
    bool CycleTabKey(const BMessage&);
    RecentTabCycle<int64> fTabCycle;
    uint64 fTabOrder = 0;
#endif
    void RunBookmarklet(const std::string& url);
    // Address field type-ahead: the typed site is completed in the field and
    // matching pages are listed under it (core/Suggest.h, AddressSuggestions.h).
    void AddressModified();
    void StepAddress(bool redo);
    AddressUndo fAddressUndo;
    // The arrow keys, Escape and Tab in the field; true when used.
    bool AddressKey(char key);
    void ShowSuggestions(const std::string& typed, bool complete = false);
    void RemoveSuggestion(const std::string& url, bool never);
    void HideSuggestions();
    // Has the network connect to the server of an address the user is likely
    // to go to next (DNS, TCP, TLS), so its first request leaves at once.
    void PreconnectTo(const std::string& url);
    // Where Enter in the field goes: the selected suggestion, the completed
    // site, or the text as typed.
    std::string AddressTarget() const;
    std::unique_ptr<AddressSuggestions> fSuggestions;
#if SUMMIT_MODERN_WEBKIT
    // What the search engine suggests for the typed text (#825,
    // core/SearchSuggest.h): asked after a pause, on a thread; the rows come
    // after the person's own (fOwnMatches), whenever the answer is there.
    void SearchSuggestionsFor(const std::string& typed, const SearchEngine&, AddressMatches);
    void AskSearchSuggestions(uint64 request);
    void SearchSuggestionsCame(const BMessage&);
    void ShowSearchSuggestions(const std::vector<std::string>& searches);
    SearchSuggestions fSearchSuggestions;
    SearchEngine fSuggestEngine;
    AddressMatches fOwnMatches;
    size_t fLateSearchPlace = 0;
#endif
    // What was typed in the field, and what the field shows for it (the
    // typed text and its completion).
    std::string fAddressTyped, fAddressShown;
    // The field shows the address of the page that is shown. With the focus it
    // follows the page too, and stays selected, as long as it still has the
    // page's address in it; what was typed stays.
    void ShowPageAddress(const std::string& url);
    std::string fAddressOfPage;
    Autofill fAutofill;
    // What the field remembers (#722) and site searches (#721),
    // BrowserWindowAddressField.cpp.
    void WatchTypedAddress(Tab& tab, const std::string& url, bool typed);
    void TypedLoadStarted(const Tab& tab, const std::string& url);
    void TypedAddressLanded(const Tab& tab, const std::string& url, const std::string& title, bool retitled);
    TypedRedirectWatch fTypedWatch;
    struct { int64 tab = 0; int loads = 0; std::string address; } fTypedLoad;
    bool fNavigatingTyped = false;
    std::string SiteSearchHint(const std::string& text) const;
    bool EnterSiteSearch();
    void LeaveSiteSearch(bool back = false);
    void ShowSiteSuggestions(const std::string& typed);
    void ShowSiteSearchChip();
    SiteSearchMode fSiteSearch;
    void AddSearchEngine();
    bool SearchLinksResult(const BMessage& message);
    std::string fSearchLinksURL;
    // Servers connected to ahead of time, by origin, and when.
    std::map<std::string, bigtime_t> fPreconnected;
    // When typing in the field last asked the engine for a spare web process.
    bigtime_t fProcessPrewarmedAt = 0;
#if SUMMIT_MODERN_WEBKIT
    std::atomic<thread_id> fDirectDaemon { -1 };
    std::atomic<int32> fDirectConnections { 0 };
    bool fDirectDaemonLostHandled = false;
#endif
    void RefreshChrome();
    // The window's icon for the Deskbar: the site icon of the selected tab, as
    // an archived BBitmap in "result" (no "result" without one).
    void AddWindowIcon(BMessage& message);
    // Tells the window's observers (the Deskbar watches it with
    // BHandler::StartWatching) when that icon changes.
    void NoteWindowIcon();
    std::shared_ptr<const BBitmap> fNotedWindowIcon;
    // Site icons were stored or forgotten since the last notice.
    bool fWindowIconStale = true;
    void AnnouncePointer();
#if SUMMIT_MODERN_WEBKIT
    void SyncBrowserWindow(const std::vector<int64>& moved = { });
    // Extension requests to change tabs and windows (B_WEBKIT_BROWSER_COMMAND).
    // Every accepted command is answered exactly once through the context.
    struct OpenCommand {
        uint64 identifier = 0;
        size_t pending = 0;
        std::vector<BWebKitView*> views;
        std::string error;
        bool window = false;
        // tabs.create({openInReaderMode}): Reader view once an article is found.
        bool reader = false;
        std::string extension;
        std::string restoredSession;
    };
    struct CloseCommand {
        uint64 identifier = 0;
        bool clearHighlightsOnActiveClose = false;
        std::set<int64> tabs;
    };
    void BrowserCommand(const BMessage&);
    void OpenTabsForCommand(const BMessage&, uint64 identifier, bool window);
    // WebDriver session windows also say "(Automated)" in the title.
    void MarkAutomated();
    void CloseTabsForCommand(uint64 identifier, const std::vector<int64>&, bool clearHighlightsOnActiveClose = false);
    void TabOpenedForCommand(uint64 command, Tab*, const std::string& error);
    void TabCloseSettled(int64 id, bool closed);
    void RespondToCommand(uint64 identifier, status_t, const std::vector<BWebKitView*>& = { }, const char* error = nullptr);
    bool PrepareTabNavigation(const Tab&);
    // Loads it in place of a load the page started, and counts as that (#795).
    void LoadForPage(Tab&, const std::string& url);
    std::vector<OpenCommand> fOpenCommands;
    std::vector<CloseCommand> fCloseCommands;
    // Tabs opened for windows.create(), per extension. This single-window
    // browser closes those, never itself, when that extension removes "its" window.
    std::map<std::string, std::vector<int64>> fExtensionWindowTabs;
    void RefreshExtensionActions();
    void ExtensionActionsReceived(const BMessage&);
    void ActivateExtensionAction(const BMessage&);
    // An extension's keyboard shortcut (manifest "commands"); false when the
    // keys are not one, or Summit uses them.
    bool RunExtensionShortcut(const BMessage& keyDown);
    void PreloadExtensionAction(const BMessage&);
    // Tells the engine which button each extension's popup opens under: its
    // toolbar button, or the overflow button when it is in the overflow menu.
    void ReportExtensionAnchors();
public:
    void DispatchMessage(BMessage*, BHandler*) override;
private:
    void ShowExtensionActions();
    // The sidebar the restored session had (#389), opened once its
    // extension has loaded; and sidebarAction.setIcon's pictures.
    void RestoreSidebar();
    std::string fRestoreSidebar;
    std::map<std::string, std::vector<uint8>> fSidebarIcons;
    // The button's menu, for a secondary click on an action or page action
    // button: the extension's own items (items, B_WEBKIT_EXTENSION_MENU, or
    // null), Options, Unpin from Toolbar, Manage extensions.
    void ShowExtensionActionMenu(const BMessage& message, const BMessage* items = nullptr);
    // Extension items in the browser's own menus (#374,
    // BrowserWindowExtensionUI.cpp): asks for the extensions' items of
    // context for pending (a kExtensionActionMenu or kTabMenu message), then
    // shows that menu with them.
    void RequestExtensionMenu(const BMessage& pending, const char* extension, const char* context, BWebKitView* tab,
        bool pageAction = false, const char* bookmark = nullptr);
    void ExtensionMenuReceived(const BMessage& reply);
    // The "menu" messages of a MENU reply into menu: under the extension's
    // name unless flat (the toolbar button's own menu) or it has one item.
    static void AddBrowserExtensionMenuItems(BMenu* menu, const BMessage& reply, BHandler* target, bool flat);
    uint64 fExtensionMenuRequest = 0;
    BMessage fPendingExtensionMenu;
    // runtime.openOptionsPage's page from the browser (#359): its tab when
    // open, else a new tab.
    void OpenExtensionOptions(const std::string& extension);
    // Page actions (#373): buttons at the end of the address field for the
    // shown tab's page actions that are shown (and pinned).
    void PageActionsReceived(std::vector<BMessage> actions);
    BGroupView* fPageActions = nullptr;
    std::vector<ExtensionActionButton*> fPageActionButtons;
    std::vector<BMessage> fPageActionState;
    // Shown page actions that are not pinned (page_action.pinned false):
    // in the overflow menu.
    std::vector<BMessage> fPageActionOverflow;
    // The address bar in an extension's keyword mode (omnibox, #391).
    struct OmniboxSuggestion {
        std::string content, description;
        bool deletable = false;
    };
    // True when typed starts with a keyword: its rows are shown.
    bool ShowOmniboxSuggestions(const std::string& typed);
    // Leaves keyword mode, with onInputCancelled when cancelled.
    void EndOmnibox(bool cancelled);
    // Enter, or a click on a row (index, or -1 for Enter on what is typed or
    // selected): onInputEntered. True when in keyword mode.
    bool EnterOmnibox(int32 row, uint32 modifiers);
    void OmniboxUpdate(const BMessage&);
    void ExtensionDebuggerNotice(const BMessage&);
    void StopExtensionDebugger(int64 tab);
    std::string fOmniboxExtension, fOmniboxKeyword, fOmniboxText;
    uint64 fOmniboxRequest = 0;
    std::vector<OmniboxSuggestion> fOmniboxSuggestions;
    bool fExtensionsEnabled = false;
    BGroupView* fExtensionActions = nullptr;
    BGroupView* fTabActions = nullptr;
    BMenuItem* fVerticalTabsItem = nullptr;
    BMenuItem* fCollapseTabsItem = nullptr;
    BMenuItem* fSidebarRightItem = nullptr;
    BGroupView* fBookmarkActions = nullptr;
    ToolButton* fExtensionActionsOverflow = nullptr;
    std::vector<ExtensionActionButton*> fExtensionActionButtons;
    std::vector<BMessage> fExtensionActionState;
    uint64 fExtensionActionRequest = 0;
    uint64 fExtensionActionSnapshot = 0;
    uint64 fExtensionActionRevision = 0;
    uint64 fExtensionActionInvocation = 0;
    uint64 fExtensionActionResultIdentifier = 0;
    status_t fExtensionActionResultError = B_OK;
    std::shared_ptr<std::atomic<bool>> fExtensionMenuCancelled;
#endif
#if SUMMIT_MODERN_WEBKIT
    // October 2026 features (BrowserWindowFeatures.cpp).
    // The scripts and script message handlers every web tab gets: pop-up
    // detection, the Picture in Picture API and the password manager.
    // unrecorded: a private window's or off-the-record visit's page (#345).
    // Returns the name of the view's channel (StandInsForPages).
    std::string AddPageScripts(BWebKitView* view, bool unrecorded);
    void PageScriptMessage(BMessage& message);
    // Since Last Visit (BrowserWindowSinceLastVisit.cpp).
    void AddSinceLastVisitScript(BWebKitView* view, bool unrecorded);
    void SinceLastVisitMessage(Tab* tab, BMessage& message, uint64 token);
    // The page menu's Track Changes (track) and Stop Tracking Changes; the
    // track script's result; whether the menu offers them, and which.
    void TrackChanges(Tab* tab, bool track);
    bool TrackChangesResult(const BMessage& result);
    bool CanTrackChanges(const Tab& tab) const;
    bool ChangesTracked(const Tab& tab) const;
    // "Notify me when this page changes…" (#1376, BrowserWindowPageWatch.cpp).
    bool CanWatchPage(const Tab& tab) const;
    SinceLastVisitPreferences fTracking; // for that, which is asked while the profile is read
    void PageWatchAction(const BMessage& message);
    bool PageWatchResult(const BMessage& result);
    BMessage fPageWatch; // what was chosen, until the page is read
    // group: the tab group it is in afterwards (a drag along the strip).
    void MoveTabTo(int64 id, size_t index, std::optional<int64> group = std::nullopt);
    void SetTabPinned(int64 id, bool pinned);
    // Tab hygiene (#632, #633, #645; BrowserWindowTabHygiene.cpp).
    // A close the user asked for (Command+W, a middle click, the close box,
    // the tab menu): a pinned tab unloads and goes back to its page, as the
    // preference says (summit::DecideTabClose).
    void UserCloseTab(int64 id);
    bool ResetPinnedTab(int64 id, summit::CloseAction);
    void SeparateFromPin(int64 id);
    void ShowEditPin(int64 id);
    void TabHygieneCommand(const BMessage&);
    std::vector<summit::HygieneTab> HygieneTabs() const;
    // Closes tabs as one action that the notice bar's Undo reopens; cleaned:
    // "Close tabs not used for" closed them (Recently Cleaned keeps them).
    void CloseTabsWithUndo(const std::vector<int64>& ids, const std::string& what, bool cleaned);
    void NoteTabClosing(const Tab&, size_t index);
    void BulkCloseSettled(int64 id);
    void UndoTabClose();
    void ScheduleTabCleanUp();
    void CleanUpUnusedTabs();
    void ReadTabPreferences();
    uint32 PreviewModifiers() const;
    void DecorateTabLabel(StripTab&, const Tab&);
    // The title lists of tabs show: its own name (#712), else a pin's, else
    // the page's, a pin's without an unread count.
    std::string TabListTitle(const Tab&) const;
    std::shared_ptr<const BBitmap> TabListIcon(const Tab&);
    std::shared_ptr<const BBitmap> FadedIcon(const std::shared_ptr<const BBitmap>& icon);
    void AddTabHygieneItems(BMenu*, int64 id);
    // The menu of the strip's (or sidebar's) empty part.
    void ShowStripMenu(BPoint where);
    void RefreshRecentlyCleanedMenu();
    void NoteOpener(int64 nextIDBefore, int64 opener);
    int32 NewTabIndex() const;
    // The group a new tab joins: the current tab's, 0 for none (#1372).
    int64 NewTabGroup() const;
    void JoinGroup(int64 tab, int64 group);
    summit::Profile::TabPreferences fTabPrefs;
    summit::OpenerReturn fOpenerReturn;
    struct ClosedForUndo {
        size_t index = 0;
        std::string url, title, sessionState;
        int64 group = 0;
        uint32 container = 0;
        int64 id = 0;
        std::string name, icon, space;
    };
    struct BulkClose {
        std::set<int64> pending;
        std::vector<ClosedForUndo> closed;
        std::string what;
        bool cleaned = false;
        // Its first tab closed: the strip before it is on the undo stack.
        bool noted = false;
        // Its closed tabs are one close of the 25 that are kept (#818).
        uint64_t batch = 0;
        // The tab on show before the close.
        int64 selected = 0;
    } fBulkClose;
    // The empty tab put in place of the last one closed (#920). Undo closes
    // it again unless it was used; select is the tab to show then.
    int64 fStandInTab = 0;
    std::string fStandInURL;
    int64 UnusedStandInTab() const;
    void CloseStandInTab(int64 id, int64 select);
    std::vector<ClosedForUndo> fUndoTabs;
    std::string fUndoText;
    int64 fUndoSelected = 0;
    // The notice is about a change (Tidy Tabs), not closed tabs.
    bool fUndoIsChange = false;
    uint64 fUndoGeneration = 0;
    std::unique_ptr<BMessageRunner> fCleanUpRunner, fUndoRunner;
    int64 fCleanUpDue = 0;
    BMenu* fRecentlyCleanedMenu = nullptr;
    BMenuItem* fReopenWindowItem = nullptr;
    // Faded icons of unloaded tabs, by the icon they are made from.
    std::map<const BBitmap*, std::pair<std::weak_ptr<const BBitmap>, std::shared_ptr<const BBitmap>>> fFadedIcons;
    // Tab groups, as in Chrome and Firefox (BrowserWindowFeatures.cpp): a
    // title, one of Chrome's nine colours and whether it is collapsed; its
    // tabs are adjacent and never pinned. Identifiers are unique among the
    // windows (extensions' tabGroups names them). Saved with the session.
    struct TabGroup {
        int64 id = 0;
        std::string title, color;
        bool collapsed = false;
        // The group it is in (#736), 0 for none.
        int64 parent = 0;
    };
    // Groups in groups and folders of pinned tabs (#736): core TabGroups.h,
    // BrowserWindowNesting.cpp. Whatever is done to a group is done to the
    // groups inside it.
    std::vector<summit::groups::Group> CoreGroups() const;
    // Whether a group is another one or somewhere inside it; a tab's.
    bool GroupInside(int64 group, int64 around) const;
    bool InGroup(const Tab& tab, int64 group) const { return tab.group && GroupInside(tab.group, group); }
    std::vector<int64> TabsInGroup(int64 group) const;
    // A tab that was moved without saying into which group: the group it was
    // put into the middle of, or out of its own when it left that. Without
    // this the longest run would decide, and could split the group it passed.
    void GroupMovedTab(int64 id);
    // The innermost group both are in, 0 for none.
    int64 CommonGroup(int64 a, int64 b) const;
    // "Outer / Inner", as the menus and lists name a group.
    std::string TabGroupTitle(int64 group) const;
    // The groups around a tab are opened, so that it shows.
    void ExpandGroupsOf(const Tab& tab);
    // Into another group, or to the top (0).
    void PutTabGroup(int64 group, int64 into);
    void SortTabGroup(int64 group, summit::TabSort by);
    // Asks for a name; the answer is sent here with it as "title".
    void AskForName(const char* window, const std::string& name, BMessage answer);
    // The commands of a group: its label's menu and the tab menu's Tab Group.
    void FillTabGroupMenu(BMenu* menu, int64 group);
    // The group a tab of another window comes from, with those around it.
    void AddGroupsTo(BMessage& adopt, const std::vector<TabGroup>& groups, int64 group) const;
    int64 TakeGroupsFrom(const BMessage& adopt);
    struct PinFolder {
        int64 id = 0;
        std::string title, icon, color;
    };
    std::vector<PinFolder> fPinFolders;
    // The profile's pins in this window (#1030, BrowserWindowPins.cpp).
    bool PinsOn() const;
    int64 PinNumber(const std::string& pin);
    const summit::PlacedPin* PlaceOfPin(const std::string& pin) const;
    std::vector<const Tab*> ListedTabs(bool here) const;
    void ListUnusedPins();
    bool UsePin(int64 id);
    std::string TakeRestoredPin(int32 index, const std::string& extensionPage);
    void LeavePin(Tab& tab);
    bool RefreshPins(bool always = false);
    // space: empty for the one on show.
    void PinTab(int64 id, bool pinned, const std::string& space = {});
    void ChangePin(const std::string& id, const std::string& url, const std::string& title);
    void PinCurrentPage(int64 id);
    void PinToContainer(Tab& from, Tab& to);
    void TitlePinOf(const Tab&);
    // The latest pins of the profile. False: they are those of this window.
    bool ReadPins();
    bool ChangePins(const char* what, const std::function<bool(summit::PinMap&, const std::vector<summit::SpaceEntry>&)>& change);
    std::string PinWithNumber(int64 number) const;
    const Tab* FindListedTab(int64 id) const;
    void PinsChangedHere();
    void PinIntoFolder(int64 id, int64 folder);
    // BrowserWindowPinCommands.cpp.
    std::string PinOrFolder(int64 id) const;
    void AddFavoriteItem(BMenu* menu, int64 id);
    void AddPinPlaceItems(BMenu* menu, int64 id);
    void FillPinFolderCommands(BMenu* menu, int64 folder);
    void PinCommand(const BMessage& message);
    void PlacePin(const BMessage& message);
    void KeepPinInSight(const std::string& pin);
    void ShowPinFolderIcon(int64 folder, const std::string& icon, const std::string& title);
    std::string PinFor(const summit::ClosedPlace& place) const;
    // The favorites' folders as tiles and the space's pins as rows; what is
    // unread in the closed ones comes from the tabs' labels.
    void LabelPins(std::vector<StripTab>& labels);
    bool InPinFolder(const Tab& tab, int64 folder) const;
    int64 PinToSelect(const std::string& closed);
    // The folders of the space's pins that this window shows closed.
    std::set<std::string> fClosedPins;
    summit::PinMap fPins;
    std::map<std::string, std::string> fPinsWithoutContainer; // Profile's
    std::vector<summit::PlacedPin> fPlacedPins;
    std::map<std::string, int64> fPinNumbers;
    // Pins without a tab, as tabs without a view; those that have one.
    std::vector<Tab> fUnusedPins;
    std::set<std::string> fUsedPins;
    bool fPinsStale = false;
    PinFolder* FindPinFolder(int64 id);
    static int64 NewPinFolderID();
    std::string PinFolderTitle(int64 id) const;
    // The pins of folders that are gone and folders without pins.
    bool NormalizePinFolders();
    void PinFoldersChanged();
    void PutInPinFolder(int64 tab, int64 folder);
    void PinFolderMessage(const BMessage& message);
    void FillPinFolderMenu(BMenu* menu, int64 folder);
    void AddPinFolderItems(BMenu* menu, const Tab& tab);
    void AddPinFolderMenu(BMenu* menu, const Tab& tab);
    void SavePinFolders(summit::WindowSession& session) const;
    // The panel that lists the tabs of a closed group or a folder.
    class GroupPanelWindow* fGroupPanel = nullptr;
    int64 fPanelGroup = 0, fPanelFolder = 0, fPanelHoverGroup = 0, fPanelHoverFolder = 0;
    int32 fPanelSerial = 0;
    std::unique_ptr<BMessageRunner> fPanelRunner;
    void GroupHovered(int64 group, int64 folder);
    void GroupPanelTimer(const BMessage& message);
    void ShowGroupPanel(int64 group, int64 folder, bool focus);
    void CloseGroupPanel();
    void QuitGroupPanel();
    TabGroup* FindTabGroup(int64 id);
    static rgb_color TabGroupColor(const std::string& name);
    static int64 NewTabGroupID();
    // A new group of the tabs (moved next to the first), or the tabs added
    // to the end of group; pinned tabs are unpinned. inside: the group a new
    // one is in. The group, 0 if none.
    int64 GroupTabs(const std::vector<int64>& tabs, int64 group = 0, const std::string& title = {}, const std::string& color = {}, int64 inside = 0);
    // Out of their groups, each to the place after its group.
    void UngroupTabs(const std::vector<int64>& tabs);
    void UngroupTabGroup(int64 group);
    void CloseTabGroup(int64 group, bool ask = false);
    void NewTabInGroup(int64 group);
    // Moves the group's tabs together to index (-1: the end), not into another group.
    void MoveTabGroup(int64 group, int32 index);
    void ShowTabGroupMenu(const BMessage& message);
    void TabGroupMessage(const BMessage& message);
    // An extension's tabs.group, tabs.ungroup or tabGroups change (B_WEBKIT_BROWSER_TAB_GROUPS).
    void TabGroupsCommand(const BMessage& message, uint64 identifier);
    // Keeps the groups whole: pinned tabs leave theirs, a group's tabs stay
    // together (the longest run keeps it), a tab between two of a group
    // joins it, and a group without tabs is gone. True when it changed something.
    bool NormalizeTabGroups();
    // Spaces (#629, BrowserWindowSpaces.cpp): the profile's spaces in order
    // (read again when the settings change), the one the window shows, and
    // whether this window has them at all (not private, Tor, web app,
    // pop-up or mobile windows: there every tab is in the strip).
    std::vector<summit::SpaceEntry> fSpaceList;
    std::string fSpace;
    BMenu* fSpacesMenu = nullptr;
    bool SpacesOn() const;
    // Its tabs have spaces, though the mobile view shows no foot to change them.
    bool SpacesKept() const;
    // Move Tab to Window or Profile, Merge All Windows (#733) and pages and
    // extension packages dropped on the window (#734): BrowserWindowTabMoves.cpp.
    struct PeerWindow { BMessenger window; uint64 key; std::string title; };
    // The windows this one can give tabs to: private ones only among
    // themselves, and those with Tor.
    std::vector<PeerWindow> PeerWindows() const;
    void FillMoveTabMenu(BMenu* menu, int64 id, const std::vector<PeerWindow>& others);
    void AddMoveTabItems(BMenu* menu, const Tab& tab);
    void MoveAllTabs(const BMessenger& target);
    void MoveTabToProfile(int64 id, const std::string& profile);
    // False when the message holds nothing to open.
    bool DropItems(const BMessage& message, int64 before);
    void OpenDroppedPages(const std::vector<std::string>& urls, int64 before);
    bool TabMoveMessage(const BMessage& message);
    BMenu* fMoveTabMenu = nullptr;
    // DetachTab as part of Merge All Windows: groups go along, and the other
    // window keeps the tab it shows.
    bool fMergingAway = false;
    // The card of the tab under the pointer (#713), the cards while Ctrl+Tab
    // is held (#714) and their pictures of pages: small, in memory only, at
    // most 8 MB a window, never of private or Tor windows
    // (BrowserWindowTabCards.cpp, TabCards.h).
    void PublishSharedTabs();
    void RemoveSharedPicture(Tab&);
    void EraseSharedTab(size_t);
    bool fShareReady = false, fSharePending = false, fShareJoined = false, fSharing = false;
    bool fSharePlaceholder = false, fSaveShared = false, fShareRetired = false;
    std::optional<bool> fPinShared;
    int64 fTakeShared = 0, fCloseShared = 0;
    std::vector<int64> fSharedClosed;
    bool WantsTabPictures() const;
    void RequestTabPicture(int64 id);
    void TabLeft(int64 id);
    void TabPictureTaken(const BMessage& message);
    std::shared_ptr<const BBitmap> TabPicture(const Tab& tab) const;
    void ForgetTabPictures();
    BRect TabCardAnchor(int64 id) const;
    void ShowTabCard(int64 id, bool focus);
    void CloseTabCard();
    void TabHovered(int64 id);
    void TabCardTimer(const BMessage& message);
    std::vector<int64> CycleTabIDs();
    void TabCycleStepped();
    void ShowTabSwitcher();
    void HideTabSwitcher();
    void QuitTabCards();
    // Their messages: true when message was one.
    bool TabCardMessage(const BMessage& message);
    TabCardWindow* fTabCard = nullptr;
    TabSwitcherWindow* fTabSwitcher = nullptr;
    int64 fHoverTab = 0, fCardTab = 0;
    bool fCardFocused = false, fSwitcherShown = false;
    int32 fCardSerial = 0;
    BRect fCardAnchor;
    bigtime_t fCardDrawn = 0;
    uint64_t fPictureOrder = 0;
    int64 fPictureLeft = 0;
    bigtime_t fPictureLeftAt = 0;
    std::unique_ptr<BMessageRunner> fCardRunner, fSwitcherRunner, fPictureRunner;
    // Names, icons, Tidy Tabs and Undo Tab Change (#712, #723, #724;
    // BrowserWindowTabChanges.cpp, core TabOrganizer.h and ChangeStack.h).
    // The strip as an undo goes back to it: its tabs in order, with what a
    // change changes, its groups and tilings.
    struct StripState {
        struct Entry {
            int64 id = 0;
            bool pinned = false;
            int64 group = 0;
            std::string space, pinTarget, pinTitle, name, icon, pinID;
            int64 pinFolder = 0;
        };
        std::vector<Entry> tabs;
        std::vector<TabGroup> groups;
        std::vector<PinFolder> pinFolders;
        std::vector<TabTiling> tilings;
        int64 selected = 0;
        // What the change that left this state did to the profile's pins
        // (#1030), in whichever window: that alone is undone and redone.
        std::shared_ptr<summit::PinChange> pins;
        // The tabs that leaving this state reopened: going back to it (Redo
        // of a close) closes them again.
        std::shared_ptr<std::vector<int64>> reopened;
    };
    summit::ChangeStack<StripState> fTabChanges;
    // The change going on, for its pins.
    std::shared_ptr<summit::PinChange> fPinChange;
    // "Sorted 5 tabs into 2 groups." with Undo.
    void ShowChangeNotice(const std::string& text);
    // A change is being applied, or a larger one notes itself: no others.
    int fTabChangeDepth = 0;
    int32 fNotedDrag = 0, fJoiningDrag = -1;
    // What closed tabs that an undo may reopen showed, oldest first, and the
    // tabs they became when reopened.
    std::vector<ClosedForUndo> fClosedDetails;
    std::map<int64, int64> fReopenedTabs;
    // Closed by Redo: no change of its own.
    std::set<int64> fRedoneCloses;
    // Closed without a trace: not for Reopen Closed Tab.
    std::set<int64> fForgottenCloses;
    StripState CaptureStrip() const;
    // Before a change of the user's: what names it in the menu ("Move Tab").
    void NoteTabChange(const char* what);
    struct TabChange {
        TabChange(BrowserWindow& window, const char* what) : fWindow(window) { window.NoteTabChange(what); ++window.fTabChangeDepth; }
        ~TabChange() { --fWindow.fTabChangeDepth; }
        BrowserWindow& fWindow;
    };
    // The tab a saved identifier means now.
    int64 CurrentTabID(int64 id) const;
    int64 ReopenForUndo(const ClosedForUndo& closed);
    void StepTabChange(bool redo);
    void ClearTabChanges();
    // Edit > Undo and Redo (Command+Z) where no text field has the focus:
    // true when they were for the tabs, or the page is asked whether one has.
    bool UndoKeyForTabs(uint32 what);
    bool UndoFocusResult(const BMessage& message);
    uint32 fUndoKeyAsked = 0;
    void ShowRenameTab(int64 id, bool icon);
    void TabNamed(const BMessage& message);
    void TabCommand(const std::string& id);
    bool TabCommandFits(const std::string& id);
    int64 NeighbourTab(int64 id) const;
    std::vector<int64> LeftPins() const;
    void ReturnPins();
    void ClearSpace(const std::string& space);
    // Links as a list or a file, and a folder's pins at once (#1363).
    std::map<std::string, std::vector<PageRecord>> TabsOfSpaces();
    void CopyLinks(const std::vector<BookmarkNode>& links);
    void CopySpaceLinks(const std::string& space);
    void CopyGroupLinks(int64 group);
    // answer: 0 not asked yet, 1 as they open by themselves, 2 those whose
    // container is missing without one.
    void OpenPinsIn(const std::string& folder, int32 answer);
    void ExportSpaces();
    void ExportSpacesTo(const BMessage& message);
    void GoToPlace(const std::string& id, bool folder);
    // The field shows the page's address again, and the page has the focus.
    void RevertAddress();
    void FillMoveToSpaceMenu(BMenu*, int64 tab);
    bool NamePin(int64 id, const std::string& name);
    void TidyTabs();
    // Tidy Tabs, Undo and Redo of the last change, for a menu; without all
    // (a tab's long menu) no Redo, and Undo only when there is something.
    void AddTidyItem(BMenu* menu);
    void AddTabChangeItems(BMenu* menu, bool all);
    std::vector<summit::TidyTab> TidyableTabs() const;
    // Switch to the open tab (#731, core FindOpenTab): what each ordinary
    // window has open is known to the others while the setting asks for it.
    void PublishOpenTabs();
    void ImportedTabs(const BMessage&);
    // True when a tab that shows url was selected, here or in its window,
    // instead of opening it. except: the tab the link is on.
    bool GoToOpenTab(const std::string& url, uint32 container, int64 except = 0);
    void ShowOpenTab(int64 id, const std::string& url);
    bool fPublishedTabs = false;
    // A name for a new group of these tabs.
    std::string SuggestedGroupName(const std::vector<int64>& tabs) const;
    // The tab CreateTab just made takes the name and icon it had.
    // Command+Enter in the address field (#824).
    void MakeTabForEntry(const std::string& text);
    bool fEntryInNewTab = false;
    void NameCreatedTab(int64 nextIDBefore, const PageRecord& page);
    // Reopen Closed Tab (#818, BrowserWindowNesting.cpp): what a tab is in,
    // and back into it, for the tab made since then.
    ClosedPlace PlaceOf(const Tab& tab) const;
    void RestoreCreatedTab(int64 nextIDBefore, const PageRecord& page, size_t index);
    // Reads the list again; true when it changed (the strip is redrawn).
    bool RefreshSpaces();
    // The tab is in the strip: not hidden by an extension, and in the
    // window's space (the selected tab always is).
    bool InStrip(const Tab&) const;
    // Locked spaces (#1377, BrowserWindowSpaceLock.cpp).
    bool SpaceShut(const std::string& space) const;
    bool MayShow(const Tab&) const;
    bool ReadSpaceLocks(); // false: as before
    void SpaceLocksChanged();
    void CoverLockedSpace();
    void RemoveSpaceCover();
    void PublishHiddenViews();
    void AskForSpace(const std::string& space, const BMessage& then);
    void AskForPrimaryPassword(const char* title, const char* text);
    void SpaceUnlocked(const BMessage& message);
    void LockSpaceNow(const std::string& space); // empty: all
    void AskToLockSpace(const std::string& space);
    bool SpaceLockAction(const BMessage& message, const std::string& space, const std::string& action);
    void AddSpaceLockItems(BMenu* menu, const std::string& space);
    void AddGoneSpaceItems(BMenu* menu);
    std::string SpaceLabelText(const SpaceEntry&) const;
    void ShowTabOfSpace();
    std::set<std::string> fShutSpaces, fLockableSpaces;
    std::optional<std::string> fOwnerSpace;
    BView* fSpaceCover = nullptr;
    // The tab that shows once the window's space is unlocked.
    int64 fCoveredTab = 0;
    BMessenger fSpaceQuestion;
    std::string fAskedSpace;
    std::vector<BMessage> fAfterUnlock;
    int32 fSpaceQuestionNumber = 0;
    const summit::SpaceEntry& ActiveSpace() const;
    // Shows a space: its last selected tab, or a new tab when it has none.
    void SelectSpace(const std::string& id);
    // The space a tab that is to be selected is in, when it is not in the
    // window's: SelectTab switches to it first.
    void FollowTabToSpace(const Tab&);
    void MoveTabToSpace(int64 id, const std::string& space);
    void DropInSpace(int64 id, const BMessage& message);
    void SpaceMessage(BMessage* message);
    void ShowSpaceMenu(const BMessage& message);
    void FillSpaceMenu(BMenu* menu, const std::string& id);
    void RefreshSpacesMenu();
    void UpdateSpaceFoot();
    // The container a new tab of the window's space opens in (0: none).
    uint32 SpaceContainer() const;
    // Compact Mode and Focus Mode (#630, BrowserWindowCompact.cpp): the
    // chrome hides (Compact: the menu bar, toolbar, bookmarks and tabs, the
    // sidebar apart; Focus: all of that and the status line) and comes back
    // while the pointer rests at the window's top (or left, for the
    // sidebar) edge, the address field has the focus, a menu or a sheet of
    // the window is open or a tab is dragged. Revealed chrome pushes the
    // page down (Haiku draws sibling views in no set order and direct
    // present writes over anything in the page's place: no overlay).
    bool fCompact = false, fFocus = false;
    bool fRevealTop = false, fRevealSide = false;
    // The views it hid (each Hide()n once) and the reveal strip of Focus Mode.
    std::vector<BView*> fConcealed;
    BView* fRevealStrip = nullptr;
    BMenuItem* fCompactItem = nullptr;
    BMenuItem* fFocusItem = nullptr;
    // A pointer resting in an edge zone (1 top, 2 left) since, and where
    // it last was (window coordinates); the timer of rests and of checks
    // while revealed; when the pointer left the revealed chrome.
    int fEdgeZone = 0;
    bigtime_t fEdgeSince = 0, fLeftChromeAt = 0;
    BPoint fChromePointer;
    std::unique_ptr<BMessageRunner> fChromeTimer;
    int fChromeLift = 0;
    bool ChromeHides() const { return (fCompact || fFocus) && !fMobile && !fFullScreenTab; }
    void SetCompactMode(bool on);
    void SetFocusMode(bool on);
    // Hides what the modes and the reveal state say, shows the rest.
    void ConcealChrome();
    void UncoverChrome();
    void RevealChrome(bool top, bool side);
    // The keyboard (#1049): F6 takes it from the address field to the tabs,
    // the bookmarks bar and the page, Shift+F6 the other way (false: there is
    // no other place); FocusPage gives it to the page.
    bool FocusNextPane(bool back);
    void FocusPage();
    void FocusShown(Tab& tab);
    // A tab chosen or closed from the strip with the keyboard, which stays there.
    bool StripKeepsFocus() const;
    bigtime_t fStripFocusUntil = 0;
    void ChromePointerMoved(BPoint where);
    void ChromeTick();
    bool ChromeHeld() const;
    void NoticeBackgroundTab(const std::string& title);
    // Around code that shows or hides the chrome's views itself: the modes'
    // hiding is lifted meanwhile and applied again after.
    struct ChromeLift {
        explicit ChromeLift(BrowserWindow& window) : fWindow(window) { if (fWindow.fChromeLift++ == 0) fWindow.UncoverChrome(); }
        ~ChromeLift() { if (--fWindow.fChromeLift == 0) fWindow.ConcealChrome(); }
        BrowserWindow& fWindow;
    };
    // Every change to the groups: the strip, extensions and the session.
    void TabGroupsChanged(const std::vector<int64>& moved = { });
    // What extensions are told of this window's groups (SetBrowserWindowTabGroups).
    void ReportTabGroups();
    // Records a visit in the history the tab's pages belong to; outside
    // private windows, and unless it is a container's own, extensions hear of
    // it (history.onVisited).
    // transition: the visit's Firefox type (Tab::nextTransition), 0 unknown.
    // referrer: the visit (microseconds) it came from, 0 unknown. Answers
    // the time of the visit recorded, 0 when none was.
    int64 RecordVisit(const Tab& tab, const PageRecord& visit, uint32 transition = 0, int64 referrer = 0);
    // An extension's chrome.history call (B_WEBKIT_BROWSER_HISTORY).
    void HistoryCommand(const BMessage& message, uint64 identifier);
    // An extension's chrome.bookmarks call (B_WEBKIT_BROWSER_BOOKMARKS).
    void BookmarksCommand(const BMessage& message, uint64 identifier);
    // The reply to an extension's history or bookmarks command (core/ExtensionBrowserData).
    void RespondWithBrowserData(uint64 identifier, const BrowserDataAnswer& answer);
    // An extension's chrome.search call (B_WEBKIT_BROWSER_SEARCH): searches in
    // tab (the one named, else the active one), a new tab or a new window.
    void SearchCommand(const BMessage& message, uint64 identifier, Tab* tab);
    // An extension's chrome.browsingData call (B_WEBKIT_BROWSER_BROWSING_DATA),
    // and the context's answers to the removals it asked for.
    void BrowsingDataCommand(const BMessage& message, uint64 identifier);
    void BrowsingDataReply(const BMessage& message);
    // An extension's chrome.sessions call (B_WEBKIT_BROWSER_SESSIONS).
    void SessionsCommand(const BMessage& message, uint64 identifier);
    // What extensions ask of tabs and windows beyond the other commands
    // (B_WEBKIT_BROWSER_TABS, BrowserWindowExtensionTabs.cpp).
    void ExtensionTabsCommand(const BMessage& message, uint64 identifier);
    // windows.create({state}) and windows.update({state}): "normal",
    // "minimized", "maximized", "fullscreen". Empty when it worked.
    std::string SetWindowState(const std::string& state);
    // Tells extensions what changed of the window (type, state) and of its
    // tabs (hidden, split view) since they were last told.
    void ReportExtensionTabProperties();
    // The tab to show when the shown tab that was at index closes: its
    // successor (Firefox's successorTabId), else the nearest tab not hidden.
    int64 TabAfterClose(size_t index, int64 successor) const;
    // Whether the window is maximized (its frame fills the screen).
    bool IsMaximized() const;
    // Gives the focus to another browser window (windows.update({focused: false})).
    bool FocusAnotherWindow();
    // The strip's index of a tab (hidden tabs are not in it) to fTabs' index,
    // the tab with id left out (it is being moved).
    size_t TabIndexForStrip(size_t stripIndex, int64 id) const;
    // Remembers a closed tab, or a closed window's tabs, for
    // sessions.getRecentlyClosed (not of private windows).
    bool HasClosedTab();
    void ReopenProfileTab();
    void RecordClosedSession(const std::vector<PageRecord>& tabs, bool window, size_t index, uint64_t* batch = nullptr);
    // Reopen Closed Tab took url back.
    void ForgetClosedSessionTab(const std::string& url, uint32 container);
    // Tells extensions how the bookmarks changed since the last report
    // (bookmarks.onCreated and the rest), whoever changed them. Windows call
    // it when the bookmarks change; the first report only remembers them.
    void ReportBookmarkChanges();
public:
    // Sends extensions the bookmark changes not yet reported (any thread).
    static void ReportBookmarkChangesFor(const SharedProfile& shared, BWebKitContext& context);
private:
    void ToggleTabMute(int64 id);
    void ToggleSiteMute(int64 id);
    void ApplySiteMute(Tab&, bool changed = false);
    // Hands tab id to target (another window), which adopts its live view.
    // command: an extension's tabs.move, answered by the window that takes
    // the tab once it is there (at index; -1 after the last).
    void DetachTab(int64 id, const BMessenger& target, int32 index = -1, uint64 command = 0, const std::string& space = {});
    void AdoptTab(BMessage& message);
    void TabTaken(bool late);
    void TabDraggedOut(int64 id, BPoint where);
    // The page area shows the crash view of a tab whose process ended.
    void ShowCrashView(Tab& tab);
    void RemoveCrashView(Tab& tab);
    void ReloadCrashedTab(Tab& tab, LoadStart start = LoadStart::Person);
    // The page the tab shows, or the address it waits for (core/PageAddress.h).
    void ReloadPage(Tab& tab, LoadStart start, bool fromOrigin = false);
    // Sending a form again (#912, BrowserWindowFormResend.cpp). Call before
    // Back, Forward, Reload or a returning tab's load.
    void LoadStarts(Tab& tab, LoadStart start);
    void FormResendRequested(const BMessage& message);
    void AnswerFormQuestion(uint64 identifier, bool send);
    void DropFormQuestion(int64 tab);
    // "Send the Form Again…", or Reload, in a tab that returned without its page.
    bool SendUnsentForm(Tab& tab);
    // A crashed process's report (kCrashReportReady) for the tabs it showed,
    // and the user's answer to sending one (kCrashReportAnswer), then every
    // window's (kCrashReportAnswered).
    void CrashReportReady(const BMessage& message);
    void AnswerCrashReport(const BMessage& message);
    void CrashReportAnswered(const std::string& path);
    // The bar between the toolbar and the page: an unresponsive page, a
    // password to save, a blocked pop-up (NoticeBar.h).
    void RefreshNoticeBar();
    void ResponsivenessChanged(const BMessage& message);
    void ProcessExitReason(Tab& tab, const std::string& reason);
    void PrintPage(uint64 frameIdentifier = 0, uint64 expectedGeneration = 0);
    void SaveAsPDF();
    void SaveAsPDFChosen(const BMessage& message);
    bool PDFPaperResult(const BMessage& message);
    void PrintPagesReceived(BMessage& message);
    // Save Page As… (#152): a web archive (MHTML), the page's source or its text.
    void SavePageAs();
    void SavePageFormatChosen(uint32 format);
    void SavePageChosen(const BMessage& message);
    void PageContentsReceived(const BMessage& message);
    // Of the selected tab, by hand.
    // What the engine tells of a page (B_WEBKIT_PAGE_NOTICE), or its stand-in.
    void PageNotice(const BMessage& message);
    void PopupBlocked(Tab& tab, const std::string& url);
    void OpenBlockedPopup(Tab& tab, const std::string& url);
    void DrmMissing(Tab& tab, const std::string& keySystem);
    void StartPictureInPicture(const std::string& token);
    void StartPictureInPicture(Tab& tab, const std::string& token, bool byItself = false);
    // The browser closes the window, not the person.
    void EndPictureInPicture();
    bool fPictureInPictureEnding = false;
    void PictureInPictureCommand(const BMessage& message);
    void SpellingCommand(const BMessage& message);
    void PasswordBarAnswer(const BMessage& message);
    void SchemeOpenRequested(const BMessage& message, Tab& tab);
    // The error page of a page that could not be loaded (#89,
    // BrowserWindowLoadErrors.cpp): shown, updated or taken away after each
    // state notification of the tab.
    void UpdateLoadErrorView(Tab& tab);
    // What to load for a typed address (#1016): a name without a scheme goes
    // over https first, as an http link does, unless the host is known to have
    // https. Then the http address comes in offer, else that is empty.
    std::string TypedAddressToLoad(const Address& address, std::string& offer) const;
    void ShowLoadErrorView(Tab& tab);
    // Why its page did not load, with the proxy of its session in mind (#923).
    LoadFailure FailureOf(const Tab& tab) const;
    void ContinueOverHttp(Tab& tab, const std::string& url);
    void OpenCaptivePortalTab();
    // The hosts Continue to http Site was chosen for in this window's
    // context this session (#343), and forgetting one.
    bool ContinuedOverHttp(const std::string& host) const;
    void ForgetContinuedOverHttp(const std::string& host);
    // focus: the page takes the focus again.
    void RemoveLoadErrorView(Tab& tab, bool focus = true);
    // Back from the error page: the page before it, which is still loaded;
    // false when there is none.
    bool LeaveLoadErrorView(Tab& tab);
    // Try Again (the button, Return, Reload): the address that failed.
    void RetryFailedLoad(Tab& tab);
    // Those that failed for the proxy script (kProxyScriptAgain).
    void RetryProxyScriptLoads();
    // Offline error pages load again once the network is back.
    void CheckNetworkForErrorPages();
    // A state notification whose load error is a media document taking the
    // load over: the page loaded (#95). Records the visit once.
    bool MediaTookOverLoad(Tab& tab, const BMessage& message, uint64 generation);
    std::unique_ptr<BMessageRunner> fNetworkCheck;
    bool fNetworkWasUp = false;
    // Fraudulent and malicious website warnings (#150,
    // BrowserWindowSafeBrowsing.cpp). The engine's B_WEBKIT_NAVIGATION_BLOCKED
    // and the warning's buttons; false for other messages.
    bool SafeBrowsingMessage(BMessage& message);
    // Browser profiles (#157, BrowserWindowProfiles.cpp): File › New Window
    // in Profile, and the profile's name in the title and its badge in the
    // toolbar (while there are several). kProfilesChanged; false for other
    // messages.
    bool ProfileMessage(BMessage& message);
    void AddProfileMenu(BMenu* file);
    void RefreshProfileMenu();
    void ShowProfile();
    BMenu* fProfileMenu = nullptr;
    class ProfileBadge* fProfileBadge = nullptr;
    // While Summit is under remote control (#488, McpService.h).
    BButton* fStopAgent = nullptr;
    void ShowRemoteControl();
    // Agent browsing (#648, BrowserWindowMcp.cpp): McpAgent's scripts in a
    // tab's isolated world, answered when the engine replies; the tabs an
    // MCP client drives or owns (a dot in the strip) and the client in
    // control of the selected tab (the robot tooltip, with Stop in the toolbar).
    bool McpIsolated(BMessage* request);
    bool McpIsolatedResult(const BMessage& result);
    void AgentTabsChanged();
    void CloseAgentTabs(const BMessage& message);
    std::map<uint64, std::unique_ptr<BMessage>> fMcpIsolated;
    uint64 fMcpIsolatedNext = 0;
    std::set<int64> fAgentTabs;
    std::string fAgentSession, fAgentClient;
    std::unique_ptr<class BMessageRunner> fAgentRunner;
    // " (Work)" after "— Summit" in the title; empty with one profile.
    std::string fProfileTitle;
    // Off-the-record visits (#345, BrowserWindowOffTheRecord.cpp): the
    // engine's B_WEBKIT_REQUEST_OFF_THE_RECORD, the application's answer with
    // the visit's session, the prompt's buttons, Reload Off the Record and
    // End Off-the-Record Visit; false for other messages.
    bool OffTheRecordMessage(BMessage& message);
    // Opens url in tab off the record (a new session, once the application
    // has made it), or with an existing visit (a tab it opened).
    void StartOffTheRecord(Tab& tab, const std::string& url);
    // The tab leaves its visit: url (or the tab's address) loads in the
    // window's own session (or the tab's container's).
    void EndOffTheRecord(Tab& tab, const std::string& url = std::string());
    // Gives tab a new page view in visit's session (null: the window's or
    // the container's) that loads url; the old page and its process go.
    bool MoveTabToSession(Tab& tab, std::shared_ptr<OffTheRecordVisit> visit, const std::string& url);
    // The prompt before a site that asks for it (reason "list" or "header").
    void ShowOffTheRecordPrompt(Tab& tab, const std::string& url, const std::string& reason);
    // The address field's indicator and its menu.
    void ShowOffTheRecordMenu(BPoint where);
    // The engine's context for a tab: its visit's, its container's or the window's.
    std::shared_ptr<BWebKitContext> TabContext(const Tab& tab) const;
    // After each state notification: with engines that do not check
    // navigations, a listed page is stopped as it starts; the warning goes
    // when another page shows.
    void UpdateSafetyWarning(Tab& tab);
    void ShowSafetyWarning(Tab& tab, const std::string& url, const std::string& reason);
    // Where a tab loads an address: the engine connects to it before it asks
    // about the navigation, so what has to be asked is asked here first
    // (core/BeforeContact.h). True: the tab shows the question instead.
    void LoadIn(Tab& tab, const std::string& url);
    bool AskBeforeContact(Tab& tab, const std::string& url);
    ContactQuestion QuestionFor(const Tab& tab, const std::string& url) const;
    void RemoveSafetyWarning(Tab& tab, bool focus = true);
    // The tab's warning in front when the tab is selected.
    void ShowSafetyWarningCard(Tab& tab);
    // Go Back: the page before, or the home page when there was none.
    void LeaveSafetyWarning(Tab& tab);
    // Responsive Design Mode (#155, BrowserWindowResponsive.cpp): its
    // messages (ResponsiveDesign.h); false for others.
    bool ResponsiveMessage(BMessage& message);
    // Enters or leaves it for a tab; the window's last choice of device is
    // where a tab starts.
    void SetResponsiveDesign(Tab& tab, bool active);
    // After a tab's state changed: its user agent (reloading the page when
    // that changed), its page's size and the bar.
    void ApplyResponsiveDesign(Tab& tab);
    // The bar, the menu item and the pages' background for the selected tab.
    void ShowResponsiveDesign();
    // The size a page view is laid out at (PageCards), when its tab is in the mode.
    std::optional<BSize> ResponsivePageSize(BView* view);
    ResponsiveBar* fResponsiveBar = nullptr;
    BMenuItem* fResponsiveItem = nullptr;
    ResponsiveState fResponsiveLast;
    std::optional<rgb_color> fPagesColor;
    // A notice for the whole window (a damaged profile was restored, #93),
    // shown in the notice bar until dismissed, and its buttons when it has
    // its own (labels and the messages they send the application).
    std::string fWindowNotice;
    // An extension whose blocking rules do not work yet (#1213).
    std::string fBlockingNotice;
    std::vector<std::pair<std::string, BMessage>> fWindowNoticeButtons;
    bool fSoftwareRenderingNoticeShown = false;
    // What this window last told the Deskbar capture indicator (#439).
    std::string fCaptureReport;
    bool fSoftwareRenderingNoticePending = false;
    // A pop-up window (BrowserWindowOptions::popup).
    bool fPopup = false;
    // An extension's pop-up window: no tab strip while it has one tab.
    bool fExtensionPopup = false;
    bool fSmall = false, fKeptAbove = false;
    int fLooksAgain = 0;
    ToolButton* fKeepAboveButton = nullptr;
    // The frame the zoom button (or windows.update({state: "maximized"}))
    // gave the window; invalid when it was zoomed back.
    BRect fMaximizedFrame;
    // The frame before that, which the session keeps (#916).
    BRect fNormalFrame;
    bool FillsScreen(const BRect& frame) const;
    // Extensions: Firefox's titlePreface, the values they keep with the
    // window (JSON as Tab::sessionValues), the state they were last told,
    // a tab to open unloaded (tabs.create({discarded})) with its title, and
    // the tabs.saveAsPDF() waiting for its file (its command, and whether
    // the file was chosen).
    std::string fTitlePreface, fWindowSessionValues, fReportedWindowState;
    // The back/forward list the next CreateTab restores (session, reopen).
    std::string fRestoringState;
    bool fOpenDiscarded = false;
    bool fWindowAttention = false;
    std::string fDiscardedTitle;
    // Hundreds of tabs come or go (ImportedTabs): the strip and the engine's
    // list of tabs are brought up to date once, at the end.
    bool fManyTabs = false;
    static constexpr size_t kMaxTabs = 512;
    // The import window that waits for its Undo here.
    BMessenger fImportUndone;
    int64 fImportUndoneID = 0;
    void TellImportDone(BMessenger window);
    uint64 fPDFCommand = 0, fPDFCommandRequest = 0;
    bool fPDFCommandChosen = false, fPDFCommandReplaces = false;
    // Its pageSettings: paper (points, 0: the default), margins, scale.
    float fPDFPaperWidth = 0, fPDFPaperHeight = 0, fPDFScale = 1;
    BRect fPDFMargins { 36, 36, 36, 36 };
    // When the window last got a mouse button press, and the buttons down:
    // the click that activates a window can ask a page to go full screen
    // before the window knows it is active (#95).
    bigtime_t fLastMouseDown = 0;
    int32 fMouseButtons = 0;
    class NoticeBar* fNoticeBar = nullptr;
    BMenuItem* fSpellingItem = nullptr;
    BMenuItem* fZoomTextOnlyItem = nullptr;
    BMenuItem* fCaretBrowsingItem = nullptr;
    BMenuItem* fReducedMotionItem = nullptr;
    BMenuItem* fIncreasedContrastItem = nullptr;
    BMenuItem* fOverrideColorsItem = nullptr;
public:
    // The profile's accessibility aids, as this window's tabs have them.
    struct AccessibilityAids {
        bool caretBrowsing = false, reduceMotion = false, increaseContrast = false;
        int minimumFontSize = 0;
        bool overrideColors = false;
        // Not an aid, but a page setting from Preferences too: HTTPS-First (#160).
        bool httpsFirst = true;
        // Preload pages and connect ahead (#416): the profile's choice, off
        // with Strict blocking and in private windows.
        bool preloadPages = true;
        // Websites may ask for USB, serial, HID and Bluetooth devices (#470): off
        // in private and Tor windows.
        bool deviceAccess = true;
        // The WebRTC IP handling policy (#339; Profile::WebRTCIPPolicyValue).
        int webrtcIPPolicy = 1;
        // The fonts and sizes extensions chose (fontSettings, #394;
        // ExtensionNamespaces::FontSettingsKey), empty when none did.
        std::string extensionFonts;
        // Shift+right-click shows Summit's menu (#638).
        bool shiftContextMenu = true;
        bool operator==(const AccessibilityAids&) const = default;
    };
private:
    AccessibilityAids fAids;
    // Save as PDF: the chosen file, waiting for the pages.
    std::unique_ptr<BFilePanel> fPDFPanel;
    struct PDFTarget {
        std::string path;
        int64 tab;
        uint64 generation;
        bool waitingForPaper;
    };
    std::map<uint64, PDFTarget> fPDFTargets;
    // Save Page As: the panel, the format its menu has chosen, and the files
    // waiting for the page's contents (by request), with their formats.
    std::unique_ptr<BFilePanel> fSavePagePanel;
    uint32 fSavePageFormat = 0;
    std::map<uint64, std::pair<std::string, uint32>> fSavePageTargets;
    uint64 fPrintRequest = 0;
    BMessenger fPictureInPicture;
    int64 fPictureInPictureTab = 0;
    uint64 fPictureInPictureSession = 0;
    // HTTP authentication (#87, BrowserWindowAuthentication.cpp): requests
    // that wait for a name and password, in the order they came, and the
    // sign-in sheet showing one of the selected tab's.
    struct AuthenticationRequest {
        uint64 identifier = 0;
        int64 tab = 0;
        // origin: the site's, where Remember saves (empty for a proxy).
        std::string origin, host, realm, scheme, user;
        int32 port = 0, failures = 0;
        bool secure = false, proxy = false, lookingUp = false, keyStoreRaised = false;
        // Another request tries the proxy's saved account.
        bool waiting = false;
        std::vector<std::pair<std::string, std::string>> accounts;
    };
    void AuthenticationRequested(const BMessage& message);
    void AuthenticationAccounts(const BMessage& message);
    // The key store took too long: asks without its accounts.
    void AuthenticationLate(const BMessage& message);
    void AuthenticationAnswered(const BMessage& message);
    void ProxyAuthentication(uint64 identifier);
    void ForgetProxyCancel(int64 tab);
    std::string SignInPage(int64 tab) const;
    void ShowAuthenticationPrompt();
    // The engine has six connections to a server, and a page that asks for a
    // sign-in keeps its own. With enough of them behind it, the page in front
    // never gets as far as asking: it shows the question of one of them.
    bool WaitsBehind(const AuthenticationRequest& request);
    // Those of a tab that is not in front any more: they come back with it.
    void PutAwaySheets();
    // A tab closes or moves to another window: its requests go on without
    // a name and password, and its passkey requests are declined.
    void DropTabAuthentications(int64 tab);
    std::vector<AuthenticationRequest> fAuthentications;
    BMessenger fAuthenticationPrompt;
    // The open question whether a form is sent again (#912); 0: none.
    struct FormQuestion {
        uint64 identifier = 0;
        int64 tab = 0;
        BMessenger alert;
    } fFormQuestion;
    uint64 fAuthenticationShown = 0;
    // The sheet shows another tab's question (WaitsBehind); a look is due.
    bool fAuthenticationBorrowed = false, fAuthenticationLook = false;
    // The name last signed in with, by protection space (AuthenticationSpace).
    std::map<std::string, std::string> fAuthenticationUsers;
    // Typed with "Remember this password", not refused so far.
    struct SignInToSave {
        std::string space, origin, user, password;
        int64 tab = 0;
        int32 looks = 0;
    };
    std::vector<SignInToSave> fSignInsToSave;
    void SaveWorkingSignIns();
    // Passkeys (#111, BrowserWindowAuthentication.cpp): requests of Summit's
    // own authenticator (B_WEBKIT_PASSKEY_REQUESTED) that wait for the user,
    // in the order they came, and the sheet showing one of the selected tab's.
    struct PasskeyRequest {
        uint64 identifier = 0;
        int64 tab = 0;
        BMessage request;
    };
    void PasskeyRequested(const BMessage& message);
    void PasskeyAnswered(const BMessage& message);
    void SecurityKeyChanged(const BMessage& message);
    void ShowPasskeyPrompt();
    std::vector<PasskeyRequest> fPasskeyRequests;
    BMessenger fPasskeyPrompt;
    uint64 fPasskeyShown = 0;
    // Passkey autofill (conditional mediation): a tab's get() that waits for
    // the user to choose one of the site's passkeys in the native menu under
    // its sign-in field (kPasskeyFieldScript).
    struct ConditionalPasskeys {
        uint64 identifier = 0;
        int64 tab = 0;
        // The relying party ID, and the origin of the frame that asks.
        std::string site, origin;
        std::vector<std::pair<std::string, std::string>> accounts;
    };
    std::vector<ConditionalPasskeys> fConditionalPasskeys;
    // A frame of the page (origin) reported its passkey field (view
    // coordinates of the page, and the page's width in its own pixels, to
    // scale them).
    void PasskeyFieldEntered(Tab& tab, BRect field, double pageWidth, const std::string& origin);
    // Conditional create (#111): a page may make a passkey without asking
    // right after the user signed in to it with a password saved in Summit
    // (submitted unchanged, or saved from the password bar), within
    // kPasswordSignInWindow; each sign-in allows one passkey.
    struct PasswordSignIn {
        std::string origin, username;
        bigtime_t when = 0;
    };
    void NotePasswordSignIn(const std::string& origin, const std::string& username);
    bool TakePasswordSignIn(const std::string& rpID, const std::string& origin, const std::string& username);
    void ConditionalCreateRequested(Tab& tab, uint64 identifier, const BMessage& message);
    std::vector<PasswordSignIn> fPasswordSignIns;
    void ConditionalPasskeyChosen(const BMessage& message);
    // A passkey chosen in the autofill, while the fingerprint reader checks
    // that it is the user (request: the fingerprint_server's).
    struct AutofillFingerprint {
        int32 request = -1;
        uint64 identifier = 0;
        int32 account = -1;
    };
    AutofillFingerprint fAutofillFingerprint;
    void AutofillFingerprintEvent(const BMessage& message);
    void CancelAutofillFingerprint(uint64 identifier);
    // The list under the field (PasskeyAutofill), when one shows.
    void ClosePasskeyAutofill();
    BMessenger fPasskeyAutofill;
    // A site's signal changed its passkeys (B_WEBKIT_PASSKEYS_CHANGED).
    void PasskeysChanged(const BMessage& message);
    // AutoFill (#149, BrowserWindowAutoFill.cpp): the page script's messages
    // (kAutoFillScript), the native list of saved addresses or cards, or of
    // the field's form history, under the field, filtered as the user types,
    // and the offer to save what a form sent.
    void AutoFillScriptMessage(Tab& tab, const BMessage& message);
    // A sign-in field of the tab's page: its saved accounts in AutoFill's list.
    void PasswordFieldEntered(Tab& tab, const BMessage& message);
    void ShowAutoFillList(const BMessage& entries);
    // Shows the entries that start with what the field holds (or hides the
    // list when none does), opening the list or updating the one showing.
    void RefreshAutoFillList();
    void AutoFillChosen(int32 index);
    void AutoFillAllowed(const BMessage& message);
    bool CaptureNotice(const Tab& tab);
    void CaptureControl(const BMessage& message);
    void CaptureIconMenu(const BMessage& message);
    void ReportCaptureTabs();
    void AutoFillSecretRead(const BMessage& message);
    // Up, Down, Return and Escape while the list shows, and Shift+Delete on
    // a remembered value (DispatchMessage).
    bool AutoFillKey(const BMessage& message);
    // Answers the page (an empty reply when nothing was chosen) and closes
    // the list.
    void CloseAutoFill();
    void AutoFillCardChecked(const BMessage& message);
    bool AutoFillNotice(const Tab& tab);
    void AutoFillBarAnswer(const BMessage& message);
    struct AutoFillOffer {
        uint64 serial = 0, token = 0;
        int64 tab = 0;
        // Every entry the field may take: its row (label and detail), the
        // values it fills in (JSON), and what typing filters it by (the
        // focused field's value in it).
        std::vector<autofill::Entry> entries;
        // The entries the list shows, as typing filters them (indexes into
        // entries), and the highlighted row.
        std::vector<size_t> shown;
        int32 selected = -1;
        BMessenger list;
        // The field in the page's CSS pixels and the page's width, to place
        // the list; what it holds; "address", "card" or "history".
        BRect field;
        double width = 0;
        std::string text, kind;
        // The field's name when the entries are its form history (the list
        // then has no AutoFill Settings row).
        std::string history;
        // Typing in a card number field: spaces and dashes do not count.
        bool cardNumber = false;
        // The keys of the form's fields (only those values go to the page),
        // and the host of the frame that receives the chosen entry.
        std::vector<std::string> keys;
        std::string site, origin;
        // Waiting for the user to confirm a card or unlock a password (#421).
        bool confirming = false;
    };
    std::optional<AutoFillOffer> fAutoFill;
    uint64 fAutoFillSerial = 0;
    // A web app's window (#75): no tabs, toolbar or bookmarks bar.
    std::string fWebApp;
    std::string fWebAppScope, fWebAppName;
    void InstallWebAppResult(const BMessage& message);
    void WebAppInstalled(const BMessage& message);
public:
    const std::string& WebAppID() const { return fWebApp; }
private:
#endif
    // Built-in pages (summit:home, summit:history, summit:bookmarks) are
    // files; this gives the address to load for any address.
    std::string LoadableURL(const std::string& url);
    std::filesystem::path InternalPagePath(const std::string& url, int64 bookmarkQuery = 0, unsigned section = 0) const;
    int64 BookmarkQueryForURL(const BString& url, unsigned* section = nullptr) const;
    void UpdateBookmarkQueryLocation(Tab&, const BString& url);
    bool WriteInternalPage(const std::string& url, int64 bookmarkQuery = 0, unsigned section = 0);
    // Where the page loads from (#438): summit-page:///NAME, served from
    // fInternalPageHTML (InternalPageResource), so neither the pages nor
    // their action token are written to disk. file:// on the old engine.
    std::string InternalPageLocation(const std::string& url, int64 bookmarkQuery = 0, unsigned section = 0) const;
#if SUMMIT_MODERN_WEBKIT
    void InternalPageResource(const BMessage&);
    std::map<std::string, std::string> fInternalPageHTML;
#endif
    void ShowBookmarkQuery(int64 id, unsigned section = 0);
    void ShowInternalPage(const std::string& url);
    void RefreshInternalPage(Tab& tab, bool force = false, bool navigate = false);
    // Privacy statistics (#342, BrowserWindowPrivacy.cpp): the start page
    // with its card, written into the profile's Pages folder (fStartURL when
    // it cannot be); the Privacy Report's text; their summit-privacy: links
    // (true when url was one); and their counts brought up to date before a
    // reload.
    std::filesystem::path GeneratedStartPagePath() const;
    std::string StartPageURL();
    std::string PrivacyReportPageHTML();
    std::string PrivacyTestURL();
    bool PrivacyPageRequest(Tab& tab, const std::string& source, const std::string& url);
#if SUMMIT_MODERN_WEBKIT
    // Tor windows (#330, BrowserWindowTor.cpp): the page of new tabs
    // (summit:tor), which waits for tor and then goes on to next; the
    // application's tor state; File › New Tor Connection for This Site.
    std::string TorPageURL(const std::string& next = {});
    bool TorReady() const;
    void TorStateChanged(const BMessage& message);
    void NewTorCircuit(const BMessage& message);
    bool TorPageRequest(Tab& tab, const std::string& source, const std::string& url);
    std::string TorSearchURL(const std::string& text) const;
    std::function<bool(std::string_view)> BookmarkKeywordOwns() const;
    void OnionLocationReceived(const BMessage& message);
    void OpenOnionLocation();
    // A new Tor window's page area is rounded down to Tor Browser's sizes
    // (multiples of 200 x 100), so that it says little about the screen.
    void RoundTorWindowSize();
    bool fTorSized = false;
    // Rounds the page area again once a resize of a Tor window settles (#462).
    std::unique_ptr<BMessageRunner> fTorResizeTimer;
    nlohmann::json fTorState;
#endif
    void PrepareGeneratedPageReload(const Tab& tab);
    void PagesChanged();
    void BookmarksChanged();
    void RefreshBookmarks();
    void RebuildDynamicMenus();
    // What the dynamic menus were last built from (#217): Haiku asks for the
    // menus (MenusBeginning) before every Command-key shortcut too.
    std::string DynamicMenusKey();
    std::string fDynamicMenusKey;
    uint64 fBackForwardReplies = 0;
#if SUMMIT_MODERN_WEBKIT
    // File › New Container Tab, filled when the menus open.
    BMenu* fContainerMenu = nullptr;
#endif
    void ShowBookmarkMenu();
    // Editing bookmarks (BookmarkEditor) and the summit:bookmarks page's
    // requests (summit-bookmarks: links; true when url was one).
    void OpenBookmarkEditor(int64 id);
    void OpenNewBookmarkEditor(int64 folder, bool newFolder);
    void BookmarkEdited(const BMessage& message);
    void DeleteBookmark(int64 id, bool confirm);
    bool BookmarkPageRequest(Tab& tab, const std::string& source, const std::string& url);
    void ExportBookmarks();
    void ExportBookmarksTo(const BMessage& message);
    std::unique_ptr<BFilePanel> fExportPanel, fSpacesPanel;
    void IconLoaded(const BMessage& message);
#if SUMMIT_MODERN_WEBKIT
    void FullScreenRequested(const BMessage&);
    // byExtension: windows.update({state: "fullscreen"}), also while the
    // window is not active.
    bool SetPageFullScreen(int64 tab, bool enter, bool byExtension = false);
    void ExitPageFullScreen();
    int64 fFullScreenTab = 0;
    BRect fBeforeFullScreen;
    window_look fBeforeFullScreenLook = B_TITLED_WINDOW_LOOK;
    uint32 fBeforeFullScreenFlags = 0;
    std::vector<BView*> fFullScreenHidden;
    BStringView* fFullScreenNotice = nullptr;
    std::unique_ptr<BMessageRunner> fFullScreenNoticeTimer;
    // The full-screen notice names the page's site (#439); it shows again on
    // the first key press in full screen and when the page locks the pointer.
    void ShowFullScreenNotice(const std::string& text);
    bool fFullScreenKeySeen = false;
    int32 fFullScreenNoticeSerial = 0;
    // Keeps the screen blanker away while the current tab asks (#88).
    void UpdateKeepScreenAwake();
    void KeepScreenAwake();
    std::unique_ptr<BMessageRunner> fKeepAwakeTimer;
#endif
    void SetBookmarksBarVisible(bool visible);
    std::string HomeAddress() const;
    // An extension's chrome_url_overrides.newtab page, else the home page.
    std::string NewTabAddress() const;
    std::string DisplayURL(const std::string& url) const;
    void SaveSession();
    void ShowError(const std::string& error);
    std::string StoredURL(const BString& url) const;
    std::shared_ptr<SharedProfile> fShared;
    std::unique_ptr<ProtocolHandlers> fProtocolHandlers;
    uint64 fKey = 0;
    bool fPrivate = false;
    bool fTor = false;
    bool fLocked = false;
    bool fAutomated = false;
    ZoomButton* fZoomButton = nullptr;
    std::string fStartURL;
    bool fBookmarksBarVisible = true;
    std::string fInterfaceStyle;
    bool fVerticalTabs = false;
    bool fVerticalTabsCollapsed = false;
    int fVerticalTabsWidth = 0;
    bool fSidebarRight = false;
    // The tabs are the sidebar (vertical tabs in a browser window): it has
    // the bookmarks bar's bookmarks and extension buttons, the bar goes.
    bool fTabSidebar = false;
    void UpdateTabSidebar();
    // The address field (#1036): in the toolbar, or, where the profile says
    // so, over the tabs of an expanded sidebar with the toolbar itself, and
    // nothing above the page but the menu bar. PlaceAddress moves them when
    // that changed (false: to the toolbar's own place); Focus Mode, which has
    // no sidebar, and the mobile view have them in the window's.
    bool fAddressInSidebar = false;
    BGroupView* fAddressRow = nullptr;
    BGroupView* fAddressExtras = nullptr;
    BGroupView* fExtensionRow = nullptr;
    BButton* fHomeButton = nullptr;
    struct ToolbarPart { BView* view; float weight; };
    std::vector<ToolbarPart> fToolbarOrder;
    bool AddressInSidebar() const;
    void PlaceAddress(bool allowed = true);
    void UpdateBookmarksRow();
    BGroupLayout* fLayout = nullptr;
    void SetMobileView(bool mobile);
    bool fMobile = false;
    BRect fDesktopFrame;
    BMessenger fMobileSheet;
    // The touch layout of air/OS Mobile (BrowserWindowMobile.cpp): metal bars
    // above and below the page, the tab switcher, the bookmarks, reading list
    // and history lists, and the bookmark editor.
    struct MobileChrome {
        BMobileKit::MetalBar* top = nullptr;
        BMobileKit::MetalBar* bottom = nullptr;
        BMobileKit::MetalButton *back = nullptr, *forward = nullptr, *action = nullptr, *bookmarks = nullptr,
            *tabs = nullptr, *reload = nullptr, *cancel = nullptr, *newTab = nullptr;
        // A tablet's row of tabs under the bar.
        BMobileKit::TabBar* tabBar = nullptr;
        BCardView* panels = nullptr;
        // The tab switcher.
        BView* tabsPanel = nullptr;
        BMobileKit::SegmentedControl* tabMode = nullptr;
        BMobileKit::CardGrid* grid = nullptr;
        uint64_t pictureOrder = 0, iconChanges = 0;
        // Metadata only. The kit owns its copies of the visible pictures.
        struct Card {
            int64 id;
            std::string title, url;
            uint64_t picture;
            bool error;
            // A pinned tab, and whether it has a page to close (#1030).
            bool pinned, open;
            bool operator==(const Card&) const = default;
        };
        std::vector<Card> cards;
        BMobileKit::MetalButton *closeAll = nullptr, *add = nullptr, *tabsDone = nullptr;
        // Bookmarks, Reading List and History.
        BView* listPanel = nullptr;
        BMobileKit::MetalButton *listBack = nullptr, *listDone = nullptr, *edit = nullptr, *newFolder = nullptr;
        BMobileKit::TitleView* listTitle = nullptr;
        BMobileKit::TableView* table = nullptr;
        BMobileKit::SegmentedControl* section = nullptr;
        // Adding or editing a bookmark or folder.
        BView* editPanel = nullptr;
        BMobileKit::MetalButton *editCancel = nullptr, *editSave = nullptr;
        BMobileKit::TitleView* editTitle = nullptr;
        BTextControl *editName = nullptr, *editURL = nullptr;
        BView* editURLLabel = nullptr;
        BMobileKit::TableView* editFolders = nullptr;
        // Settings: the common preferences as a touch table.
        BView* settingsPanel = nullptr;
        BGroupView* syncPanel = nullptr;
        BView* syncBody = nullptr;
        BMobileKit::MetalButton *settingsBack = nullptr, *settingsDone = nullptr;
        BMobileKit::TitleView* settingsTitle = nullptr;
        BMobileKit::TableView* settings = nullptr;
        // 0 the settings, 1 the search engines, 2 autoplay.
        int32 settingsPage = 0;
        // 0 the page, 1 the tab switcher, 2 the lists, 3 the editor, 4 settings.
        int32 panel = 0;
        // The panel the editor returns to.
        int32 editReturn = 0;
        // 0 bookmarks, 1 reading list, 2 history.
        int32 listSection = 0;
        // The bookmark folders opened, innermost last.
        std::vector<int64> folders;
        int32 editMode = 0;
        int64 editID = 0, editFolder = 0;
        bool compact = true, editingAddress = false;
        // The tab switcher of a normal window shows the Private section (no
        // private window is open yet).
        bool privateShown = false;
    } fMobileUI;
    // The most recently opened other browser window that is (or is not) private.
    BMessenger OtherWindow(bool privateBrowsing) const;
    void SetAddressMobile(bool mobile);
    void BuildMobileChrome();
    void LayoutMobileChrome(bool forceCompact = false);
    void RefreshMobileChrome();
    void RefreshMobileEditing();
    void RefreshMobileTabs();
    std::vector<int64> ClosableTabs() const;
    void RefreshMobileList();
    void RefreshMobileSettings();
    void AskMobileClearHistory();
    void ShowMobilePanel(int32 panel);
    void ShowMobileActions();
    void OpenMobileEditor(int32 mode, int64 id, int32 returnTo);
    void SaveMobileEditor();
    void CaptureTabPicture(Tab& tab);
    void MobileToast(const char* text);
    bool FocusMobileGrid();
    bool MobileMessage(BMessage& message);
    // The user agent a tab's pages get, unless Responsive Design Mode gives it another.
    const char* NormalUserAgent(const Tab& tab) const;
    BMenuBar* fDesktopMenu = nullptr;
    BView* fStatusLine = nullptr;
    int32 fAddressIndex = 0;
#if SUMMIT_MODERN_WEBKIT
    BMessage fExtensionColors;
    void ApplyExtensionColors();
    void ThemeAddressRow();
    bool fAddressRowThemed = false;
    uint32 fAddressRowTheme = 0;
#endif
    BGroupView* fToolbar = nullptr;
    BStatusBar* fStatusProgress = nullptr;
    // Set when the window starts closing; its open pop-up menus then close.
    std::shared_ptr<std::atomic<bool>> fMenusCancelled = std::make_shared<std::atomic<bool>>(false);
    BMenu* fWindowMenu = nullptr;
    int32 fWindowMenuFixed = 0;
    std::vector<Tab> fTabs;
    // Reopen Closed Tab's list, with each tab's container and when it
    // closed (a temporary container's are kept a short while, #634).
    struct ClosedTab {
        PageRecord page;
        uint32 container = 0;
        bigtime_t closed = 0;
        // The tab it was (Undo Tab Change, #724).
        int64 id = 0;
        size_t index = 0;
    };
    std::vector<ClosedTab> fClosedTabs;
    std::vector<ClosedTab>::reverse_iterator LastClosedTab();
    // The tabs an extension closes with one call are one close.
    std::map<int64, std::shared_ptr<uint64_t>> fCommandCloses;
    // Temporary containers (#634): a closed tab of one stays in Reopen
    // Closed Tab this long; then it goes, and with it the container when no
    // tab holds it.
    static constexpr uint32 kExpireClosedTemporaryTabs = 'xctt';
    static constexpr bigtime_t kClosedTemporaryTabLifetime = 2 * 60 * 1000000LL;
    std::unique_ptr<BMessageRunner> fClosedTemporaryTimer;
#if SUMMIT_MODERN_WEBKIT
    std::string PreviewTarget(const Tab&, std::string_view link) const;
    void ShowLinkPreview(Tab&&, int64 source);
    void FinishLinkPreview(int64 page, bool keep, bool select = true);
    void PageLeft(Tab&);
    void ReleasePage(Tab&);
    summit::LinkPreview fPreview;
    std::optional<Tab> fPreviewPage;
    BGroupView* fPreviewBar = nullptr;
    BStringView* fPreviewSite = nullptr;
    BButton* fKeepPreview = nullptr;
    BButton* fSplitPreview = nullptr;
    BButton* fDismissPreview = nullptr;
    std::vector<TabGroup> fTabGroups;
    // The groups before the last bulk close, for its notice's Undo.
    std::vector<TabGroup> fUndoGroups;
    // The group whose tabs DetachTab is moving to another window with them,
    // the groups inside it, and the group each of the tabs was in.
    struct MovingTabGroup {
        std::vector<TabGroup> groups;
        std::map<int64, int64> tabs;
    };
    std::optional<MovingTabGroup> fMovingTabGroup;
    // Tabs given to other windows that do not have them yet, and what
    // extensions are told once they do (SyncBrowserWindow).
    uint32 fTabsLeaving = 0;
    std::vector<int64> fMovedWhileLeaving;
    // Restored extension pages still to be made (the index CreateTab asked
    // for) and the group each one is in.
    std::vector<std::pair<int32, int64>> fRestoredTabGroups;
    // The tabs of pins that are made next, or later at that place (#1030).
    std::vector<std::pair<int32, std::string>> fRestoredPins;
#endif
#if SUMMIT_MODERN_WEBKIT
    // browsingData removals waiting for the context, by request identifier.
    struct BrowsingDataRequest {
        uint64 command = 0;
        uint32 types = 0;
        std::vector<std::string> hosts, excludeHosts;
    };
    std::map<uint64, BrowsingDataRequest> fBrowsingDataRequests;
    uint64 fNextBrowsingDataRequest = 0;
    // The stores (the window's and its containers') each request went to.
    summit::StoreRequests fStoreRequests;
#endif
    int64 fNextID = 1;
    int64 fSelected = 0;
    // A preview has focus and receives page events, but the underlying
    // list, session and extension registry keep the source selected.
    int64 SelectedTabID() const
    {
#if SUMMIT_MODERN_WEBKIT
        if (fPreviewPage) return fPreview.source;
#endif
        return fSelected;
    }
    BView* fTabRow;
    BView* fBookmarksRow;
    TabStripView* fTabStrip = nullptr;
    BookmarksBar* fBookmarksBar;
    BCardLayout* fCards;
    BView* fPages;
    BMenu* fHistoryMenu;
    // History › Back and Forward: the tab's history (#151).
    BMenu* fBackMenu = nullptr;
    BMenu* fForwardMenu = nullptr;
    BMenu* fBookmarksMenu;
    int32 fHistoryMenuFixed = 0, fBookmarksMenuFixed = 0;
    BMenuItem* fBookmarksBarItem;
    BMenuItem* fRemoveBookmarkItem;
    BMenuItem* fEditBookmarkItem = nullptr;
    ToolButton* fBookmarkButton;
#if SUMMIT_MODERN_WEBKIT
    ToolButton* fCertificateButton = nullptr;
    BMessenger fCertificateWindow;
    int64 fCertificateTab = 0;
    uint64 fCertificateGeneration = 0;
    bool fCertificateVerified = false;
    bool fCertificateMixedContent = false;
#endif
    std::unique_ptr<FaviconCache> fFavicons;
    // Bumped whenever history, bookmarks or icons change, so open built-in
    // pages can be brought up to date when they are shown again.
    uint64 fPagesRevision = 1;
    BStringView* fStatus;
    BTextControl* fAddress;
    BTextControl* fFindText;
    BGroupView* fFindBar;
    ToolButton* fBack;
    ToolButton* fForward;
    ToolButton* fReload;
    ProgressLine* fProgress;
    std::unique_ptr<BFilePanel> fOpenPanel;
    // One shot: the session is saved about 2 s after the window's messages.
    std::unique_ptr<BMessageRunner> fSaveTimer;
    void ScheduleSessionSave(uint32 what);
    void UpdatePulse();
#if SUMMIT_MODERN_WEBKIT
    // Reading List (#156, BrowserWindowReadingList.cpp).
    void ReadingListCommand(const BMessage& message);
    // A summit-reading-list: link of the Reading List page (true when url was one).
    bool ReadingListPageRequest(Tab& tab, const std::string& source, const std::string& url);
    void AddToReadingList(const std::string& url, const std::string& title, Tab* archiveFrom);
    void OpenReadingListItem(const std::string& id, bool offline);
    // Whether tab is going from the Reading List page to an item's page.
    bool ReadingListPageLeaving(const Tab& tab) const;
    // Asks tab's page for its web archive, to keep as item id's offline copy.
    void ArchiveForReadingList(Tab& tab, const std::string& id);
    // B_WEBKIT_PAGE_CONTENTS for an offline copy; false when it was another's.
    bool ReadingListArchiveReceived(const BMessage& message);
    void RefreshReadingListMenu();
    // After each state report: saves the copy of an item opened without one,
    // and shows or hides the offline copy's notice.
    void ReadingListTabUpdated(Tab& tab);
    // A failed load of an item's page shows its offline copy instead of the
    // error page; true when it did.
    bool ShowReadingListCopy(Tab& tab);
    // The notice above an offline copy (RefreshNoticeBar); true when shown.
    bool ReadingListNotice(Tab& tab);
    // The item whose offline copy url is, or empty.
    std::string ReadingListCopyItem(const std::string& url) const;
    std::filesystem::path ReadingListDirectory() const;
    // The summit:reading-list page (WriteInternalPage).
    std::string ReadingListPageHTML();
    static const std::string& ReadingListSecret();
    // Feeds (#335, BrowserWindowFeeds.cpp): the address field's feed button,
    // the preview of a feed (summit:feed?url=) and the summit:feeds page.
    void ProbeFeeds(Tab& tab);
    bool FeedProbeResult(const BMessage& message);
    void RefreshFeedButton();
    void SetFeedButton(bool visible, const std::string& tip);
    BRect FeedButtonFrame();
    void FeedsCommand(const BMessage& message);
    void OpenFeedPreview(Tab& tab, const std::string& feedURL);
    // The file a preview is shown from (fetching it when it is not known),
    // and the preview address of such a file.
    std::string FeedPreviewFile(const std::string& feedURL);
    std::string FeedPreviewForFile(const std::string& fileURL) const;
    // Whether the page changed.
    bool WriteFeedPreview(const std::string& feedURL);
    bool FeedsPageRequest(Tab& tab, const std::string& source, const std::string& url);
    std::string FeedsPageHTML();
    // Recently Cleaned as a page (#1355).
    bool ArchivePageRequest(Tab& tab, const std::string& source, const std::string& url);
    std::string ArchivePageHTML();
    void RefreshArchivePage();
    // These of its tabs, by ArchiveID, each in its space again.
    void ReopenCleanedTabs(const std::vector<std::string>& ids);
    void ReloadFeedPages(bool posts);
    FeedService& Feeds() const;
    struct FeedLink {
        std::string url, title;
    };
    // The feeds each tab's page lists, by tab; the generation probed.
    std::map<int64, std::pair<uint64, std::vector<FeedLink>>> fFeedLinks;
    // Feed documents shown as they are (Show the feed file), by tab.
    std::map<int64, std::set<std::string>> fFeedRawShown;
    // XML pages being fetched to see whether they are feeds, with their tab.
    std::map<std::string, int64> fFeedDocuments;
    // The previews this window shows, by feed address.
    std::map<std::string, FeedPreview> fFeedPreviews;
    FeedsPageView fFeedsView;
    // Where the feed pages sent a tab, until it is there: what is shown
    // meanwhile is not reloaded over it.
    std::map<int64, std::string> fFeedNavigations;
    // Posts came after the Feeds page was written: the page offers them
    // (once per load generation).
    bool fFeedsNew = false;
    uint64 fFeedsNewShown = 0;
    std::unique_ptr<BFilePanel> fFeedsImportPanel, fFeedsExportPanel;
    // Tab tiling (#336, BrowserWindowTiling.cpp): tabs shown side by side,
    // stacked or in a grid. The tiling of the selected tab is on screen; the
    // selected tab is its focused tile, which the toolbar follows.
    std::vector<TabTiling> fTilings;
    int64 fNextTilingID = 1;
    TabTiling* TilingOf(int64 tab);
    const TabTiling* TilingOf(int64 tab) const;
    // The tiling on screen: the selected tab's, unless a page is full
    // screen or the window shows the mobile view.
    const TabTiling* ShownTiling() const;
    // Whether the tab's page is on screen: selected, or a tile beside it.
    bool TabOnScreen(int64 tab) const;
    // The card a tab shows: the one ShowCard last showed, or its page.
    BView* TabCard(const Tab& tab);
    // The page area's part for tiles, and each tile's card and frame.
    BRect TileArea() const;
    std::vector<std::pair<BView*, BRect>> TileCardFrames(BRect area);
    // The page area's hooks (TilePages).
    std::vector<TileSplitter> TileSplittersOnScreen();
    void MoveTileSplitterOnScreen(const TileSplitter& splitter, float position, bool done);
    void EqualizeTilesOnScreen(const TileSplitter& splitter);
    std::optional<BRect> FocusedTileFrame();
    // Shows the cards of the tiling on screen (or the selected tab's alone)
    // and lays them out again.
    void ApplyTiling();
    // Puts tab beside anchor (on side), in anchor's tiling or a new one; it
    // leaves a tiling it was in. An empty string when it did, else why not.
    std::string TileTab(int64 tab, int64 anchor, TileSide side, bool focus = true);
    // A tab dropped onto another in the tab strip (Split View): into the
    // anchor's tiling (core JoinTiles), or onto a tile of its own tiling,
    // which it changes places with. Focuses the tab.
    std::string JoinTab(int64 tab, int64 anchor);
    // Makes shaped (a copy of anchor's tiling, or a new one, with tab in it)
    // the anchor's tiling; tab leaves the one it was in unless together.
    void CommitTiling(int64 tab, int64 anchor, TabTiling shaped, bool together);
    // A tiling's tabs are next to each other in the strip, in its order, so
    // that the strip shows them as one entry (those in another group than
    // its first, or pinned when it is not, stay where they are). True when
    // tabs moved.
    bool KeepTilesTogether();
    // After MoveTabTo: a tile moved away from the rest of its tiling leaves
    // it; another tab moved into a tiling's entry goes after it. True when
    // that changed anything.
    bool TabMovedInStrip(int64 id);
    // Takes tab out of its tiling (a tiling of one ends). The tile that
    // should be focused instead when tab was, or 0.
    int64 UntileTab(int64 tab, bool refresh = true);
    std::string TileGroup(int64 group);
    void SetTilingArrangement(int64 tab, TileArrangement arrangement);
    void SetTilingFollower(int64 tab, bool follower);
    // Drops tilings of tabs that are gone.
    void PruneTilings();
    // Focuses the next (1) or previous (-1) tile.
    void FocusTile(int direction);
    // A click in a tile that is not focused focuses it (DispatchMessage).
    void FocusTileUnder(BHandler* handler);
    // A tab dragged from the strip over the page area (where: screen; end:
    // the drag is over), and dropped there: true when it was tiled.
    void TabDragHover(int64 tab, BPoint where, bool end);
    bool TabDroppedOnPage(int64 tab, BPoint where);
    // Which tile, and which side of it, a tab dropped at where (in fPages
    // coordinates) goes beside; false when not on the page area.
    bool TileDropTarget(int64 tab, BPoint where, int64& anchor, TileSide& side, BRect& target);
    void TilingCommand(BMessage* message);
    void AddTilingItems(BMenu* menu, int64 tab);
    void RefreshTilingMenu();
    // Opens url in a new tab tiled beside tab (Open Link in Tiled Tab).
    void OpenLinkInTiledTab(const std::string& url, int64 tab, bool follower);
    // Follower mode: the anchor's page script reports a link it held back.
    void FollowerLink(Tab& tab, const std::string& url);
    void UpdateFollowerScript(Tab& tab);
    // Session form.
    std::vector<WindowSession::Tiling> SessionTilings() const;
    void RestoreTilings(const std::vector<WindowSession::Tiling>& tilings, const std::vector<int64>& ids);
    BWindow* fTileDropWindow = nullptr;
    BMenu* fTilingMenu = nullptr;
    // BrowserWindowLoadErrors.cpp: whether the computer is on a network.
    static bool NetworkAvailable();
    BMenu* fReadingListMenu = nullptr;
    int32 fReadingListMenuFixed = 0;
    // Archive requests waiting for the page's contents: item ids.
    std::map<uint64, std::string> fReadingListArchives;
    // Items opened from the list (or added while loading), by tab, with the
    // first load generation that is their page: a copy is saved once it has
    // loaded when the item has none, and shown when it fails.
    std::map<int64, std::pair<std::string, uint64>> fReadingListOpened;
    // Tabs showing an offline copy, with its item.
    std::map<int64, std::string> fReadingListCopyTabs;
#endif
#if !SUMMIT_MODERN_WEBKIT
    std::vector<BWebDownload*> fDownloads;
#endif
};
}
