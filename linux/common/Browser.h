// Summit for Linux: the browser both desktop interfaces share (GNOME's GTK 4
// shell in linux/gnome, KDE's Qt 6 shell in linux/kde).
//
// It owns the profile (src/core, the same profile.json as air/OS and
// Android), the engine's sessions (normal and private), the windows and their
// tabs, and everything a tab's page asks of the browser. The interfaces draw
// windows and answer the page's questions (dialogs, menus, prompts) through
// WindowDelegate; they show a tab's WebKitWebView in their toolkit's widget for
// it (summit_web_view_widget_new for GTK, WebViewWidget for Qt).
//
// Both toolkits run GLib's main loop (Qt's event dispatcher on Linux is
// GLib's), so the engine's callbacks arrive on the interface's thread.
#pragma once
#include "core/HistorySwipe.h"

#include "core/SharedTabs.h"

#include "core/BeforeContact.h"
#include "core/BlockingRules.h"
#include "core/ContentBlockerService.h"
#include "core/TabSelection.h"
#include "core/TabFreezing.h"
#include "core/CloudSync.h"
#include "core/AddressField.h"
#include "core/HttpSignIn.h"
#include "core/DownloadPlace.h"
#include "core/HttpsOnly.h"
#include "core/SearchSuggest.h"
#include "core/SiteSearch.h"
#include "core/Suggest.h"
#include "core/Address.h"
#include "common/AppNetwork.h"
#include "common/Downloads.h"
#include "common/ElementPicker.h"
#include "common/PageNotices.h"
#include "common/PageTools.h"
#include "common/NetworkStart.h"
#include "common/PictureInPicture.h"
#include "common/Extensions.h"
#include "common/Feeds.h"
#include "common/AutoFill.h"
#include "core/BookmarkIcons.h"
#include "core/BrowserProfiles.h"
#include "core/ChromeReveal.h"
#include "core/ScrollChrome.h"
#include "core/Pins.h"
#include "core/Spaces.h"
#include "core/SpaceSwipe.h"
#include "core/FirstRun.h"
#include "core/CrashReport.h"
#include "core/FormResend.h"
#include "core/UploadFolder.h"
#include "core/McpClients.h"
#include "core/TabTiling.h"
#include "core/ChangeStack.h"
#include "core/CloseQuestions.h"
#include "core/TabGroups.h"
#include "core/TabHygiene.h"
#include "common/Mcp.h"
#include "common/Pages.h"
#include "common/WebApps.h"
#include "common/Passkeys.h"
#include "common/VideoCodecs.h"
#include "common/Vpn.h"
#include "common/Passwords.h"
#include "common/Protections.h"
#include "common/Responsive.h"
#include "common/SafeBrowsing.h"
#include "common/SinceLastVisit.h"
#include "common/Look.h"
#include "common/Translation.h"
#include "common/TorService.h"
#include "core/EnergySaver.h"
#include "core/PageAddress.h"
#include "core/PageProtections.h"
#include "core/Profile.h"
#include "core/ProfileWriter.h"
#include "core/QuitClearing.h"
#include "core/SidebarImport.h"

#include <wpe/webkit.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace summit { struct ImportedBookmarks; struct HistorySource; class ContainerHistories; class FormHistory; }

namespace summit::desktop {

class Browser;
class LiveFolders;
class SiteForgetting;
class PageWatches;
class Window;

// What changed in a tab (WindowDelegate::tabChanged), as bits.
enum TabChange : unsigned {
    HighlightChanged = 1 << 15,
    TitleChanged = 1 << 0,
    AddressChanged = 1 << 1,
    LoadingChanged = 1 << 2,
    ProgressChanged = 1 << 3,
    IconChanged = 1 << 4,
    HistoryChanged = 1 << 5, // can go back / forward
    AudioChanged = 1 << 6,
    SecurityChanged = 1 << 7,
    ZoomChanged = 1 << 8,
    HoverChanged = 1 << 9, // the link under the pointer (status text)
    CrashedChanged = 1 << 10,
    // What the protections did on the page (Tab::protections()): the shield.
    ProtectionsChanged = 1 << 11,
    // The saved accounts for the page's focused login form (Passwords::accounts):
    // the address field's key button.
    PasswordsChanged = 1 << 12,
    // Whether Reader view can show the page, or shows it (Tab::readerAvailable).
    ReaderChanged = 1 << 13,
    // The camera, microphone or screen the page captures (Tab::capture): the
    // capture button.
    CaptureChanged = 1 << 14,
    // The feeds the page lists, or whether one is followed (Feeds::links):
    // the feed button.
    FeedsChanged = 1 << 16,
    // Whether the page can be or is translated, and the line about it
    // (Translation::button, notice): the translate button and the notice bar.
    TranslationChanged = 1 << 17,
    // The site's .onion address (Tab::onionLocation): the onion button.
    OnionChanged = 1 << 18,
    // An off-the-record visit started or ended (Tab::offTheRecord): the
    // address field's mask.
    OffTheRecordChanged = 1 << 19,
    // The tab got its page or let it go (Tab::unloaded): drawn faded while
    // it has none (#632).
    UnloadedChanged = 1 << 20,
};

// What a page can capture (#439), and its state: off, on, paused.
enum class Capture { Camera, Microphone, Display };

using Icon = summit::BGRAIcon;

class TabCards;
struct TabCard;

// An off-the-record visit (#345, Request-OTR; docs/off-the-record.md), as
// air/OS's: one site, in a tab of a normal window, in an ephemeral session of
// its own that nothing in Summit records. Its tabs hold it; when the last one
// leaves the site or closes, the session goes with its cookies, storage and
// cache.
struct OffTheRecordVisit {
    WebKitNetworkSession* session = nullptr;
    // The registrable domain (or host) the visit keeps to.
    std::string site;
    OffTheRecordVisit() = default;
    OffTheRecordVisit(const OffTheRecordVisit&) = delete;
    OffTheRecordVisit& operator=(const OffTheRecordVisit&) = delete;
    ~OffTheRecordVisit();
};

class Tab {
public:
    uint64_t id() const { return fId; }
    Window& window() const { return *fWindow; }
    bool isPrivate() const { return fPrivate; }
    // A Tor window's tab (#556): private, its pages through Summit's tor.
    bool isTor() const;
    // Its off-the-record visit (#345), null for none.
    const OffTheRecordVisit* offTheRecord() const { return fOtr.get(); }
    // Recorded nowhere (history, sessions, closed tabs, zoom, statistics):
    // a private window's tab, or one off the record. As air/OS's Unrecorded.
    bool unrecorded() const { return fPrivate || fOtr; }
    // For the clean-up: one that no page has come to yet stays.
    summit::TabRecord mayRecord() const;
    // The page, or null while the tab has none (not yet shown, or discarded
    // to save memory: it loads again when shown).
    WebKitWebView* view() const { return fView; }
    // The page the tab shows (the address it will load, while it has none).
    const std::string& url() const { return fUrl; }
    // What the address field shows: that, or the address the person entered,
    // until its page shows (core/PageAddress.h).
    std::string addressShown() const;
    // Whether it shows a page, whose address url() then is.
    bool showsPage() const { return fView && fAddress.HasPage(); }
    bool entering() const { return !fAddress.EnteredAddress().empty(); }
    // A page has come from its site, in this session or before, and no question
    // stands in its place. Until then its address is not among the closed or
    // cleaned-up tabs nor those other devices see; Undo has it in memory.
    bool answered() const;
    // It shows a question (askAboutContainer) instead of its page.
    bool containerMissing() const;
    const std::string& title() const { return fTitle; }
    // What lists of tabs show (#632): a pinned tab's own name (Edit Pin…),
    // else the title without its unread count (shown as a badge), else for
    // an untitled page its short address.
    std::string displayTitle() const;
    // A pinned tab's unread count from its title (#632, ParseUnreadTitle),
    // when Preferences show them for its site; count 0 for none.
    summit::UnreadTitle unread() const;
    // The site Show Unread Count is for: the pinned page's host.
    std::string unreadSite() const;
    // The name and icon the person gave the tab (#712), empty for the page's
    // own; Window::renameTab and setTabIcon change them.
    const std::string& name() const { return fName; }
    const std::string& chosenIcon() const { return fChosenIcon; }
    // A pinned tab's own name from Edit Pin… (#632), empty for the page's title.
    const std::string& pinTitle() const { return fPinTitle; }
    // The profile's pin it is the tab of (#1030), else empty.
    const std::string& pinID() const { return fPinID; }
    // When the tab was last used (#633, TabUseNow): seconds since the epoch.
    int64_t lastUsed() const { return fLastUsed; }
    // No page (never shown yet, or unloaded): lists of tabs draw it faded.
    bool mirror() const { return fMirror; }
    bool unloaded() const { return !fView; }
    bool loading() const { return fLoading; }
    double progress() const { return fProgress; }
    bool canGoBack() const { return fCanGoBack; }
    bool canGoForward() const { return fCanGoForward; }
    bool playingAudio() const { return fPlayingAudio; }
    // Whether the page captures the camera, microphone or screen (NONE, ACTIVE or MUTED).
    WebKitMediaCaptureState capture(Capture) const;
    bool capturing() const;
    bool muted() const { return fMuted; }
    bool crashed() const { return fCrashed; }
    // https with a certificate the engine trusts.
    bool secure() const { return fSecure; }
    double zoom() const { return fZoom; }
    // What the tab shows (#712): its chosen icon, drawn, else the site's.
    const Icon& icon() const { return fDrawnIcon.empty() ? fIcon : fDrawnIcon; }
    const Icon& siteIcon() const { return fIcon; }
    const std::string& swipeLabel() const { return fSwipeLabel; }
    const std::string& hoveredLink() const { return fHoveredLink; }
    // What Summit's protections did on the page since it started loading
    // (#319, #483): the shield button's count and its panel's summary.
    const summit::PageProtections& protections() const { return fProtections; }
    // The tab whose page opened this one (window.open, a link to a new tab), 0 for none.
    uint64_t openerId() const { return fOpenerId; }
    // When the tab was last shown (g_get_monotonic_time, ms).
    int64_t lastShown() const { return fLastShown; }
    // When it was last used (lastUsed, kept across restarts), shown or seen
    // on screen (Energy Saver's checks note the tabs on screen every 10 s):
    // ms on lastShown's clock (#626).
    int64_t energyLastUsed() const
    {
        const int64_t used = fLastUsed > 0 ? g_get_monotonic_time() / 1000 - std::max<int64_t>(0, summit::TabUseNow() - fLastUsed) * 1000 : 0;
        return std::max({ fLastShown, fLastOnScreen, used });
    }
    // Its web process does not answer (#640): "This page isn't responding".
    bool unresponsive() const { return fUnresponsive; }
    // Pinned tabs come first in their window (Browser::setPinned).
    bool pinned() const { return fPinned; }
    // A pinned tab that is on another page than its pin's (#1357).
    bool leftPin() const;
    const std::string& pinTarget() const { return fPinTarget; }
    // Its tab group (Window::groups), 0 for none.
    int64_t group() const { return fGroup; }
    // Its folder of pinned tabs (Window::pinFolders), 0 for none.
    int64_t pinFolder() const { return fPinFolder; }
    // Its space's id (#685, Window::spaceOf); empty: the only one.
    const std::string& space() const { return fSpace; }
    // Reader view (Extensions::toggleReader): the page has an article it can
    // show, or the tab shows one.
    bool readerAvailable() const { return fReaderAvailable; }
    bool readerActive() const { return fReaderActive; }
    // The .onion address the shown https page names (its Onion-Location
    // header, #331/#556), or empty: the address field's onion button.
    std::string onionLocation() const { return fUrl == fOnionPage ? fOnionAddress : std::string(); }
    bool highlighted() const { return fHighlighted; }
    // Its container (Firefox's contextualIdentities, #528): cookies, site
    // storage, cache and HSTS of its own. 0 for none (always in private and
    // Tor windows).
    uint32_t container() const { return fContainer; }
    // Extensions' settings (tabs.update autoDiscardable, Firefox's
    // successorTabId, tabs.setZoomSettings mode).
    bool fAutoDiscardable = true;
    uint64_t fSuccessor = 0; // a tab id; 0: none
    std::string fZoomMode = "automatic";
    // The interface's own data for the tab (its widget).
    void* interfaceData = nullptr;
    // Responsive Design Mode (#155; Browser::setResponsive changes it).
    const ResponsiveState& responsive() const { return fResponsive; }

private:
    friend class Browser;
    friend class Window;
    friend class Extensions;
    friend class Protections;
    Tab(Window& window, uint64_t id, bool isPrivate) : fWindow(&window), fId(id), fPrivate(isPrivate) { }

    bool canDiscard() const;

    Window* fWindow;
    bool fMirror = false;
    uint64_t fId;
    bool fPrivate;
    uint32_t fContainer = 0;
    WebKitWebView* fView = nullptr;
    summit::HistorySwipe fHistorySwipe;
    std::string fSwipeLabel;
    unsigned fSwipeTimer = 0;
    std::string fUrl, fTitle, fHoveredLink;
    summit::PageAddress fAddress;
    // Mute Site (#730): the site last looked up, and whether its sound is
    // off because of it.
    std::string fMuteSite;
    bool fMutedBySite = false;
    // Memory Saver (#735), ms monotonic: when it last stopped playing, was
    // unloaded, was loaded again soon after, and was selected lately.
    int64_t fAudibleUntil = 0, fUnloadedAt = 0, fReopened = 0;
    std::vector<int64_t> fSelections;
    std::string fAwaitingHistoryTitle;
    bool fLoading = false, fCanGoBack = false, fCanGoForward = false;
    bool fPlayingAudio = false, fMuted = false, fCrashed = false, fSecure = false, fPinned = false;
    int64_t fGroup = 0, fPinFolder = 0;
    std::string fSpace;
    bool fHighlighted = false;
    double fProgress = 0, fZoom = 1;
    Icon fIcon;
    uint64_t fOpenerId = 0;
    bool fOpenedByPage = false; // by window.open() or a link's target: its opener may reach it
    bool fOpensBehind = false; // the engine made its page for a middle or Ctrl click (#1020): not selected when shown
    bool fStoppedUnshown = false; // stopped before its first page came (#821)
    bool fStoppedEarly = false; // Stop came before the engine asked for the page (#1072)
    // Website rules (#635): a rule opened the tab, and whether its first
    // navigation was seen (Browser::routedNavigation).
    bool fRouted = false, fRoutedSeen = false;
    // The navigation link tracking protection replaced (fFilteredNavigation)
    // was the user's: its cleaned load counts as theirs for the rules.
    bool fFilteredUserStarted = false;
    // When a navigation of the tab last moved to another container: a page
    // retrying it opens one tab, not one per try.
    int64_t fLastRoute = 0;
    // The address of the last page the tab committed ("" before any): a tab
    // a rule moves away from closes when it showed nothing yet.
    std::string fCommittedPage;
    // A discarded page's back/forward list (webkit_web_view_get_session_state),
    // or a restored or reopened tab's from the session file (#627).
    WebKitWebViewSessionState* fState = nullptr;
    // The back/forward list with each entry's scroll position, for the
    // session file and closed tabs (#627): the page's, else fState's;
    // empty in private windows, off the record, or beyond the size limit.
    std::string sessionState() const;
    int64_t fLastShown = 0, fPageCreated = 0;
    // Energy Saver and busy tabs (#626, #640; Energy.cpp): when the tab was
    // last seen on screen; whether the navigation being decided and the
    // committed page are a form's POST answer; until when a page with a
    // changed form is not asked again; whether its web process does not
    // answer, and whether the person chose to wait for it.
    int64_t fLastOnScreen = 0;
    bool fPostPending = false, fPostPage = false;
    // A form that would be sent again (#912, core/FormResend.h): who wanted
    // the load that is under way, whether the person said no, the question
    // while it is open, and, while the tab shows that its form was not sent
    // again, the list with that form.
    summit::LoadStart fLoadStart = summit::LoadStart::Page;
    bool fFormRefused = false;
    struct FormQuestion {
        std::string url;
        bool mainFrame = true;
        WebKitPolicyDecision* decision = nullptr;
        std::string method;
        // Not whether to send it again, but whether to send it over http.
        bool overHttp = false;
        std::function<void()> close;
    };
    std::shared_ptr<FormQuestion> fFormQuestion;
    std::shared_ptr<WebKitWebViewSessionState> fUnsentForm;
    bool fUnsentFormComes = false;
    int64_t fEditedFormUntil = 0;
    bool fUnresponsive = false, fWaitedForPage = false;
    // Its page was ended, or replaced by an empty one, while its site is
    // forgotten (SiteStopping.cpp).
    bool fEndedForSite = false, fEmptiedForSite = false;
    // What forgetting its site loads is not recorded.
    summit::forgetting::LoadedByForgetting fByForgetting;
    uint64_t fSelectionOrder = 0;
    // Freezing while hidden (#617).
    summit::TabFreezer fFreezer;
    std::string fPinTarget;
    std::string fPinTitle;
    // Which of the profile's pins it is (#1030, core/Pins.h), empty for none.
    std::string fPinID;
    // An ordinary tab whose pin was removed: that pin's again when it is back.
    std::string fLostPin;
    // The import it came with (SidebarFile), until it loads: its Undo closes it.
    uint64_t fImported = 0;
    // Its own name and icon (#712), and the icon drawn.
    std::string fName, fChosenIcon;
    Icon fDrawnIcon;
    void setChosenIcon(const std::string& cleaned);
    // Which tab of the strip it is for Undo Tab Change (#724): kept when a
    // closed tab comes back as a new one.
    uint64_t fStripKey = 0;
    int64_t fLastUsed = 0;
    std::vector<gulong> fSignals;
    // Extensions (Extensions.h): a page that names the tab while it has none
    // (never loaded), what the engine was told of that, whether the page is an
    // extension's own, and the store card.
    uint64_t fOpenerCommand = 0;
    WebKitWebView* fPlaceholder = nullptr;
    std::string fReportedDiscarded;
    // The page the engine was last told is pinned (0: none).
    uint64_t fReportedPinned = 0;
    uint64_t fReaderGeneration = 0;
    bool fReaderAvailable = false, fReaderActive = false;
    std::string fReaderSource, fReaderURL, fReaderHTML;
    // The page Reader view was last shown for: its site's "Always use
    // Reader" (#639) does not open it again when the tab comes back to it,
    // until another page.
    std::string fReaderAutoShown;
    const std::string& restorableURL() const { return !fReaderURL.empty() && fUrl == fReaderURL && !entering() ? fReaderSource : entering() ? fAddress.EnteredAddress() : fUrl; }
    // What a closed tab is kept with: the page it shows, not an address typed
    // over it that has not answered yet.
    const std::string& closedURL() const;
    bool fExtensionPage = false;
    bool fStoreOfferShown = false;
    // The page is Summit's own about a load that failed, or the next one is.
    int fHTTPStatus = 0; // Main document, including late title changes.
    bool fErrorPage = false;
    std::string fErrorPageComes; // its address
    std::string fStoreOfferDismissed;
    summit::PageProtections fProtections;
    // Safe Browsing's warning shown in the tab (#483): the listed address
    // and the token its Go Back and Visit links carry. The same links serve
    // the HTTPS-Only page's Continue (the http address) and the certificate
    // warning's (the address, and the certificate shown with its host).
    std::string fSafetyURL, fSafetyToken;
    bool fSafetyComes = false, fSafetyShown = false; // that page: loaded, and what the tab shows
    std::string fSafetyText, fSafetyTextToken; // the page last loaded, without its token, and that
    bool fHistoryLoad = false; // the last navigation went back or forward
    // The address of the page that waits for the desktop's proxy script.
    std::string fWaitsForScript, fScriptPage; // its text
    bool fScriptNoAnswer = false; // the page is for an error of the script in use
    // The load that runs has its page already (WEBKIT_LOAD_COMMITTED).
    bool fCommitted = false;
    // No page has come from the tab's address (answered()).
    bool fAwaitsAnswer = true;
    gint64 fLoadStartedAt = 0; // g_get_monotonic_time()
    bool fAsked = false; // for a sign-in, since that load started
    // What the person answered about the local network without "Remember", by
    // permission: it holds for the page that asked.
    std::map<std::string, bool> fNetworkAnswers;
    // What this page may not ask for again until it is loaded anew (#1278),
    // "permission origin": true after Don't Allow without "Remember", false
    // when the question was closed instead. For HoldsForPage()'s permissions.
    std::map<std::string, bool> fRefused;
    // A proxy's question that was answered while a page loaded, until the
    // proxy has let a page through (#1002): the page's host, and whether
    // another load started since.
    struct ProxyAnswer {
        std::shared_ptr<WebKitAuthenticationRequest> request;
        std::shared_ptr<WebKitCredential> credential;
        std::string host;
        bool restarted = false;
    };
    std::optional<ProxyAnswer> fProxyAnswer;
    // A page the filter lists block whole (#636): the list whose warning
    // shows (empty for Safe Browsing's).
    std::string fSafetyList;
    std::shared_ptr<GTlsCertificate> fWarningCertificate;
    std::string fWarningHost;
    // Bounce tracking (#326): the address Summit itself last sent the page
    // to (typed, a bookmark, a warning's link), the address link tracking
    // protection put in place of a page's navigation, and the last
    // main-frame navigation's target (a redirect's source).
    std::string fUrlBefore; // fUrl before the engine emptied it
    std::string fBrowserNavigation, fFilteredNavigation, fLastNavigationTarget;
    // The https address HTTPS-Only sent the page to in place of an http one:
    // when it fails, the HTTPS-Only page offers the http one.
    std::string fHttpsOnlyURL;
    // The page's address as it was asked for, before the engine tried it over
    // https (Try Again, #1016).
    std::string fAskedUrl;
    // Typed without a scheme and loaded over https because its host has had it:
    // the http address its failure page offers.
    std::string fHttpOffer;
    // The http address that page's Continue asked for.
    std::string fHttpContinued;
    summit::HttpsOnlyRounds fHttpsOnlyRounds;
    // The question whether the failed page's proxy can be reached (#923).
    std::shared_ptr<void> fProxyAttempt;
    // A Tor tab's address that waits for tor to connect (the Tor page shows).
    std::string fTorPending;
    // An onion address this (non-Tor) tab refused: "Open in a Tor Window".
    std::string fBlockedOnion;
    // The page whose response named a .onion address, and the address.
    std::string fOnionPage, fOnionAddress;
    // Off the record (#345): the visit, and the address the prompt asks about
    // (its links carry fSafetyToken).
    std::shared_ptr<OffTheRecordVisit> fOtr;
    // Responsive Design Mode: the state, and the page's own settings while it
    // sends another user agent (made from the settings it would have, with
    // scripts on or off as those).
    ResponsiveState fResponsive;
    std::shared_ptr<WebKitSettings> fResponsiveSettings;
    bool fResponsiveScriptsOff = false;
    std::string fOtrPrompt;
    // An MCP client's lean tab (#648, Browser::setLean): no images, no
    // autoplay, on settings of its own (fResponsiveSettings).
    bool fLean = false;
};

// NotNow: the question was closed (Esc, the close button) instead of answered.
// This request gets no, and nothing is saved, whatever "Remember" says (#1278).
enum class PermissionAnswer { Allow, DontAllow, NotNow };

// A request a page made that needs the user's answer.
struct PermissionPrompt {
    Tab* tab;
    WebKitPermissionRequest* request;
    std::string origin;
    // "geolocation", "notifications", "camera", "microphone", "screen",
    // "clipboard", "storage-access", "midi", "pointer-lock", ...
    std::vector<std::string> permissions;
    std::string site; // the origin's short address
    // A frame asking for its site's cookies ("storage-access", #758): the
    // question naming both sites, and what Allow lets the frame's site do.
    // Empty for every other permission.
    std::string question, detail;
    // Whether the answer may be kept for the site (#485): never in private
    // windows, nor for screen sharing and clipboard reads (Profile keeps only
    // SitePermissionNames()). The interface's "Remember" box starts unticked.
    bool rememberable = false;
    // Asked by a private or off-the-record tab.
    bool unrecorded = false;
    // The interface's answer. remember: keep it for the site.
    std::function<void(PermissionAnswer, bool remember)> answer;
    // The window that shows it now (Browser::updatePrompts).
    Window* shownIn = nullptr;
};

// A server's or proxy's question for a name and password.
struct SignInQuestion {
    Tab* tab = nullptr;
    std::shared_ptr<WebKitAuthenticationRequest> request;
    // Of a picture or frame of the page that shows: it goes with the page.
    bool ofPart = false;
    // The window that shows it now (Browser::updatePrompts).
    Window* shownIn = nullptr;
};

// A question of a page that has just come up takes no answer for this long, in
// milliseconds: a click or key meant for the page must not grant anything.
constexpr unsigned kPromptSettles = 500;

// What was under the pointer when the page's context menu opened.
// Share (summit#145), as air/OS's: File › Share… (the page, request 0) or a
// page's navigator.share() (the engine's request, answered once).
struct ShareRequest {
    uint64_t tab = 0;
    uint64_t request = 0;
    std::string title, text, url;
    std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
    bool answered = false;
};

struct ContextMenuInfo {
    Tab* tab;
    std::string linkUrl, linkText, imageUrl, mediaUrl, selectedText;
    // The video under the pointer (the Picture in Picture script's token).
    std::string pictureInPictureToken;
    bool editable = false, isVideo = false;
    double x = 0, y = 0; // in the view
    // The engine's menu (the items it would show: Back, Copy, Paste,
    // Inspect Element, ...); the interface may show them as they are.
    WebKitContextMenu* menu = nullptr;
    // The extensions' items (menus / contextMenus API): the interface adds
    // them, calls Extensions::performContextMenuItem for the one chosen and
    // Extensions::contextMenuClosed when the menu closes.
    std::vector<Extensions::ExtensionMenu> extensionMenus;
};

// A window's normal size, that of its content without shadows, and its place
// where the system tells it (X11; else 0, 0) (#916, WindowSize.cpp).
struct WindowFrame {
    int left = 0, top = 0, width = 1280, height = 860;
    bool maximized = false;
};

class WindowDelegate {
public:
    virtual ~WindowDelegate() = default;
    virtual void tabInserted(Tab&, size_t index) = 0;
    // The tab is about to go (its widget too).
    virtual void tabRemoving(Tab&) = 0;
    virtual void tabSelected(Tab&) = 0;
    virtual void tabChanged(Tab&, unsigned changes) = 0;
    // The tab got its page (tab.view()): the interface makes its widget.
    virtual void pageCreated(Tab&) = 0;
    virtual void pagePicture(Tab&, const Icon*) { }
    // Whether the window's pages are drawn (#619, Browser::setWindowCovered):
    // occluded, every page view of the window is treated as not shown (the
    // engine's view unmapped; the widget keeps showing its last frame) until
    // this says false, at once when any part of the window shows again.
    virtual void setPagesOccluded(bool) { }
    // The tab's page goes: the interface drops its widget for it.
    virtual void pageDestroying(Tab&) = 0;
    virtual void tabMoved(Tab&, size_t index) = 0;
    // The window has no tabs left: the interface closes it.
    virtual void requestClose() = 0;
    virtual void fullscreenChanged(Tab&, bool fullscreen) = 0;
    virtual void showPermissionPrompt(PermissionPrompt&) = 0;
    virtual void permissionPromptCancelled(PermissionPrompt&) = 0;
    // Each returns whether the interface handles it (and later answers the
    // engine's object, which it then references).
    virtual bool showScriptDialog(Tab&, WebKitScriptDialog*) = 0;
    virtual bool showFileChooser(Tab&, WebKitFileChooserRequest*) = 0;
    virtual bool showOptionMenu(Tab&, WebKitOptionMenu*, const WebKitRectangle&) = 0;
    virtual bool showContextMenu(ContextMenuInfo&) = 0;
    virtual bool showColorChooser(Tab&, WebKitColorChooserRequest*) = 0;
    // A server or proxy asks for a name and password (Browser::updatePrompts).
    virtual void authenticate(Tab&, WebKitAuthenticationRequest*) = 0;
    // Its dialog goes without an answer: another tab is in front, or nobody
    // waits for the answer any more.
    virtual void signInHidden(WebKitAuthenticationRequest*) = 0;
    // Ask whether to save a password the person signed in with (#487); call
    // the offer's answer once (the offer itself goes after this returns).
    virtual void offerToSavePassword(const PasswordSaveOffer&) { }
    // AutoFill (#149): the list under a field of the shown tab, shown or
    // shown again as typing filters it (Browser::autoFill().choose() with
    // the list's serial and the row; dismiss() for Escape or a click
    // elsewhere), and closed. While it shows, Up, Down, Enter and Escape are
    // the list's, and the page keeps the keyboard.
    virtual void showAutoFill(const AutoFillList&) { }
    // Passkeys (#111, Passkeys.h): the prompt for a page's passkey request,
    // one at a time in a window, over its page (shown again with other
    // fields, for the same identifier, when a security key asks something
    // else: it replaces what shows); what a security key is doing, changed
    // in place; and the prompt's end, when it was answered elsewhere or the
    // request went.
    virtual void showPasskeyPrompt(const PasskeyPromptFields&) { }
    virtual void passkeyNoteChanged(uint64_t identifier, const std::string& note) { }
    virtual void closePasskeyPrompt(uint64_t identifier) { }
    // The account chosen in the prompt's menu (0 without one), for a finger
    // that confirms it.
    virtual int passkeyPromptAccount(uint64_t identifier) { return 0; }
    virtual void hideAutoFill() { }
    // A sent form had a new address: ask whether to save it; answer once.
    virtual void offerToSaveAddress(const AddressSaveOffer&) { }
    // air/OS's vault::RunWhenAllowed (#421), before a card is filled in: a
    // finger where fprintd knows one ("Touch the fingerprint reader to
    // WHAT."), then done(allowed).
    virtual void confirmUser(const std::string& what, std::function<void(bool allowed)> done) { done(true); }
    // The address field should take the keyboard (a new empty tab).
    virtual void focusAddressField() = 0;
    // The page takes it (Capture Area's keys, #711).
    virtual void focusPage() { }
    // A PNG picture for the clipboard (#711); a text.
    virtual void copyPicture(const std::string& png) { }
    virtual void copyText(const std::string& text) { }
    virtual bool windowIsActive() const = 0;

    // Extensions (Extensions.h). The installed extensions changed (added,
    // loaded, removed); the actions of this window's shown tab changed.
    virtual void setExtensionTheme(const ExtensionTheme&) = 0;
    virtual void extensionsChanged() { }
    virtual void extensionActionsChanged() { }
    // A message about adding or removing an extension ("" clears it).
    virtual void extensionStatus(const std::string&) { }
    // Extensions whose blocking does not work yet, as a line that stays until
    // the next call ("" takes it away, #1213).
    virtual void blockingNotice(const std::string&, bool /* closable, by Extensions::dismissBlockingFaults() */) { }
    // Extensions::blockingChangeText() may have changed: for an open site panel.
    virtual void blockingChange() { }
    // An action's popup: show its view over the window, by the action's button.
    virtual void showExtensionPopup(const Extensions::Popup&) { }
    // The window's extension sidebar (#389): show view (the interface takes
    // its own reference) with title beside the pages; the same view again:
    // only its title changed; nullptr: close it.
    virtual void sidebarChanged(WebKitWebView* view, const std::string& title) { }
    // The containers changed (an extension made, renamed or removed one): the
    // New Container Tab menus again.
    virtual void containersChanged() { }
    virtual void closeExtensionPopup(const Extensions::Popup&) { }
    // The popup's page wants this size (CSS pixels).
    virtual void resizeExtensionPopup(const Extensions::Popup&, int width, int height) { }
    // Ask whether to add the extension; answer with Extensions::approve.
    virtual void showExtensionApproval(const Extensions::Pending&) { }
    // An extension that runs asks for more access (#1055): Allow or Don't
    // Allow, which closing it means too. What comes back takes the question
    // away without an answer.
    virtual std::function<void()> askExtensionAccess(const std::string& heading, const std::string& text, std::function<void(bool)> answer)
    {
        answer(false);
        return { };
    }
    // Show the list of extensions (the store card's Manage).
    virtual void showExtensions() { }
    virtual bool showExtensionOptions(const std::string&, const std::string&) { return false; }
    // An extension asks to raise the window, change its state ("normal",
    // "minimized", "maximized", "fullscreen") or size (NaN: keep).
    virtual void presentWindow() { }
    // The share menu at the pointer: Copy Link, Copy Text, E-mail…, Save
    // Files to Downloads (ShareRequest's choices); the interface copies, or
    // calls Browser::shareChosen, and answers with Browser::answerShare when
    // the menu goes without a choice. Without one, nothing is shared.
    virtual bool showShareMenu(std::shared_ptr<ShareRequest>) { return false; }
    // The tab's Responsive Design Mode changed: its bar and page size.
    virtual void responsiveChanged(Tab&) { }
    // Lock Private Windows (#430): a locked window is hidden until unlocked.
    virtual void setLocked(bool) { }
    virtual void setWindowState(const std::string&) { }
    virtual void setWindowSize(double width, double height) { }
    // Before the window shows: as it was last time, no larger than the screen
    // is now (#916).
    virtual void setFrame(const WindowFrame&) { }
    // Above other programs' windows, or no longer (#841; asked only where
    // Browser::canKeepAbove).
    virtual void setKeepAbove(bool) { }
    // The bookmarks changed (by an extension, or another window).
    virtual void bookmarksChanged() { }
    // The first closed tab there is: Reopen Closed Tab has something to do.
    virtual void closedTabsKept() { }
    virtual void siteIconChanged(const std::string&, const Icon&) { }
    // An accessibility aid was turned on or off (Browser::setAid).
    virtual void aidsChanged() { }
    // The downloads list changed (Browser::downloads()); a download started
    // in this window (the window in use): its panel opens.
    virtual void downloadsChanged() { }
    virtual void downloadStarted() { }
    // The tab was pinned or unpinned (it has moved already: tabMoved).
    virtual void tabPinnedChanged(Tab&) { }
    // The window's type ("popup": no tab strip), or its title preface changed.
    virtual void windowChromeChanged() { }
    // Compact Mode and Focus Mode (#686): one was turned on or off, or what
    // shows of the hidden chrome changed (Window::chromeShown): shows that.
    virtual void chromeChanged() { }
    // While hidden chrome is revealed: how far down and in from the sidebar's
    // side it reaches in the window, and whether it is in use (its text field has the focus, a
    // menu or dialog is open, a button pressed in it is down), so stays.
    struct ChromeInUse {
        double top = 0, side = 0;
        bool held = false;
    };
    virtual ChromeInUse chromeInUse() { return {}; }
    // The Search button for selected text (#720): for this selection of the
    // selected tab's page, or gone.
    virtual void selectionSearch(const summit::selectionsearch::Selection*) { }
    // Spaces (#685): the list, the window's space or the tabs its strip
    // shows changed (Window::inStrip): shows them. Before tabSelected when
    // the selection changes the space.
    virtual void spacesChanged() { }
    // The profile's pins in this window are others, are elsewhere, or one of
    // their folders opened or closed (Window::favorites, Window::pinRows).
    virtual void pinsChanged() { }
    virtual void showPinFolder(const std::string& id) { } // brought into sight
    // The live folders or one's list changed (#737, Browser::liveFolders()).
    virtual void liveFoldersChanged() { }
    // A newer Summit is out (#481): offer its release page (page), where the
    // packages are.
    virtual void updateAvailable(const std::string& version, const std::string& page) { }
    // The report of the last run's crash (#956): shows all of it and asks
    // whether to send it. A yes opens form in a new tab.
    virtual void showCrashReport(const char* title, const std::string& report, const std::string& form) { }
    // Rows for the end of the address field's list, for the text it is for.
    virtual void searchSuggestionsArrived(const std::vector<summit::Suggestion>&) { }
    // A short message for the person (a toast, a line over the page).
    virtual void notice(const std::string&) { }
    // A message with buttons (Safe Mode's, a form a website rule did not
    // move, #628/#635): a bar over the page until a button or its close
    // button is used, or another such message replaces it. A button closes
    // the bar, then runs its action. Without one, notice(text).
    // An action without a label has no button: it runs when the bar's close
    // button is used.
    struct NoticeAction {
        std::string label;
        std::function<void()> run;
    };
    virtual void actionNotice(const std::string& text, std::vector<NoticeAction> actions) { notice(text); }
    // How often, and for what, this tab's page is to be looked at (#1376):
    // PageWatches::start() or stop() with the answer.
    virtual void askPageWatch(Tab&) { }
    // A question with that button and Cancel; yes only for the button.
    virtual void confirmChoice(const std::string& title, const std::string& text, const std::string& button, std::function<void()> yes) { }
    // Something was deleted at once: a message for a while with an Undo.
    virtual void offerUndo(const std::string& text, std::function<void()> undo) { actionNotice(text, { { "Undo", std::move(undo) } }); }
    // Tabs closed together (Close Other Tabs, Close Duplicate Tabs, the
    // clean-up, ...): the message with an Undo (Window::undoClose).
    virtual void offerUndoClose(const std::string& message) { notice(message); }
    // Whether a tab is being dragged in the strip: its moves are one change
    // (#724) however long the drag takes.
    virtual bool draggingTab() const { return false; }
    // A change to the tabs was undone or redone (#724): the message with an
    // Undo (offerUndoClose) goes.
    virtual void tabChangeUndone() { }
    // What a tab's card says changed (#713), and the cards of Ctrl+Tab
    // (#714, Window::switcherCards) show, moved on or went.
    virtual void tabCardChanged(Tab&) { }
    virtual void tabSwitcherChanged() { }
    // Link preview (#645, Window::previewLink): show the preview's page
    // (preview.view()) over the selected tab's, with its site, Open as Tab,
    // Split and Close; and take it away (its widget only: Open as Tab moves
    // the page into a tab, which pageCreated shows there).
    virtual void showLinkPreview(Tab& preview) { }
    virtual void closeLinkPreview(Tab& preview) { }
    // Closes actionNotice's bar when it still shows text (a notice that no
    // longer holds: the page answers again).
    virtual void dismissNotice(const std::string& text) { }
    // Busy background tabs (#640): tabs of site (all hidden) used cores of
    // a processor core for two minutes. By default actionNotice with Keep
    // Running, Always for This Site and Unload Tab(s), which call
    // Browser::answerBusyTabs.
    virtual void busyTabWarning(const std::string& site, const std::vector<uint64_t>& tabs, double cores);
    // The VPN button (#333, Vpn.h): its state changed, or whether it shows
    // (profile.showVpnButton).
    virtual void vpnChanged(const VpnState&) { }
    // Block Element… (#320, ElementPicker.h): an element was picked; ask for
    // the rule (ElementPicker::preview and finish, once). close: the page
    // went, the question goes (finish is not called then).
    // An MCP client started or stopped using the tools, or the server did
    // (#488): the address field indicator
    // (Browser::mcp().remoteControlDescription(), "" for none).
    virtual void remoteControlChanged() { }
    // An MCP client's first request (#648, McpClients.h) when Preferences ›
    // Developer asks about new clients: Deny, Allow Once, Allow for 30
    // Minutes or Always Allow, answered once (None when the window cannot
    // ask, or goes without an answer). The front window is asked. Returns
    // what closes the question, if it is still there: Mcp.cpp does when the
    // client is gone or nobody answers (#838), and takes no answer after it.
    virtual std::function<void()> askMcpClient(const std::string& client, const std::string& address,
        std::function<void(summit::mcp::Approval)> answer) { answer(summit::mcp::Approval::None); return {}; }
    // A question over the window: answered with true for its confirm button, once;
    // not at all when the window goes first.
    virtual void askQuestion(const summit::UploadFolderQuestion&, std::function<void(bool)>) { }
    // A form that would be sent again (#912): the question, with Cancel as the
    // default, answered once (false when it is closed). Returns what closes it.
    virtual std::function<void()> askToSendFormAgain(const summit::FormResendQuestion&, std::function<void(bool)> answer)
    { answer(false); return {}; }
    // First-run setup (#647, core/FirstRun.h): show it over this window.
    // first: Summit's own connections wait for it (it cannot be closed
    // without choosing); else Run Setup Again.
    virtual void showFirstRun(bool first) { }
    // Preferences › Shortcuts changed the profile's keys (#642): the
    // window's accelerators again.
    virtual void shortcutsChanged() { }
    // The window's tilings changed (#336): the page area shows the selected
    // tab's tiling, or the selected tab alone.
    virtual void tilingChanged() { }
    // The window's tab groups or which tabs are in them changed (Window::groups).
    virtual void tabGroupsChanged() { }
    // The page area tiles are laid out in (its own coordinates).
    virtual summit::TileRect tileAreaRect() const { return {}; }
    // profiles.json changed (here or in another profile's Summit): the
    // window's profile label and the menu of profiles.
    virtual void profilesChanged() { }
    // Preferences › Privacy › Tor (the Tor page's Tor Settings…, #556).
    virtual void showTorSettings() { }
    // Clear History and Website Data.
    virtual void showClearData() { }
    virtual void showBlockElement(const ElementPicker::Request&) { }
    // Look.h: the selected tab's website colour (#643) or the preference
    // changed (the window themes itself again with Look::websiteColor), the
    // Page Tweaks of a page or their state changed (#637: an open panel
    // shows them again), and the media and call cards (#646, Look::mediaCards).
    virtual void websiteColorChanged() { }
    virtual void pageTweaksChanged() { }
    virtual void mediaCardsChanged() { }
    virtual void closeBlockElement(uint64_t session) { }
    // File › Print… and the page's window.print() (frame: the frame that asked,
    // 0 for the page): the shell's print dialog, then Browser::printToPDF.
    virtual void printTab(Tab&, uint64_t frame, double width, double height) { }
    // Asks for a file: one to open, or (save) where to save one named
    // suggestedName (or at a suggested path). answer gets its path, "" when the person cancelled.
    // unrecorded: for a tab that keeps none (Tab::unrecorded), in any window.
    virtual void chooseFile(const std::string& title, bool save, const std::string& suggestedName,
        std::function<void(const std::string& path)> answer, bool unrecorded = false)
    {
        answer({});
    }
    // Asks the person (an extension removing another): answer(true) for accept.
    virtual void confirm(const std::string& title, const std::string& message, const std::string& accept, std::function<void(bool)> answer)
    {
        answer(false);
    }
    // As confirm, with a check box (option, unticked; none when option is
    // empty) that the answer reports; accept is the suggested (not
    // destructive) choice.
    virtual void confirmWithOption(const std::string& title, const std::string& message, const std::string& accept,
        const std::string& option, std::function<void(bool accepted, bool option)> answer)
    {
        confirm(title, message, accept, [answer](bool accepted) { answer(accepted, false); });
    }
};

// When Summit starts (#728): the windows and tabs of last time, the same
// with none loaded until it is selected, or one new window.
enum class StartChoice { Restore, Unloaded, Fresh };
// What unloads a tab that is not used.
enum class UnloadReason { Energy, Memory };

// Tab groups' colours (Chrome's tabGroups.Color), as air/OS's, with their
// labels and RGB.
struct TabGroupColor {
    const char* name;
    const char* label;
    unsigned rgb;
};
inline constexpr TabGroupColor kTabGroupColors[] = {
    { "grey", "Gray", 0x5f6368 }, { "blue", "Blue", 0x1a73e8 }, { "red", "Red", 0xd93025 },
    { "yellow", "Yellow", 0xf9ab00 }, { "green", "Green", 0x1e8e3e }, { "pink", "Pink", 0xd01884 },
    { "purple", "Purple", 0xa142f4 }, { "cyan", "Cyan", 0x007b83 }, { "orange", "Orange", 0xfa903e },
};
bool IsTabGroupColor(const std::string&);
unsigned TabGroupRGB(const std::string&);

class Window {
public:
    // The window's identifier, unique in the process (extensions name windows by it).
    uint64_t id() const { return fId; }
    bool isPrivate() const { return fPrivate; }
    // A private window with Tor (#556): private, with a session of its own
    // whose every request goes through Summit's tor.
    bool isTor() const { return fTor; }
    bool covered() const { return fCovered; } // Browser::setWindowCovered
    // A web app's window (#75, Browser::makeWebApp): the app's identifier,
    // name and scope; empty for a browser window.
    const std::string& webApp() const { return fWebApp; }
    const std::string& webAppName() const { return fWebAppName; }
    const std::string& webAppScope() const { return fWebAppScope; }
    // The last Responsive Design Mode choices in the window: a tab put in
    // the mode starts with them.
    ResponsiveState lastResponsive;
    const std::vector<std::unique_ptr<Tab>>& tabs() const { return fTabs; }
    Tab* selected() const { return fSelected; }
    WindowDelegate* delegate() const { return fDelegate; }
    std::optional<size_t> indexOf(const Tab&) const;
    Tab* find(uint64_t id) const;

    // A tab showing url (empty: the start page) after `after` (null: at the end).
    // container: the new tab's (Tab::container); none in a private window.
    // sessionState: its back/forward list from the session file or a closed
    // tab (Tab::sessionState), which its page restores (#627).
    Tab& newTab(const std::string& url = {}, bool select = true, Tab* after = nullptr, uint64_t openerCommand = 0,
        uint32_t container = 0, const std::string& savedTitle = {}, const std::string& sessionState = {});
    void selectAfterRemoval(Tab& fallback);
    void leaveLocked();
    void select(Tab&, const std::set<Tab*>& highlighted = {});
    void close(Tab&, bool clearHighlightsOnActiveClose = false);
    void closeTabs(const std::vector<uint64_t>& ids, bool clearHighlightsOnActiveClose = false);
    void move(Tab&, size_t index);
    // Goes where the address field's text says: an address, a bookmark keyword or a search.
    void go(const std::string& text, Tab* tab = nullptr);
    // What Enter does with typed text that is not a bookmark keyword: a
    // !bang (#624; a bookmark keyword keeps its "!word"), an address, or a
    // search with this window's engine (private windows may have their own,
    // which a tab off the record uses too). tab: the one shown.
    summit::Address resolve(const std::string& text, const Tab* tab = nullptr) const;
    // What the address field searches with in that tab.
    summit::SearchEngine searchEngine(const Tab* tab = nullptr) const;
    void goResolved(const std::string& url);
    std::vector<OpenTab> suggestibleTabs() const;
    std::vector<SearchEngine> searchChoices(const std::string& text) const;
    void acceptSuggestion(std::string text, uint64_t tabID, std::string engine);
    // The address field's pages, tabs and sites for typed text (#722), or
    // while one site is searched that site's pages (AddressField.cpp).
    summit::AddressMatches addressMatches(const std::string& typed, bool complete) const;
    // A row of the address field's list (#1365): its page out of the history,
    // or its site never in the list again. What to say, "": nothing changed.
    std::string removeSuggestion(const std::string& url);
    std::string neverSuggest(const std::string& url);
    // What the search engine suggests for it (#825, core/SearchSuggest.h):
    // adds what is known to the matches and asks for the rest, which comes
    // with WindowDelegate::searchSuggestionsArrived(). Nothing unless it is
    // turned on, and never in private and Tor windows. The other ends it:
    // the list closed.
    void askSearchSuggestions(const std::string& typed, summit::AddressMatches&);
    void stopSearchSuggestions();
    // go() for what was typed itself, not chosen from the list: where the
    // address leads is remembered.
    void goTyped(const std::string& text);
    // While on, go(), goTyped(), goSiteSearch() and acceptSuggestion() open
    // in a new tab, with this one's container (#824, Alt+Enter).
    void setGoInNewTab(bool on) { fGoInNewTab = on; }
    // Searching one site (#721, core/SiteSearch.h): what Tab would do for the
    // field's text ("" nothing), doing it, and Enter's search.
    std::string siteSearchHint(const std::string& text) const;
    bool enterSiteSearch(const std::string& text);
    void goSiteSearch(const std::string& text);
    summit::SiteSearchMode& siteSearch() { return fSiteSearch; }
    // The command palette (#631, core/Commands.h): the calculator's row,
    // quick create and the commands the front end has (`supported`), with
    // its keys for them (`shortcut`); and a command chosen for typed text,
    // learnt except in private and Tor windows and off-the-record tabs.
    std::vector<summit::Suggestion> commandRows(const std::string& typed, const std::function<bool(std::string_view)>& supported,
        const std::function<std::string(std::string_view)>& shortcut) const;
    void commandChosen(const std::string& typed, std::string_view id);
    void updatePin(Tab&);
    void backToPin(Tab&);
    // A person's close of a tab (Ctrl+W, a middle click, its close button,
    // Close Tab; #632): a pinned tab unloads, going back to its pinned page,
    // or only unloads, as Preferences say (summit::DecideTabClose). Other
    // closes (pages, extensions, windows) are close(). True when it closed.
    bool closeByUser(Tab&); // (false too while its page is asked, #1306)
    // Edit Pin… (#632): the pin's own name (empty: the page's title) and its
    // address (a WebActionURL; an empty one keeps the pinned page).
    void editPin(Tab&, const std::string& title, const std::string& address);
    // Separate from Pin (#632): the pinned tab's page, with its back and
    // forward list, in a normal tab after the pinned ones; the pin unloads
    // back to its pinned page.
    void separateFromPin(Tab&);
    // Where the New Tab command puts its tab (Browser::openNewTab): after
    // the selected tab when Preferences say "Open new tabs next to the
    // current tab" (#633), else nullptr for the end.
    Tab* newTabAfter() const;
    // A new tab that the person asked for, in front, where Preferences say
    // (#1372): at the end, beside the current one or at the top, and in its
    // group.
    Tab& newTabByUser(const std::string& url, uint32_t container = 0);
    // A middle click on Back, Forward or Reload, or one with Ctrl: that page,
    // or a copy of this one, in a tab beside it. front: with Shift.
    enum class Step { Back, Forward, Copy };
    void openBeside(Tab&, Step, bool front);
    // Tab menu (#633): Close Duplicate Tabs (how many closed), Sort Tabs by
    // site or title, Unload Other Tabs, Close Tabs to the Left (not pinned
    // ones), and Copy Address(es): the clicked tab's, or each highlighted
    // tab's when it is one of them, a line each.
    size_t closeDuplicateTabs();
    void sortTabs(summit::TabSort);
    void unloadOtherTabs(Tab& keep);
    void closeTabsToLeft(Tab&);
    std::string addresses(const Tab& clicked) const;
    // The clicked tab, or all highlighted ones when it is one of them.
    std::vector<Tab*> clickedTabs(const Tab& clicked) const;
    // Undo for tabs closed together: back in their places.
    bool canUndoClose() const { return !fUndo.empty(); }
    void undoClose();

    // Tab names, Tidy Tabs and Undo Tab Change (#712, #723, #724;
    // TabChanges.cpp, docs/tabs-and-links.md).
    // A typed name ("": the page's title again), a typed or picked icon.
    void renameTab(Tab&, const std::string& typed);
    // A pin or a folder of them, in every window ("": the page's title again;
    // a folder keeps its name). A pinned tab off the record: that tab alone.
    void renamePin(const std::string& id, const std::string& typed);
    // What its row says, to start from, and what it says without a name.
    struct PinNames {
        std::string shown, own;
        bool folder = false;
    };
    std::optional<PinNames> pinNames(const std::string& id) const;
    void setTabIcon(Tab&, const std::string& typed);
    // Loose tabs into groups by site, with an Undo; empty, or why not.
    std::string tidyTabs();
    // A name for a group (a new one, still unnamed): what its tabs share.
    std::string suggestedGroupName(int64_t group) const;
    // The strip's last changes: "Close Tab" for "Undo Close Tab", empty when
    // there is none.
    std::string undoTabsName() const { return fChanges.UndoName(); }
    std::string redoTabsName() const { return fChanges.RedoName(); }
    void undoTabs();
    void redoTabs();
    // Clear History and Forget This Site: nothing closed comes back.
    void dropTabChanges();
    // The window's tabs as TabHygiene's rules see them.
    std::vector<summit::HygieneTab> hygieneTabs() const;
    // "Close tabs not used for" (#633): one timer, aimed at when the next
    // tab falls due; re-aimed when that changes. Never in private windows.
    void scheduleCleanUp();
    // Link preview (#645, core/LinkPreview.h): one page per window, outside
    // the tab list, for a link of the selected tab, in its session and
    // container. previewLink: false when it cannot (one is shown, source is
    // not selected, an off-the-record visit's other site). keepPreview
    // moves the live page into a new tab next to its source (split: tiled
    // right of the source); closePreview ends it. Both only for the preview
    // they name (0: any). Selecting another tab or closing the source
    // closes it.
    Tab* preview() const { return fPreview.get(); }
    uint64_t previewSource() const { return fPreviewSource; }
    bool previewLink(Tab& source, const std::string& link);
    Tab* keepPreview(uint64_t preview, bool split);
    void closePreview(uint64_t preview = 0);
    // Whether the steps are this cycle's: with cards (#714) or in the
    // recently used order, unless the keys are another command's (#642).
    bool cyclesTabs(bool reverse) const;
    bool cycleTab(bool reverse);
    bool endCycle(bool cancel);
    // The cards shown while its keys are held (#714, TabCards.cpp): the page
    // of at most limit cards that has the current one (its index in the
    // result), of total from first on. None while they do not show.
    std::vector<TabCard> switcherCards(size_t limit, size_t& current, size_t& first, size_t& total) const;
    void pickInSwitcher(uint64_t tab);
    void closeAll();
    // The tab menu's Close Other Tabs (keep stays selected) and Close Tabs to
    // the Left or Right, and what they close: no pinned tabs, as on air/OS.
    enum class Beside { Left, Right, Both };
    std::vector<uint64_t> tabsBeside(const Tab& tab, Beside side) const;
    void closeOtherTabs(Tab& keep);
    void closeTabsToRight(Tab& tab);

    // Tab tiling (#336, core TabTiling, docs/tab-tiling.md): up to four of
    // the window's tabs shown at once. The selected tab is the focused tile,
    // and selecting a tiled tab shows its whole tiling. Every change tells
    // the delegate (tilingChanged) and saves the session.
    const std::vector<summit::TabTiling>& tilings() const { return fTilings; }
    const summit::TabTiling* tilingOf(const Tab&) const;
    // The selected tab's tiling (on screen), or null.
    const summit::TabTiling* shownTiling() const;
    // Shown: the selected tab or a tile beside it.
    bool onScreen(const Tab&) const;
    // And its window in view too (not minimised or suspended), or in the
    // Picture in Picture window: what its time unused and the busy-tab
    // notice go by (#626, #640).
    bool onScreenNow(const Tab&) const;
    // tab beside anchor (into anchor's tiling, out of any other); empty or
    // why not.
    std::string tile(Tab& tab, Tab& anchor, summit::TileSide side = summit::TileSide::Right);
    // A tab dragged from the strip over the page area (as air/OS): the tile
    // under the point (tileAreaRect's coordinates: the shown tiling's tiles,
    // else the selected tab's whole area), the side of it the tab would go
    // and the "Drop to tile" panel's rect. None over the tab's own tile or
    // onto a full tiling.
    struct TileDrop {
        uint64_t anchor = 0;
        summit::TileSide side = summit::TileSide::Right;
        summit::TileRect panel;
    };
    std::optional<TileDrop> tileDropAt(const Tab& dragged, float x, float y) const;
    bool untile(Tab&);
    bool endTiling(Tab&);
    // Split View (as air/OS's and Windows'): the selected tab beside the one
    // before it (after it, for the first), or an end to its tiling. Empty or
    // why not. And the next tile, or with -1 the previous one.
    std::string toggleSplit();
    void stepTile(int by);
    bool arrangeTiling(Tab&, summit::TileArrangement);
    // Moves splitter index of TileSplitters(tiling, area, kTileGap).
    bool moveTileSplitter(Tab&, size_t index, float position, const summit::TileRect& area);
    // A double click on it (#1369).
    bool equalizeTiles(Tab&, size_t index, const summit::TileRect& area);
    // Follower mode (links clicked in tab load in the next tile).
    bool setFollower(Tab& leader, bool on);
    // A link in a new tab tiled to the right of source (Open Link in Tiled
    // Tab), with source leading it in follower mode if asked.
    std::string openTiled(Tab& source, const std::string& url, bool follower);
    // The session's form: tiles as indices into tabs.
    std::vector<summit::WindowSession::Tiling> sessionTilings() const;
    void restoreTilings(const std::vector<summit::WindowSession::Tiling>&);

    // Tab groups, as air/OS's and Chrome's: a group's tabs stay together
    // (pinned tabs are in none), with a title and one of kTabGroupColors.
    // Every change tells the delegate (tabGroupsChanged) and extensions
    // (tabGroups), and saves the session. Ids are unique in the process.
    struct TabGroup {
        int64_t id = 0;
        std::string title;
        std::string color = "grey";
        bool collapsed = false;
        int64_t parent = 0; // the group it is in (#736), 0: none
    };
    const std::vector<TabGroup>& groups() const { return fGroups; }
    const TabGroup* group(int64_t id) const;
    // Puts tabs in group (0: a new one, in the first colour no group of the
    // window has, where the first of the tabs is), after its last tab, in
    // the order given. The group's id, 0 when nothing could be grouped.
    // inside: the group a new one goes into (#736).
    int64_t groupTabs(const std::vector<Tab*>&, int64_t group = 0, const std::string& title = {}, const std::string& color = {}, int64_t inside = 0);
    // Takes tabs out of their groups, each to the place after its group.
    // Into the group around theirs, if any; ofAll: out of every group.
    void ungroupTabs(const std::vector<Tab*>&, bool ofAll = false);
    // Changes a group (unchanged for nullopt). False when there is no such group.
    bool updateGroup(int64_t id, std::optional<std::string> title, std::optional<std::string> color, std::optional<bool> collapsed);
    void ungroupAll(int64_t id);
    void closeGroup(int64_t id);
    Tab* newTabInGroup(int64_t id);
    // Moves a group's tabs to index (-1: the end), not into another group.
    void moveGroup(int64_t id, int index);
    // Groups in groups (#736, core's TabGroups.h; TabNesting.cpp). Everything
    // done to a group is done to those inside it as well.
    bool inGroup(const Tab&, int64_t id) const;
    // "Outer / Inner", for the tabs across the top; "Unnamed group".
    std::string groupTitle(int64_t id) const;
    // A new group with the tab, inside the one it is in. 0: too deep.
    int64_t newGroupInside(Tab&);
    // Into another group (0: out to the top), after its last tab.
    bool canPutGroup(int64_t id, int64_t into) const;
    void putGroup(int64_t id, int64_t into);
    // To another window, with the groups inside it.
    void sendGroup(int64_t id, Window& target, int index);
    // Sorts the group's own tabs; those of groups inside it stay.
    void sortGroup(int64_t id, summit::TabSort);
    // The vertical tabs' rows: for each tab that is not pinned, the headers
    // above it, its indent and whether it shows (it does not in a closed
    // group, unless it is selected). A closed group's headers are at its first tab.
    struct SidebarRow {
        std::vector<int64_t> headers;
        int depth = 0;
        bool shown = true;
        bool operator==(const SidebarRow&) const = default;
    };
    std::map<uint64_t, SidebarRow> sidebarRows() const;
    int groupDepth(int64_t id) const;
    std::vector<Tab*> tabsInGroup(int64_t id) const;

    // Folders of pinned tabs (#736), each a tile of the vertical tabs. One is
    // gone with its last pin.
    struct PinFolder {
        int64_t id = 0;
        std::string title;
        bool operator==(const PinFolder&) const = default;
    };
    const std::vector<PinFolder>& pinFolders() const { return fPinFolders; }
    const PinFolder* pinFolder(int64_t id) const;
    std::vector<Tab*> tabsInFolder(int64_t id) const;
    // Into a folder (0: a new one); its id, 0 when the tab is not pinned.
    int64_t putInFolder(Tab&, int64_t id);
    void takeFromFolder(Tab&);
    void namePinFolder(int64_t id, const std::string& title);
    // Its pins stay, on their own.
    void removePinFolder(int64_t id);
    void sessionPinFolders(summit::WindowSession&) const;
    void restorePinFolders(const summit::WindowSession&);
    // What a closed tab was in (#818): for the profile's list, and back there
    // when it is reopened at index.
    summit::ClosedPlace closedPlace(const Tab&) const;
    void restorePlace(Tab&, const summit::ClosedPlace&, size_t index);
    // Tile Group (as air/OS's): the group's first 16 tabs in one tiling.
    // Empty, or what happened instead.
    std::string tileGroup(int64_t id);
    // The session's form, and back (after the tabs are restored).
    void sessionGroups(std::vector<summit::WindowSession::TabGroup>&, std::vector<uint32_t>& tabGroups) const;
    void restoreGroups(const std::vector<summit::WindowSession::TabGroup>&, const std::vector<uint32_t>& tabGroups);
    // A group is gone when its last tab is; a tab put between two of a
    // group's tabs joins it, and a pinned one leaves. After tabs change.
    void normalizeGroups();
    // The group of a tab that was moved to index (#736).
    void groupMovedTab(Tab&, size_t index);
    // Back into the group it had when its drag began, which may have gone since:
    // only where the drag stops counts, not the groups it passes through.
    void regroupMovedTab(Tab&);
    // The next move is a new drag's (#724). With it go the other highlighted
    // tabs, as they are now: the press selects the tab alone.
    void beginTabDrag(const Tab* = nullptr);
    // The drag ended where the tab can't go: it is selected, back at the place
    // and in the group it was dragged from.
    void takeBackTabDrag(uint64_t id);

    // Compact Mode and Focus Mode (#686, WindowChrome.cpp), as air/OS's: the
    // window's chrome hides until the pointer rests at the window's edge.
    // Compact Mode is remembered for new windows, Focus Mode for a web app's
    // next window; both are in the session. Pop-ups have neither.
    bool compactMode() const { return fCompact; }
    bool focusMode() const { return fFocus; }
    void setCompactMode(bool);
    void setFocusMode(bool);
    void restoreChrome(const summit::WindowSession&);
    // The window's size (#916, WindowSize.cpp): what it opens with, what the
    // person made it since (never a maximized, tiled or full-screen window's),
    // and what an extension or a page asks for, which is not kept.
    const WindowFrame& frame() const { return fFrame; }
    void frameChanged(int left, int top, int width, int height);
    void askSize(double width, double height); // NaN: keep
    void sessionFrame(summit::WindowSession&) const;
    void restoreFrame(const summit::WindowSession&);
    bool chromeHides() const { return fReveal.hides() || fScrolled.Hidden(); }
    // The toolbar went while the page was scrolled down (#732); the pointer
    // is of interest while it may.
    bool chromeScrolledAway() const { return fScrolled.Hidden() && !fReveal.hides(); }
    // Compact Mode or Focus Mode does.
    bool chromeModeHides() const { return fReveal.hides(); }
    // Back, Forward, Reload and the address field are at the top of the
    // vertical tabs' sidebar, with nothing above the page (#1036): not while
    // the sidebar is collapsed nor in Focus Mode, which shows the toolbar.
    bool addressInSidebar() const;
    // Too narrow for more of the sidebar than icons (GNOME's breakpoints).
    void setNarrow(bool narrow);
    bool chromeTracksPointer() const;
    void pageScrolled(const summit::scrollchrome::Position&);
    void showScrolledChrome();
    bool pageFullscreen() const { return fPageFullscreen; }
    summit::ChromeReveal::Shown chromeShown() const;
    // The pointer in the window (its size), and gone from it.
    void chromePointerMoved(double x, double y, double width, double height);
    void chromePointerLeft();
    // Shows hidden chrome at once: before the address field takes the
    // focus, or a menu of the toolbar opens.
    void revealChrome(bool top = true, bool side = false);

    // Spaces (#629, #685, Spaces.cpp, docs/spaces.md), as air/OS's: named
    // sets of tabs. The browser has the list (Browser::spaces); a window
    // shows one space and its strip that space's tabs (and the pinned ones
    // it shares); selecting a tab of another space shows its space. Private,
    // Tor, web app and pop-up windows have none: their strip has every tab.
    bool spacesOn() const;
    const summit::SpaceEntry& activeSpace() const;
    const summit::SpaceEntry& spaceOf(const Tab&) const;
    // Whether the strip shows the tab: always the selected one.
    bool inStrip(const Tab&) const;
    std::vector<Tab*> stripTabs() const;
    std::vector<Tab*> tabsForSpace(const Tab* dragged, const std::string& space) const;
    // Close Unpinned Tabs (#1356): those of the space but the ones on show or
    // with sound, the camera or the microphone. False: there is none.
    // Links (#1363, SpaceLinks.cpp): a space, a folder of pins or a tab group
    // as a Markdown list on the clipboard; the pins of a folder opened.
    void copySpaceLinks(const std::string& space);
    void copyFolderLinks(const std::string& folder);
    void copyGroupLinks(int64_t group);
    void openPinFolder(const std::string& folder);
    bool clearSpace(const std::string& space);
    std::vector<uint64_t> clearableTabs(const std::string& space) const;
    // The pins of the space and the favorites back at their pages (#1357).
    void returnPins(const std::string& space);
    bool leftPins(const std::string& space) const;
    // The commands of both shells (WindowCommands.cpp): whether one would do
    // something now, its label where that changes, and doing it.
    bool commandUseful(std::string_view id) const;
    std::string commandLabel(std::string_view id) const;
    void runWindowCommand(std::string_view id);
    // A space or a folder of pins chosen in the address field; false: PLACE is
    // none ("place:space:ID", "place:folder:ID").
    bool showPlace(std::string_view place);
    // move()'s index for a tab (moving; null for a new one) dropped at a
    // place among the strip's other tabs.
    size_t indexForStrip(size_t stripIndex, const Tab* moving) const;
    // Next and Previous Tab, and Ctrl+1 to 9 (9: the last), in the strip.
    void selectBeside(int direction);
    void selectNumber(int number);
    // The container the space's new tabs open in, 0 for none.
    uint32_t spaceContainer() const;
    // Shows a space: its tab selected last, or a new one in its container.
    // (Asks for the password first when it is locked.)
    void selectSpace(const std::string& id);
    void switchSpace(int direction);
    // A scroll over the tab sidebar, in pixels (fingers) or wheel notches:
    // a sideways swipe switches the space. True when it is sideways, so
    // does not scroll the tabs.
    bool swipeSpaces(double dx, double dy, bool fingers);
    void swipeSpacesEnded() { fSwipe.Ended(); }
    // To another space (not a pinned tab), out of its tiling and group.
    void moveTabToSpace(Tab&, const std::string& space);
    // What is dropped on a space's mark goes there, as one change with an
    // Undo: a pin or a folder, or a tab, with the other highlighted ones when
    // it is one of them. dropsOnSpace: whether it can.
    bool dropsOnSpace(const std::string& pin, const Tab*, const std::string& space) const;
    // before: dropped there on a tab's row, and goes to its place.
    void dropOnSpace(const std::string& pin, const Tab*, const std::string& space, const Tab* before = nullptr);
    // The rest of a drag on a mark that shows its space (ms).
    static constexpr unsigned kShowSpace = 700;
    // A new space, in a colour no other has and with the container of the
    // tab on show: shown, or tab moved into it. False for an empty name or a
    // full list.
    bool newSpace(const std::string& name, const std::string& icon, Tab* moving = nullptr);
    void restoreSpaces(const summit::WindowSession&);
    void sessionSpaces(summit::WindowSession&) const;

    // The profile's pinned tabs (#1030, Pins.cpp), the same in every ordinary
    // window. In private, Tor,
    // web app and pop-up windows, a window has pinned tabs of its own.
    bool pinsOn() const;
    // Whether the tab may make or change one of them: no other place decides.
    bool mayPin(const Tab&) const;
    struct PinRow {
        std::string id, parent;
        int depth = 0;
        bool folder = false, closed = false; // of folders
        bool unread = false;                 // something in a closed folder is
        size_t pages = 0;                    // in a folder and those in it
        Tab* tab = nullptr;                  // null until it is used here
        std::string title, says;             // says: a folder, for a screen reader
        std::string icon, color, url;
        uint32_t container = 0;
    };
    // The tiles that every space shows (a folder is one), and the rows of the
    // space on show with their folders open and closed as in this window.
    std::vector<PinRow> favorites() const;
    std::vector<PinRow> pinRows() const;
    // The pages in a folder and in those in it.
    std::vector<PinRow> pinsInFolder(const std::string& id) const;
    void togglePinFolder(const std::string& id);
    // The pin's tab; made, not loaded, when it has none here. showPin: selected.
    Tab* usePin(const std::string& id);
    Tab* showPin(const std::string& id);
    // What menus and drags do with them: each one change for Undo.
    struct PinCommand {
        enum class Do {
            Favorite, Unfavorite, Into, Out, NewFolder, FolderAround, FolderInside, Up, Down, Space, Name, Icon, Color, Ungroup, Delete,
            Toggle,  // a folder open or closed in this window
            OpenAll, // its pins
            Links,   // on the clipboard
            Place,   // dropped: in space (kFavorites, empty: here), into, before
            PlaceTab // dropped below the pins, before the tab beforeTab (0: last)
        } what = Do::Toggle;
        std::string pin;  // a pin or folder,
        uint64_t tab = 0; // or a tab, which is pinned first
        std::string into, before, space, text;
        uint64_t beforeTab = 0;
    };
    bool pinCommand(const PinCommand&);
    // Whether it can be dropped there; whether the shown tab is in the folder.
    bool canPlacePin(const std::string& pin, const std::string& space, const std::string& into) const;
    bool folderHasSelected(const std::string& id) const;
    // move() for a drag in the strip, or an extension: a pin goes there in
    // every window.
    void moveByUser(Tab&, size_t index);
    // The items for them (PinMenus.cpp), in the menu of a tab and of a folder.
    struct PinMenuItem {
        enum class Ask { Nothing, Name, Icon }; // asked for first: command.text
        std::string label;
        PinCommand command;
        bool enabled = true, checked = false, separator = false;
        Ask ask = Ask::Nothing;
        std::string value; // to start with in what is asked
        std::vector<PinMenuItem> items;
    };
    std::vector<PinMenuItem> pinMenu(const Tab&) const;
    std::vector<PinMenuItem> pinFolderMenu(const std::string& id) const;
    std::string pinFolderTitle(const std::string& id) const;
    bool pinTab(Tab&, bool pinned, const std::string& space = {});
    // What lists of tabs show, in the sidebar's order: also the pins that have
    // no tab here, with a number of their own. here: those on show alone.
    struct ListedTab {
        uint64_t id = 0;
        Tab* tab = nullptr; // null: a pin without one
        std::string title, url;
        uint32_t container = 0;
        bool pinned = false;
        std::string space;
    };
    std::vector<ListedTab> listedTabs(bool here) const;
    // The tab of such a number; a pin's is made. (The tab's own, else.)
    Tab* listedTab(uint64_t id);
    Tab* tabOfPin(const std::string& id) const;

    // "normal", or "popup" for a window an extension opened as one (no tab strip).
    const std::string& type() const { return fType; }
    // Closes without a question (#729): not the person's doing.
    // Until Browser::selectRestored: the tabs added load no page, not even
    // the first, which is selected as long as it is the only one.
    void beginRestoring() { fRestoring = true; }
    bool restoring() const { return fRestoring; }
    void closeWithoutAsking() { fCloseAnswered = true; }
    // A small window (#716): one page and its address, no tabs. What it
    // opens in a tab goes to tabHome(), another window (or this one, when it
    // is not small); it is not part of the saved session.
    bool small() const { return fSmall; }
    Window& tabHome();
    // Whether it stays above other programs' windows (#841).
    bool keepsAbove() const { return fKeepAbove; }
    void setKeepAbove(bool);
    // Whether tabs of other may move here (#733).
    bool takesTabsOf(const Window& other) const;
    void setType(const std::string&);
    // "normal", "minimized", "maximized" or "fullscreen", as the interface reports it.
    const std::string& state() const { return fState; }
    void setState(const std::string&);
    // Text put before the window's title (Firefox's titlePreface).
    void setTitlePreface(const std::string&);
    std::string windowTitlePrefix() const { return (fAttention ? "● " : "") + fTitlePreface; }
    void setAttention(bool requested, bool movingFocus = false);
    // What extensions were last told of type and state.
    std::string fReportedProperties;
    // What extensions were last told of the tab groups (setWindowTabGroups).
    std::string fReportedGroups;

private:
    friend class Browser;
    Window(Browser& browser, uint64_t id, bool isPrivate, bool tor, WindowDelegate* delegate)
        : fBrowser(&browser), fId(id), fPrivate(isPrivate || tor), fTor(tor), fDelegate(delegate) { }
    Browser* fBrowser;
    uint64_t fId;
    bool fPrivate;
    bool fTor;
    WindowDelegate* fDelegate;
    std::string fWebApp, fWebAppName, fWebAppScope;
    std::vector<std::unique_ptr<Tab>> fTabs;
    Tab* fSelected = nullptr;
    uint64_t fSelectionOrder = 0;
    std::vector<uint64_t> recentIDs() const;
    std::vector<uint64_t> cycleIDs() const;
    void switcherChanged();
    RecentTabCycle<uint64_t> fTabCycle;
    guint fSwitcherSource = 0;
    bool fSwitcherShown = false;
    bool fClosing = false;
    // The question before closing (#729): one shows; the person went on, or
    // nobody has to be asked.
    bool fAskingToClose = false, fCloseAnswered = false;
    bool fRestoring = false; // no page is made (beginRestoring)
    bool fSmall = false, fKeepAbove = false, fNarrow = false;
    WindowFrame fFrame;
    int fAskedWidth = 0, fAskedHeight = 0;
    bool keepsSize() const;
    bool fAttention = false;
    // Compact Mode and Focus Mode (WindowChrome.cpp).
    bool fCompact = false, fFocus = false, fPageFullscreen = false;
    summit::ChromeReveal fReveal;
    summit::scrollchrome::Toolbar fScrolled { 80 };
    double fPointerY = -1; // in the window, while the toolbar may go
    guint fChromeSource = 0;
    std::vector<uint64_t> fOpenedBehind;
    // Spaces (Spaces.cpp): the one shown (empty: the first), and whether the
    // strip changed since the delegate was told.
    std::string fSpace;
    bool fStripChanged = false;
    summit::SpaceSwipe fSwipe;
    bool inSpace(const Tab&, const std::string& space) const;
    summit::PageRecord linkOf(const Tab&) const;
    std::vector<summit::BookmarkNode> groupLinks(int64_t group) const;
    void followTabToSpace(const Tab&);
    void stripChanged();
    // What to select when the tab that was at index is gone.
    Tab* tabAfterClose(size_t index) const;
    // The modes, the tabs' place or a full-screen page changed.
    void updateChrome(bool modeChanged = false);
    void setPageFullscreen(bool);
    void timeChrome();
    void noticeBackgroundTab(const Tab&);
    // The tab close() is taking out of the interface: GNOME's tab view asks
    // to close it again from inside that, which must not close it twice.
    Tab* fRemoving = nullptr;
    std::string fType = "normal", fState = "normal", fTitlePreface;
    std::vector<summit::TabTiling> fTilings;
    std::vector<TabGroup> fGroups;
    std::vector<PinFolder> fPinFolders;
    std::vector<summit::groups::Group> coreGroups() const;
    // The innermost group both are in; 0: none.
    int64_t commonGroup(int64_t a, int64_t b) const;
    void pinFoldersChanged();
    bool normalizePinFolders();
    // The profile's pins (#1030). The folders that are closed in this window;
    // what the change going on did to the pins, for its Undo.
    std::set<std::string> fClosedPins;
    std::shared_ptr<summit::PinChange> fPinChange;
    bool fRefreshingPins = false;
    // Pins of the strip still without a tab: a timer makes more.
    bool fPinTabsMade = false, fMorePinsDue = false, fMorePinsNow = false;
    void morePinsSoon();
    // closeTabs leaves nothing to reopen.
    bool fForgetClosed = false;
    void refreshPins();
    void leavePin(Tab&, bool remember);
    bool needsNoTab(const Tab&) const;
    void fitPinTabs();
    void dropTabs(const std::vector<uint64_t>& ids);
    Tab* makePinTab(const std::string& id);
    // One that is not loaded, for Browser::insertTab.
    std::unique_ptr<Tab> unloadedTab(const std::string& url, const std::string& title, uint32_t container);
    Tab* pinAfterClose(const std::string& closed);
    std::vector<PinRow> pinRowsOf(const std::string& space, const std::set<std::string>& closed, const std::string& selected) const;
    bool changePins(const std::string& what, const std::function<bool(summit::PinMap&, const std::vector<summit::SpaceEntry>&)>& change);
    bool changePin(const Tab&, const std::string& what, const std::string& url, const std::string* title, const std::string& pageTitle);
    void titlePin(const Tab&);
    void pinToContainer(Tab& from, Tab& to);
    std::string pinOfClosed(const summit::ClosedPlace&) const;
    void keepPinInSight(const std::string& pin);
    bool pinOfSpace(const Tab&, const std::string& space) const;
    void addPinPlaces(std::vector<PinMenuItem>&, const std::string& pin, uint64_t tab) const;
    void addPinSpaces(std::vector<PinMenuItem>&, const std::string& pin) const;
    void offerUndoChange(const std::string& message);
    // Inside a group operation: no normalizing between its moves.
    bool fGroupsBusy = false;
    void groupsChanged();
    void applyOrder(const std::vector<Tab*>&);
    // closeByUser's Unload and Reset (#632): the selected tab gives way to
    // its neighbour first (a new tab when it is the only one).
    void unloadPinned(Tab&, bool reset);
    // A closed tab as Undo needs it (cleaned: by the clean-up, kept in
    // Recently Cleaned rather than closed tabs; closedSession: its place there).
    struct ClosedPlace {
        summit::PageRecord page;
        uint32_t container = 0;
        bool pinned = false, cleaned = false, awaitsAnswer = false;
        std::string pinTarget, pinTitle, pinID, space;
        uint64_t closedSession = 0;
    };
    // The strip before a change (#724), in memory only.
    struct StripState {
        struct Entry {
            uint64_t key = 0;
            bool pinned = false, selected = false;
            int64_t group = 0, pinFolder = 0;
            std::string pinTarget, pinTitle, pinID, name, icon, space;
        };
        std::vector<Entry> tabs;
        std::vector<TabGroup> groups;
        std::vector<PinFolder> pinFolders;
        // Tabs that were closed then: Redo of a close closes them again.
        std::set<uint64_t> closed;
        // What the change that left this state did to the profile's pins.
        std::shared_ptr<summit::PinChange> pins;
    };
    friend class StripChange;
    summit::ChangeStack<StripState> fChanges;
    summit::SiteSearchMode fSiteSearch;
    summit::SearchSuggestions fSearchSuggestions;
    std::vector<summit::Suggestion> fOwnMatches; // the rows of the text they are asked for
    guint fSuggestSource = 0;
    bool fGoInNewTab = false;
    // Tabs closed in the window, by strip key, and their order (the oldest go).
    std::map<uint64_t, ClosedPlace> fGone;
    std::deque<uint64_t> fGoneOrder;
    // Inside a change; inside one that is not recorded; inside Undo or Redo.
    int fChangeDepth = 0, fQuietChanges = 0;
    bool fApplyingChange = false;
    // Counts changes: the drag's last move, and the change the Undo message is for.
    uint64_t fChangeSerial = 0, fMoveSerial = 0, fMovedKey = 0, fOfferedSerial = 0;
    // The dragged tab's group, and all groups, before the drag.
    int64_t fMovedGroup = 0;
    std::vector<uint64_t> fDragged;
    std::vector<TabGroup> fMovedGroups;
    bool recordsChanges() const;
    StripState stripState() const;
    void applyStrip(const StripState&);
    void stepPins(const StripState&, summit::PinChange& other, bool redo);
    void keepGone(const Tab&, uint64_t closedSession);
    Tab* reopenGone(uint64_t key);
    Tab* findKey(uint64_t key) const;
    // Tabs closed together, with their places (undoClose).
    std::vector<std::pair<uint64_t, size_t>> fUndo;
    void closeTogether(const std::vector<uint64_t>& ids, const std::string& message, bool cleaned = false);
    void closeTogetherAsking(const std::vector<uint64_t>& ids, const std::string& message);
    bool closeOrUnload(Tab&); // closeByUser, once its page was asked
    // Inside the clean-up's close: not recorded as closed tabs.
    bool fCleaning = false;
    summit::OpenerReturn fOpenerReturn;
    int64_t fLastFocused = summit::TabUseNow(); // for a small window
    guint fCleanUpSource = 0;
    int64_t fCleanUpDue = 0;
    void cleanUp();
    // Covered by other windows, suspended or minimised (#619,
    // Browser::setWindowCovered), since when, and whether its pages are
    // treated as not shown now.
    bool fCovered = false, fOccluded = false;
    int64_t fCoveredSince = 0;
    guint fCoverageSource = 0;
    std::unique_ptr<Tab> fPreview;
    uint64_t fPreviewSource = 0;
    int64_t fNextTiling = 1;
    summit::TabTiling* tilingOf(uint64_t tab);
    // Takes tab out of its tiling (ending a tiling of one); the tile beside
    // it, or null.
    Tab* dropTile(Tab&);
    void tilingsChanged();
};

// A change to a window's tabs, from here to the end of the scope: what Undo
// Tab Change (#724) takes back in one step. Changes inside it are part of
// it. With an empty name, a change that is not the person's (a session
// restored, a page closing itself): not recorded.
class StripChange {
public:
    StripChange(Window&, const std::string& what);
    ~StripChange();
    StripChange(const StripChange&) = delete;
    StripChange& operator=(const StripChange&) = delete;

private:
    Window& fWindow;
    bool fQuiet;
};

inline bool Tab::isTor() const { return fWindow->isTor(); }

// What Change Icon… offers at a click (#712); any emoji or letter can be typed.
inline constexpr std::pair<const char*, const char*> kTabIconChoices[] = {
    { "📌", "Pin" }, { "⭐", "Star" }, { "❤️", "Heart" }, { "✅", "Done" }, { "🔥", "Fire" }, { "💡", "Idea" },
    { "💼", "Work" }, { "🏠", "Home" }, { "📚", "Books" }, { "📝", "Notes" }, { "📅", "Calendar" }, { "💬", "Chat" },
    { "🛒", "Shopping" }, { "✈️", "Travel" }, { "🎵", "Music" }, { "🎬", "Film" }, { "🎮", "Games" }, { "🐛", "Bug" },
};

// Called first in main() (#486, #411's rule): Summit as the packages install
// it (in /opt/summit, also inside the AppImage) ignores the variables that
// turn the sandbox off (WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS,
// SUMMIT_NETWORK_SANDBOX=0) unless it was started with --testing, which this
// takes out of argv. A copy run from elsewhere (a build tree) keeps them. The same goes for every testing
// switch src/core/TestingSwitches.h names.
void GateSandboxSwitches(int& argc, char** argv);

// A copy of the arguments, for everything that main() does with them; of the
// process's own only the options' names stay. Called first in main().
char** TakeCommandLine(int argc, char** argv);

// Browser profiles (#157), as air/OS's: each has its own settings, history,
// bookmarks, extensions, cookies and website data, in folders of its own
// (Profiles/<id> under Summit's config, data and cache folders; the
// default profile is Summit's folders themselves, whose profiles.json lists
// them all). Each runs in a Summit process of its own, started with
// --profile=ID, which this takes out of argv (after GateSandboxSwitches):
// the profile's D-Bus name keeps one process per profile, a second start
// handing its windows to the first.
void TakeProfileArgument(int& argc, char** argv);
// --private-url=ADDRESS: a link that a rule of another profile sends to a
// private window of this one (#715). Taken out of argv and wiped there, so that
// the process list does not show it for as long as Summit runs; not a web
// address: left out. The same for the addresses and files beside
// --private-window, which is taken out with them.
std::vector<std::string> TakePrivateURLArguments(int& argc, char** argv);
// For the running Summit's action open-private ("as").
GVariant* StringsVariant(const std::vector<std::string>&);
std::vector<std::string> Strings(GVariant*);
// --automation (WebDriver, docs/linux.md "WebDriver"): takes it from the
// arguments; AutomationRequested() says whether it was there.
void TakeAutomationArgument(int& argc, char** argv);
bool AutomationRequested();
// --safe-mode (#628, docs/linux.md): takes it from the arguments;
// SafeModeRequested() says whether it was there (Browser::safeMode).
void TakeSafeModeArgument(int& argc, char** argv);
bool SafeModeRequested();
// --no-first-run (#647): takes it from the arguments; the first-run setup
// is not shown at this start (Browser::firstRunPending).
void TakeFirstRunArgument(int& argc, char** argv);
bool NoFirstRunRequested();
// This process's profile ("default" without --profile) and its D-Bus name
// (works.airos.Summit, works.airos.Summit.Profile_<id> for the others).
const std::string& CurrentProfileID();
std::string ApplicationID();
// What windows show of their profile: nothing while there is only one.
struct ProfileLabel {
    bool shown = false;
    std::string name;
    uint8_t red = 0, green = 0, blue = 0;
};

// A saved permission's name as Preferences shows it ("Camera").
std::string PermissionLabel(const std::string& permission);
// The ranges Clear History and Website Data offers: label and seconds back
// (0: everything).
struct ClearRange {
    const char* label;
    int64_t seconds;
};
const std::vector<ClearRange>& ClearRanges();
// What a time range means for cookies and data (#1007), and the choice beside it.
inline constexpr const char* kClearRangeText = "For a time range, sites you already used before stay signed in and keep their data, "
    "as do sites you keep signed in. Cached pages and images are always removed entirely.";
inline constexpr const char* kClearUsedBeforeLabel = "Also for sites you already used before";

class Browser {
public:
    // The browser of this process, made by start().
    static Browser& shared();
    // Whether start() was called: another start can ask this one for a window before.
    static bool started();
    // Opens the profile and starts the engine on display, the interface's
    // WPE display (made the engine's primary display). Returns an error
    // message, or "" when it started.
    static std::string start(WPEDisplay* display);
    ~Browser();

    summit::Profile& profile() { return fProfile; }
    void saveProfile(bool removal = false); // ProfileWriter::Schedule()
    sync::Service* syncService() { return fSync.get(); }
    // Saves the profile soon (after changes that come in bursts, as visits).
    void saveSoon();
    // What saveSoon() would write in up to two seconds, now.
    void saveNow();
    // Saves the profile now, then removes from its backup copies what
    // removal removed from it (and deletes the damaged copies): for what
    // was cleared or forgotten (#530). historySince: pages used since then
    // were removed (seconds since the epoch, 0: from all time), so a copy with
    // tabs of that time gets the tabs open now.
    void saveAndScrub(std::function<void(summit::Profile&)> removal, std::optional<int64_t> historySince = { });
    // Remove from history.
    bool removePage(const Tab&, const std::string& url);
    // Removes the history of the last seconds since the epoch (0: all of it,
    // with the recently closed tabs).
    static std::function<void(summit::Profile&)> historyRemoval(int64_t since, int64_t until = INT64_MAX);
    // The open tabs' Back and Forward lead to no cleared page (#915): their
    // lists are emptied, with a site only those that lead to one of its pages.
    // The page that shows stays. Call it before the session is saved.
    void clearTabLists(const std::string& site = {});

    const std::vector<std::unique_ptr<Window>>& windows() const { return fWindows; }
    // tor: a private window with Tor (#556).
    Window& newWindow(bool isPrivate, WindowDelegate* delegate, bool tor = false);
    // The interface's window closed: its tabs (and private session) go.
    void closeWindow(Window&);
    // The interface's window became the active one.
    void windowFocused(Window&);
    void windowLeft(Window&); // it is no longer the active one
    void sharingChanged();
    void updatePictures(Tab&, const Icon*);
    Window* focusedWindow() const { return fFocused; }
    // Show in Folder (ShowInFolder.h); a window says when nothing opened.
    void showInFolder(const std::string& path);
    // Makes a window of the interface (shown, with no tabs yet), for
    // extensions' windows.create; set by the interface.
    std::function<Window*(bool isPrivate)> windowFactory;
    // Whether a window can stay above other programs' (#841): in an X11
    // session. Wayland has no way to ask for it. The interface says it once.
    bool canKeepAbove = false;
    // What the interface calls its settings: core's and common's texts say
    // "Preferences › Privacy", which pages and notices show with this name.
    std::string preferencesName = "Preferences";
    std::string nameSettings(std::string text) const;
    // Preferences shows no row for this one of core's SettingsIndex here.
    bool settingHidden(std::string_view id) const { return id == "small-windows-above" && !canKeepAbove; }
    // While windowFactory runs: the window the new one must not be hidden
    // behind (transient for it), or null.
    Window* openingOver() const { return fOpeningOver; }
    // A window opened from front: over it, when front stays above others.
    Window* openWindowOver(Window* front, bool isPrivate);
    // Opens the Preferences window (the shells set it; MCP preferences show).
    // Opens Preferences, at a page when one is named (air/OS's section ids,
    // "privacy"; the command palette's settings rows, #631; see
    // preferencesPage).
    std::function<void(const std::string& page)> preferencesOpener;
    // The names of the desktop's font families, sorted, each once (the shells
    // set it).
    std::function<std::vector<std::string>()> fontFamilies;
    // Dismiss the initiating settings dialog when the sign-in tab is ready.
    std::function<void()> syncSignInReady;
    // Called whenever a window is made (the KDE interface leaves running
    // without windows, keepRunningForNotifications()).
    std::function<void()> windowCreated;
    // The same for a private window with Tor (the onion page's "Open in a
    // Tor Window", the MCP server).
    std::function<Window*()> torWindowFactory;
    // Lock Private Windows (#430), as air/OS's Window menu and Preferences ›
    // Privacy: private and Tor windows are hidden and their media paused
    // until Unlock in the lock dialog (privateLockShown: the shell shows it,
    // or takes it away); Close Them ends them. They lock after Preferences'
    // minutes without input in Summit's windows (noteInput) and when the
    // desktop's screen saver starts, and close after the longer time.
    // Share (summit#145): File › Share… for the tab's page; a choice of the
    // share menu ("email", "files"; "link" and "text" are the interface's
    // copies) and the page's answer (once; File › Share… has none).
    void sharePage(Tab&);
    // PageCommands.cpp (#740): E-mail Page Address, Jump to Selection, and
    // the selected text for the find field (not called without one).
    void emailPage(Tab&);
    void jumpToSelection(Tab&);
    // The search engine's page for text of the tab's page, in a tab next to
    // it with the same container and Tor circuit.
    void searchFor(Tab&, const std::string& text);
    void selectionForFind(Tab&, std::function<void(const std::string&)> take);
    // Develop › Responsive Design Mode (#155): the tab's state; a changed
    // user agent loads the page again, as in Safari. The interface hears it
    // (WindowDelegate::responsiveChanged).
    void setResponsive(Tab&, ResponsiveState);
    void shareChosen(const std::shared_ptr<ShareRequest>&, const std::string& action);
    void answerShare(ShareRequest&, bool shared);
    void watchShares(Tab&);
    // Remote automation (WebDriver), as air/OS's --automation: on when
    // started with --automation and allowed (a profile of its own, or
    // Preferences › Developer). Its sessions open windows of their own,
    // whose pages the driver controls; no session is restored or saved and
    // no content blocker runs (test pages load as written).
    bool automation() const { return fAutomation; }
    // A session's new page: in a new window, or a tab of the window it uses.
    WebKitWebView* automationView(bool asTab);
    // The driver switched to view's page: its tab selected, its window in front.
    void switchToAutomationView(WebKitWebView*);
    void lockPrivateWindows();
    void unlockPrivateWindows(bool close);
    bool privateWindowsLocked() const { return fPrivateLocked; }
    // Unlocking needs a finger the reader knows where fprintd has one, as
    // air/OS's fingerprint reader: the lock dialog says so and starts
    // verifyPrivateUnlock, whose status it shows (a known finger unlocks).
    bool privateUnlockNeedsFinger() const;
    void verifyPrivateUnlock(std::function<void(const std::string& status)>);
    void noteInput();
    // Locked spaces (#1377, SpaceLocks.cpp). Whether the tab, or what is in
    // that space, may be listed, named or shown now.
    bool mayShow(const Tab&) const;
    bool mayShowSpace(const std::string& space) const;
    bool hasLock(const std::string& space) const;
    // Does it at once, or after the password; not when that isn't given.
    void withSpaceOpen(Window&, const std::string& space, std::function<void(Window&)> then);
    // Locks it now, or asks to give it a lock.
    void lockSpace(Window&, const std::string& space);
    void removeSpaceLock(Window&, const std::string& space);
    void lockAllSpaces();
    // The times were changed in Preferences.
    void scheduleSpaceLock();
    // Reopen Closed Tab: the newest that may show.
    std::optional<ClosedSession> lastClosed();
    bool canReopenClosed() const;
    std::function<void(bool shown)> privateLockShown;

    // Private windows with Tor (#556, docs/tor-windows.md, as air/OS's
    // #330-#332): one ephemeral session for all of them, every request of it
    // through Summit's own tor (TorService) with a circuit per site, names
    // resolved by tor, nothing before tor is connected (the engine's
    // webkit_summit_network_session_set_tor). tor runs while there are Tor
    // windows; they end the session with the last of them.
    static constexpr const char* kTorPageURL = "summit:tor";
    const TorState& torState() const;
    // Preferences › Privacy › Tor (tor.json in the profile's folder).
    const summit::tor::Settings& torSettings() const { return fTorChoices; }
    void setTorSettings(const summit::tor::Settings&);
    // New Tor Connection for This Site: the tab's site gets new circuits,
    // and the tab loads again through them.
    void newTorConnection(Tab&);
    // A Tor window showing url (the start page when empty).
    Window* openInTorWindow(const std::string& url);
    // The onion button: the tab's site's .onion address, in this Tor tab or
    // in a Tor window.
    void openOnionLocation(Tab&);
    // tor again (the Tor page's Try Again).
    void restartTor();
    // A tab showing url (empty: the start page) at the end of window; its page
    // is made even when it is not selected (extensions' tabs.create).
    Tab& openTab(Window&, const std::string& url, bool select, uint64_t openerCommand = 0, uint32_t container = 0,
        const std::string& sessionState = {});
    // The engine's containers changed (contextualIdentities, #528): the
    // list again; a removed container's tabs close and its session goes.
    void containersChanged(const std::string& event, uint32_t container);
    void setOpener(Tab& tab, const Tab& opener) { tab.fOpenerId = opener.fId; }
    // Shows url in the tab exactly (no search, no keywords). An extension's
    // page gets a page made for that extension, a web page a normal page.
    // entered: the person's own (typed, a bookmark, another application), which
    // the address field shows at once; else for a page or an extension.
    void navigate(Tab&, const std::string& url, bool entered = true);
    // Every load of an address in a tab's page goes through this one.
    void loadIn(Tab&, const std::string& url, const std::string& entered = {}, bool onward = false);
    // The tab's address, once its page has another.
    unsigned takeAddress(Tab&, const std::string& url);
    // The windows and tabs of the last session, for the interface to make
    // windows for (restoreSession setting), or an empty list.
    std::vector<summit::WindowSession> savedSession() const;
    void saveSession();
    // Summit quits: the session is saved as it is now, and closing the
    // windows afterwards leaves it so.
    void quit();
    bool quitting() const { return fQuitting; }

    WebKitWebContext* context() const { return fContext; }
    WebKitNetworkSession* session(bool isPrivate, bool tor = false, uint32_t container = 0);
    // Offline: for a page of Summit's own that loads nothing.
    enum class SessionKind { Profile, Container, Private, Tor, OffTheRecord, Offline };
    WebKitNetworkSession* makeSession(SessionKind, uint32_t container = 0);
    // What it was made as, also once its last window has closed and
    // fPrivateSession or fTorSession is empty or another one.
    static bool madeAs(WebKitNetworkSession*, SessionKind);
    // The container it was made for, 0 for none.
    static uint32_t containerOf(WebKitNetworkSession*);
    WebKitNetworkSession* session(const Tab& tab) { return tab.fOtr ? tab.fOtr->session : session(tab.fPrivate, tab.isTor(), tab.fContainer); }
    // The profile's own sessions made so far: the normal one and each
    // container's (#528). Settings and site choices go to all of them.
    std::vector<WebKitNetworkSession*> profileSessions() const;
    // Clearing also reaches containers with data from previous runs.
    std::vector<WebKitNetworkSession*> sessionsForClearing();
    // The sessions of the off-the-record visits there are now (#345):
    // settings that private sessions get reach them too.
    std::vector<WebKitNetworkSession*> offTheRecordSessions() const;
    // Containers (#528, Firefox's contextualIdentities, as air/OS's): the
    // list in <data>/containers/containers.json (Firefox's four for a new
    // profile), each with its data in <data>/containers/<id>.
    struct Container {
        uint32_t id = 0;
        std::string name, color, icon;
    };
    const std::vector<Container>& containers() const { return fContainers; }
    const Container* findContainer(uint32_t id) const;
    // The profile's spaces in order (#685, Spaces.cpp), never none, and
    // their editing: each tells every window (WindowDelegate::spacesChanged)
    // and is false when nothing changed. An empty id is the default space,
    // saved once it is edited. The last space is not removed; a removed
    // one's tabs go to the first.
    const std::vector<summit::SpaceEntry>& spaces() const;
    bool renameSpace(const std::string& id, const std::string& name, const std::string& icon);
    // "Close tabs not used for" in it (#1361): one of kCloseUnusedChoices, or
    // -1 as in Settings.
    bool setSpaceHours(const std::string& id, int hours);
    bool setSpaceColor(const std::string& id, const std::string& color);
    bool setSpaceTheme(const std::string& id, const summit::SpaceTheme&); // without colours: none
    bool setSpaceContainer(const std::string& id, uint32_t container);
    bool moveSpace(const std::string& id, int direction);
    bool removeSpace(const std::string& id);
    // Delete Space, from a window's menu: it can be undone there for a while.
    void deleteSpace(Window&, const std::string& id);
    // After the profile's list changed (an edit, sync).
    void refreshSpaces();
    // Firefox's colour code for a container colour ("#37adff" for blue).
    static std::string containerColorCode(const std::string& color);
    // Containers the browser manages itself (#634, #635, core/ContainerRules.h;
    // Containers.cpp). A temporary container: removed with its data once no
    // tab holds it and no closed tab of it can be reopened (2 minutes).
    bool isTemporaryContainer(uint32_t id) const;
    // A new temporary container: a random two-word name unlike the others',
    // a random colour; 0 when none could be made (it says why in a notice).
    uint32_t newTemporaryContainer();
    // A new tab in choice (a container's id, kNewTabsNoContainer, or
    // kNewTabsTemporary for a new temporary container) showing url (empty:
    // the start page), after after; null when the container could not be made.
    Tab* openInContainer(Window&, int64_t choice, const std::string& url = {}, Tab* after = nullptr, bool select = true);
    // New Tab, Ctrl+T, the + button: a tab in the container Preferences ›
    // Containers › New tabs open in chose; private, Tor and app windows' new
    // tabs have none.
    Tab& openNewTab(Window&);
    // The tab menu's Reopen in ▸: the tab's address in a new tab of choice
    // beside it, which replaces it (its data stays in the old container).
    void reopenInContainer(Tab&, int64_t choice);
    // The tab menu's Always Open This Site in ▸: the tab's site
    // (ContainerRuleSite) opens in container from now on, 0: in any; the
    // tab moves there now.
    void alwaysOpenSiteIn(Tab&, uint32_t container);
    // The container the rule of the tab's site names, 0 for none; the site, "" for a page that has none.
    uint32_t siteRuleContainer(const Tab&) const;
    static std::string containerRuleSite(const Tab&);
    // Preferences › Containers (#634, #635). Through the engine
    // (contextualIdentities events follow). create: the new id, 0 when it
    // could not be made; error: why (the disk may be full, #1056: nothing
    // changed then).
    uint32_t createContainer(const std::string& name, const std::string& color, const std::string& icon, std::string* error = nullptr);
    bool updateContainer(uint32_t id, const std::string& name, const std::string& color, const std::string& icon, std::string* error = nullptr);
    // Its tabs close, its data goes.
    bool removeContainer(uint32_t id, std::string* error = nullptr);
    // A site (a host name, ContainerRuleHost) that always opens in container
    // (0: the rule goes); false when nothing changed or host is not usable.
    bool setContainerRule(const std::string& host, uint32_t container);
    void setNewTabContainer(int64_t choice);
    // Each container's website data (bytes, by id), measured; and a
    // container's cleared (then done).
    void containerDataSizes(std::function<void(std::map<uint32_t, uint64_t>)> done);
    void clearContainerData(uint32_t id, std::function<void()> done);
    // A history of a container's own (#1318, ContainerHistory.cpp). The one that
    // a tab's pages are looked up in, the profile's or its container's (its
    // history and typedRedirects), and the only way to change it: change is not
    // called for a tab that records nothing.
    const summit::Profile& historyOf(const Tab*) const;
    bool changeHistory(const Tab&, const std::function<bool(summit::Profile&)>& change);
    summit::FormHistory& formHistoryOf(const Tab&);
    // The values typed into forms, the containers' own too.
    size_t formHistoryCount() const;
    // Those last used since then, of the profile (container 0), of one container, or all.
    void clearFormHistory(int64_t since = 0, std::optional<uint32_t> container = std::nullopt);
    void flushFormHistory();
    bool hasOwnHistory(uint32_t container) const;
    // The profile's first, then the containers' own.
    std::vector<summit::HistorySource> historySources() const;
    // On, empty at first; and off, its pages added to the profile's or deleted.
    // Why not, or nothing.
    std::string giveOwnHistory(uint32_t container);
    std::string endOwnHistory(uint32_t container, bool merge);
    // What Preferences says of it, on or off; and before it ends, which it does
    // without a question when it is empty (then this is).
    std::string ownHistoryText(uint32_t container) const;
    std::string endOwnHistoryText(uint32_t container) const;
    // What deleting the container takes.
    std::string deleteContainerText(uint32_t container) const;
    // Clear History's choices (ClearChoices::historyOf), all of them first; none
    // while there is only the profile's.
    std::vector<std::pair<std::optional<uint32_t>, std::string>> clearHistoryChoices() const;
    // Their pages. container: only that one's; else all of them, not the profile's.
    void clearOwnHistories(int64_t since, int64_t until, std::optional<uint32_t> container = std::nullopt);
    // Safe Mode (#628, --safe-mode, SafeModeRequested()): one new window, the
    // last session kept (not overwritten) until restored, no extensions
    // loaded until turned back on. The interface asks once, at its first
    // windows, whether this start is one (then opens one new window and
    // shows safeModeNotice in it).
    bool takeSafeModeStart();
    // The saved session's windows open (the first windows after Safe Mode's
    // start was used elsewhere): it is the open windows' from now on.
    void savedSessionOpened();
    // The start's first window, where the last session does not come back (#916).
    void takeLastFrame(Window&);
    void giveFirstSize(Window&);
    // The window being made is an ordinary one, not an extension's or a small one.
    bool openingOrdinary() const { return fOpeningOrdinary; }
    bool fOpeningOrdinary = false;
    // Before a page or window that something else than an ordinary start opens
    // (a link of another program, --new-window): the last session's windows,
    // when Preferences reopen them and no normal window is open. Without this
    // the new window would become the session and those tabs be lost (#978).
    // True when they opened.
    bool openLastSessionFirst();
    // The page an extension sets for the start (chrome_settings_overrides):
    // beside the last session, not in place of it, and not again when one of
    // the session's tabs is on its site. False without a session.
    bool openLastSessionWith(const std::string& startPage);
    // Whether the network process may write a file there: its sandbox lets it
    // into the folder that was the one for downloads at the start.
    bool networkWrites(const std::filesystem::path& target) const;
    // A folder it can write to, for a file that is moved to its place after.
    std::filesystem::path networkFolder() const;
    // As that, for a new window asked for while only private windows or web
    // apps' are open: not when this run had normal windows already (they were
    // closed on purpose and are in Recently Closed).
    bool openWaitingSession() { return !fSessionTaken && openLastSessionFirst(); }
    // A new normal window, after the waiting session's; null without one.
    Window* newNormalWindow();
    // For a sidebar's import (#1039, SidebarFile.cpp).
    Window* windowForImport(uint64_t id);
    void pinsEdited();
    void openImported(Window&, const std::vector<summit::importing::StoredSidebar::OpenTab>&, uint64_t mark);
    void closeImported(uint64_t mark);
    bool safeMode() const { return fSafeMode; }
    // What Safe Mode still keeps off, with a button for each ("Restore Last
    // Session", "Turn Extensions Back On"), in window's notice bar.
    void showSafeModeNotice(Window&);
    // The interface makes a window of a saved session.
    std::function<void(const summit::WindowSession&)> sessionWindowOpener;
    // The windows of a saved session; false: it has none with a tab. step: with
    // very many tabs the one in front opens at once and the others after it,
    // one at a time, so that the window answers meanwhile (#1311).
    bool openSessionWindows(std::vector<summit::WindowSession> session, bool step);
    bool restoringWindows() const { return !fWindowsToRestore.empty(); }
    // Those that are left, at once: for what counts on all of them.
    void finishRestoring();
    // The session when it was made already (null otherwise).
    WebKitNetworkSession* existingSession(bool isPrivate) const { return isPrivate ? fPrivateSession : fSession; }
    WebKitNetworkSession* existingTorSession() const { return fTorSession; }
    // The proxy and the secure DNS of a session's pages, for a request that
    // Summit makes on their behalf. One that sends nothing for the Tor
    // windows' session.
    RequestRoute requestRoute(WebKitNetworkSession*);
    // The answer of a sign-in dialog. One for a proxy also serves the
    // session's requests that Summit makes itself.
    void signIn(WebKitAuthenticationRequest*, const std::string& user, const std::string& password);
    // Who asks, for the question's words (core/HttpSignIn.h).
    static summit::httpsignin::Request signInRequest(WebKitAuthenticationRequest*);
    // Its Cancel. A page that a proxy does not let through says so (#882).
    void cancelSignIn(WebKitAuthenticationRequest*);
    // The http page came after https had failed: the proxy took the answer.
    void proveProxyAnswer(Tab&);
    // Summit's privacy protections (#483).
    Protections& protections() { return *fProtections; }
    // Saved passwords of web forms (#487).
    Passwords& passwords() { return *fPasswords; }
    Passkeys& passkeys() { return *fPasskeys; }
    Vpn& vpn() { return *fVpn; }
    // The VPN's state changed (Vpn); exitChanged: pages' traffic now leaves
    // elsewhere. vpnSettingsChanged: the button or the network lock was
    // turned on or off.
    void vpnChanged(bool exitChanged);
    void vpnSettingsChanged();
    // Missing video codecs: what is said, and installing them.
    VideoCodecs& videoCodecs() { return *fVideoCodecs; }
    // A window to say something about this computer in (VideoCodecs.cpp).
    WindowDelegate* noticeWindow();
    // The network lock (#419): why loading is paused, or empty; going on
    // without the VPN (the paused page's button).
    const std::string& networkPaused() const { return fNetworkPaused; }
    void continueWithoutVpn();
    AutoFill& autoFill() { return *fAutoFill; }
    // Beside a choice that clears form values (#1321): that sync deletes them on
    // the other devices too, or nullptr.
    const char* formsSyncedText() const;
    // Fraudulent and malicious website warnings (#150, #483).
    SafeBrowsing& safeBrowsing() { return *fSafeBrowsing; }
    // The Privacy Report's page (#342, #483).
    static constexpr const char* kPrivacyReportURL = "summit:privacy-report";

    // Preferences › Privacy › Clear History and Website Data (#483): what was
    // recorded since (seconds since the epoch; 0: everything) in the normal
    // session. done(error) on the main loop ("" when it went).
    // For a range, cookies and data go by site: core's SiteForgetting.h says which.
    // History goes from the profile's backup copies too.
    // Something chosen to be cleared that is not all gone: a quit waits for
    // it, and with an entry in clear-at-start.json (QuitClearing.h) the next
    // start does it again, also after a crash or a kill. Ends with its last
    // holder.
    struct Clearing {
        Browser& browser;
        std::optional<uint64_t> note;
        int errors; // fClearingErrors when it began
        summit::quitclearing::Pending::Clearing what;
        std::shared_ptr<void> pages { }; // that wait for it at the start
        ~Clearing();
    };
    struct ClearChoices {
        bool history = true, cookies = true, cache = true, downloads = false;
        // For a time range: the data of sites used before it too (#1007).
        bool usedBefore = false;
        // Only this container's own history, or the profile's (0); none: all.
        std::optional<uint32_t> historyOf { };
    };
    // left: one an earlier run did not finish, done again (clearLeftOver).
    void clearBrowsingData(int64_t since, const ClearChoices&, std::function<void(const std::string& error)> done, std::shared_ptr<Clearing> left = { });
    // The sites noted as used or bounced through go with the history and the
    // data, once those are cleared.
    void clearBounces(int64_t since, std::function<void()> done);

    // The shield panel (#319, #483). The site its choices are kept for
    // (registrable domain of a web page, "" for other pages).
    static std::string shieldSite(const Tab&);
    // Whether the tab's site choices can be changed: web pages of normal
    // windows (a private window's choices would be written to the profile).
    bool shieldEditable(const Tab&) const;
    // A change from the panel (Profile.h ApplyShieldChange: permission and
    // state) for the tab's site: saved, given to the engine, and the page
    // loads again with it.
    void changeShield(Tab&, const std::string& permission, int32_t state);
    // Forget This Site (#328): its cookies, storage and cache, its history,
    // downloads list entries and every choice the profile keeps for it
    // (saved passwords stay); its open pages load again.
    // The whole site with every host under it ("example.com" for
    // mail.example.com), as its data and history are kept; "" for none.
    static std::string siteToForget(const Tab&);
    void forgetSite(const std::string& site, std::shared_ptr<Clearing> left = { });
    // What the question before it says is removed.
    std::string forgetSiteText(const std::string& site) const;

    // Per-site scripts and HTTPS-Only (the shield, #319, #343, #483), as the
    // profile's choices say for url's site: whether its pages run no
    // JavaScript, and the https address a main-frame navigation of the tab to
    // an http one goes to instead (core/HttpsOnly.h: Preferences' HTTPS-Only
    // and the site's own Only HTTPS switch, always in a Tor window), or nullopt.
    bool siteScriptsOff(const std::string& url) const;
    std::optional<std::string> httpsOnlyAddress(const Tab&, const std::string& url) const;
    // Whether HTTPS-Only applies to url's site: the shield's choice for it,
    // else Preferences'; and to the tab's page, a Tor window's always.
    bool siteHttpsOnly(const std::string& url) const;
    // What an address that was typed loads (#1016). offer: the http address the
    // failure page offers when it stays https because its host has had it.
    std::string addressToLoad(const summit::Address&, bool tor, std::string& offer) const;
    bool siteHttpsOnly(const Tab&) const;
    // Whether the HTTPS-Only page's Continue let the http pages of the tab's site through.
    bool siteHttpContinued(const Tab&) const;
    // Whose answers count for the tab, or for what a session loads.
    static summit::BrowsingKind kindOf(const Tab&);
    static summit::BrowsingKind kindOf(WebKitNetworkSession*);
    // The answers given in windows of the kind go with the last of them (off
    // the record tabs are of the private kind).
    bool kindOpen(summit::BrowsingKind) const;
    void forgetAnswersUnlessOpen(summit::BrowsingKind);

    // Certificate exceptions (#409, #483): certificates the person chose to
    // trust for a host although they failed verification ("Continue" on the
    // warning), kept in the profile for a week (TrustedCertificateLifetime)
    // in normal windows, until the private session ends in private ones.
    // The list drops lapsed ones. A removed certificate is refused again at
    // Summit's next start: the engine cannot take an allowed one back.
    std::vector<summit::TrustedCertificate> trustedCertificates();
    // The shield panel's View Certificate, as air/OS's Connection security
    // window: a heading ("Connection is encrypted and verified") and the
    // page's certificate (issued to and by, names, validity, SHA-256).
    // Empty when the page has none (not https).
    struct CertificateSummary {
        std::string heading, text;
    };
    CertificateSummary certificateSummary(Tab&);
    // The certificate authorities added to this computer (#1058), whether
    // Summit trusts them or not.
    size_t localAuthorityCount() const;
    void removeTrustedCertificate(const std::string& host, const std::string& sha256);
    void removeAllTrustedCertificates();

    // A click or key press in a page, or an address typed: what tells a
    // page's own downloads from those the user asked for (#436).
    void noteUserGesture() { ++fGestures; }
    // The same, from a page's own input (a click or key press in view): the
    // user acted on the page's site (bounce tracking, #326).
    void noteUserGesture(WPEView* view);
    // The registrable domain of an http(s) address ("" for others).
    static std::string webSite(const std::string& url);
    // Bounce tracking (#326): the site's cookies, storage and cache go.
    void forgetSiteData(const std::string& site);

    // Preferences › Site Permissions (#485): the saved answers, and removing one.
    struct SavedPermission {
        std::string permission, origin;
        std::string site; // the origin as shown: "b.example on a.example" for a site pair
        bool allowed = false;
        int64_t until = 0; // seconds since the epoch; 0: until removed
    };
    std::vector<SavedPermission> savedPermissions();
    void removeSavedPermission(const std::string& permission, const std::string& origin);
    void removeAllSavedPermissions();

    // The once-a-day update check (#481), when Preferences allow it; now:
    // at once (Help › Check for Updates).
    // asker: the window whose Check for Updates… asked (as air/OS's menu
    // item): it is told the outcome, up to date or not checked too.
    void checkForUpdates(bool now = false, Window* asker = nullptr);
    // The last check's outcome (MCP updates): the installed package's
    // version, a newer release and its page, or why there was no answer.
    struct UpdateStatus {
        bool checking = false;
        std::string installed, latest, page, error;
        int64_t checkedAt = 0;
    };
    const UpdateStatus& updateStatus() const { return fUpdateStatus; }
    WPEDisplay* display() const { return fDisplay; }

    // Settings shown in Preferences (profile fields) applied to every page.
    void applySettings();
    // Middle-click autoscroll (#718): the setting, off until chosen since the
    // button pastes here, and whether the engine has it.
    bool autoscrolls() const;
    static bool canAutoscroll();
    // Accessibility aids (as air/OS's View menu and Preferences › Browsing),
    // the profile's: caret browsing (F7), zooming text only, pages' reduced
    // motion and more contrast (their prefers-reduced-motion and
    // prefers-contrast media queries), and overriding pages' colours (light
    // text on black, a user style sheet in every frame). Saved and applied
    // to every page at once.
    enum class Aid { CaretBrowsing, ZoomTextOnly, ReduceMotion, IncreaseContrast, OverrideColors };
    bool aid(Aid) const;
    void setAid(Aid, bool on);
    // From a page's input method: the caret is in a text field.
    void textFieldFocused();
    // The smallest text size pages get, in pixels (0: none).
    void setMinimumFontSize(int pixels);
    // The system's name servers (secure DNS's Automatic mode, #484).
    static std::vector<std::string> systemNameServers();
    // Hardened mode (#456, WebKit's Lockdown Mode: no JIT, WebAssembly, WebGL,
    // WebGPU, Web Audio, WebRTC and more) for a tab's site. Always on in Tor
    // windows.
    summit::Profile::Hardening hardeningFor(const Tab&) const;
    void updateFamiliarHosts();
    // The engine's site icons go with the history (SiteIconStore.h).
    void clearSiteIcons(std::function<void()> done = { });
    // Clearing that nothing is noted for: the quit waits only.
    std::shared_ptr<Clearing> holdQuit();
    // Called when a quit takes a moment: the windows go, the process finishes.
    std::function<void()> quitTakesTime;
    // Another start that comes while Summit quits: true, and what it asked
    // for is opened by a new Summit once this one has let go of the profile
    // (startNext, at main's end).
    static bool leaveToNextStart(const std::vector<std::string>& arguments);
    static void startNext();
    // Turns it on or off for the site of the tab's page (normal windows only:
    // the choice is kept in the profile) and loads the page again.
    void setSiteHardened(Tab&, bool on);
    // The page's own answer for media that play by themselves (#730), none
    // for Preferences'. Setting it loads the site's pages again.
    std::optional<bool> siteAutoplay(const Tab&) const;
    void setSiteAutoplay(Tab&, std::optional<bool> allowed);
    // Zoom of a tab's page (and remembered for its site in normal windows).
    void setZoom(Tab&, double zoom);
    // The tab's zoom given to its page: times its site's Page Tweaks text
    // size (#637).
    void applyZoom(Tab&);
    void zoom(Tab&, int direction); // +1 in, -1 out, 0 back to 100 %
    void setMuted(Tab&, bool muted);
    // A tab of any window by its id.
    Tab* findTab(uint64_t id) const;
    // Mute All Tabs (#1367; again: unmutes those it muted) and Pause All
    // Media, in every window; how many tabs. WindowCommands.cpp.
    bool allMuted() const;
    size_t muteAll();
    size_t pauseAll();
    // Freezing tabs hidden for a while (#617, core TabFreezing.h): asks the
    // engine to freeze or wake tabs whose time came and sets a timer for the
    // next. Runs with every budget check, the engine's answers, the timer and
    // the preference (profile().freezeHiddenTabs).
    void updateFreezing();
    // Covered windows (#619): the front end says whether the window is
    // hidden from view, covered entirely by other windows, suspended by the
    // compositor or minimised. After a second its pages stop drawing
    // (WindowDelegate::setPagesOccluded), as a minimised window's do on
    // air/OS, unless a page of it captures, plays in Picture in Picture, the
    // browser is under WebDriver or MCP tools worked in the last minute; they
    // draw again at once when it is uncovered. SUMMIT_COVERED_DRAWING=1 keeps
    // drawing; SUMMIT_COVERAGE_TRACE=1 prints each change.
    void setWindowCovered(Window&, bool covered);
    // An MCP tool call reached the main loop: covered windows draw for a
    // minute (the tools read and capture the pages).
    void noteMcpRequest();
    // A link of a scheme another application opens (mailto:, tel:, magnet:,
    // zoommtg:...): opened in the desktop's application for it, after asking,
    // unless the site was always allowed (#437). userGesture: a click, not a
    // page's own script. typed: not the page's link but an address the
    // browser was given (the address field, a bookmark, an extension): asked
    // about without naming the page, and never remembered.
    void openExternal(Tab&, const std::string& url, bool userGesture, bool typed = false);
    // Whether the decide-policy hook hands the address to openExternal.
    static bool isExternalLink(const std::string& url);
    // Pauses (MUTED), resumes (ACTIVE) or stops (NONE) the page's capture.
    void setCapture(Tab&, Capture, WebKitMediaCaptureState);
    // The capture menu's "Always Ask on This Site" (#439): whether the page's
    // origin has saved camera, microphone or screen answers, and forgetting
    // them (the capture goes on; the next request asks again).
    bool hasCaptureAnswers(const Tab&);
    void forgetCaptureAnswers(const Tab&);

    // start: who wants it, for a page that would send a form again (#912).
    void reload(Tab&, bool bypassCache = false, summit::LoadStart start = summit::LoadStart::Person);
    void stop(Tab&);
    void goBack(Tab&, summit::LoadStart start = summit::LoadStart::Person);
    void goForward(Tab&, summit::LoadStart start = summit::LoadStart::Person);
    // The pages behind (back) or ahead of the tab's current one, nearest
    // first, for the Back and Forward buttons' lists (as air/OS's): each
    // with its offset for goToHistoryOffset (-1 the previous page).
    struct HistoryEntry {
        std::string title, url;
        int offset = 0;
    };
    std::vector<HistoryEntry> historyEntries(const Tab&, bool back, int limit = 15) const;
    void goToHistoryOffset(Tab&, int offset);
    // Makes the tab's page (again) when it has none, as for showing it.
    void ensurePage(Tab&);
    // Lets go of the tab's page, keeping its history (it loads again when
    // shown). Not one that plays or captures, unless the person said so (anyway).
    void discard(Tab&, bool anyway = false);
    // Unload Tab (#919), in the tab menu, Task Manager and the notice about a
    // busy tab: when something would end with a page (typed text, a call,
    // sound), a window names it and asks once for all of tabs (ask: another
    // than the first tab's, as WindowDelegate::confirm). done: how many were
    // unloaded, not called after Cancel.
    using AskUser = std::function<void(const std::string& title, const std::string& message, const std::string& accept,
        std::function<void(bool)> answer)>;
    void unloadByUser(const std::vector<uint64_t>& tabs, std::function<void(size_t unloaded)> done = { }, AskUser ask = { });
    // Unload Other Tabs, a group's: such tabs and those on screen stay, and
    // the window says how many were unloaded and how many stay awake.
    void unloadTabs(Window&, const std::vector<uint64_t>& tabs);
    // Pins or unpins the tab: pinned tabs come first in their window.
    // An ordinary window's pins are the profile's (Window::pinTab).
    void setPinned(Tab&, bool pinned);
    // The same for the tab alone, at its pin's address: the profile's pins
    // stay as they are.
    void markPinned(Tab&, bool pinned, const std::string& target = {});
    // The profile's pins changed: in all windows (#1030, Pins.cpp).
    void pinsChanged();
    void loadPins();
    void fitPinsForSaving();
    // The windows to open of the saved session (fProfile.windows is as older
    // versions read it, with a tab for every pin).
    std::vector<summit::WindowSession> openableSession() const;
    const summit::PlacedPin* placeOfPin(const std::string& id) const;
    // A container's name, empty for a temporary one; and its number, 0 for none.
    std::string containerName(uint32_t id) const;
    uint32_t containerNumber(const std::string& name) const; // also by an earlier name
    std::map<uint32_t, std::string> containerNames() const; // without temporary ones
    // Where the pin opens (summit::ContainerOfPin): kUnknownContainer asks first.
    uint32_t containerOfPin(const std::string& id) const;
    // A tab of the saved session (window's index'th) as it was: pinned,
    // with its pinned page and own name, and its last use (#632, #633).
    void restoreTab(Tab&, const summit::WindowSession& window, size_t index);
    // Preferences › Tabs changed (profile.tabPreferences): the lists of tabs
    // and the clean-up timers follow.
    void tabPreferencesChanged();
    // Recently Cleaned (#633, profile.recentlyCleaned): the latest for a menu
    // (ArchiveID and name), and one opened again in its space, which takes it
    // out. The page with all of them is summit:archive (#1355).
    std::vector<std::pair<std::string, std::string>> cleanedMenu() const;
    void reopenCleaned(Window&, const std::string& id);
    // Moves the tab, with its page, into another window of the same kind (at
    // index, clamped); false when it cannot go there.
    bool transferTab(Tab&, Window& target, size_t index);
    // Merge All Windows, Move Tab to Window and to Profile (#733,
    // MoveTabs.cpp): the windows (id, "Selected tab and 3 more tabs") and
    // profiles (id, name) a tab can go to; moving it there; every tab of the
    // other windows of into's kind, at its end (how many).
    struct TabTarget {
        std::string id, label;
    };
    std::vector<TabTarget> windowsForTab(const Tab&) const;
    std::vector<TabTarget> profilesForTab(const Tab&) const;
    bool moveToWindow(Tab&, uint64_t window);
    // Loads its address there and closes it here; "" or why not.
    std::string moveToProfile(Tab&, const std::string& profile);
    // Files and links dropped on a window (#734, Drops.cpp): the addresses
    // in text dropped (none when it is not one); opening them in new tabs
    // from index on, the first one shown, and an extension's package as
    // Install from File does (how many). fromSummit: dragged out of Summit,
    // where a page may have chosen them: no files.
    static std::vector<std::string> droppedAddresses(const std::string& text);
    size_t openDropped(Window&, const std::vector<std::string>& urls, size_t index, bool fromSummit);
    bool canMergeWindows(const Window& into) const;
    // Starting (#728, Startup.cpp). setStartPages: false when a word is not
    // an address. selectRestored: once a restored window has its tabs, the
    // one that shows, and the pages to open at the start. takeStartPages:
    // those pages, once, for a start that restores nothing.
    StartChoice startChoice() const;
    void setStartChoice(StartChoice);
    std::string startPagesText() const;
    bool setStartPages(const std::string& text);
    std::vector<std::string> takeStartPages();
    void openStartPages(Window&, const std::vector<std::string>& pages, size_t from, bool select);
    void selectRestored(Window&, size_t selected);
    // Its tabs are there: this one shows, and only what is on screen loads.
    void showRestored(Window&, Tab& shown);
    // Before closing (#729, Closing.cpp): false when there is nothing to
    // ask; then: the person goes on (close again, which asks no more).
    bool askBeforeClosing(Window&, std::function<void()> then);
    bool askBeforeQuitting(std::function<void()> then);
    void closeGroupAsking(Window&, int64_t group);
    // Asks the tabs' pages whether they may go (their beforeunload), and the
    // person once for all of those that want a question (#1306). False when
    // no page is there to be asked; then: nothing speaks against it.
    bool askPages(Window&, const std::vector<uint64_t>& ids, std::function<void()> then);
    // Mute Site (#730, SiteSound.cpp).
    bool canMuteSite(const Tab&) const;
    bool siteMuted(const Tab&) const;
    void setSiteMuted(const std::string& url, bool mute);
    // A new tab's sound and its mark, before its page is made.
    void startSiteMute(Tab&);
    void applySiteMute(Tab&);
    // Memory Saver (#735) after its setting changed; Unload Tabs of a group.
    void memorySettingsChanged();
    void unloadGroup(Window&, int64_t group);
    size_t mergeWindows(Window& into);
    // The tab that already shows url (#731, tabPreferences.switchToOpen):
    // selected in place of opening it, for a link source follows (null: a
    // link from another application). False when there is none.
    bool switchToOpenTab(const std::string& url, uint32_t container, Tab* source);
    // Links from other applications (and a web app's to other sites): each
    // in the tab that shows it, else in a normal browser window, shown. That
    // window, or null.
    // routed: by the rules for links (#715), and to a small window.
    Window* openFromOutside(const std::vector<std::string>& urls, bool routed = true);
    // Where links open (#715, core's LinkRouting.h, LinkRouting.cpp). A link
    // of another application, opened by the rules; one followed in tab to
    // another site; and the address to load instead of url, if any.
    bool routeOutside(const std::string& url);
    bool routeFollowed(Tab&, const std::string& url, bool select);
    std::optional<std::string> rewrittenAddress(const std::string& url) const;
    // Small windows (#716): for an address (empty: a blank page, to search
    // from), for a tab with its page, and back to a tab.
    Window* openSmallWindow(const std::string& url, bool isPrivate, uint32_t container);
    bool canBeSmall(const Tab&) const;
    void moveToSmallWindow(Tab&);
    // space: the one it goes to ("": the one shown there).
    void openInMainWindow(Window& small, const std::string& space = {});
    // Small windows nobody used for the hours in Preferences close (#1371).
    void scheduleSmallWindows();
    // The page's start or end (Scroll to Top and Bottom, #717).
    void scrollToEnd(Tab&, bool bottom);
    // Draws a tab's chosen icon (#712), an emoji or letters: the front end's.
    std::function<Icon(const std::string& text)> drawTabIcon;
    // What a closed tab leaves: its page, back/forward list, name and icon;
    // and the name and icon back.
    summit::PageRecord closedPage(const Tab&) const;
    void restoreName(Tab&, const summit::PageRecord&);
    // Ctrl+Z in a page that has no field in use and leaves the key: the
    // tabs' Undo (#724).
    void addTabKeysScript(WebKitWebView*);
    void dropTabChanges();
    // Tab cards and the tab switcher (#713, #714, TabCards.h).
    TabCards& tabCards() { return *fTabCards; }

    // Tabs and windows closed recently (at most 25), newest last.
    const std::vector<ClosedSession>& closedSessions() const { return fProfile.closedSessions; }
    // Takes one out of the list (id 0: the newest).
    std::optional<ClosedSession> takeClosed(uint64_t id);
    // Opens a closed tab (in window, else the focused normal window) or window again.
    std::vector<Tab*> reopen(ClosedSession, Window* window = nullptr);

    // Bookmarks of the profile.
    bool isBookmarked(const std::string& url) const;
    bool toggleBookmark(const Tab&);
    // Bookmark Link (the page menu, as air/OS's): the link, titled with its
    // text, in Other Bookmarks. The message to show.
    std::string bookmarkLink(const std::string& url, const std::string& title);
    // Copy Address, Copy as Markdown and Copy Link with Highlight (#644, as
    // air/OS's): the address to share, clean when links lose their tracking
    // parameters (always in private windows) or when clean is set; and a
    // link to the selection's passage (resources/text-fragment, in an
    // isolated world), given to done with what to tell the user, or an
    // empty link and why not.
    std::string sharingAddress(const Tab&, bool clean) const;
    // Any address a command copies or sends (#822; core's CopiedAddress).
    std::string copiedAddress(const std::string& url, bool isPrivate) const;
    void copyLinkWithHighlight(Tab&, std::function<void(const std::string& link, const std::string& message)> done);
    // Speech › Start Speaking / Stop Speaking and the selection's Speak, as
    // air/OS's: the page's speechSynthesis (the engine's eSpeak NG voices),
    // from an isolated world the page's scripts cannot see, speaks the
    // selection, else the article or the page's text.
    void speak(Tab&, bool start);
    // Force Paste (#638): the clipboard's text into the focused field as
    // typing (InsertText: beforeinput and input, no paste event), where a
    // page cancels pasting.
    void forcePaste(Tab&, const std::string& text);
    // Save Linked File As…, Save Image As…, Save Media As… (as air/OS's):
    // where to save it (the window's save dialog, the address's file name
    // suggested), then a download that goes there.
    void saveLinkAs(Tab&, const std::string& url);
    // Download Image and Download Linked File: to the downloads folder, or
    // where the person says.
    void downloadAddress(Tab&, const std::string& url, bool ask = false);
    // A file to download by the rule of the window it was asked for in
    // (core/HttpsOnly.h, SecureFile), and where it is to be saved if the
    // person chose that.
    struct FileDownload {
        summit::SecureFile file;
        std::string saveAs;
        uint64_t tab = 0;
        bool isPrivate = false;
        // Its tab's (#528): it goes on there or not at all.
        uint32_t container = 0;
        // Its session, which it keeps when the last window of its kind closes.
        WebKitNetworkSession* session = nullptr;
        // It follows from one the person or the page began: not another one.
        bool again = false;
        // The rest of an unfinished one (Downloads::resume): from this byte on.
        uint64_t from = 0;
        std::string validator, referrer;
        // Ended by Summit: no answer in time, or on the way to http.
        bool late = false, stopped = false;
        // It failed, and another follows or Summit asks about it.
        bool goesOn = false;
        guint timer = 0;
        FileDownload() = default;
        FileDownload(const FileDownload&) = delete;
        ~FileDownload()
        {
            if (timer)
                g_source_remove(timer);
            g_clear_object(&session);
        }
        // The same file, to be asked for once more.
        std::unique_ptr<FileDownload> following() const;
    };
    static FileDownload* fileOf(WebKitDownload*);
    // In the tab, or once that has gone in its session. Null when that has too.
    WebKitDownload* startFile(std::unique_ptr<FileDownload>);
    std::unique_ptr<FileDownload> fileIn(const Tab&, const std::string& url) const;
    // Open Link in New Private Window (as air/OS's).
    Window* openInPrivateWindow(const std::string& url);
    Window* openInPrivateWindow(const std::vector<std::string>& urls); // one window, the first in front

    // Off-the-record visits (#345, as air/OS's; docs/off-the-record.md).
    // Whether the tab's page can go off the record (Reload Off the Record):
    // an http(s) page of a normal window, not off the record already.
    bool canGoOffTheRecord(const Tab&) const;
    void reloadOffTheRecord(Tab&);
    // End Off-the-Record Visit: the tab loads url (the home page when empty)
    // in the window's own session; nothing of the visit stays.
    void endOffTheRecord(Tab&, const std::string& url = { });
    // The bookmarks bar (as air/OS's): the Bookmarks Bar folder's items under
    // the toolbar, shown unless the profile says not (View › Bookmarks Bar,
    // Ctrl+Shift+B). Changing it tells every window (bookmarksChanged).
    void setVerticalTabs(bool);
    void setVerticalTabsCollapsed(bool);
    std::string readerChoice(std::string_view part) const;
    void setReaderChoice(std::string_view part, const std::string& id);
    void applyReaderLook();
    // The side of the vertical tabs' sidebar, as seen, in right-to-left
    // languages too (#1378).
    bool sidebarOnRight() const { return fProfile.sidebarSide == "right"; }
    void setSidebarOnRight(bool);
    // Preferences › Appearance (#1036): Window::addressInSidebar says when.
    void setAddressInSidebar(bool);
    // The expanded sidebar's width in logical pixels (Profile::verticalTabsWidth);
    // saved without telling the windows, whose sidebar was just dragged.
    void setVerticalTabsWidth(int);
    bool bookmarksBarShown() const { return fProfile.showBookmarksBar; }
    void setBookmarksBarShown(bool);
    // Bookmarks › Add to Bookmarks Bar: the tab's page at the bar's end
    // (moved there if it is bookmarked elsewhere). What happened, for the user.
    std::string addToBookmarksBar(const Tab&);
    // A bar button's menu: deletes the bookmark, folder (with what is in it) or separator.
    void deleteBookmark(int64_t id);
    // The same, but a folder with bookmarks in it is asked about first
    // (#834); done: afterwards, when it was deleted.
    void askDeleteBookmark(int64_t id, WindowDelegate*, std::function<void()> done = { });
    // The bar's menus, as air/OS's: Remove from Bookmarks Bar moves the
    // bookmark into Other Bookmarks; New Folder… makes a folder in a folder
    // (the bar's, or a folder on it). What happened, for the user.
    std::string removeFromBookmarksBar(int64_t id);
    // Drag and drop on the bookmarks bar, as air/OS's: a bookmark (id) moved,
    // or a page (url, title) dropped, into folder before its child at index
    // (kBookmarkEnd: the end). A page already bookmarked moves there. An
    // error to show, or empty.
    std::string dropOnBookmarksBar(int64_t id, const std::string& url, const std::string& title, int64_t folder, size_t index);
    // An owned icon stays valid across cache eviction. After constructing
    // the bar, or when the pins changed, ask for missing icons once. They
    // arrive via siteIconChanged.
    BookmarkIcons::Icon siteIcon(const std::string& url) { return fSiteIcons->Find(url); }
    void loadSiteIcons();
    std::string newBookmarkFolder(int64_t parent, const std::string& name);
    // Edit Bookmark… (Bookmarks menu, the bar's menu), as air/OS's
    // BookmarkEditor: a bookmark's or folder's fields, and the folders it can
    // go in (not itself or its own). False when there is no such node.
    struct BookmarkFields {
        int64_t id = 0, folder = 0;
        bool isFolder = false;
        std::string title, url, tags, keywords, description;
        std::vector<summit::BookmarkFolderChoice> folders;
    };
    bool bookmarkFields(int64_t id, BookmarkFields&);
    // The id of the tab's page's bookmark, 0 when it has none.
    int64_t bookmarkOf(const Tab&) const;
    // Saves edited fields (moved to the end of folder when that changed).
    // What happened, for the user.
    std::string editBookmark(const BookmarkFields&);
    // Opens every bookmark in a folder (and its folders) in new tabs after the window's tab.
    void openFolderInTabs(Window&, int64_t folder);
    // Bookmark All Tabs (as air/OS's): the window's pages in a new folder
    // named after the time, in Other Bookmarks. The number bookmarked and the
    // folder's name; none (no folder) when no page can be bookmarked.
    std::pair<size_t, std::string> bookmarkTabs(const Window&);
    // As air/OS's File menu: Import Bookmarks and History… reads another
    // browser's export or profile file (Netscape bookmarks HTML, Chrome's
    // Bookmarks JSON or History, Firefox's places.sqlite) into "Imported
    // from <browser>" in Other Bookmarks and History; Export Bookmarks… writes
    // Netscape bookmarks HTML. The file is read or written beside the main
    // loop (FileWork.h); told: what happened, for the user.
    void importBookmarks(const std::string& path, std::function<void(std::string)> told);
    std::string addImportedBookmarks(const summit::ImportedBookmarks&);
    void exportBookmarks(const std::string& path, std::function<void(std::string)> told);
    // In this window or, when it is closed by now, in another; as a
    // notification of the desktop's when there is none.
    void tell(uint64_t window, const std::string& message);
    // The File menu's flows for a window: asks for the file (its delegate's
    // chooseFile), then opens it in a new tab (Open File…) or imports or
    // exports, telling the user what happened (notice).
    void openFileIn(Window&);
    // Printing, as air/OS's (WPE has none): the tab's page, or one of its
    // frames, laid out on paper (points) and spooled into a PDF by the engine,
    // whose text stays text. done gets the PDF (empty when it could not be
    // made) and its page count. The shells print it (GTK's print job, CUPS).
    struct Paper {
        double width = 595.28, height = 841.89; // A4
        double top = 36, right = 36, bottom = 36, left = 36;
    };
    // The locale's paper (LC_PAPER: A4 or US Letter), with half-inch margins.
    static Paper defaultPaper();
    void pagePaper(Tab&, std::function<void(Tab&, const Paper&, bool)>);
    void printTab(Tab&, uint64_t frame);
    void printToPDF(Tab&, uint64_t frame, const Paper&, bool backgrounds, std::function<void(std::string pdf, unsigned pages)> done);
    // File › Save as PDF…: asks where, then writes the page with its suggested paper.
    void savePageAsPDF(Window&);
    // File › Save Page As…, as air/OS's formats: a web page is saved as the
    // name's extension says: .mhtml a Web Archive (one file, the default),
    // .html its source, .txt its text. Anything else (a picture, a PDF) is
    // downloaded as it is.
    void savePageIn(Window&);
    void importBookmarksIn(Window&);
    void exportBookmarksIn(Window&);
    // Export Spaces… (#1363): a file of bookmarks with a folder for each.
    void exportSpacesIn(Window&);
    // The profile's bookmarks were changed (by an interface, or by an
    // extension): windows update, extensions hear of the browser's changes.
    void bookmarksEdited(bool byExtension = false);

    // The built-in pages: History, Bookmarks, Reading List (Pages.h).
    Pages& pages() { return *fPages; }
    // Open tabs of other devices and Send to Device (#725, DeviceTabs.cpp,
    // core/SyncTabs.h): only while Open tabs is on in What to sync and the
    // vault is unlocked (syncsTabs). sendTab returns what to say.
    bool syncsTabs() const;
    // Sync is set up and its vault locked: say "Unlock", not "Set up".
    bool syncLocked() const;
    std::vector<sync::DeviceTabs> deviceTabs() const;
    static std::string deviceDetail(const sync::DeviceTabs&); // "Linux · 5 minutes ago"
    std::string sendTab(const std::string& device, const std::string& url, const std::string& title);
    // A notification of the desktop's; clicked: it was clicked.
    void desktopNotification(const std::string& title, const std::string& body, const char* label, std::function<void()> clicked);
    // Add Search Engine… (#721, AddressField.cpp): the page's own ones
    // (OpenSearch), and one of them read, for the Add dialog; or why not.
    // Not from private or Tor windows' pages.
    bool canAddSearchEngine(const Tab*) const;
    void findSearchEngines(Tab&, std::function<void(std::vector<summit::OpenSearchLink>)> done);
    void readSearchEngine(Tab&, const summit::OpenSearchLink&, std::function<void(std::optional<summit::CustomEngine>, std::string error)> done);
    // Feeds (#335): the feed button, the Feeds page, the refresher (Feeds.h).
    Feeds& feeds() { return *fFeeds; }
    LiveFolders& liveFolders() { return *fLiveFolders; }
    // Sites forgotten when their last tab closes, and those with data (#952).
    SiteForgetting& siteForgetting() { return *fSiteForgetting; }
    // How often the engine could not look up or clear website data so far.
    int clearingErrors() const { return fClearingErrors; }
    void liveFoldersShown();
    // Translating pages on this computer (#334, Translation.h).
    Translation& translation() { return *fTranslation; }
    // Since Last Visit (docs/since-last-visit.md).
    SinceLastVisit& sinceLastVisit() { return *fSinceLastVisit; }
    PageWatches& pageWatches() { return *fPageWatches; }
    // A page of no tab, for a watched one (#1376): in the container's session,
    // with the site's settings. The caller's to close.
    WebKitWebView* makeHiddenView(uint32_t container, const std::string& url);
    // Website colours, Page Tweaks, media and call cards (Look.h).
    Look& look() { return *fLook; }
    // Block Element… (#320, ElementPicker.h).
    ElementPicker& elementPicker() { return *fElementPicker; }
    // Picture in Picture (PictureInPicture.h).
    PictureInPicture& pictureInPicture() { return *fPictureInPicture; }
    PageTools& pageTools() { return *fPageTools; }
    PageNotices& pageNotices() { return *fPageNotices; }
    // Web Push and service workers' notifications (#148), as air/OS's: the
    // engine's notification permissions follow the profile's saved answers
    // (and this run's unsaved ones). A site that may no longer notify loses
    // its push subscriptions. saveSoon() calls it after a change.
    void syncNotificationPermissions();
    // Refuses a request that nobody answered: Notification.permission is
    // "default" then, not "denied".
    void denyUnanswered(WebKitPermissionRequest*, const std::string& origin);
    // A page's process notes a refused request for notifications as the site's
    // answer; this puts what is known in its place.
    void correctNotificationPermission(const std::string& origin);
    // Push messages arrive only while Summit runs: closing the last window
    // leaves it running without windows while a site may notify, unless
    // Preferences › General says otherwise (backgroundNotifications).
    bool keepRunningForNotifications() const;
    // The built-in MCP server (Preferences › Developer, Mcp.h).
    McpService& mcp() { return *fMcp; }
    // An MCP client's lean tab (#648): its pages load no images and play
    // nothing by themselves (settings of its own, as Responsive Design
    // Mode's), from its next load.
    void setLean(Tab&, bool);

    // First-run setup (#647, core/FirstRun.h, docs/first-run.md): pending
    // when the profile has not done it and nothing skips it (--no-first-run,
    // WebDriver, the MCP server on: firstRunSkipReason). While pending,
    // Summit's own connections wait (summit::HoldOwnConnections); the first
    // window shows it (WindowDelegate::showFirstRun). finishFirstRun puts
    // the choices into the profile (recommended: what it has, unchanged),
    // lets the connections go, starts those that waited, and does the
    // rest: the default browser, a password manager's store page.
    bool firstRunPending() const { return fFirstRunPending; }
    const std::string& firstRunSkipReason() const { return fFirstRunSkip; }
    // The first setup went with its window, unanswered: the next window
    // shows it.
    void firstRunClosed() { fFirstRunShown = false; }
    void finishFirstRun(const summit::firstrun::Choices&, bool recommended, Window* from);
    // The search engines the setup offers, in its order (ids and names).
    std::vector<std::pair<std::string, std::string>> firstRunEngines() const;
    // Preferences › Shortcuts changed the keys (#642): every window again.
    void shortcutsChanged();
    // Websites installed as apps (#75, WebApps.h).
    WebApps& webApps() { return *fWebApps; }
    // Makes window the app's window and shows its start page; false when
    // no such app is installed.
    bool makeWebApp(Window&, const std::string& id);
    // The app's window when one is open.
    Window* webAppWindow(const std::string& id) const;
    // Opens url in a browser window (not an app's or a private one): the
    // focused one, else the last, else a new one.
    void openInBrowser(const std::string& url);
    // The interface opens an app's window (or brings it forward).
    std::function<void(const std::string& id)> openWebAppWindow;

    // WebExtensions (started with the normal session).
    Extensions& extensions() { return *fExtensions; }
    // A page with the normal session that is not a tab's (a popup's, a placeholder).
    // in: a session of the caller's (an off-the-record visit's, #345).
    WebKitWebView* makeView(bool isPrivate, bool tor = false, uint32_t container = 0, WebKitNetworkSession* in = nullptr, bool tabPage = false, bool placeholder = false);
    // The tab gets a placeholder page while it has no page (Extensions::syncTabs).
    void ensurePlaceholder(Tab&);

    std::string homeUrl() const;
    // Where the profile and the engine's data live (XDG folders).
    // Browser profiles (#157): the list (from the default profile's folder),
    // this one's label, a window of another (started when it is not
    // running), and making and deleting one (its folders go to the Trash;
    // not this process's own, nor one that is running). Errors as text.
    // Tab tiling's follower mode (#336): every page gets the script; a
    // leader's content manager gets the handler while its mode is on.
    void addFollowerScript(WebKitWebView*);
    // The page's selection as its context menu opens (ContextMenuInfo's
    // selectedText, for "Search for …"): WPE's hit test has no selected
    // text, so a script in its own world posts it on the DOM contextmenu
    // event, which reaches us just before the engine's context-menu signal.
    void addSelectionScript(WebKitWebView*);
    std::map<WebKitUserContentManager*, std::pair<std::string, gint64>> fMenuSelections;
    void updateFollowers();
    std::filesystem::path profilesBase() const;
    summit::BrowserProfiles profiles() const;
    ProfileLabel profileLabel() const;
    // url: a page to open there, instead of a new window.
    std::string openProfile(const std::string& id, const std::string& url = {}, bool isPrivate = false);
    static std::string startSummit(const std::string& id, const std::vector<std::string>& arguments);
    std::string createProfile(const std::string& name, std::string& id);
    std::string deleteProfile(const std::string& id);
    // Deletions that were cut short (#826), at the start.
    void finishDeletions();
    bool profileRunning(const std::string& id) const;
    const std::filesystem::path& configDirectory() const { return fConfigDir; }
    const std::filesystem::path& dataDirectory() const { return fDataDir; }
    const std::filesystem::path& cacheDirectory() const { return fCacheDir; }
    // The folder of Preferences, or the usual one with the reason why (#954).
    summit::downloads::Place downloadPlace() const;
    // Whether the last run crashed, asked once, in an ordinary window (#956).
    void offerCrashReport();
    // And a page of it, in the tab's own window.
    void offerPageCrashReport(Tab&);
    void askAboutCrash(WindowDelegate&, const summit::crash::Report&);
    void neverAskAfterCrash();
    // Preferences: empty for the usual folder. The reason when files cannot be
    // saved there (nothing changes then), else empty.
    std::string setDownloadFolder(const std::string& folder);
    std::string downloadDirectory() const;
    std::string usualDownloadDirectory() const;
    // The address of the engine's Web Inspector server ("" when off): with
    // SUMMIT_INSPECTOR=1 in the environment the engine also serves the
    // inspector over HTTP on a local port (for another browser or computer).
    const std::string& inspectorAddress() const { return fInspectorAddress; }
    // The Web Inspector in a window of its own (Develop › Web Inspector,
    // Inspect Element): showInspector() opens it for the tab's page; the
    // interface's inspectorWindow puts the engine's view for it in a window
    // (event 0), closes that window (1) or brings it to the front (2).
    // Closing the window is wpe_view_closed() on the view.
    void showInspector(Tab&);
    std::function<void(WPEView*, unsigned event)> inspectorWindow;

    // The downloads, running and earlier ones.
    Downloads& downloads() { return *fDownloads; }

    // Energy Saver (#626) and busy background tabs (#640), Energy.cpp,
    // docs/energy-saver.md: every 10 s while there are windows, the
    // background tabs' CPU (busyTabWarning) and, while Energy Saver saves,
    // unloading tabs unused for Profile::unloadUnusedMinutes; every 30 s
    // the power state (UPower's OnBattery, the system's power saver;
    // SUMMIT_ON_BATTERY=1 or 0 overrides). Saving also has the engine run
    // pages' animations at 30 fps (webkit_summit_set_low_power_mode).
    bool energySaving() const { return fEnergySaving.value_or(false); }
    // Preferences changed the mode: whether it saves is decided again now.
    void energySettingsChanged();
    // The busy-tab notice's answer: "keep" (quiet for the site for two
    // hours), "always" (the site joins Profile::keepAwakeSites) or "unload".
    void answerBusyTabs(const std::string& site, const std::vector<uint64_t>& tabs, const std::string& action);
    // The unresponsive page notice's Wait (asked again only after it
    // answers) and End This Page (its web process ends; the tab shows that).
    void waitForPage(Tab&);
    void endPage(Tab&);
    std::vector<uint64_t> fMutedAll;
    void closeUnusedSmallWindows();
    std::vector<summit::HygieneTab> smallWindows() const;
    guint fSmallWindowsSource = 0;
    int64_t fSmallWindowsDue = 0;
    Tab* tabForView(WebKitWebView*) const;

    // The desktop's icon for a file's type, as a PNG data: URL ("" for none),
    // size pixels square; set by the interface (downloads.getFileIcon).
    std::function<std::string(const std::string& path, int size)> fileIcon;

private:
    friend class Window;
    friend class Extensions;
    friend class Downloads;
    friend class Pages;
    friend class Feeds;
    friend class SinceLastVisit;
    friend class PageWatches;
    friend class LiveFolders;
    friend class SiteForgetting;
    friend class Translation;
    Browser() = default;
    // The profile's spaces in order, made when first asked for (Spaces.cpp).
    mutable std::vector<summit::SpaceEntry> fSpaces;
    // Where the profile's pins are, and those that the windows show (Pins.cpp).
    std::vector<summit::PlacedPin> fPlacedPins;
    // At once when the profile's pins are others: pinsChanged() comes later,
    // and what draws until then must not look for a pin that is gone.
    void placePins();
    mutable std::map<std::string, uint64_t> fPinNumbers; // Window::ListedTab::id
    uint64_t pinNumber(const std::string& id) const;
    summit::PinMap fPinsShown;
    bool editSpace(const std::string& id, const std::function<bool(const std::string& id)>& edit);
    std::string open(WPEDisplay*);
    Tab& insertTab(Window&, std::unique_ptr<Tab>, size_t index, bool select);
    void createPage(Tab&, WebKitWebView* related = nullptr);
    void watchSessionDownloads(WebKitNetworkSession*);
    void setUpSession(WebKitNetworkSession*);
    void giveTrackingPrevention(WebKitNetworkSession*);
    void destroyPage(Tab&, bool keepState);
    // askPages: a page's answer (dialog: it wants a question; true: it was
    // asked, and its answer is taken), its end, all answers, the question.
    struct PageAsk;
    std::vector<std::shared_ptr<PageAsk>> fPageAsks;
    bool pageAnswered(Tab&, WebKitScriptDialog* dialog = nullptr);
    void pageAskGone(Tab&);
    void pagesAnswered(const std::shared_ptr<PageAsk>&);
    void showPagesQuestion(const std::shared_ptr<PageAsk>&);
    void cancelSwipe(Tab&);
    void watchWheel(Tab&, bool);
    void configurePage(Tab&);
    void removeTab(Window&, Tab&);
    void scheduleBudgetCheck(int64_t deadline = 0);
    void enforceBudget();
    bool freezeExempt(const Tab&) const;
    void updateCoverage(Window&);
    void showLoadError(Tab&, const char* uri, GError*, bool scriptAsked = false, std::optional<RequestRoute::ProxyReach> = std::nullopt);
    // The proxy of the page cannot be reached (#923).
    void showProxyPage(Tab&, const std::string& url);
    bool refusedByProxy(Tab&, WebKitPolicyDecision*);
    // Safe Browsing (#483): whether a navigation of the tab's page (its main
    // frame or a frame) to url is stopped as dangerous; a page's shows the
    // warning. A link of the warning (summit-safety:).
    bool stopDangerousNavigation(Tab&, const char* url, bool mainFrame);
    // A page or frame the filter lists block whole (#636), the same way.
    bool stopBlockedPage(Tab&, const char* url, bool mainFrame);
    std::optional<summit::ContentBlockerService::PageBlock> pageBlock(const Tab&, const std::string& address) const;
    summit::ContactQuestion questionBeforeContact(const Tab&, const std::string& url) const;
    bool askBeforeContact(Tab&, const std::string& url);
    void safetyLink(Tab&, const std::string& link);
    // Loads a page of Summit's own with such links (fSafetyToken), for url's
    // address, unless the tab shows that very page.
    void loadSafetyPage(Tab&, const std::string& html, const char* url);
    // A form that would be sent again (#912): true when the decision is held,
    // refused or used here. The rest: the question goes, without an answer;
    // the form of a tab that shows it was not sent.
    bool askToSendFormOverHttp(Tab&, WebKitPolicyDecision*, const std::string& url, const char* method);
    bool holdFormResend(Tab&, WebKitPolicyDecision*, const std::string& url, bool mainFrame, const char* method);
    void dropFormQuestion(Tab&);
    void answerFormQuestion(Tab&, bool send);
    void resendForm(Tab&);
    // A link page (the HTTPS-Only page, the certificate warning) whose links
    // carry a new token of the tab's.
    void showWarningPage(Tab&, const std::string& url, const std::string& title, const std::vector<std::string>& paragraphs,
        const std::string& continueAction, const std::string& continueLabel, const std::string& firstAction = "back",
        const std::string& firstLabel = "Go Back");
    // The desktop's proxy script cannot be loaded: nothing goes out until it
    // is there or the person goes on without it (DesktopScript).
    bool stoppedByScript(WebKitNetworkSession*) const;
    void showScriptPage(Tab&, const std::string& url, bool noAnswer = false);
    bool waitsForScript(const Tab&) const;
    void proxyScriptAnswered();
    void retryOwnRequests();
    // Summit's page about a load that failed, in place of the page at uri.
    void loadErrorPage(Tab&, const std::string& html, const char* uri);
    // Forget This Site (SiteStopping.cpp): the site's pages end, its data
    // goes, its tabs load again.
    void forgetSitePages(const std::string& site, std::shared_ptr<Clearing>);
    void stopSite(const std::string& site, std::function<void(std::vector<uint64_t> frames)> done);
    void startSite(const std::string& site, const std::vector<uint64_t>& frames);
    void endPageOf(Tab&);
    // A page's certificate failed verification: the warning, or the
    // certificate trusted already given to the engine and the page loaded again.
    void certificateFailed(Tab&, const char* uri, GTlsCertificate*, GTlsCertificateFlags);
    // Applies the shield's scripts and HTTPS choices to a main-frame navigation
    // of the tab's page to url (the decision is used or ignored here); false
    // for none.
    bool applySitePolicies(Tab&, WebKitPolicyDecision*, const char* url, const char* method);
    // Sites whose http pages the HTTPS-Only page's Continue let through.
    summit::HttpsOnly fHttpsOnly;
    // Off the record (OffTheRecord.cpp): the hosts that ask for it (Brave's
    // list and the profile's request-otr.json; their subdomains too), those
    // visited normally since Summit started, and the visits there are.
    void loadOffTheRecordSites();
    void watchPrivateLock();
    void confirmForSpaces(Window&, std::function<void(const std::string& problem)>);
    void spacesShut();
    void locksChanged();
    void spacesUsed();
    bool fAskingForSpace = false;
    std::vector<uint64_t> fHushed; // tabs of locked spaces that were made silent
    unsigned fSpaceLockTimer = 0;
    void startAutomation();
    bool fAutomation = false;
    void privateLockPulse();
    bool fPrivateLocked = false;
    int64_t fLastInput = 0;
    guint fPrivateLockPulse = 0;
    std::vector<guint> fScreenSaverSubscriptions;
    bool offTheRecordListed(const std::string& url) const;
    // The prompt (in the tab, before the request; reason "list" or "header").
    void askOffTheRecord(Tab&, const std::string& url, const char* reason);
    void startOffTheRecord(Tab&, const std::string& url);
    void askAboutContainer(Tab&);
    bool findContainerAgain(Tab&);
    void leaveQuestion(Tab&, uint32_t container);
    void openWithoutContainer(Tab&);
    void moveTabToVisit(Tab&, std::shared_ptr<OffTheRecordVisit>, const std::string& url);
    // Parts of a page (data: and blob:) about to be downloaded; true: ask where.
    std::map<std::string, bool> fPagePartDownloads;
    void askWhereToSave(WebKitDownload*, const std::filesystem::path& suggested);
    std::set<std::string> fOtrHosts, fOtrVisitedNormally;
    std::vector<std::weak_ptr<OffTheRecordVisit>> fOtrVisits;
    // Certificates given to the engine this run, by session (normal,
    // private, Tor): "host sha256".
    std::set<std::string> fAllowedCertificates[3];
    static size_t certificateSlot(const Tab& tab) { return tab.isTor() ? 2 : tab.fPrivate ? 1 : 0; }
    // Those given to each container's session (#528).
    std::map<uint32_t, std::set<std::string>> fAllowedContainerCertificates;
    std::set<std::string>& allowedCertificates(const Tab& tab)
    {
        return tab.fContainer && !tab.fPrivate ? fAllowedContainerCertificates[tab.fContainer] : fAllowedCertificates[certificateSlot(tab)];
    }
    std::vector<Container> fContainers;
    std::unique_ptr<summit::ContainerHistories> fContainerHistories;
    void openContainerHistories();
    std::map<uint32_t, WebKitNetworkSession*> fContainerSessions;
    // A list that can't be read (#1381) gets another name at start, before the
    // engine writes a new one in its place; which, for the notice.
    void setAsideUnreadableContainers();
    std::string fContainersKeptAs;
    void loadContainers();
    // Tor windows (#556): the session, its pages' settings, tor's settings
    // given to the engine (port 0 until tor is ready: nothing loads), and
    // their end with the last Tor window.
    WebKitNetworkSession* fTorSession = nullptr;
    WebKitSettings* fTorPageSettings = nullptr;
    std::unique_ptr<TorService> fTor;
    summit::tor::Settings fTorChoices;
    std::string fTorSecret, fTorPageToken;
    std::map<std::string, int> fTorGenerations;
    int fTorCircuitCounter = 0;
    guint fTorRestart = 0, fTorPageRefresh = 0;
    TorService& torService();
    void giveTorSettings();
    void torStateChanged(const TorState&);
    void endTorBrowsing();
    // tor stops once no Tor window is open and no download of theirs runs.
    void stopTorUnlessUsed();
    WebKitSettings* torPageSettings();
    void enforceTorPageSettings();
    // The Tor page (summit:tor) of a Tor tab: tor's progress, then its search;
    // and its links (summit-tor:ACTION?token=).
    std::string torPage(const Tab&) const;
    // The privacy self-test (#473, core/PrivacyTest), as air/OS's: a run of
    // the test server with the tab's settings and its first page, or "" with
    // why in fPrivacyTestError (summit:privacy-test then shows it).
    std::string privacyTestURL(const Tab&);
    std::string privacyTestErrorPage() const;
    std::string fPrivacyTestError;
    void showTorPage(Tab&);
    void torLink(Tab&, const std::string& link);
    // Typed text in a Tor window: an onion site, or a search with
    // DuckDuckGo's onion service; nullopt for other addresses.
    static std::optional<std::string> torAddress(const std::string& text);
    void handlePermission(Tab&, WebKitPermissionRequest*);
    // A page's question shows with its tab only, one at a time in a window; it
    // waits while the tab is not on screen.
    void updatePrompts();
    // The tab on screen in this window that waits for the question's server
    // behind other tabs, or null (updatePrompts).
    const Tab* waitsBehind(const Window&, const SignInQuestion&);
    void hidePrompts(const Tab&);
    // Sign-in questions that need no answer any more.
    void dropSignIns(const std::function<bool(const SignInQuestion&)>& gone);
    // Its dialog was answered and closes by itself.
    void signInClosed(WebKitAuthenticationRequest*);
    // The page that asked is gone: refused, and nothing is kept.
    // committed: another page shows, whose own sign-in was answered.
    void refusePrompts(const Tab&, bool committed = false);
    // A site's saved answer, if it has one that is still valid.
    std::optional<bool> savedPermission(const std::string& permission, const std::string& origin);
    void updateIcon(Tab&);
    std::shared_ptr<BookmarkIcons> fSiteIcons = std::make_shared<BookmarkIcons>();
    summit::BookmarkNode fIconsWanted; // the bar's pages, and the pins'
    void requestSiteIcons();
    void siteIconArrived(const std::string&, const Icon&);
    void changed(Tab&, unsigned changes);
    void endPrivateBrowsing();
    // containers: each tab's (#634), parallel to tabs (empty: none).
    // batch: the same for the tabs closed in one action (Profile).
    void recordClosed(std::vector<summit::PageRecord> tabs, bool window, size_t index, std::vector<uint32_t> containers = {},
        uint64_t* batch = nullptr);
    // Containers.cpp (#634, #635). The containers of closed tabs (by the
    // ClosedSession id of a closed tab, the closedWindowTabID of a closed
    // window's tab) and when they closed (monotonic seconds): they reopen
    // there; a temporary container's can be reopened for 2 minutes.
    struct ClosedContainer {
        uint32_t container = 0;
        int64_t closed = 0;
    };
    std::map<uint64_t, ClosedContainer> fClosedContainers;
    // After recordClosed: the newest entry's containers.
    void rememberClosedContainers(bool window, const std::vector<uint32_t>& containers);
    // The containers of last run's closed tabs (#818), when the profile is read.
    void loadClosedContainers();
    // A closed tab's container (by its key), taken from the list; 0 for none or one that is gone.
    uint32_t closedContainer(uint64_t key);
    // Closed tabs whose container drop says to (with when they closed) go
    // from the list (a closed window with them).
    void dropClosedTabs(const std::function<bool(uint32_t container, int64_t closed)>& drop);
    // Containers that are gone: closed tabs and windows and cleaned tabs of
    // theirs go too, and none opens again outside its container; and what only
    // they used (Profile::ForgetContainers, compiled scripts).
    bool containerGone(uint32_t id) const;
    void forgetContainers(const std::function<bool(uint32_t container)>& gone);
    // What is remembered of a container's pages, its closed tabs and what only it used.
    void forgetContainerRecords(uint32_t id);
    void dropOfGoneContainers(std::vector<summit::PageRecord>& pages, Window* window);
    // When each temporary container was made (monotonic seconds): one no
    // tab holds yet is kept a moment.
    std::map<uint32_t, int64_t> fTemporaryMade;
    guint fTemporaryCheck = 0, fClosedTemporaryExpiry = 0;
    void scheduleTemporaryCheck();
    void removeUnusedTemporaryContainers();
    void expireClosedTemporaryTabs();
    // At start, after the extension host: last run's temporary containers
    // go; those the session to restore (or Safe Mode's kept one) uses are
    // made again, empty, under the same names, and its tabs moved to them.
    void prepareTemporaryContainers();
    // A container that is gone: its rules, the choice of it for new tabs,
    // its place among the temporary ones.
    void forgetContainer(uint32_t id);
    // The rules' container names, by which they sync, and a container for
    // the synced ones that waited for one of their name (#683).
    void resolveContainerRules();
    // Website rules (#635) in the main frame's navigation decision: true
    // when the navigation was ignored (it opens in a new tab of the rule's
    // container). Routed tabs keep their first page's loads.
    bool routeToContainer(Tab&, const std::string& url, bool redirect, bool formSubmission, bool userStarted);
    bool routedNavigation(Tab&, bool userStarted, bool redirect);
    bool fSafeMode = false, fSafeModeTaken = false, fKeepSavedSession = false;
    // The saved session is this run's: its windows opened, or others were saved.
    bool fSessionTaken = false;
    // The session's windows still to open, in their order (openSessionWindows).
    std::vector<summit::WindowSession> fWindowsToRestore;
    size_t fWindowsRestored = 0; // in front of the first of them
    uint64_t fRestoredFront = 0; // the window that opened first, their last
    guint fRestoreSource = 0;
    bool fRestoringNext = false;
    void restoreNextWindow();
    // The folder for downloads in the network process's sandbox, as it was
    // at the start; empty without the sandbox.
    std::filesystem::path fNetworkDownloads;
    std::pair<uint64_t, uint64_t> fNetworkDownloadsID;
    // The windows' tabs changed (extensions learn of it soon).
    void tabsChanged();
    summit::SharedTabs fShared;
    bool fSharing = false;
    bool share(Window&);
    Tab* takePage(Tab&);
    void copyRow(Tab&, const Tab&);
    void publish(Window&);
    void followShared(Window&);
    bool releasePages(Window&);
    summit::TabStrip stripOf(const Window&) const;
    // The keys held with a click (Control, Shift, Alt and Meta of its
    // WPEModifiers), and whether they are exactly link preview's (#645,
    // tabPreferences.linkPreviewClick).
    static unsigned keyboardModifiers(unsigned modifiers);
    static bool previewClick(unsigned modifiers);
    // The pages' settings; those of the sites whose scripts are off (the
    // shield) differ in that only.
    // The pages' settings: the shield's Block scripts has its own, and
    // private windows theirs (no preloading, their WebRTC policy).
    WebKitSettings* settings(bool scriptsOff = false, bool isPrivate = false);
    bool isPageSettings(WebKitSettings*) const;
    // The settings of tab's page: settings(), or its Responsive Design Mode
    // settings while the mode sends another user agent.
    WebKitSettings* pageSettings(Tab&, bool scriptsOff);
    // A page settings object made ready (created: its fixed choices too).
    void configureSettings(WebKitSettings*, bool created, bool isPrivate, bool scriptsOff);
    // Hardened mode's choices (#456) given to the session, and to all of them
    // but Tor's again after a change (sites no longer chosen are forgotten).
    void giveHardened(WebKitNetworkSession*);
    void applyHardened();
    // The sites where the shield allows cross-site cookies (#483), given to
    // the normal session again after each change.
    void applyCrossSiteCookies();
    // Secure DNS and the rest of the session's network settings (#484).
    // A session's way to the network, by Preferences and the extensions: its
    // proxy, and secure DNS and the rest of the engine's network settings.
    // refreshNetworkSettings gives it again to all but the Tor windows'.
    void giveNetwork(WebKitNetworkSession*);
    void giveOwnRequestWay();
    // Names and passwords for proxies from the keyring.
    ProxySignIns fSavedProxySignIns;
    std::shared_ptr<AskedProxies> fAskedProxySignIns = std::make_shared<AskedProxies>();
    ProxyChoice proxyChoice(WebKitNetworkSession*) const;
    void applyNetworkSettings(WebKitNetworkSession*);
    void refreshNetworkSettings();
    void prepareCertificateFiles();
    // The "ct" of a network process's settings: what it checks certificates
    // with, the authorities in the file `roots`.
    std::string certificatePolicy(const std::string& roots) const;
    bool fWatchingNetwork = false;
    std::set<std::string> fHardenedSites;
    std::set<std::string> fFamiliarHosts;
    // When Summit quits (#328): the profile's clearOnQuit choices; the
    // website data part waits for the engine briefly. What was not cleared
    // then, or after a crash all of it, goes at the next start (#819,
    // QuitClearing.h).
    void clearOnQuit();
    std::shared_ptr<Clearing> noteClearing(summit::quitclearing::Pending::Clearing);
    int fClearings = 0; // under way
    int fClearingErrors = 0; // the engine's; what it could not clear stays noted
    std::unique_ptr<summit::quitclearing::Pending> fPending;
    void clearLeftOver();
    std::string fGivenUpText; // of what is not tried any more
    bool sayWhatWasGivenUp();
    void clearChosen(const summit::quitclearing::Work&, std::function<void()> done);
    std::unique_ptr<summit::quitclearing::Note> fQuitNote;
    bool fLeftOver = false, fHoldForClearing = false; // under way; pages wait for it
    void clearSitesSince(int64_t since, int64_t until, bool usedBefore, summit::forgetting::SiteUses, std::function<void(const std::string& error)> done);
    void clearWebsiteData(unsigned types, std::set<std::string> kept, std::vector<std::string> sites, std::function<void()> done);
    void clearWebsiteDataOf(WebKitNetworkSession*, unsigned types, std::set<std::string> kept, std::vector<std::string> sites, std::function<void()> done);
    bool fQuitCleared = false;
    // Downloads a page starts by itself (#436): the second one without a
    // click or key press in between waits for the user's answer, per site,
    // in windows of the same kind.
    bool holdDownload(WebKitDownload*);
    uint64_t fGestures = 1;
    summit::PerBrowsingKind<std::map<std::string, bool>> fDownloadSites; // site: allowed
    std::map<uint64_t, uint64_t> fLastDownloadGesture; // tab id: fGestures then
    summit::PerBrowsingKind<std::map<std::string, std::vector<std::shared_ptr<FileDownload>>>> fHeldDownloads; // by site
    void guardFile(WebKitDownload*, WebKitNetworkSession*, std::unique_ptr<FileDownload>);
    void fileFailed(WebKitDownload*, FileDownload&, bool byPerson);
    void askAboutFile(uint64_t item, std::shared_ptr<FileDownload>);

    static Browser* sShared;
    summit::Profile fProfile;
    summit::ProfileWriter fWriter;
    // Saving failed (the reason), or works again (empty): told to the person (#837).
    void savingTrouble(const std::string& reason);
    // What was removed while saving failed: still to be taken out of the copies.
    std::vector<std::function<void(summit::Profile&)>> fScrubWhenSaved;
    UpdateStatus fUpdateStatus;
    void scheduleUpdateCheck(bool first);
    void updateScheduledConnections();
    guint fUpdateSource = 0;
    bool fProfileWritable = true;
    std::filesystem::path fConfigDir, fDataDir, fCacheDir, fProfilePath;
    // Tor windows' authorities are Summit's own list, always.
    std::string fCTLogList, fTLSRoots, fTorTLSRoots;
    // The authorities of this computer that pages trust in this run (#1058).
    std::vector<std::pair<std::string, std::shared_ptr<GTlsCertificate>>> fLocalAuthorities;
    bool fCertificateFilesChecked = false;
    WPEDisplay* fDisplay = nullptr;
    WebKitUserStyleSheet* fOverrideColorsSheet = nullptr;
    void applyMediaAids(bool initial);
public:
    // Whether the desktop has a dark appearance (the interface says, at start
    // and when it changes): pages' prefers-color-scheme (#739).
    void setDesktopDark(bool);
private:
    void applyOverrideColors(WebKitWebView*);
    WebKitWebContext* fContext = nullptr;
    WebKitNetworkSession* fSession = nullptr;
    WebKitNetworkSession* fPrivateSession = nullptr;
    WebKitSettings* fSettings = nullptr;
    WebKitSettings* fScriptsOffSettings = nullptr;
    WebKitSettings* fPrivateSettings = nullptr;
    WebKitSettings* fPrivateScriptsOffSettings = nullptr;
    std::vector<std::unique_ptr<Window>> fWindows;
    std::vector<std::unique_ptr<PermissionPrompt>> fPrompts;
    std::vector<std::unique_ptr<SignInQuestion>> fSignIns;
    guint fPromptsSource = 0;
    uint64_t fNextTabId = 1;
    guint fSaveSource = 0;
    bool fQuitting = false;
    // An "open in another application" question is showing (one at a time).
    bool fExternalPrompt = false;
    size_t fMaxLivePages = 8;
    guint fBudgetSource = 0;
    int64_t fBudgetDeadline = 0;
    guint fFreezeSource = 0;
    int64_t fFreezeDue = 0;
    int64_t fLastMcpRequest = 0;
    summit::FreezeTimings fFreezeTimings = summit::FreezeTimings::FromEnvironment();
    std::string fInspectorAddress;
    uint64_t fNextWindowId = 1000;
    Window* fFocused = nullptr;
    Window* fOpeningOver = nullptr;
    std::unique_ptr<Extensions> fExtensions;
    std::unique_ptr<Downloads> fDownloads;
    std::unique_ptr<Protections> fProtections;
    // The first pages after the start wait until the content blocker's lists
    // are in use (#858), for two seconds at most; later ones never do. Pages
    // also wait for the extensions that block to load (#1072, #1314).
    using PolicyHandler = gboolean (*)(WebKitWebView*, WebKitPolicyDecision*, WebKitPolicyDecisionType, Tab*);
    struct HeldNavigation {
        uint64_t tab;
        WebKitWebView* view; // only compared
        WebKitPolicyDecision* decision;
        PolicyHandler decide;
        bool isPrivate;
        bool lists, rules; // what it waits for
        int64_t since;
    };
    bool holdForLists(Tab&, WebKitWebView*, WebKitPolicyDecision*, PolicyHandler);
    void dropHeld(uint64_t tab);
    bool releaseHeld(); // whether pages still wait
    void heldEnded(Tab&);
    std::vector<HeldNavigation> fHeld;
    unsigned fHeldTimer = 0;
    int64_t fListsWaitSince = 0, fStartedAt = 0;
    summit::RulesClock fListsClock { 0 }; // from fListsWaitSince
    bool fListsWaitOver = false, fListsSeenReady = false;
    std::unique_ptr<Passwords> fPasswords;
    std::unique_ptr<Passkeys> fPasskeys;
    std::unique_ptr<Vpn> fVpn;
    std::string fVpnTimeZone;
    std::string fNetworkPaused;
    bool fSyncStopped = false; // by the pause: it goes on after it
    bool fOwnWayGiven = false, fOwnStoppedByScript = false; // Summit's own requests
    guint fScriptSource = 0;
    bool fNetworkLockWaived = false;
    void setNetworkPaused(const std::string&);
    std::unique_ptr<AutoFill> fAutoFill;
    std::unique_ptr<sync::Service> fSync;
    guint fSyncSource = 0;
    void serviceSync();
    // Tabs other devices sent (#725): into an ordinary window, or kept in the
    // profile until there is one.
    std::vector<sync::SyncedTab> tabsForSync() const;
    void takeSentTabs();
    bool openSentTabs(Window*);
    std::set<std::string> fAnnouncedSentTabs; // ids with a notification
    // Where typed addresses lead (#722, AddressField.cpp).
    summit::TypedRedirectWatch fTypedRedirects;
    void typedCommitted(Tab&);
    void typedTitled(Tab&);
    void wakeSync();
    // Closed and discarded tabs leave free memory with the browser's and the
    // network process's allocators: given back 5 s after the last page of a
    // burst goes, at most every 30 s (#620).
    void scheduleFreeMemoryRelease();
    bool fTextFieldFocused = false;
    std::optional<std::string> fSpellingLoaded; // Profile::spellingLanguage as the engine has it.
    guint fFreeMemorySource = 0;
    gint64 fLastFreeMemoryRelease = 0;
    void stopSync();
    std::unique_ptr<SafeBrowsing> fSafeBrowsing;
    std::unique_ptr<Pages> fPages;
    std::unique_ptr<Feeds> fFeeds;
    std::unique_ptr<LiveFolders> fLiveFolders;
    std::unique_ptr<SiteForgetting> fSiteForgetting;
    std::unique_ptr<Translation> fTranslation;
    std::unique_ptr<SinceLastVisit> fSinceLastVisit;
    std::unique_ptr<PageWatches> fPageWatches;
    std::unique_ptr<Look> fLook;
    std::unique_ptr<ElementPicker> fElementPicker;
    std::unique_ptr<PictureInPicture> fPictureInPicture;
    std::unique_ptr<PageNotices> fPageNotices;
    std::unique_ptr<NetworkStart> fNetworkStart;
    std::unique_ptr<PageTools> fPageTools;
    std::unique_ptr<VideoCodecs> fVideoCodecs;
    // Notification permissions: what the engine's processes know, and this
    // run's answers that were not saved (origin, allowed).
    std::map<std::string, bool> fAppliedNotificationPermissions;
    std::map<std::string, bool> fSessionNotificationPermissions;
    std::map<std::string, bool> notificationPermissions() const;
    void initializeNotificationPermissions();
    // A service worker's clients.openWindow() (a notification's click).
    static WebKitWebView* openWindowForServiceWorker(WebKitNetworkSession*, const char* url, gpointer);
    std::unique_ptr<McpService> fMcp;
    bool fFirstRunPending = false;
    bool fFirstRunShown = false;
    std::string fFirstRunSkip;
    GFileMonitor* fProfilesMonitor = nullptr;
    std::unique_ptr<WebApps> fWebApps;
    std::unique_ptr<TabCards> fTabCards;
    // Energy Saver and busy tabs (Energy.cpp).
    void startEnergyChecks();
    void stopEnergyChecks();
    void energyTick();
    void updateEnergySaver();
    void checkBusyTabs(int64_t now);
    void unloadUnusedTabs(int64_t now);
    // Unloads it, unless its page says a form has changes or it was used
    // meanwhile (idle: ms unused).
    void unloadUnlessEdited(Tab&, int64_t idle, UnloadReason);
    void editedFormAnswer(uint64_t tab, WebKitWebView*, std::optional<bool> edited, int64_t idle, UnloadReason);
    summit::energy::Tab energyTab(const Tab&, int64_t now);
    // What would end with the tab's page (#919), its forms asked now.
    void askUnloadLosses(Tab&, std::function<void(summit::energy::Losses)>);
    struct UnloadWork;
    void askBeforeUnloading(const std::vector<uint64_t>& tabs, std::function<void(std::shared_ptr<UnloadWork>)>);
    Tab* stillUnloadable(uint64_t tab, WebKitWebView*);
    // Memory Saver (#735, MemorySaver.cpp).
    void checkMemory(int64_t now);
    void saveMemory(const std::map<int, int64_t>& bytes);
    bool fMemoryReading = false;
    int64_t fMemoryCheckAt = 0;
    int fMemoryPressure = 0; // memory::Pressure
    // The questions before closing (#729, Closing.cpp): true when one is
    // asked, and then runs once the person goes on.
    bool openRouted(const std::string& url, const summit::routing::Decision&, Tab* from, bool select);
    Window* outsideWindow();
    Window* makeSmallWindow(bool isPrivate);
    bool ask(Window&, summit::Closing, const summit::ClosingState&, std::function<void()> then);
    bool fStartPagesTaken = false;
    void unresponsiveChanged(Tab&);
    guint fEnergySource = 0;
    unsigned fEnergyTicks = 0;
    std::optional<bool> fEnergySaving;
    GDBusProxy* fUPower = nullptr;
    GCancellable* fUPowerCancellable = nullptr;
    GObject* fPowerProfileMonitor = nullptr;
    summit::energy::BusyMonitor fBusyTabs;
    // The busy-tab notices up: taken down when their tabs are shown,
    // unloaded or closed (busyNoticesChanged).
    struct BusyNotice {
        std::string text;
        uint64_t window = 0;
        std::vector<uint64_t> tabs;
    };
    std::vector<BusyNotice> fBusyNotices;
    void busyNoticesChanged();
    uint64_t fEnergyFormCheck = 0;
    int64_t fEnergyFormCheckAt = 0;
    // url: the page a navigation goes to, whose site may have its own user
    // agent (#639; not in private and Tor tabs).
    WebKitWebsitePolicies* websitePolicies(bool tor = false, const std::string& url = { }, bool unrecorded = false);
};

// Preferences › Browsing › Energy (#626): Energy Saver's modes (Profile::
// energySaver's values, as air/OS's), and "Keep these sites awake" as text
// (sites between commas or spaces, each normalized; empty ones dropped).
struct EnergyModeChoice {
    const char* id;
    const char* label;
};
inline constexpr EnergyModeChoice kEnergyModes[] = { { "off", "Off" }, { "battery", "On battery" }, { "always", "Always" } };
// notASite: the first word that is none, which the list leaves out.
std::vector<std::string> ParseSiteList(const std::string& text, std::string* notASite = nullptr);
std::string SiteListText(const std::vector<std::string>& sites);

// The Linux Preferences page that has an air/OS Preferences section's
// settings (#631): "general", "privacy", "sites", "network", "sync",
// "containers" or "shortcuts" (#642).
std::string_view preferencesPage(std::string_view section);
// What can be chosen for Reader's articles (#1366), as menus and Preferences
// list it: Browser::readerChoice and setReaderChoice take a part's id.
struct ReaderPart {
    const char* id;
    const char* label;
    std::vector<std::pair<std::string, std::string>> choices; // id, label
};
const std::vector<ReaderPart>& ReaderParts();
// The commands that Window::runWindowCommand does, in both shells.
const std::vector<std::string_view>& WindowCommands();

} // namespace summit::desktop
