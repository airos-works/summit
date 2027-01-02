#pragma once
#include "AutoPictureInPicture.h"
#include "DarkPages.h"
#include "OwnConnections.h"
#include "NetworkSettings.h"
#include "Bookmarks.h"
#include "ContainerRules.h"
#include "LinkRouting.h"
#include "LiveFolders.h"
#include "MouseGestures.h"
#include "PageRecord.h"
#include "PageTweaks.h"
#include "ReaderLook.h"
#include "Protocol.h"
#include <chrono>
#include "ReadingList.h"
#include "SiteSearch.h"
#include "Pins.h"
#include "Spaces.h"
#include "TabHygiene.h"
#include "SyncTabs.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <tuple>
#include <ctime>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// Short-lived cloud authorization links must never be restored or synced.
bool SyncAuthorizationURL(std::string_view url);
// One browser window of a saved session.
struct WindowSession {
    std::vector<PageRecord> tabs;
    size_t selected = 0;
    // Window frame in screen coordinates (left, top, right, bottom); all zero
    // when the window was never placed.
    float frame[4] = {0, 0, 0, 0};
    // The window was maximized; frame is its normal size then (#916).
    bool maximized = false;
    // The first `pinned` tabs are pinned (small, icon-only tabs).
    size_t pinned = 0;
    // Original address of each pin, independent of subsequent navigations.
    std::vector<std::string> pinTargets;
    std::string PinTarget(size_t index) const
    {
        return index < pinned && index < pinTargets.size() ? pinTargets[index] : std::string();
    }
    // Each pin's own name from Edit Pin… (#632), empty for the page's title;
    // parallel to pinTargets, possibly shorter.
    std::vector<std::string> pinTitles;
    std::string PinTitle(size_t index) const
    {
        return index < pinned && index < pinTitles.size() ? pinTitles[index] : std::string();
    }
    // Which of the profile's pins (Profile::pins, #1030) each pinned tab
    // belongs to; parallel to the pins, empty before MakePins(). The lists
    // above repeat what the pins say, for older versions.
    std::vector<std::string> pinIDs;
    // The folders among the profile's pins that this window shows closed.
    std::vector<std::string> closedPins;
    // When each tab was last used (#633, TabHygiene.h TabUseNow), seconds
    // since the epoch; parallel to tabs, possibly shorter (0: unknown, or
    // the site of its https page had not answered yet, TabHygiene.h RecordOf).
    std::vector<int64_t> lastUsed;
    // Each tab's container (Firefox's contextualIdentities), 0 for none;
    // parallel to tabs, possibly shorter (older sessions).
    std::vector<uint32_t> containers;
    // Tab groups: each tab's group is an index into groups plus one, 0 for
    // none; parallel to tabs, possibly shorter (older sessions).
    struct TabGroup {
        std::string title;
        std::string color; // grey, blue, red, yellow, green, pink, purple, cyan, orange
        bool collapsed = false;
        // The group it is in (#736, TabGroups.h): an index into groups plus
        // one, 0 at the top.
        uint32_t parent = 0;
        bool operator==(const TabGroup& other) const { return title == other.title && color == other.color && collapsed == other.collapsed && parent == other.parent; }
        bool operator!=(const TabGroup& other) const { return !(*this == other); }
    };
    std::vector<TabGroup> groups;
    std::vector<uint32_t> tabGroups;
    // Folders of pinned tabs (#736): each pin's folder is an index into
    // pinFolders plus one, 0 for none; parallel to the pins, possibly shorter.
    struct PinFolder {
        std::string title, icon, color;
        bool operator==(const PinFolder&) const = default;
    };
    std::vector<PinFolder> pinFolders;
    std::vector<uint32_t> pinFolderOf;
    // Tab tilings (#336): their lines of tiles as indices into tabs (rows,
    // or columns), the arrangement (TileArrangementName), the shares, and
    // follower mode's leader and follower (indices, -1 for none).
    struct Tiling {
        std::vector<std::vector<uint32_t>> lines;
        bool columns = false;
        std::string arrangement;
        std::vector<double> lineShares;
        std::vector<std::vector<double>> tileShares;
        int32_t leader = -1, follower = -1;
        bool operator==(const Tiling&) const = default;
    };
    std::vector<Tiling> tilings;
    // Extensions: the tabs hidden with Firefox's tabs.hide() (indices into
    // tabs), the values extensions keep with each tab (JSON {extension:
    // {key: value JSON}}, parallel to tabs, possibly shorter) and with the
    // window (sessions.setTabValue, setWindowValue).
    std::vector<uint32_t> hiddenTabs;
    std::vector<std::string> tabValues;
    std::string windowValues;
    // The extension whose sidebar the window showed (#389), or empty.
    std::string sidebar;
    // Spaces (#629): each tab's space id (parallel to tabs, possibly
    // shorter; empty: the first space) and the space the window shows.
    std::vector<std::string> tabSpaces;
    std::string space;
    // Compact Mode and Focus Mode (#630): the chrome hides until the
    // pointer reaches the window's edge.
    bool compact = false, focus = false;
    // Not a window: pins that no window had room for, which older versions open
    // (WindowsForSaving in Pins.h). Dropped when a file with pins is read.
    bool onlyPins = false;
    bool HasFrame() const { return frame[2] > frame[0] && frame[3] > frame[1]; }
};
// Forget This Site: the tabs of the site load again without being a visit, also
// when they are restored at the next start (PageRecord::byForgetting).
void MarkForgotten(WindowSession&, const std::string& site);
// A server certificate the user chose to trust for a host although it failed
// verification: typically a router or NAS with a self-signed certificate.
struct TrustedCertificate {
    std::string host;
    std::string sha256; // lower-case hex SHA-256 of the DER leaf certificate
    std::string subject;
    int64_t added = 0;  // seconds since the epoch
};
// A certificate exception lapses a week after it was made (#409), as in
// Chrome; one without a date (from older versions) has lapsed.
constexpr int64_t kTrustedCertificateLifetime = 7 * 24 * 3600;
inline bool TrustedCertificateExpired(const TrustedCertificate& certificate, int64_t now)
{
    return certificate.added <= 0 || now - certificate.added > kTrustedCertificateLifetime;
}
// A website installed as an app (#75): its own window and launcher.
struct WebApp {
    std::string id;       // letters and digits, unique
    std::string name;
    std::string startURL;
    std::string scope;    // pages under this address belong to the app
    std::string launcher; // the launcher file (Deskbar and Tracker open it)
    // Its windows open in Focus Mode (#630): the page alone.
    bool focusMode = false;
};
// A contact card or postal address for AutoFill (#149). Kept in the profile,
// as Firefox keeps its addresses in a plain file: it is what the user types
// into forms anyway, and the suggestion list reads it on the window's thread
// without the key store's prompts. Payment cards are secrets and live in the
// key store (AutoFillStore.h).
struct AutoFillAddress {
    std::string id; // letters and digits, unique
    std::string givenName, familyName, organization;
    std::string street; // lines separated by '\n'
    std::string city, region, postalCode, country, email, tel;
    int64_t added = 0; // seconds since the epoch
    bool operator==(const AutoFillAddress&) const = default;
};
// Its fields with their names in profile.json (and in the AutoFill page
// script's messages), in the order forms usually have them.
const std::vector<std::pair<const char*, std::string AutoFillAddress::*>>& AutoFillAddressFields();
// The shield panel's choices for a site (#319), by registrable domain
// (CrossSiteCookieSite()).
struct SiteShields {
    // "Shields down": every protection off (blocker, cross-site cookies,
    // fingerprinting, parameter stripping when #324 lands).
    bool off = false;
    // "" the default level, "standard", "aggressive" ("off" stays in
    // Profile::contentBlockingOff).
    std::string blocking;
    // Block scripts: no JavaScript on the site's pages.
    bool scriptsOff = false;
    bool httpsOnly = false;
    // #343: http pages allowed on the site even with HTTPS-Only everywhere.
    bool httpsOnlyOff = false;
    // #337: cookie notices are not hidden on the site.
    bool cookieNoticesShown = false;
    // #324: links to and from the site keep their tracking parameters.
    bool linkTrackingKept = false;
    // #328: the site's data is removed when its last tab closes
    // (forgetOnClose), or never by that rule or when Summit quits: a site to
    // stay signed in to (keepSignedIn).
    bool forgetOnClose = false;
    bool keepSignedIn = false;
    // #456: hardened mode (Lockdown Mode: no JIT, WebAssembly, WebGL, WebGPU
    // and the rest) for the site, or not even when it is on everywhere.
    // Shields down leave it as it is: it protects the computer, not privacy.
    bool hardened = false;
    bool hardenedOff = false;
    // #639: the site's user agent ("" the default; SiteUserAgentChoices()),
    // its web fonts ("" the default, "allow", "third-party" blocks other
    // sites' fonts; Profile::webFonts is the default) and Reader view
    // whenever its page is an article.
    std::string userAgent, webFonts;
    bool readerAlways = false;
    // #628: Compatibility mode, for a site that does not work: shields down
    // (blocker, cross-site cookie blocking, fingerprinting noise, cookie
    // notice and annoyance hiding off), the default user agent, web fonts
    // allowed and every extension off on its pages. The choices above are
    // kept and come back when it is reset.
    bool compatibility = false;
    // The user agent and web fonts in force (Compatibility mode's, else the
    // site's own choice).
    std::string UserAgentChoice() const { return compatibility ? std::string() : userAgent; }
    std::string WebFontsChoice() const { return compatibility ? std::string("allow") : webFonts; }
    bool empty() const { return !off && blocking.empty() && !scriptsOff && !httpsOnly && !cookieNoticesShown && !linkTrackingKept
        && !forgetOnClose && !keepSignedIn && !hardened && !hardenedOff && !httpsOnlyOff && userAgent.empty() && webFonts.empty()
        && !readerAlways && !compatibility; }
    bool operator==(const SiteShields&) const = default;
};
// Everything the shield panel shows for a site: its SiteShields and its
// entries in the profile's other per-site lists.
struct SiteShieldChoices {
    SiteShields shields;
    // Profile::contentBlockingOff, crossSiteCookieSites (its third parties
    // keep their cookies) and fingerprintingOff (#322).
    bool blockerOff = false, crossSiteCookies = false, fingerprintingOff = false;
    bool empty() const { return shields.empty() && !blockerOff && !crossSiteCookies && !fingerprintingOff; }
    bool operator==(const SiteShieldChoices&) const = default;
};
// Applies a change from the shield panel or Preferences (kSitePermissionChange's
// permission and state) to a site's choices: "shields" 0 down, -1 up;
// "content-blocker" 0 off, 1 Standard, 2 Aggressive, -1 the default level;
// "cross-site-cookies" 1 kept, -1 withheld; "fingerprinting" 0 off, -1 on;
// "javascript" 0 off, -1 on; "https-only" 1, -1; "hardened" 1 on, 0 off even
// when it is on everywhere, -1 the default; "cookie-notices" 0 shown,
// -1 hidden; "link-tracking" 0 parameters kept, -1 removed; "forget-on-close" 1
// forgotten when its tabs close, 0 kept (stay signed in), -1 the default;
// "compatibility" 1 Compatibility mode on, 0 or -1 off (#628); "forget"
// every choice gone. False for other permissions.
bool ApplyShieldChange(SiteShieldChoices&, const std::string& permission, int32_t state);
// A choice of a shield panel menu (#639): the value kept and its label.
struct SiteChoice {
    const char* id;
    const char* label;
};
// The per-site user agents, "" (the default) first: "user-agent" changes
// take the index of one.
const std::vector<SiteChoice>& SiteUserAgentChoices();
// The agent of a SiteShields::userAgent choice; nullptr for the default or
// an unknown one.
const char* SiteUserAgent(std::string_view choice);
// The web font choices ("allow", "third-party"): "web-fonts" changes take
// the index of one (-1 the default).
const std::vector<SiteChoice>& WebFontChoices();
// What the engine's contexts are told for a site with these choices: each
// policy (BWebKitContext::SetSitePermission's permission) and its state, -1
// for none of the site's own. Shields down turn the blocker, cross-site
// cookie blocking, fingerprinting protection, cookie notice and annoyance
// hiding off; scripts and HTTPS-only keep the site's choice. Compatibility
// mode (#628) does what shields down do and turns extensions off
// ("extensions" 0).
std::vector<std::pair<std::string, int32_t>> ShieldSitePolicies(const SiteShieldChoices&);
// Whether Profile keeps fingerprinting protection's sites (#322,
// fingerprintingOff): until it does, the shield panel offers no switch for it.
bool SiteFingerprintingChoices();
// A text the Translate window translated (#334), kept unless the user turns
// its history off; never from a private window.
struct TranslationHistoryItem {
    std::string from, to, text, result;
    int64_t time = 0; // seconds since 1970
    bool operator==(const TranslationHistoryItem&) const = default;
};
// Translation choices (#334), in profile.json as "translation".
struct TranslationPreferences {
    // Offer to translate pages in a language other than the target.
    bool offer = true;
    // While Blend in sends US English, automatically use installed
    // models. Downloading missing models still needs a user action.
    bool autoBlendIn = false;
    // The language pages and text go to; empty for the system's first
    // language (Locale preferences).
    std::string target;
    // Languages translated without asking, languages never offered (keys
    // as PageLanguageKey gives them), and sites never offered
    // (CrossSiteCookieSite() names; a site covers its subdomains).
    std::set<std::string> always, never, neverSites;
    // The Translate window keeps its last kHistoryLimit translations.
    bool keepHistory = true;
    std::vector<TranslationHistoryItem> history;
    static constexpr size_t kHistoryLimit = 50, kHistoryTextLimit = 5000;
    bool operator==(const TranslationPreferences&) const = default;
};
// Since Last Visit (docs/since-last-visit.md), in profile.json as
// "sinceLastVisit": when the person comes back to a page, what is new or
// changed on it since their last visit is marked, with a counter to step
// through it. What it remembers of pages is kept apart
// (sincelastvisit::Store); these are only the choices.
struct SinceLastVisitPreferences {
    // Whether pages can be tracked at all (the page menus' Track Changes).
    bool enabled = true;
    // "tint" (the new text tinted, marks beside the scroll bar and the
    // counter), "marks" (the marks and the counter; a change is tinted only
    // while it is stepped to) or "count" (the counter only).
    std::string style = "tint";
    // Tracked pages not visited for this long stop being tracked; 0: never.
    int keepDays = 0;
    static constexpr int kKeepChoices[] = { 30, 90, 365, 0 };
    bool operator==(const SinceLastVisitPreferences&) const = default;
};
enum class TranslationOffer { None, Offer, Automatic, AutomaticLocal };
// What a page in language on site gets: the rules for the site, then for
// the language, then whether pages are offered at all.
TranslationOffer DecideTranslation(const TranslationPreferences&, const std::string& language, const std::string& site,
    bool blendingInWithModels = false);

// In a tab's back/forward list (PageRecord::sessionState as air/OS's engine
// writes it: each string after its length), an address that is another now.
void MoveSessionAddress(std::string& sessionState, std::string_view from, std::string_view to);
struct ClosedSession {
    uint64_t id = 0;
    int64_t time = 0;
    std::vector<PageRecord> tabs;
    bool window = false;
    size_t index = 0;
    // The tabs closed in one action (Close Other Tabs, a group) share this:
    // each is a session of its own, and all of them are one close (#818).
    uint64_t batch = 0;
};

// A closed window (or its tabs) as one that can be opened: its pins, groups,
// folders and containers from each tab's place (#818).
WindowSession ReopenedWindow(std::vector<PageRecord> tabs);

// Flush an owner-only temporary file before replacing an existing file.
void WriteProfileFile(const std::filesystem::path&, const std::string& bytes);
// For the tests, which end a process there: called after each step of such a
// write (not on Windows).
extern void (*gWriteStepForTests)();
// A write that was cut off (Summit was killed, the computer went off) leaves
// its unfinished file beside path, with everything in it (#849). Removes those:
// ordinary files of this user with exactly such a name, none that this process
// writes. olderThan: seconds, so that another process's write is left alone; 0
// only for a caller that holds the profile's lock.
constexpr int64_t kUnfinishedSeconds = 300;
void RemoveUnfinishedFiles(const std::filesystem::path& path, int64_t olderThan);

struct ProfileLoad;
// An address that was typed and led to another site (#722, AddressField.h).
struct TypedRedirect {
    // As typed, with its scheme; and where it led, without query or fragment
    // (exact: it had none, so it can be opened as it is).
    std::string url, target, title;
    int visits = 1;
    // Seconds since the epoch.
    int64_t visited = 0;
    bool exact = true;
    const std::string& Opens() const { return exact ? target : url; }
    bool operator==(const TypedRedirect&) const = default;
};

// Names an entry of Profile::recentlyCleaned for the archive's page: made of
// its time and address, 16 hex digits.
std::string ArchiveID(const PageRecord&);

struct Profile {
    // Open windows, front to back as they were created. Older builds only
    // read "tabs" and "selected", which hold the first window.
    std::vector<WindowSession> windows;
    // Most recently closed last. Keep the sequence across restarts, including
    // after the last session is restored, so old IDs cannot name a new close.
    std::vector<ClosedSession> closedSessions;
    uint64_t lastClosedSessionID = 0;
    // The last 25 closes are kept. Several tabs closed in one action count
    // as one: record each with the same batch, which starts at 0.
    void RecordClosedSession(std::vector<PageRecord>, bool window, size_t index, uint64_t* batch = nullptr);
    std::optional<ClosedSession> TakeClosedSession(std::string_view id);
    size_t ForgetClosedPages(const std::function<bool(const PageRecord&, int64_t)>&);
    // In folders: the bookmarks bar and Other Bookmarks. profile.json keeps
    // the folders in "bookmarkTree" and every bookmark in "bookmarks" too, the
    // flat list older builds read (they ignore the folders).
    Bookmarks bookmarks;
    // Opaque, device-local receipt for a profile write. This is never sent
    // to a provider or used as an account or device identifier.
    std::string syncReceipt;
    std::vector<PageRecord> history;
    // Reading List (#156): pages to read later, newest first ("readingList"
    // beside the bookmarks in profile.json; offline copies in ReadingList/).
    std::vector<ReadingListItem> readingList;
    // Where the Home button goes; empty means the built-in start page.
    std::string homeURL;
    bool showBookmarksBar = true;
    bool verticalTabs = false;
    bool verticalTabsCollapsed = false;
    // The expanded tab sidebar's width in points (at 100 %, before any
    // interface scale); 0 for the front end's own default. Dragging the
    // sidebar under its minimum collapses it instead (verticalTabsCollapsed).
    int verticalTabsWidth = 0;
    // The width of the panel an extension shows beside the page (#1086), in
    // points; 0 for the usual one.
    int extensionSidebarWidth = 0;
    // The side of the vertical tabs (#1378): "left" or "right". Synced.
    std::string sidebarSide = "left";
    // The address field at the top of the sidebar, and not in the toolbar
    // (#1036). Only with vertical tabs that are not collapsed.
    bool addressInSidebar = false;
    // Spaces (#629, Spaces.h): the profile's list, synced as one record per
    // space, and the container each space's new tabs open in (this device's).
    SpaceMap spaces;
    // Its file was last written by a version that doesn't keep the spaces'
    // themes: what it lacks of them was not removed here. Until the next sync.
    bool spaceThemesLost = false;
    // The same for the synced settings of January 2027 and later (kLaterSettings
    // in Profile.cpp): those that the file lacked. They come from the other
    // devices at the next sync, and aren't sent to them.
    std::set<std::string> lostSettings;
    SpaceContainers spaceContainers;
    // The spaces with a lock (#1377, SpaceLock.h), and when it falls shut.
    // This device's: not synced.
    struct SpaceLocks {
        std::set<std::string> spaces;
        int minutes = 15;
        bool withScreen = true;
        // Those that are unlocked now, and when they were used last. Never saved.
        std::map<std::string, int64_t> open;
    } spaceLocks;
    // Pinned tabs, their folders and the favourites (#1030, Pins.h), the same
    // in every window. pinsKept: the profile has its own (MakePins() was here);
    // until then the windows' pinned tabs are all there is. pinsJoined: they
    // were synced as they are now. A profile that an older version saved has
    // neither, so that pins which are missing there count as never known and
    // not as deleted.
    PinMap pins;
    bool pinsKept = false, pinsJoined = false;
    // The pins that the person opened without the container they name, because
    // this device has none of that name: pin id -> that name (ContainerOfPin).
    // Of this device alone: others can have the container.
    std::map<std::string, std::string> pinsWithoutContainer;
    // Names that containers had on this device before they were renamed, for
    // the pins that still say them: name -> number (NoteContainerNames).
    std::map<std::string, uint32_t> earlierContainerNames;
    // Compact Mode (#630) for new windows: the last window's choice.
    bool compactMode = false;
    // The toolbar's VPN button (#333): shown unless the user hid it.
    bool showVpnButton = true;
    TranslationPreferences translation;
    SinceLastVisitPreferences sinceLastVisit;
    // Preferences › Browsing › Spelling: the dictionary to check with ("de_DE");
    // empty for the system's language.
    std::string spellingLanguage;
    // View › Zoom Text Only: zooming changes the text's size, not the page's.
    bool zoomTextOnly = false;
    // Accessibility aids (#118): View › Caret Browsing (F7), Reduce Motion
    // (prefers-reduced-motion) and Increase Contrast (prefers-contrast), and
    // Preferences › Browsing's minimum font size (CSS pixels, 0 for none).
    bool caretBrowsing = false, reduceMotion = false, increaseContrast = false;
    int minimumFontSize = 0;
    // View › Override Page Colours: pages drawn in high-contrast colours of
    // the browser's choosing, whatever their style sheets say.
    bool overrideColors = false;
    // Appearance › Use website colours (#643): the toolbar and the selected
    // tab take the page's theme colour (private windows never do).
    bool useWebsiteColors = false;
    // Page Tweaks (#637, PageTweaks.h), by host; hosts without any are not
    // listed. Synced.
    std::map<std::string, PageTweak> pageTweaks;
    // How Reader shows articles (#1366). Synced.
    ReaderLook readerLook;
    // Preferences › Browsing: unload long-unseen background tabs when memory
    // is low (#116).
    bool unloadWhenMemoryIsLow = true;
    // Energy Saver (#626, docs/energy-saver.md), in profile.json as
    // "energySaver": {"mode", "unloadAfterMinutes", "keepAwake",
    // "busyTabWarnings"}. mode: "off", "battery" (on battery or when the
    // system saves power) or "always"; while it saves, background tabs not
    // used for unloadUnusedMinutes (0: never) are unloaded, except the
    // keep-awake sites (host names, subdomains included). busyTabWarnings
    // (#640): say when a hidden tab keeps using a lot of CPU.
    std::string energySaver = "battery";
    int unloadUnusedMinutes = 30;
    std::vector<std::string> keepAwakeSites;
    bool busyTabWarnings = true;
    // Preferences › Browsing: freeze tabs hidden for a while (#617,
    // TabFreezing.h).
    bool freezeHiddenTabs = true;
    // Downloads carry where they came from (#436): the SUMMIT:origin and
    // SUMMIT:referrer attributes, never in private windows.
    bool recordDownloadOrigin = true;
    // Shift+right-click opens Summit's own menu even where a page cancels
    // or replaces the context menu (#638); the page does not see that click.
    bool shiftContextMenu = true;
    // Tools for the page, all off by default and synced: a Search button
    // beside selected text (#720, SelectionSearch.h) and the toolbar going
    // away while the page is scrolled down (#732, ScrollChrome.h).
    bool selectionSearchButton = false;
    bool hideToolbarWhileScrolling = false;
    // Experimental desktop page overview. Opt in separately on each device.
    bool pageMinimap = false;
    // Pulling a page down at its top loads it again (PullToReload.h; Android).
    bool pullToReload = true;
    // Windows a page opens with a size of its own (window.open): "tabs",
    // "windows", or "default", as the platform did before there was a choice
    // (#740): windows on air/OS, tabs on Linux. Synced.
    std::string popUps = "default";
    bool PopUpsAsTabs(bool usual) const { return popUps == "default" ? usual : popUps == "tabs"; }
    // New small windows (#716) stay above other programs' windows (#841),
    // where a program can ask for that. Synced.
    bool smallWindowsAbove = false;
    // Small windows not used for this many hours close (#1371, TabHygiene.h
    // SmallWindowHours); 0: never. Synced.
    int smallWindowHours = 0;
    // Automatic Picture in Picture (#719, AutoPictureInPicture.h) and the
    // sites it is off for.
    autopip::Settings autoPictureInPicture;
    // Dark Pages (#739, DarkPages.h). What is known of each site goes with
    // the history and is never synced.
    darkpages::Settings darkPages;
    darkpages::Verdicts darkPageSites;
    // Whether Summit starts with the windows and tabs open when it last quit
    // (or the system shut down), where they were; otherwise with one window.
    bool restoreSession = true;
    bool recentTabOrder = false;
    // Starting (#728). With restoreSession: the windows and tabs come back
    // but none loads until it is selected (startUnloaded). Pages opened at
    // every start, after the restored ones (at most kMaxStartPages).
    bool startUnloaded = false;
    std::vector<std::string> startPages;
    static constexpr size_t kMaxStartPages = 20;
    // Questions before closing (#729; "closeWarnings"; CloseQuestions.h):
    // a window with several tabs, a tab group, quitting while downloading.
    struct CloseWarnings {
        bool window = true, group = true, downloads = true;
        bool operator==(const CloseWarnings&) const = default;
    } closeWarnings;
    // Defaults for every site (#730): no site may ask to send notifications
    // (those already allowed keep it), and the sites whose sound is off
    // (host names; SiteMuted).
    bool blockNotificationRequests = false;
    std::set<std::string> mutedSites;
    // Link routing (#715), gestures and mouse buttons (#717, #718, #740).
    routing::Rules linkRouting;
    // Live folders (#737): what they list; their rows are never saved.
    // Not synced: they rely on this device's sign-ins.
    std::vector<live::Folder> liveFolders;
    // Tabs other devices sent here (#725; SyncTabs.h), oldest first, until a
    // window has opened them: they outlast a quit before that. Not synced.
    std::vector<sync::SentTab> sentTabs;
    // The ids of the latest that were opened or forgotten: sync may deliver
    // a tab again after an interruption.
    std::vector<std::string> doneSentTabs;
    static constexpr size_t kMaxDoneSentTabs = 256;
    // From sync::Service: false for one that is known or unusable.
    bool ReceiveSentTab(sync::SentTab);
    // From the front end, for each tab it opens: true the first time only.
    // Save the session with it, so that a tab is never in neither.
    bool SentTabOpened(const std::string& id);
    size_t ForgetSentTabs(const std::function<bool(const sync::SentTab&)>&);
    mouse::Settings mouse;
    // Memory Saver (#735; MemorySaver.h): "off", "moderate", "balanced" or
    // "maximum". Not synced.
    std::string memorySaver = "balanced";
    // Tabs (#632, #633, #645; "tabPreferences" in profile.json; TabHygiene.h
    // parses the names): what closing a pinned tab does ("reset", "unload",
    // "close"); unread counts from pinned tabs' titles as badges, except on
    // these sites (host names); "Close tabs not used for" in hours (0:
    // never); new tabs next to the current one; closing a tab returns to the
    // tab that opened it; the click that previews a link ("shift", "alt", "off").
    struct TabPreferences {
        std::string pinnedClose = "reset";
        bool unreadBadges = true;
        std::set<std::string> unreadBadgesOff;
        int closeUnusedHours = 0;
        bool shareAcrossWindows = false;
        bool newTabsNextToCurrent = false;
        // At the top, below the pins (#1372). Older versions know only the one
        // above, which wins when it is set there: use the two functions.
        bool newTabsFirst = false;
        // A new tab joins the group of the tab on show.
        bool newTabsInGroup = false;
        enum class Place { End, Next, Top };
        Place NewTabPlace() const { return newTabsNextToCurrent ? Place::Next : newTabsFirst ? Place::Top : Place::End; }
        void SetNewTabPlace(Place place)
        {
            newTabsNextToCurrent = place == Place::Next;
            newTabsFirst = place == Place::Top;
        }
        bool returnToOpener = false;
        std::string linkPreviewClick = "shift";
        // A link or address already open goes to its tab (#731,
        // TabOrganizer.h): "off", "window" or "all".
        std::string switchToOpen = "off";
        // A card with a picture of the page while the pointer rests on a tab
        // (#713), and cards of the tabs while Ctrl+Tab is held (#714).
        bool hoverCards = true;
        bool switcherCards = true;
        bool operator==(const TabPreferences&) const = default;
    } tabPreferences;
    // Recently Cleaned (#633), the archive (#1355): tabs "Close tabs not used
    // for" closed, oldest first, at most kMaxRecentlyCleaned and a MiB. Each
    // one's visited is when, and its closedPlace has the space and the container
    // it was in and nothing else. spacelock::MayShow says which may be listed. In the file
    // the latest 100 are as older versions know them, and all in archivedTabs;
    // archivedContainers has the containers, which those carry along.
    std::vector<PageRecord> recentlyCleaned;
    static constexpr size_t kMaxRecentlyCleaned = 2000;
    // Every way that closes tabs for the person (unused, a cleared space, small
    // windows) brings them here. Only those with TabRecord::Allowed are taken.
    void RecordCleanedTabs(std::vector<CleanedTab> tabs, int64_t now);
    // One by its ArchiveID, taken out (to open or remove it).
    std::optional<PageRecord> TakeCleanedTab(std::string_view id);
    // "Clear": all but those of locked spaces. How many went.
    size_t ClearCleanedTabs();
    // Containers that are gone: their closed tabs and windows and cleaned tabs
    // go, which would otherwise open again outside them, and their proxies; the
    // spaces that opened new tabs in them open them in none. Whether any did.
    bool ForgetContainers(const std::function<bool(uint32_t container)>& gone);
    // Push messages (#148) arrive only while Summit runs: closing the last
    // window leaves it running without windows while a site may notify.
    // File › Quit still quits.
    bool backgroundNotifications = true;
    // "haiku" draws the window like other Haiku applications (real buttons and
    // tabs); "safari" is the flat, Safari-like look.
    std::string interfaceStyle = "haiku";
    // The engine that searches text typed in the address field (SearchEngines()).
    std::string searchEngine = "duckduckgo", searchEngineFallback = "duckduckgo";
    // Search engines and site searches of the user's own (#721, SiteSearch.h),
    // synced. Saving one tidies and checks it (the answer is what is wrong,
    // "" when it was saved) and gives a new one its id; removing the chosen
    // engine goes back to the one before it. Both tell the address field.
    CustomEngines customEngines;
    std::string SaveCustomEngine(CustomEngine);
    bool RemoveCustomEngine(const std::string& id);
    // Return goes to a tab that has the typed address open instead of loading
    // it again (#722, AddressField.h). Synced.
    bool openTabFirst = false;
    // Where downloads go (#954, DownloadPlace.h): a folder's whole path, empty
    // for the system's Downloads, and whether each one asks. Not synced: the
    // folders of each device are its own.
    std::string downloadFolder;
    bool askDownloadPlace = false;
    // Suggestions from the search engine in the address field (#825,
    // SearchSuggest.h): what is typed goes to it. Not synced: each device is
    // asked by itself.
    bool searchSuggestions = false;
    // Where typed addresses led (#722, AddressField.h), newest first. Part of
    // the history: forgotten with it, never synced, not in private windows.
    std::vector<TypedRedirect> typedRedirects;
    // Sites that the address field never offers or completes (#1365): hosts
    // without "www.", each with its subdomains, synced. Give it to MatchAddress
    // and AddTypedRedirects. NeverSuggest takes an address or a host; false
    // when nothing changed.
    std::set<std::string> neverSuggest;
    bool NeverSuggest(std::string_view address);
    // Shift+Delete on a row of the history: the page goes from the history and
    // from what was typed for it. Bookmarks and open tabs stay.
    bool RemoveSuggestion(const std::string& url);
    // What a TypedRedirectWatch returned; false when nothing changed. now:
    // seconds since the epoch.
    bool RememberTypedRedirect(TypedRedirect, int64_t now);
    // Whether the history has an https page of url's host (as the engine writes
    // it, xn--). A name typed without a scheme then does not go to http by
    // itself (#1016). Only reads, so private windows may ask too.
    bool OpenedOverHttps(std::string_view url) const;
    // Private windows' engine (#624): empty for the one above; a built-in
    // one or one of the user's own.
    std::string privateSearchEngine;
    // !bangs in the address field (#624, Bangs.h), and whether AI answer
    // services are among them.
    bool bangs = true, bangsAI = true;
    // Gives the address field these settings (Address.h, Bangs.h).
    void ApplySearchSettings() const;
    // Commands chosen in the address field (#631, Commands.h): by command
    // and the text typed, how often (decaying with a 30-day half-life) and
    // when last. Never from private or Tor windows.
    struct CommandPick {
        double count = 0;
        int64_t last = 0;
    };
    std::map<std::string, std::map<std::string, CommandPick>> commandPicks;
    // Preferences › Shortcuts (#642, Shortcuts.h): the keys the user gave
    // commands, by registry id ("" = none; absent = the default), and each
    // command's choice when a page uses its keys ("browser", "page", "ask").
    struct ShortcutSettings {
        std::map<std::string, std::string> keys;
        std::map<std::string, std::string> policies;
        bool operator==(const ShortcutSettings&) const = default;
    };
    ShortcutSettings shortcuts;
    bool ChooseSearchEngine(const std::string& id);
    bool ForgetExtensionSearchEngine(const std::string& identifier);
    // Preferences › Compatibility: a UserAgentPresets() identifier.
    std::string userAgent = "default";
    // Web fonts on every site without a choice of its own (#639): "allow"
    // or "third-party" (other sites' fonts blocked). A site's own fonts are
    // never blocked: at Standard the engine spares a site's own requests
    // from Summit's lists.
    std::string webFonts = "allow";
    // Page zoom remembered per site (ZoomKey()); sites at 100% are not listed.
    std::map<std::string, double> siteZoom;
    // Extensions whose action button is not on the toolbar (their actions
    // are in the toolbar's extensions menu), by installation identifier.
    std::set<std::string> unpinnedExtensions;
    // The initial manifest placement, or the placement the user chose later.
    // Remember it when an extension is updated or installed again.
    std::map<std::string, std::string> extensionActionAreas;
    bool RememberExtensionActionArea(const std::string& id, const std::string& area);
    std::string ExtensionActionArea(const std::string& id) const;
    bool SetExtensionActionPinned(const std::string& id, bool pinned);
    // Certificates trusted despite failing verification, by host.
    std::vector<TrustedCertificate> trustedCertificates;
    // What sites may do, as the user answered when they asked: permission
    // ("notifications", "geolocation") -> origin ("https://host[:port]") ->
    // allowed. Sites not listed ask again.
    // "storage-access" answers are for a site pair, "top-site embedded-site"
    // (StorageAccessPair()): whether a frame of the embedded site may have
    // its cookies on the top site's pages.
    std::map<std::string, std::map<std::string, bool>> sitePermissions;
    // When a sitePermissions answer lapses (#344): seconds since 1970, for
    // answers given "for 24 hours" or "for a week"; answers not listed last
    // until removed. Expired ones are dropped when the profile is read and by
    // DropExpiredSitePermissions(). Saved inside sitePermissions as
    // {"allowed": bool, "until": seconds}, which older versions drop.
    std::map<std::string, std::map<std::string, int64_t>> sitePermissionUntil;
    // Preferences › Privacy (#141): cross-site tracking prevention, as in
    // Safari (third-party cookies are blocked unless a frame is granted
    // storage access), and the sites whose embedded third parties keep
    // their cookies anyway (host names, CrossSiteCookieSite()).
    bool preventCrossSiteTracking = true;
    // HTTPS-First (#160): http:// pages are tried over https first.
    bool httpsFirst = true;
    // HTTPS-Only (#343): a page that cannot be loaded over https is not
    // loaded over http without asking (the warning's Continue).
    bool httpsOnly = false;
    // Hardened mode for every site (#456, Preferences › Privacy); a site's
    // own choice (SiteShields::hardenedOff) still counts.
    bool hardenedEverywhere = false;
    // #517. Familiarity is derived from the current profile, never a
    // second record of history. A site's explicit choice takes precedence.
    bool hardenUnfamiliar = false;
    std::set<std::string> FamiliarHosts() const;
    struct Hardening { bool enabled, defaultOn, unfamiliar; };
    // Pass the current snapshot for frequent UI reads. Private sessions
    // pass an empty set, so sites cannot infer regular browsing history.
    Hardening HardeningFor(const std::string& url, const std::set<std::string>* familiar = nullptr) const;
    // Preload pages and connect ahead (#416): rel=prefetch and preconnect,
    // speculation rules, DNS prefetching and the address field's
    // connection while typing. Off in private windows and with the
    // blocker set to strict, whatever this says.
    bool preloadPages = true;
    // Let websites ask to use USB, serial, HID and Bluetooth devices (#470):
    // navigator.usb, .hid and .bluetooth. Never in private or Tor windows.
    bool deviceAccess = true;
    // WebRTC IP handling policy (#339), Chrome's names:
    // "default" (every interface), "default_public_and_private_interfaces"
    // (the default route, host addresses behind mDNS names until camera or
    // microphone access: Summit's default), "default_public_interface_only"
    // (host addresses never shown), "disable_non_proxied_udp" (relay only).
    // A manual proxy restricts WebRTC to relays.
    std::string webrtcIPPolicy = "default_public_and_private_interfaces";
    bool SetWebRTCIPPolicy(const std::string& value)
    {
        if (value != "default" && value != "default_public_and_private_interfaces"
            && value != "default_public_interface_only" && value != "disable_non_proxied_udp")
            return false;
        webrtcIPPolicy = value;
        return true;
    }
    // The engine's value of it (0-3) for a window.
    int WebRTCIPPolicyValue(bool privateWindow = false) const
    {
        if (network.proxy.Manual() || (privateWindow && OwnPrivateProxy()) || webrtcIPPolicy == "disable_non_proxied_udp") return 3;
        if (webrtcIPPolicy == "default") return 0;
        if (webrtcIPPolicy == "default_public_interface_only") return 2;
        return 1;
    }
    // Network lock (#419): when Proton VPN goes down, pages stop loading
    // until it is back or the user goes on without it.
    bool vpnNetworkLock = false;
    // Linux (#1058): also trust the certificate authorities added to this
    // computer. Not synced: another computer has others.
    bool trustLocalAuthorities = false;
    std::set<std::string> crossSiteCookieSites;
    // Preferences › Privacy › Block trackers and ads (#318): "off",
    // "standard" or "aggressive" (contentblocker::Level), and the sites it
    // is turned off for (host names, CrossSiteCookieSite(); a site covers
    // its subdomains).
    std::string contentBlocking = "standard";
    std::set<std::string> contentBlockingOff;
    // The shield panel's other choices per site (#319), in profile.json as
    // "siteShields": {"example.com": {"off": true, ...}}; sites without
    // any are not listed.
    std::map<std::string, SiteShields> siteShields;
    // Containers the browser manages (#634, #635; ContainerRules.h): the
    // website rules ("Always Open This Site in"), the temporary containers
    // (removed with their data once no tab or closed tab holds them, and at
    // the next start) and the container new tabs open in
    // (kNewTabsNoContainer, kNewTabsTemporary or a container).
    std::vector<ContainerRule> containerRules;
    // Where named stores are owned by spaces, the source for new tabs can
    // be chosen separately from the space that owns the website data.
    SpaceContainerSources spaceContainerSources;
    std::vector<uint32_t> temporaryContainers;
    int64_t newTabContainer = kNewTabsNoContainer;
    // The sites in Compatibility mode (#628): extensions are off there.
    std::set<std::string> CompatibilitySites() const;
    // A site's choices from here and the lists above, and setting them
    // (false when nothing changed or site is not a usable host name).
    SiteShieldChoices ShieldChoices(const std::string& site) const;
    bool SetShieldChoices(const std::string& site, const SiteShieldChoices&);
    // Every site with a choice of its own: those of siteShields and of the
    // lists above.
    std::set<std::string> ShieldSites() const;
    // The sites whose blocker is off (contentBlockingOff) or whose shields
    // are down: the blocked page check (#636) leaves their pages alone.
    std::set<std::string> BlockerSitesOff() const;
    // A site's web fonts (#639): its own choice, else webFonts.
    std::string WebFontsFor(const std::string& site) const;
    // The sites with web fonts of their own (#639): site -> choice.
    std::map<std::string, std::string> WebFontSites() const;
    // Summit said once that its blocker and uBlock Origin were both on.
    bool contentBlockingNoticeShown = false;
    // Preferences › Privacy › Fingerprinting protection (#322, #323): pages
    // read canvas, WebGL and audio with a little noise of their site and
    // session and see reduced machine details; and the sites it is off for
    // (host names, CrossSiteCookieSite(); a site covers its subdomains).
    bool fingerprintingProtection = true;
    // Blend in (#465): protected pages get the Safari-on-macOS user agent
    // (and navigator.platform) instead of Summit's, which names Haiku.
    // Off by default: pages told "Mac" expect Command (metaKey) shortcuts,
    // and Summit gives pages Ctrl for the Command key. Tor windows always do.
    bool fingerprintingBlendIn = false;
    // Android only checks an active VPN's exit with Proton by explicit choice.
    bool vpnTimeZoneLookup = false;
    std::set<std::string> fingerprintingOff;
    // The start page shows what the protections blocked in the last 30 days
    // (#342; the counts are in privacy-stats.json, PrivacyStats.h). Its Hide
    // link and Preferences › Privacy turn it off.
    bool showPrivacyStats = true;
    // Preferences › Privacy › Remove tracking parameters from links (#324):
    // in every window (private windows always), on navigations to another
    // site; sites can keep them (SiteShields::linkTrackingKept).
    bool removeTrackingParameters = true;
    // Skip tracking redirects (#326, Brave's debouncing): a link through a
    // known redirector goes straight to where it leads; with AMP pages
    // replaced by the publisher's own (skipAMP).
    bool skipTrackingRedirects = true;
    bool skipAMP = true;
    // Forget the cookies and storage of sites a page only bounced through
    // (redirects without interaction, #326).
    bool forgetBounceTrackers = true;
    // Forget sites when their last tab closes (#328): every site but those
    // kept (SiteShields::keepSignedIn) when on; otherwise the sites with
    // SiteShields::forgetOnClose.
    bool forgetSitesOnClose = false;
    // Lock private and Tor windows after this many minutes without input
    // (#430); 0: never (Window › Lock Private Windows still does).
    int lockPrivateWindowsMinutes = 0;
    // Also lock them when the screen saver starts (#430).
    bool lockPrivateWindowsOnScreenSaver = true;
    // Close private and Tor windows after this many minutes without input
    // (#430); 0: never.
    int closePrivateWindowsMinutes = 0;
    // Preferences › History and Data › When Summit quits, clear (#328):
    // "history", "cache", "cookies" (and site data), "downloads". Sites kept
    // (SiteShields::keepSignedIn) keep their cookies and data.
    std::set<std::string> clearOnQuit;
    // And what was typed into forms (#1321). Not one of clearOnQuit's names: a
    // version that doesn't know it would drop it there, and keeps it here.
    bool clearFormsOnQuit = false;
    // Preferences › Network (#329, #338) and the network side of Privacy
    // (#325 GPC, #327 partitioning).
    network::NetworkChoices network;
    // A proxy per container (#329, as Firefox's Multi-Account Containers),
    // by the container's identifier; containers not listed use network.proxy.
    std::map<uint32_t, network::ProxySettings> containerProxies;
    // The private windows' own proxy (#952, GNOME and KDE): in force with mode
    // "manual", else they use network.proxy. What was typed stays with the
    // mode "system".
    network::ProxySettings privateProxy;
    bool OwnPrivateProxy() const { return privateProxy.mode == "manual"; }
    std::map<std::string, ProtocolHandler> protocolHandlers;
    // A declined site registration is not prompted again until removed in Preferences.
    std::map<std::string, std::set<std::string>> declinedProtocolHandlers;
    // The sites (origins) the user allowed, by ticking "Always allow", to
    // open a scheme's links in the chosen application without asking, by
    // scheme (#437, as Chrome and Firefox). Listed and removable in
    // Preferences › Site Permissions; never from a private or Tor window.
    std::map<std::string, std::set<std::string>> externalApplications;
    bool AllowExternalApplication(const std::string& scheme, const std::string& origin, bool allowed);
    bool ExternalApplicationAllowed(const std::string& scheme, const std::string& origin) const;
    // Summit's built-in debugging server (MCP) for tools such as Claude Code:
    // off unless turned on in Preferences › Developer. The token is made when
    // it is first turned on. It listens on this computer only unless the
    // user unticks "Only from this computer" (#488), and reaches private and
    // Tor windows only with mcpPrivateWindows.
    bool mcpEnabled = false;
    int mcpPort = 7790;
    bool mcpLocalOnly = true;
    bool mcpPrivateWindows = false;
    std::string mcpToken;
    // Client approval (#648, McpClients.h): ask before a client on this
    // computer that is not known yet may act (clients from other computers
    // are always asked); new profiles ask, profiles saved before #648 do
    // not. The clients allowed always ("name@address").
    bool mcpAskClients = true;
    std::set<std::string> mcpApprovedClients;
    // WebDriver (summitdriver) may drive this profile, the everyday one
    // included (#488): only Summit's own folder needs it, as Chrome refuses
    // remote debugging of its default profile and Safari has "Allow Remote
    // Automation".
    bool automationAllowed = false;
    // Extension developer mode (#443): packages that no store signed (ZIPs,
    // folders, self-signed CRX3, unsigned XPIs) install only with it on, as
    // in Chrome.
    bool extensionDeveloperMode = false;
    // Saved passwords (#67, kept in the Haiku key store, not here): whether
    // Summit offers to save them, and sites it never offers for.
    bool savePasswords = true;
    std::set<std::string> passwordNever;
    // Whether a field for a new password offers a strong one (#953,
    // PasswordSuggestion.h). Synced, as savePasswords.
    bool suggestPasswords = true;
    // AutoFill (#149): whether forms are filled from, and offer to save to,
    // the addresses here and the payment cards in the key store.
    bool autoFill = true;
    std::vector<AutoFillAddress> autoFillAddresses;
    // Form history (#149): whether what the user types in forms' ordinary
    // text fields is remembered and offered again (the values are kept in
    // form-history.json beside this profile: FormHistory.h).
    bool formHistory = true;
    // Spelling is checked while typing in pages (#66).
    bool spellChecking = true;
    // Media that start by themselves (#70): "allow", "block-audio" (only
    // without sound) or "block" (not before the user interacts). Sites can
    // have their own choice ("autoplay" in sitePermissions).
    std::string autoplay = "block-audio";
    std::vector<WebApp> webApps;
    const WebApp* FindWebApp(const std::string& id) const;
    // Preferences › General: look for a new Summit build once a day (File ›
    // Check for Updates… looks at once), and when GitHub last answered that
    // question, in seconds since the epoch (0: never).
    bool checkForUpdates = true;
    // After a crash the next start asks whether to send a report (#956). Not
    // synced.
    bool askAfterCrash = true;
    int64_t lastUpdateCheck = 0;
    // Summit's own connections (#625, OwnConnections.h): the master switch,
    // the connections switched off and the schema the user answered, in
    // profile.json as "services": {"enabled", "acceptedSchema", "off"}. A
    // profile without it accepted schema 1 (the connections before #625).
    OwnConnectionChoices services;
    // The first-run setup (#647, FirstRun.h) was completed: false only for
    // a profile made by this version or later until it is; profiles saved
    // before it are done.
    bool setupDone = false;
    // Linux: the offer to install OpenH264 (linux/common/VideoCodecs.cpp) is
    // not shown again.
    bool h264NoticeOff = false;
    // Linux: a video that this computer has no decoder for says so
    // (VideoCodecHelp.h).
    bool videoHelp = true;
    bool SetProtocolHandler(const std::string& scheme, const ProtocolHandler&);
    bool RemoveProtocolHandler(const std::string& scheme);
    // In-memory variants use the same validation and size limits as disk
    // profiles. Sync supplies a document containing only portable fields.
    static Profile FromJSON(const nlohmann::json& document, std::string& error);
    // count: which save it is, else `saves`.
    std::string Serialize(uint64_t count = 0) const;
    static Profile Load(const std::filesystem::path& path, std::string& error);
    // Load(), and when the file is damaged, the newest of its copies that
    // can be read (Backups()), so that a power cut that zero-filled the
    // file costs at most the last changes (#93). The damaged file is kept
    // beside it as profile.damaged-DATE.json.
    // Whether another program holds the file no longer.
    static bool CanRead(const std::filesystem::path& path);
    // A file that is there and cannot be read (another program holds it, #817)
    // is tried again for as long as `wait`.
    // A whole save that was cut short before its rename, and is later than the
    // file, is used and takes its place (#908).
    static ProfileLoad LoadOrRestore(const std::filesystem::path& path, int64_t now = std::time(nullptr),
        std::chrono::milliseconds wait = std::chrono::seconds(4));
    // Writes the profile (a new file, then renamed over the old one). The
    // file it replaces becomes path.1, and the first save of a day is also
    // kept as profile-backup-DATE.json, for the last kDailyBackups days.
    // copies: false writes path alone (a backup copy being rewritten).
    bool Save(const std::filesystem::path& path, std::string& error, int64_t now = std::time(nullptr), bool copies = true) const;
    static constexpr size_t kDailyBackups = 3;
    // The copies Save() keeps, newest first.
    static std::vector<std::filesystem::path> Backups(const std::filesystem::path& path);
    // After a clearing (history, a site): applies the same removal to every
    // copy Save() kept, so that what was cleared cannot be read back from
    // them (#425). A copy that cannot be read is deleted, and so are the
    // damaged copies LoadOrRestore() set aside.
    static void ScrubBackups(const std::filesystem::path& path, const std::function<void(Profile&)>& removal);
    // After one page was removed from the history, or a container deleted:
    // as Save(), and then path.1 gets the same content, in place of the file
    // that still had it. One of the two is whole at every moment. The daily
    // copies keep it until they go.
    bool SaveRemoval(const std::filesystem::path& path, std::string& error, int64_t now = std::time(nullptr)) const;
    // For a copy, when the history since then (0: all of it) is cleared: a
    // copy of another day also names the tabs that were open on that day. If
    // one of them was used since, or it is not known when, the copy gets
    // those that are open now.
    void ReplaceTabsUsedSince(int64_t since, const std::vector<WindowSession>& open);
    // Settings of a newer Summit: the names in profile.json that this version
    // does not know, as one JSON object, or empty. Save() writes them back, so
    // that an older version in between loses nothing. Nothing reads them, they
    // are not synced, and more than kMaxNewerSettings bytes are not kept.
    std::string newerSettings;
    static constexpr size_t kMaxNewerSettings = 4 * 1024 * 1024;
    // Entries that FromJSON() left out: too long, too many, or of no known
    // form. LoadOrRestore() then keeps the file as it was (#896).
    size_t leftOut = 0;
    // Which save the file was read from; each one has a higher number (#908).
    // 0: none, or an older Summit's.
    uint64_t saves = 0;
    // Set when FromJSON() took a password out of an address: the next Save()
    // takes it out of the copies too, once (snapshots share it).
    std::shared_ptr<std::atomic<bool>> cleanCopies;
    // Damaged copies are kept this long for whoever wants to look.
    static constexpr int64_t kDamagedCopySeconds = 7 * 24 * 3600;
    static std::vector<std::filesystem::path> DamagedCopies(const std::filesystem::path& path);
    // Records a visit to an http(s) page; returns false for other pages.
    bool Visit(const PageRecord& page);
    bool Visit(const PageRecord& page, int64_t now);
    // A visit of a known Firefox visit type (1 link, 2 typed, 3 bookmark,
    // 9 reload, …; 0 unknown). As in Firefox, a reload, embed or framed-link
    // visit does not add to the page's visit count.
    // referrer: the visit (microseconds) this one came from, 0 unknown.
    bool VisitWithTransition(const PageRecord& page, uint32_t transition, int64_t referrer = 0);
    // A visit at a time (microseconds since the epoch) with a Firefox
    // transition type (history.addUrl).
    bool VisitWithTransitionAt(const PageRecord& page, uint32_t transition, int64_t micros);
    // Forgets the visits from start to end (microseconds, both included);
    // pages left without one go, and their addresses are added to removed.
    // Only of the pages selected says so, when given.
    bool ForgetVisitsBetween(int64_t start, int64_t end, std::vector<std::string>& removed,
        const std::function<bool(const std::string& url)>& selected = nullptr);
    // A download is a history visit of its original URL, but does not add to
    // the page's visit count. Keep an existing title; otherwise use filename.
    // The caller supplies the start time in microseconds, once per download.
    bool VisitDownload(const PageRecord& page, int64_t startedMicros);
    // The destination name may arrive later. Never recreate cleared history.
    bool SetDownloadTitle(const std::string& url, int64_t startedMicros, const std::string& filename);
    // Forgets every page visited and what goes with it: recently closed and
    // cleaned up tabs, commands chosen, where typed addresses led, tabs sent
    // here that no window has opened yet. What
    // "Clear History" calls, and Profile::ScrubBackups with it.
    void ClearHistory();
    // Forgets the visits from since (seconds since the epoch) on, and the
    // pages visited only then (and the commands chosen then, #631); returns
    // how many visits went. What came after the second until stays.
    size_t ForgetVisitsSince(int64_t since, int64_t until = INT64_MAX);
    // Forgets the pages of a site (registrable domain, #328 Forget This
    // Site); returns how many pages went. The site's tabs in windows are
    // marked as in MarkForgotten.
    size_t ForgetSiteHistory(const std::string& site);
    // Forget This Site (#328, #426): every record the profile keeps about a
    // site (registrable domain) besides its history: protection choices,
    // permissions, zoom, protocol handlers it registered or was declined,
    // "never save passwords here", translation's "never for this site".
    // Certificate exceptions are removed by the caller, which also tells the
    // engine (#409). Saved passwords, bookmarks, the reading list and web
    // apps stay: the user made them. tests/SiteForgettingTests.cpp fails
    // when profile.json gains a field not classified there.
    bool ForgetSite(const std::string& site);
    // Adds the page to the bar or Other Bookmarks, or moves an existing
    // bookmark of its address onto the bar (bar true).
    void AddBookmark(const PageRecord& page, bool bar);
    bool RemoveBookmark(const std::string& url) { return bookmarks.RemoveURL(url); }
    // Adds pages visited in another browser that history does not have yet,
    // keeping the most recent 2000 pages; returns how many were added.
    size_t ImportHistory(const std::vector<PageRecord>& pages, bool* changed = nullptr);
    // Remembers a trusted certificate (host names compare without case); false
    // when that host already had it.
    bool TrustCertificate(const TrustedCertificate&);
    // The SHA-256 of the certificates the user accepted for host, without
    // the lapsed ones.
    std::vector<std::string> AcceptedCertificates(const std::string& host, int64_t now) const;
    // Records (allowed or denied) or forgets (nullopt) a site's permission;
    // false when nothing changed or the names are not usable.
    // until: when it lapses (seconds since 1970), 0 for never.
    bool SetSitePermission(const std::string& permission, const std::string& origin, std::optional<bool> allowed, int64_t until = 0);
    // When a saved answer lapses, 0 for never (or none saved).
    int64_t SitePermissionUntil(const std::string& permission, const std::string& origin) const;
    // Forgets the answers whose time is up at now; returns them
    // (permission, origin, allowed).
    std::vector<std::tuple<std::string, std::string, bool>> DropExpiredSitePermissions(int64_t now);
};
// What Profile::LoadOrRestore() found.
struct ProfileLoad {
    Profile profile;
    // Why the profile itself could not be read; empty when it was.
    std::string error;
    // The copy loaded instead, and when it was written (seconds since the
    // epoch); empty when none could be read (the profile starts afresh).
    std::filesystem::path restoredFrom;
    int64_t restoredTime = 0;
    // Where the unreadable file was moved.
    std::filesystem::path damagedCopy;
    // Whether the profile may be saved. Not when the file is a newer
    // Summit's (an unknown version), could not be read at all (nobody knows
    // what is in it) or could not be moved aside: it is then left as it is.
    bool writable = true;
    // It could not be read at all: when Profile::CanRead says that it can be
    // now, a restart has it again.
    bool unreadable = false;
};
// The permissions sites can ask for, in the order the Preferences list them.
const std::vector<std::string>& SitePermissionNames();
// The host name of a site for the cross-site cookie exceptions, from what the
// user typed ("Teams.Microsoft.com", "https://login.example.com/x"); empty
// when it is not a usable host name.
std::string CrossSiteCookieSite(const std::string& input);
// Whether text is a "storage-access" site pair: two host names (registrable
// domains or addresses) separated by one space.
bool StorageAccessPair(const std::string& text);
}
