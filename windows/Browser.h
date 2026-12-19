#pragma once

#include "Instance.h"
#include "TorService.h"
#include "core/Address.h"
#include "core/Profile.h"
#include "core/ProfileWriter.h"
#include "core/Suggest.h"
#include <windows.h>
#include <WebKit/WKBase.h>
#include <WebKit/WKType.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKView.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

// engine/windows: the navigation goes ahead with Summit's policies.
extern "C" __declspec(dllimport) void WKSummitUsePolicy(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef);

namespace summit::win {
namespace fs = std::filesystem;

template<typename T> struct Release {
    void operator()(T ref) const { WKRelease(ref); }
};
template<typename T> using Owned = std::unique_ptr<std::remove_pointer_t<T>, Release<T>>;
template<typename T> Owned<T> adopt(T value) { return Owned<T>(value); }

std::wstring wide(std::string_view);
std::string utf8(std::wstring_view);
std::wstring string(WKStringRef);
std::string urlString(WKURLRef);
Owned<WKStringRef> wkString(std::wstring_view);
std::string fileURL(const fs::path&);
std::string externalURL(std::wstring_view);
std::wstring windowText(HWND);
std::wstring label(const PageRecord&);
bool update(HWND, bool automatic);
// The page-world scripts every window's pages get (#608: protected video).
void installPageScripts(WKUserContentControllerRef);
// Summit.exe --prepare-blocker (Setup, #599): compiles this version's default
// filter lists for new profiles.
bool prepareBlocker();

constexpr UINT closePage = WM_APP + 1;
constexpr UINT refreshPage = WM_APP + 2;
enum Command : unsigned {
    Back = 100, Forward, Reload, Home, Star, Menu, NewTab, CloseTab, UndoClose,
    NewWindow, PrivateWindow, NextTab, PreviousTab, AddressBar, OpenFile,
    ZoomIn, ZoomOut, ZoomReset, Find, FindNext, FindPrev, EndFind, Fullscreen,
    BookmarksMenu, HistoryMenu, Downloads, ClearHistory, RestoreSession, AutoUpdate, BlockOff, BlockStandard, BlockAggressive,
    CheckUpdates, Inspect, About, Exit, DefaultBrowser, RefreshFromOrigin,
    AddressField, FindField, TabList, CloudSync, SavedSignIns, OwnConnections, ExtensionMenu, ManageExtensions,
    DismissNotice, StopCapture, ForgetCapture, TorWindow, TorMenu, TorNewCircuits, TorEndSession,
    TorBridges = 900,
    SearchProvider = 1000, AgentProvider = 1500,
    // Since Last Visit's menu items and settings (SinceLastVisit.cpp).
    SinceLastVisitToggle = 1700, SinceLastVisitStyle = 1710, SinceLastVisitKeep = 1730, SinceLastVisitStopAll = 1740,
    SinceLastVisitTrack = 1750, SinceLastVisitUntrack = 1751, SinceLastVisitPage = 1800, SinceLastVisitPageLimit = 150,
    ChooseTab = 2000,
    ChoosePage = 10000
};
class WinSync;
class WinSinceLastVisit;
class WinExtensions;
struct Application;
struct Window;
struct Tab {
    Window& window;
    PageRecord record;
    Owned<WKViewRef> view;
    WKPageRef page = nullptr;
    HWND child = nullptr;
    bool loading = false;
    bool waitingForExtensions = false;
    bool failed = false;
    double progress = 0;
    double zoom = 1;
    std::wstring error;
    std::string awaitingTitle;
    // A key system the page asked for (#608), "-" once the notice is closed.
    std::string drmKeySystem;
    // What a command on this page did (Since Last Visit's Track Changes), in
    // the notice bar until it is closed or the tab moves on.
    std::wstring status;
    // What the page captures (#606): WKMediaState's capture bits.
    uint32_t captureState = 0;
    explicit Tab(Window&, PageRecord);
    ~Tab();
    void create(WKPageConfigurationRef popup = nullptr);
    void release();
    void navigate(std::string);
    void show(bool);
    void resized(RECT);
    void setZoom(double);
    void applyUserAgent();
    void changed();
    void committed();
    void finished();
    void fail(WKErrorRef);
    void configureDialogs(WKPageUIClientV13&);
    // Capture.cpp (#606).
    void configureCapture(WKPageUIClientV13&);
    uint32_t captureKinds() const;
    std::wstring captureNotice() const;
    void stopCapture();
    bool captureChoiceSaved() const;
    void forgetCaptureChoice();
    // WebKit reports a capture that ends in its first 3 s only when its own
    // timer fires; Window rechecks the tabs a little later (captureTimer).
    void refreshCaptureState();
    static constexpr UINT_PTR captureTimer = 2;
};
struct Button {
    unsigned id;
    RECT rect;
    const wchar_t* glyph;
    const wchar_t* help;
    bool enabled = true;
};
struct Window {
    Application& app;
    // A Tor window (#609) is private too.
    const bool privateMode, tor;
    HWND hwnd = nullptr, address = nullptr, find = nullptr, suggestions = nullptr, tip = nullptr;
    UINT dpi = 96;
    HFONT font = nullptr, smallFont = nullptr, largeFont = nullptr, icons = nullptr;
    HBRUSH field = nullptr;
    bool dark = false, editing = false, finding = false, fullscreen = false;
    Tab* fullscreenTab = nullptr;
    HWND fullscreenHint = nullptr;
    bool extensionRefresh = false;
    bool minimized = false, closing = false, pendingRefresh = false, filling = false;
    WINDOWPLACEMENT placement { sizeof(WINDOWPLACEMENT) };
    RECT pageRect {}, addressRect {}, tabRow {}, noticeRect {};
    std::vector<std::unique_ptr<Tab>> tabs;
    size_t active = 0, first = 0;
    int tabWidth = 0, visibleCount = 0;
    std::vector<Button> buttons;
    std::vector<Suggestion> matches;
    std::vector<std::string> menuURLs;
    int suggestionIndex = -1;
    unsigned hover = 0;
    Window(Application&, bool privateMode, bool tor = false);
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
    void paint(HDC, RECT);
    void chrome();
    std::wstring notice() const;
    std::wstring torStatus() const;
    void noticeChanged(Tab&);
    void invalidate();
    void fillAddress(const std::wstring&);
    void focusAddress();
    void suggest();
    void dismiss();
    void showHistory();
    void showFind(bool);
    void findText(bool);
    void enter();
    void command(unsigned);
    void menu(unsigned);
    void toggleFullscreen();
    bool pageFullscreen(Tab&, bool enter);
    void hideFullscreenHint();
    void open(PageRecord = {}, bool select = true, WKPageConfigurationRef = nullptr);
    void select(size_t);
    void close(Tab*);
    void navigate(std::string);
    WindowSession session() const;
    unsigned hit(POINT) const;
    RECT tabRect(size_t) const;
};
struct Application {
    fs::path path;
    Profile profile;
    ProfileWriter writer;
    bool writable = true, restoring = false;
    std::vector<std::unique_ptr<Window>> windows;
    Owned<WKContextRef> context;
    Owned<WKPreferencesRef> preferences;
    Owned<WKWebsiteDataStoreRef> store, privateStore;
    // For pages without Sync's controller (private windows, a read-only profile).
    Owned<WKUserContentControllerRef> pageScripts;
    // The Tor session (#609): its own store, network process and preferences
    // while a Tor window is open, and the tor that Summit runs for it.
    Owned<WKWebsiteDataStoreRef> torStore;
    Owned<WKPreferencesRef> torPreferences;
    std::string torSecret;
    std::unique_ptr<WinSinceLastVisit> sinceLastVisit;
    std::unique_ptr<WinSync> sync;
    std::unique_ptr<WinExtensions> extensions;
    UINT_PTR saveTimer = 0, updateTimer = 0, syncTimer = 0;
    UINT syncInterval = 0;
    std::unique_ptr<TorService> tor;
    Application();
    ~Application();
    WKWebsiteDataStoreRef dataStore(bool privateMode, bool torMode = false);
    Owned<WKPageConfigurationRef> configuration(bool privateMode, bool torMode = false);
    Window* open(bool privateMode, const WindowSession* = nullptr, bool torMode = false);
    bool torReady() const { return tor && tor->state().ready(); }
    void startTor();
    void torChanged();
    void setTorProxy();
    std::string torBridges() const;
    void setTorBridges(const std::string&);
    void newTorCircuits();
    void closed(Window*);
    void schedule();
    void setSyncTimer(UINT interval);
    void save();
    void check();
    void startBlocker();
    void startBlockerService();
    void setBlocker();
    // Navigations wait until the content blocker's lists are in use (#599).
    struct HeldNavigation {
        WKPageRef page;
        WKNavigationActionRef action;
        WKFramePolicyListenerRef listener;
    };
    std::vector<HeldNavigation> held;
    UINT_PTR heldTimer = 0;
    bool blockerStarted = false;
    bool holdNavigation(WKPageRef, WKNavigationActionRef, WKFramePolicyListenerRef);
    void releaseNavigations();
    // SUMMIT_STARTUP_TRACE: the first navigation's policy, and when it went ahead.
    void noteNavigation();
    void noteBlockerReady();
    int run(std::wstring_view);
};
void startDownload(WKDownloadRef);
bool downloading();
void quitAfterDownloads();
void cleanUpDownloads();
}
