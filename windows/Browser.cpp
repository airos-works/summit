#include "WindowsSpelling.h"
#include "Browser.h"
#include "OffTheRecord.h"
#include "DialogLook.h"
#include "Bookmarks.h"
#include "OwnPages.h"
#include "CrashNotes.h"
#include "SiteWarnings.h"
#include "DeviceTabs.h"
#include "LiveFolders.h"
#include "PageTools.h"
#include "PanelDialog.h"
#include "Palette.h"
#include "Preferences.h"
#include "core/PrivacyStats.h"
#include "core/Bangs.h"
#include "Containers.h"
#include "Extensions.h"
#include "Menu.h"
#include "Sync.h"
#include "Translation.h"
#include "MainThread.h"
#include "Mcp.h"
#include "SinceLastVisit.h"
#include "core/ContentBlockerService.h"
#include "core/OwnConnections.h"
#include "core/ExtensionPrivacy.h"
#include "core/TabOrganizer.h"
#include "core/UpdateCheck.h"
#include "ui/PageScripts.h"
#include "PictureInPicture.h"
#include "ReplaceBar.h"
#include "ResponsiveDesign.h"
#include "BusyTabs.h"
#include "PageCaptures.h"
#include "Share.h"
#include "SignIn.h"
#include "MediaPanel.h"
#include "GroupPanel.h"
#include "DownloadPanel.h"
#include "TabCards.h"
#include "PageWatches.h"
#include <commctrl.h>
#include <ctime>
#include <dxgi1_2.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <stdexcept>
#include <WebKit/WKContext.h>
#include <WebKit/WKContextPrivate.h>
#include <WebKit/WKContextConfigurationRef.h>
#include <WebKit/WKPageConfigurationRef.h>
#include <WebKit/WKPreferencesRef.h>
#include <WebKit/WKPreferencesRefPrivate.h>
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKPageFullScreenClient.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKUserContentControllerRef.h>
#include <WebKit/WKUserScriptRef.h>
#include <WebKit/WKWebsiteDataStoreConfigurationRef.h>
#include <WebKit/WKWebsiteDataStoreRef.h>
#include <WebKit/WKWebsiteDataStoreRefCurl.h>

// engine/windows/tor.patch: the store gets a network process of its own.
extern "C" __declspec(dllimport) bool WKSummitWebsiteDataStoreUseOwnNetworkProcess(WKWebsiteDataStoreRef);

namespace summit::win {
static Application* application;
Application* Application::shared;

// Startup.ps1 compares these FILETIMEs with the process creation times.
// DLL loading and CRT initialization precede even the first mark. Only
// emit timings on request, once the initial page has been scheduled.
static struct StartupTimes {
    uint64_t entry {}, profile {}, context {}, services {}, window {};
    // Within the window stage (0 when skipped): the restored page's web and
    // network processes started. Then the first navigation: when its policy
    // was asked for and when it went ahead, after the content blocker's lists
    // were in use (#599).
    uint64_t webProcess {}, networkProcess {}, navigation {}, released {};
    fs::path directory;

    static uint64_t now()
    {
        FILETIME time;
        GetSystemTimePreciseAsFileTime(&time);
        return uint64_t(time.dwHighDateTime) << 32 | time.dwLowDateTime;
    }

    void record(const fs::path& to)
    {
        if (!window) window = now();
        directory = to;
        auto file = directory / (L"Startup-" + std::to_wstring(GetCurrentProcessId()) + L".txt");
        std::ofstream(file) << entry << ' ' << profile << ' ' << context << ' ' << services << ' ' << window << '\n'
                            << webProcess << ' ' << networkProcess << ' ' << navigation << ' ' << released << '\n';
    }
} startup;

std::wstring wide(std::string_view text)
{
    if (text.empty()) return {};
    auto n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), n);
    return result;
}

std::string utf8(std::wstring_view text)
{
    if (text.empty()) return {};
    auto n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), n, nullptr, nullptr);
    return result;
}

std::wstring string(WKStringRef value)
{
    if (!value) return {};
    std::wstring result(WKStringGetLength(value), 0);
    WKStringGetCharacters(value, reinterpret_cast<WKChar*>(result.data()), result.size());
    return result;
}

std::string urlString(WKURLRef url)
{
    return url ? utf8(string(adopt(WKURLCopyString(url)).get())) : std::string();
}

void loadURL(WKPageRef page, const std::string& address)
{
    const auto file = application && application->bookmarkPages ? application->bookmarkPages->file(address) : std::string();
    const auto& url = file.empty() ? address : file;
    auto target = adopt(WKURLCreateWithUTF8CString(url.c_str()));
    // The engine lets a page read "/", which no path on a drive is below.
    if (url.size() > 10 && url.starts_with("file:///") && std::isalpha(static_cast<unsigned char>(url[8])) && url[9] == ':' && url[10] == '/') {
        auto drive = adopt(WKURLCreateWithUTF8CString(url.substr(0, 11).c_str()));
        WKPageLoadFile(page, target.get(), drive.get());
    } else WKPageLoadURL(page, target.get());
}

Owned<WKStringRef> wkString(std::wstring_view value)
{
    return adopt(WKStringCreateWithUTF8CString(utf8(value).c_str()));
}

std::wstring windowText(HWND window)
{
    std::wstring result(GetWindowTextLengthW(window) + 1, 0);
    result.resize(GetWindowTextW(window, result.data(), static_cast<int>(result.size())));
    return result;
}

std::string fileURL(const fs::path& path)
{
    DWORD length = 65536;
    std::wstring url(length, 0);
    if (FAILED(UrlCreateFromPathW(path.c_str(), url.data(), &length, 0))) return {};
    return utf8(std::wstring_view(url.data(), length));
}

std::string externalURL(std::wstring_view input)
{
    if (input.empty() || input.find(L'\0') != input.npos || input.size() > 32767) return {};
    fs::path path(input);
    if (path.is_absolute() && path.root_name().wstring().size() == 2) {
        auto suffix = path.extension().wstring();
        // The kinds the installer offers Summit for (Installer.nsi).
        for (const auto* kind : { L".htm", L".html", L".xhtml", L".svg", L".pdf", L".mhtml", L".mht" })
            if (!_wcsicmp(suffix.c_str(), kind)) return fileURL(path);
        return {};
    }
    auto link = ResolveExternalAddress(utf8(input));
    return link.search ? std::string() : link.url;
}

std::wstring label(const PageRecord& record)
{
    if (record.url.empty() || record.url == "summit:home") return L"New tab";
    return wide(DisplayText(record.title.empty() ? record.url : record.title, 140));
}

bool update(HWND window, bool automatic)
{
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!length || length >= std::size(path)) return false;
    // The updater reads the proxy from the profile.
    if (application) {
        application->save();
        if (const auto error = application->writer.Flush(); !error.empty()) {
            if (!automatic) showMessage(window, (L"Summit couldn’t save your changes.\n\n" + wide(error)).c_str(), L"Summit", MB_ICONERROR);
            return false;
        }
    }
    auto executable = fs::path(path).replace_filename(L"SummitUpdate.exe");
    std::wstring command = L"\"" + executable.wstring() + L"\"";
    if (automatic) command += L" --automatic";
    STARTUPINFOW startup { sizeof(STARTUPINFOW) };
    PROCESS_INFORMATION process {};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
            executable.parent_path().c_str(), &startup, &process)) {
        if (!automatic) showMessage(window, L"Unable to start the updater.", L"Summit", MB_ICONERROR);
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

void installPageScripts(WKUserContentControllerRef controller, PageKind kind)
{
    Window::installUndoKeys(controller);
    if (auto* app = Application::shared; app && app->tools) app->tools->install(controller, kind);
}

// With only a software rasterizer, uploading a full-size video frame
// to another process to paint a small rectangle wastes CPU and memory
// bandwidth. Keep that work local. ANGLE can still provide WebGL, and
// video decoding is selected separately (e.g. NVDEC on a compute GPU).
static bool useLocalPainting()
{
    wchar_t mode[32] { };
    if (GetEnvironmentVariableW(L"SUMMIT_GRAPHICS_MODE", mode, std::size(mode)) < std::size(mode)) {
        if (!wcscmp(mode, L"local")) return true;
        if (!wcscmp(mode, L"accelerated")) return false;
    }
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    bool software = false;
    for (UINT index = 0; ; ++index) {
        IDXGIAdapter1* adapter = nullptr;
        if (FAILED(factory->EnumAdapters1(index, &adapter))) break;
        DXGI_ADAPTER_DESC1 desc {};
        HRESULT result = adapter->GetDesc1(&desc);
        adapter->Release();
        // The primary Basic Render Driver can appear twice. On Windows
        // only the second entry necessarily carries the SOFTWARE flag.
        software = SUCCEEDED(result) && ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            || (desc.VendorId == 0x1414 && desc.DeviceId == 0x008c));
        if (!software) break;
    }
    factory->Release();
    return software;
}

Application::Application()
{
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &local)))
        throw std::runtime_error("Unable to locate your Windows profile.");
    const fs::path localAppData = local;
    CoTaskMemFree(local);
    path = localAppData / L"Summit" SUMMIT_INSTANCE / L"Profile.json";
    fs::create_directories(path.parent_path() / L"Data");
    // Before the engine runs. The old folders belong to the installed Summit,
    // not to a development build beside it.
    if (!*SUMMIT_INSTANCE) tidyEngineFolders(localAppData, path.parent_path() / L"Data", true);
    keepCrashNotes(path.parent_path() / L"Crashes");
    std::error_code unknown;
    const bool fresh = !fs::exists(path, unknown) && !unknown;
    auto loaded = Profile::LoadOrRestore(path);
    profile = std::move(loaded.profile);
    writable = loaded.writable;
    if (!loaded.error.empty())
        MessageBoxW(nullptr, wide(loaded.error).c_str(), L"Summit profile", MB_ICONWARNING);
    if (loaded.unreadable)
        profileTimer = SetTimer(nullptr, 0, 30000, [](HWND, UINT, UINT_PTR timer, DWORD) {
            if (!shared || !Profile::CanRead(shared->path)) return;
            KillTimer(nullptr, timer);
            shared->profileTimer = 0;
            shared->profileBack = true;
            for (const auto& window : shared->windows)
                if (window->tab()) window->translationChanged(*window->tab());
        });
    bangs::SetListLoader([] { return builtIn(L"BANGS"); });
    profile.ApplySearchSettings();
    startCommands();
    startFirstRun(fresh);
    application = shared = this;
    webApps = std::make_unique<WebApps>(*this);
    writer.OnTrouble([](const std::string& reason) {
        onMain([reason] { if (shared) shared->savingTrouble(reason); });
    });
    startMainThread();
    if (startup.entry) startup.profile = startup.now();
    context = adopt(WKContextCreateWithConfiguration(adopt(WKContextConfigurationCreate()).get()));
    preferences = adopt(WKPreferencesCreate());
    WKPreferencesSetDeveloperExtrasEnabled(preferences.get(), true);
    WKPreferencesSetTabsToLinks(preferences.get(), true);
    WKPreferencesSetFullScreenEnabled(preferences.get(), true);
    // Cameras, microphones, screen sharing and WebRTC (#606), with the
    // profile's WebRTC IP handling policy (#339).
    WKPreferencesSetMediaDevicesEnabled(preferences.get(), true);
    WKPreferencesSetBoolValueForKeyForTesting(preferences.get(), true, wkString(L"ScreenCaptureEnabled").get());
    // A whole folder for a page that asks for one (#887); off on Windows in the engine.
    WKPreferencesSetBoolValueForKeyForTesting(preferences.get(), true, wkString(L"DirectoryUploadEnabled").get());
    // navigator.share() (#816), with files.
    if (canTakeShares())
        for (auto key : { L"WebShareEnabled", L"WebShareFileAPIEnabled" })
            WKPreferencesSetBoolValueForKeyForTesting(preferences.get(), true, wkString(key).get());
    // Tests: the engine's own camera and microphone (a test pattern and a tone).
    if (GetEnvironmentVariableW(L"SUMMIT_TEST_MOCK_CAPTURE", nullptr, 0))
        WKPreferencesSetMockCaptureDevicesEnabled(preferences.get(), true);
    if (useLocalPainting()) {
        // Use conservative layer promotion on a software display. Disabling
        // compositing altogether would also turn off CSS view transitions.
        WKPreferencesSetAcceleratedDrawingEnabled(preferences.get(), false);
        WKPreferencesSetExperimentalFeatureForKey(preferences.get(), false, wkString(L"UseGPUProcessForDOMRenderingEnabled").get());
    }
    startLocalNetwork(); // before the private windows' copy is made
    applyPreferences();
    if (startup.entry) startup.context = startup.now();
    startIcons(path.parent_path() / L"Icons");
    startWebNotifications();
    startLocation();
    downloads = std::make_unique<DownloadList>(*this);
    bookmarkPages = std::make_unique<BookmarkPages>(*this);
    readingList = std::make_unique<win::ReadingList>(*this);
    cleanedPage = std::make_unique<CleanedPage>(*this);
    offlineCopies = std::make_unique<OfflineCopies>(*this);
    privacyReport = std::make_unique<PrivacyReport>(*this);
    feeds = std::make_unique<Feeds>(*this);
    for (OwnPage* page : { static_cast<OwnPage*>(readingList.get()), static_cast<OwnPage*>(cleanedPage.get()), static_cast<OwnPage*>(offlineCopies.get()), static_cast<OwnPage*>(privacyReport.get()), static_cast<OwnPage*>(feeds.get()) }) bookmarkPages->add(*page);
    takeProxy();
    watchProxy();
    removeProtectedStores();
    startBlocker();
    startSiteWarnings();
    loadOffTheRecordSites();
    // Before WinSync: its content controller carries Since Last Visit's script.
    if (writable) {
        // Read before the engine opens it: what a deleted container left goes.
        auto list = sincelastvisit::ReadContainerList(path.parent_path() / L"Containers" / L"containers.json");
        if (list && profile.ForgetContainers([&](uint32_t id) { return list->Gone(id); })) schedule();
        sinceLastVisit = std::make_unique<WinSinceLastVisit>(*this, std::move(list));
    }
    if (sinceLastVisit) pageWatches = std::make_unique<PageWatches>(*this, sinceLastVisit->kept());
    tools = std::make_unique<PageTools>(*this);
    if (writable) sync = std::make_unique<WinSync>(*this);
    if (writable) extensions = std::make_unique<WinExtensions>(*this);
    if ((containers = Containers::start(*this))) {
        containers->prepareTemporary();
        containers->resolveRules();
    }
    openOwnHistories();
    if (startup.entry) startup.services = startup.now();
}

void Application::setSyncTimer(UINT interval)
{
    if (interval == syncInterval) return;
    if (syncTimer) KillTimer(nullptr, syncTimer);
    syncTimer = interval ? SetTimer(nullptr, 0, interval, [](HWND, UINT, UINT_PTR timer, DWORD) {
        if (application && application->syncTimer == timer && application->sync)
            application->sync->tick();
    }) : 0;
    syncInterval = syncTimer ? interval : 0;
}

Application::~Application()
{
    setSpelling(false, {});
    mcp.reset();
    endSystemMedia();
    endWebNotifications();
    endLocation();
    removeNotification();
    ContentBlockerService::Shared().Stop();
    siteWarnings.reset();
    stopTracking();
    if (saveTimer) KillTimer(nullptr, saveTimer);
    if (updateTimer) KillTimer(nullptr, updateTimer);
    if (syncTimer) KillTimer(nullptr, syncTimer);
    if (heldTimer) KillTimer(nullptr, heldTimer);
    if (protectionTimer) KillTimer(nullptr, protectionTimer);
    if (profileTimer) KillTimer(nullptr, profileTimer);
    windows.clear();
    live.reset();
    downloads.reset();
    pip.reset();
    translation.reset();
    extensions.reset();
    containers.reset();
    sync.reset();
    pageWatches.reset();
    sinceLastVisit.reset();
    if (auto error = writer.Flush(); !error.empty())
        MessageBoxW(nullptr, (L"Summit couldn’t save your last changes.\n\n" + wide(error)).c_str(), L"Summit", MB_ICONWARNING);
    endMainThread();
    application = shared = nullptr;
}

std::vector<WKWebsiteDataStoreRef> Application::ordinaryStores() const
{
    auto all = containers ? containers->stores() : std::vector<WKWebsiteDataStoreRef>();
    if (store) all.insert(all.begin(), store.get());
    return all;
}

std::vector<WKWebsiteDataStoreRef> Application::storesForClearing()
{
    if (containers) containers->storesWithData();
    dataStore(false);
    return ordinaryStores();
}

WKWebsiteDataStoreRef Application::dataStore(bool privateMode, bool torMode, uint32_t container)
{
    // A tab and a download ask before whether it can be had.
    if (container && containers && !privateMode && !torMode)
        if (auto* own = containers->store(container)) return own;
    if (torMode) {
        // Tor windows' data stays in memory, in a session of their own whose
        // network process reaches the web only through tor (#609).
        if (!torStore) {
            torStore = adopt(WKWebsiteDataStoreCreateNonPersistentDataStore());
            WKSummitWebsiteDataStoreUseOwnNetworkProcess(torStore.get());
            torSecret = summit::tor::NewSecret();
            torSites.clear();
            setTorProxy();
            applyTracking();
        }
        return torStore.get();
    }
    if (privateMode && !privateStore) {
        privateStore = adopt(WKWebsiteDataStoreCreateNonPersistentDataStore());
        // The curl proxy belongs to the network process. A private change
        // must never reroute ordinary pages, even after the last window closes.
        WKSummitWebsiteDataStoreUseOwnNetworkProcess(privateStore.get());
        applyProxy();
        applyTracking();
    }
    if (!privateMode && !store) {
        auto options = adopt(WKSummitWebsiteDataStoreConfigurationCreate(wkString((path.parent_path() / L"Data").wstring()).get()));
        // Set by name where the engine's own name for the folder is another,
        // or was not always this one.
        auto location = [this](const wchar_t* name) {
            return wkString((path.parent_path() / L"Data" / name).wstring());
        };
        WKWebsiteDataStoreConfigurationSetGeneralStorageDirectory(options.get(), location(L"Storage").get());
        WKWebsiteDataStoreConfigurationSetLocalStorageDirectory(options.get(), location(L"LocalStorage").get());
        WKWebsiteDataStoreConfigurationSetNetworkCacheDirectory(options.get(), location(L"Cache").get());
        WKWebsiteDataStoreConfigurationSetCacheStorageDirectory(options.get(), location(L"CacheStorage").get());
        WKWebsiteDataStoreConfigurationSetIndexedDBDatabaseDirectory(options.get(), location(L"IndexedDB").get());
        WKWebsiteDataStoreConfigurationSetCookieStorageFile(options.get(), location(L"Cookies.sqlite").get());
        WKWebsiteDataStoreConfigurationSetServiceWorkerRegistrationDirectory(options.get(), location(L"ServiceWorkers").get());
        WKWebsiteDataStoreConfigurationSetResourceLoadStatisticsDirectory(options.get(), location(L"ResourceLoadStatistics").get());
        store = adopt(WKWebsiteDataStoreCreateWithConfiguration(options.get()));
        applyProxy();
        applyTracking();
    }
    return privateMode ? privateStore.get() : store.get();
}

Owned<WKPageConfigurationRef> Application::configuration(bool privateMode, bool torMode, WKWebsiteDataStoreRef visit, uint32_t container)
{
    privateMode |= !!visit;
    auto config = adopt(WKPageConfigurationCreate());
    WKPageConfigurationSetWebsiteDataStore(config.get(), visit ? visit : dataStore(privateMode, torMode, container));
    WKPageConfigurationSetContext(config.get(), context.get());
    if (torMode && !torPreferences) {
        // No DNS prefetching: the network process would ask the system's
        // resolver, around tor. Summit's switch for connecting ahead (#416)
        // covers rel=dns-prefetch; the engine has no DNS prefetching setting.
        torPreferences = adopt(WKPreferencesCreateCopy(preferences.get()));
        // Tor windows are all alike: nothing the person set for pages.
        WKPreferencesSetMinimumFontSize(torPreferences.get(), 0);
        for (auto key : { L"ForcedPrefersReducedMotionAccessibilityValue", L"ForcedPrefersContrastAccessibilityValue" })
            WKPreferencesSetUInt32ValueForKeyForTesting(torPreferences.get(), 0, wkString(key).get());
        for (auto key : { L"CaretBrowsingEnabled", L"LinkPrefetchEnabled", L"SpeculationRulesPrefetchEnabled", L"LinkPreconnectEarlyHintsEnabled" })
            WKPreferencesSetBoolValueForKeyForTesting(torPreferences.get(), false, wkString(key).get());
        WKPreferencesSetBoolValueForKeyForTesting(torPreferences.get(), false, wkString(L"LinkPreconnect").get());
        // HTTPS-Only decides here (HttpsOnly.cpp). The engine's own try over
        // https came again after Continue, and did not go back to http when
        // tor said that nothing answers there.
        WKPreferencesSetBoolValueForKeyForTesting(torPreferences.get(), false, wkString(L"HTTPSByDefaultEnabled").get());
        // Nothing that connects outside tor or shows the person (#606): no
        // WebRTC, cameras, microphones or screen sharing.
        WKPreferencesSetPeerConnectionEnabled(torPreferences.get(), false);
        WKPreferencesSetMediaDevicesEnabled(torPreferences.get(), false);
        WKPreferencesSetBoolValueForKeyForTesting(torPreferences.get(), false, wkString(L"ScreenCaptureEnabled").get());
        // Hardened mode for every page and its workers, as on air/OS (#456): no
        // JIT, WebAssembly, WebGL, WebGPU or service workers.
        WKPreferencesSetBoolValueForKeyForTesting(torPreferences.get(), true, wkString(L"ForceLockdownMode").get());
        // PlayReady gives a site an identifier, and Windows may connect
        // for it outside tor (#1059).
        WKPreferencesSetBoolValueForKeyForTesting(torPreferences.get(), false, wkString(L"EncryptedMediaAPIEnabled").get());
        // Another program would get the page's address (#816).
        for (auto key : { L"WebShareEnabled", L"WebShareFileAPIEnabled" })
            WKPreferencesSetBoolValueForKeyForTesting(torPreferences.get(), false, wkString(key).get());
    }
    WKPageConfigurationSetPreferences(config.get(), torMode ? torPreferences.get() : privateMode ? privatePreferences.get() : preferences.get());
    if (sync && !privateMode) sync->configure(config.get());
    else {
        const auto kind = torMode ? PageKind::Tor : privateMode ? PageKind::Private : PageKind::Ordinary;
        auto& scripts = pageScripts[size_t(kind)];
        if (!scripts) {
            scripts = adopt(WKUserContentControllerCreate());
            installPageScripts(scripts.get(), kind);
        }
        WKPageConfigurationSetUserContentController(config.get(), scripts.get());
    }
    return config;
}

Window* Application::open(bool privateMode, const WindowSession* session, bool torMode, bool compact, const WebApp* webApp)
{
    if (sessionWaits && !privateMode && !torMode && !compact) return openLastSession(session);
    // It would show what the hidden ones share.
    if (privateMode && unlockFirst()) return nullptr;
    // tor connects while the window opens.
    if (torMode) startTor();
    // Start the selected page's processes while Win32 creates the first
    // window. Home is native and the other tabs have no views yet.
    if (restoring && windows.empty() && !privateMode && session && session->selected < session->tabs.size()) {
        const auto& url = session->tabs[session->selected].url;
        if (!url.empty() && url != "summit:home") {
            WKContextWarmInitialProcess(context.get());
            if (startup.entry) startup.webProcess = startup.now();
        }
        // Asking the configured store for its process starts it. Otherwise
        // it waits for the web process to initialize and request a connection.
        // The first navigation still owns DNS and the actual request.
        if (url.starts_with("https://") || url.starts_with("http://")) {
            const auto place = session->selected < session->containers.size() ? session->containers[session->selected] : 0;
            WKWebsiteDataStoreGetNetworkProcessIdentifier(dataStore(false, false, place));
            if (startup.entry) startup.networkProcess = startup.now();
        }
    }
    auto window = std::make_unique<Window>(*this, privateMode, torMode, compact);
    auto* result = window.get();
    windows.push_back(std::move(window));
    if (webApp) {
        result->webApp = webApp->id;
        result->webAppName = webApp->name;
        result->webAppScope = webApp->scope;
    }
    if (!compact) {
        result->compactMode = session ? session->compact : profile.compactMode;
        result->focusMode = session && session->focus;
    }
    updateScheduledConnections();
    if (result->privateMode) ContentBlockerService::Shared().SetPrivateSessions(true);
    if (!result->create(session)) {
        std::erase_if(windows, [result](auto& item) { return item.get() == result; });
        updateScheduledConnections();
        if (torMode && tor && std::ranges::none_of(windows, [](auto& w) { return w->tor; })) tor->stop();
        return nullptr;
    }
    if (result->privateMode) watchPrivateWindows();
    if (!result->privateMode && !compact) openSentTabs(*this, result);
    if (!restoring) offerCrashReport(*result);
    return result;
}

void Application::closed(Window* window)
{
    bool wasPrivate = window->privateMode, wasTor = window->tor;
    std::erase_if(windows, [window](auto& item) { return item.get() == window; });
    updateScheduledConnections();
    // The last Tor window ends the Tor session: its data, its network
    // process and tor (#609).
    if (wasTor && std::ranges::none_of(windows, [](auto& w) { return w->tor; })) {
        torStore.reset();
        torCertificates.clear();
        torSecret.clear();
        answersEnd(BrowsingKind::Tor);
        if (tor && !downloads->runsInTor()) tor->stop();
    }
    if (wasPrivate && !wasTor && std::ranges::none_of(windows, [](auto& w) { return w->privateMode && !w->tor; })) {
        privateStore.reset();
    }
    if (wasPrivate) privateSessionEnded();
    if (wasPrivate) watchPrivateWindows();
    if (windows.empty()) closeTaskManager();
    if (windows.empty()) whenCleared([this] { clearAtQuit([this] { downloads->quit(); }); });
    else schedule();
}

// What was answered in windows of a kind goes with the last of them.
void Application::answersEnd(BrowsingKind kind)
{
    httpsOnly.WindowsClosed(kind);
    if (siteWarnings) siteWarnings->WindowsClosed(kind);
    ContentBlockerService::Shared().WindowsClosed(kind);
    downloads->answersEnd(kind);
}

// ---- Tor windows (#609) ----

// The filter lists wait while only Tor windows are open (#831). The update
// check needs an ordinary window anyway, and live folders belong to one.
void Application::updateScheduledConnections()
{
    // Without a window it stays as it was: the last one may have been Tor's.
    if (!windows.empty())
        SetOnlyTorWindows(std::ranges::all_of(windows, [](auto& window) { return window->tor; }));
}

void Application::startTor()
{
    if (!tor)
        tor = std::make_unique<TorService>(path.parent_path() / L"Tor", [this](const TorState&) { torChanged(); });
    if (tor->running()) return;
    summit::tor::Settings settings;
    settings.bridges = torBridges();
    tor->start(settings);
}

// Pages of the Tor session reach the web only through tor's SOCKS port. Until
// tor is connected, and after it stopped or failed, the proxy is a closed
// port on this computer: loads fail, and none goes around tor.
void Application::setTorProxy()
{
    if (!torStore) return;
    uint16_t port = torReady() ? tor->state().socksPort : 1;
    // engine/windows/tor-circuits.patch reads the sites after the secret.
    auto secret = torSecret;
    for (const auto& [site, times] : torSites) secret += "," + site + "=" + std::to_string(times);
    auto proxy = "socks5h://summit-tor:" + secret + "@127.0.0.1:" + std::to_string(port);
    auto url = adopt(WKURLCreateWithUTF8CString(proxy.c_str()));
    WKWebsiteDataStoreEnableCustomNetworkProxySettings(torStore.get(), url.get(), wkString(L"").get());
}

void Application::torChanged()
{
    setTorProxy();
    for (auto& window : windows) {
        if (!window->tor || window->closing) continue;
        // The address a tab waited with loads once tor is connected.
        auto* current = window->tab();
        if (torReady() && current && !current->page && !current->record.url.empty())
            current->navigate(current->record.url);
        window->layout();
        window->invalidate();
    }
}

// New circuits for the whole Tor session: a new secret makes new SOCKS
// credentials for every site, so tor builds new circuits and no connection is
// reused. Cookies and site data of the session stay.
void Application::newTorCircuits()
{
    if (!torStore) return;
    torSecret = summit::tor::NewSecret();
    torSites.clear();
    setTorProxy();
    for (auto& window : windows)
        if (window->tor && !window->closing && window->tab() && window->tab()->page)
            window->tab()->reloadByItself();
}

// The same for one site; the others keep their circuits.
void Application::newTorConnection(Tab& tab)
{
    if (!torStore || !tab.window.tor || !tab.page) return;
    const auto host = AddressHost(tab.record.url);
    auto site = RegistrableDomain(host);
    if (site.empty()) site = host;
    if (site.empty()) return;
    // An engine without tor-circuits.patch, which came with this function,
    // would take the sites for a part of the secret: all get new circuits.
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
    if (!engine || !GetProcAddress(engine, "WKSummitSetLowPowerMode")) return newTorCircuits();
    static int times = 0;
    torSites[site] = ++times;
    setTorProxy();
    tab.reloadByItself();
}

static constexpr const wchar_t* settingsKey = L"Software\\airOS\\Summit";

std::string Application::torBridges() const
{
    wchar_t value[32] {};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"TorBridges", RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
        return "none";
    auto chosen = utf8(value);
    for (const auto& choice : summit::tor::BridgeChoices())
        if (chosen == choice.id && chosen != "custom") return chosen;
    return "none";
}

void Application::setTorBridges(const std::string& bridges)
{
    auto value = wide(bridges);
    RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"TorBridges", REG_SZ, value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t)));
    // A running tor starts again with the new bridges.
    if (tor && std::ranges::any_of(windows, [](auto& w) { return w->tor; })) {
        summit::tor::Settings settings;
        settings.bridges = torBridges();
        tor->start(settings);
    }
}

// Coalesce navigation, title and selection changes before copying the profile.
// The writer serializes and atomically replaces it on a separate thread.
void Application::schedule()
{
    syncNotificationSites();
    if (!writable || restoring || saveTimer) return;
    saveTimer = SetTimer(nullptr, 0, 900, [](HWND, UINT, UINT_PTR timer, DWORD) {
        if (application && application->saveTimer == timer) application->save();
    });
}

// Told once, and once more when it works again: ProfileWriter goes on trying
// by itself (#837).
void Application::savingTrouble(const std::string& reason)
{
    if (reason.empty() && !scrubWhenSaved.empty()) {
        // The save that worked at last kept the file it replaced as a copy.
        writer.Flush();
        for (const auto& removal : std::exchange(scrubWhenSaved, {})) Profile::ScrubBackups(path, removal);
    }
    Window* front = nullptr;
    for (const auto& window : windows)
        if (!window->closing && (!front || window->hwnd == GetForegroundWindow())) front = window.get();
    auto why = wide(reason);
    while (!why.empty() && (why.back() == L'.' || iswspace(why.back()))) why.pop_back();
    if (front) front->showToast(reason.empty() ? L"Your changes are saved again." : L"Summit can’t save your changes: " + why + L". It keeps trying.");
}

void Application::scheduleRemoval()
{
    removal = true;
    schedule();
}

void Application::save()
{
    if (saveTimer) KillTimer(nullptr, saveTimer);
    saveTimer = 0;
    if (quitNote) quitNote->Keep(profile);
    if (!writable || restoring) return;
    if (PinsWanted()) std::erase_if(profile.windows, [](const auto& window) { return window.onlyPins; });
    std::vector<WindowSession> sessions;
    bool savedShared = false;
    for (const auto& window : windows)
        if (!window->privateMode && !window->compact && !window->closing && !window->tabs.empty()) {
            if (sharedTabs.Contains(window->id) && std::exchange(savedShared, true)) continue;
            sessions.push_back(window->session());
        }
    if (keepSession) {
        // As it was before Safe Mode.
    } else if (!profile.restoreSession) {
        // Where the next window opens (#916), and nothing of what it showed.
        const auto& known = sessions.empty() ? profile.windows : sessions;
        WindowSession place;
        if (!known.empty()) {
            place.tabs.push_back({ "summit:home" });
            std::ranges::copy(known.back().frame, place.frame);
            place.maximized = known.back().maximized;
        }
        profile.windows.clear();
        if (place.HasFrame()) profile.windows.push_back(std::move(place));
    } else if (!sessions.empty()) profile.windows = std::move(sessions);
    fitPins();
    writer.Schedule(profile, path, std::exchange(removal, false));
}

void Application::check()
{
    if (updateTimer) KillTimer(nullptr, updateTimer);
    if (profile.checkForUpdates && OwnConnectionAllowed("updates") && std::ranges::any_of(windows, [](auto& w) { return !w->privateMode; })) {
        // The updater may finish after all windows close. Only a successful
        // check starts the daily interval. Retry offline starts next hour.
        int64_t last = 0;
        DWORD size = sizeof last;
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\airOS\\Summit", L"LastSuccessfulCheck",
                RRF_RT_REG_QWORD, nullptr, &last, &size) != ERROR_SUCCESS)
            last = 0;
        if (UpdateCheckDue(last, std::time(nullptr)))
            update(nullptr, true);
    }
    if (extensions) extensions->update();
    updateTimer = SetTimer(nullptr, 0, UpdateCheckDelaySeconds(false) * 1000, [](HWND, UINT, UINT_PTR, DWORD) {
        if (application) application->check();
    });
}

void Application::noteNavigation()
{
    if (startup.entry && !startup.navigation) startup.navigation = startup.now();
}

void Application::noteBlockerReady()
{
    if (!startup.entry || startup.released) return;
    startup.released = startup.now();
    if (!startup.directory.empty()) startup.record(startup.directory);
}

Window* Application::openLastSession(const WindowSession* beside)
{
    sessionWaits = false;
    // Nothing saves the first of them in place of all.
    restoring = true;
    lightPins();
    Window* last = nullptr;
    for (auto& session : profile.windows) {
        if (session.tabs.empty()) continue;
        startWith(session, &session == &profile.windows.back());
        if (auto* window = open(false, &session)) last = window;
    }
    restoring = false;
    if (last) openStartPins(*last);
    if (beside || !last) last = open(false, beside);
    if (last) offerCrashReport(*last);
    schedule();
    return last;
}

Window* Application::openAsked(bool privateMode, const std::string& url)
{
    WindowSession session;
    if (!url.empty()) session.tabs.push_back({ url });
    auto* window = open(privateMode, url.empty() ? nullptr : &session);
    if (window) SetForegroundWindow(window->hwnd);
    return window;
}

int Application::run(const LaunchRequest& request)
{
    WNDCLASSEXW type { sizeof(type) };
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = Window::proc;
    type.hIcon = LoadIconW(type.hInstance, MAKEINTRESOURCEW(1));
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.style = CS_DBLCLKS;
    type.lpszClassName = windowClass;
    if (!RegisterClassExW(&type)) throw std::runtime_error("Unable to register the Summit window.");
    allowDarkMenus();
    clearLeftOver();
    loadPins();
    restoring = true;
    auto url = externalURL(request.address);
    const bool privateOnly = request.kind == Launch::PrivateWindow;
    // An app's window opens alone too. One that is gone: Summit starts as usual.
    std::string appID;
    if (request.kind == Launch::WebApp) {
        url.clear();
        if (profile.FindWebApp(utf8(request.address))) appID = utf8(request.address);
    }
    const bool alone = privateOnly || !appID.empty();
    // The page of a window of its own opens there, after the others.
    std::string asked;
    if (request.kind != Launch::Ordinary) asked = std::exchange(url, {});
    // Select an incoming link before restoring views. Otherwise launching
    // from another app starts the old page and immediately hides it.
    WindowSession initial;
    WindowSession* last = &initial;
    if (alone) sessionWaits = profile.restoreSession && std::ranges::any_of(profile.windows, [](const auto& session) { return !session.tabs.empty(); });
    else if (safeMode) keepSession = true;
    else if (profile.restoreSession) {
        for (auto& session : profile.windows) {
            if (session.tabs.empty()) continue;
            if (last != &initial) {
                startWith(*last, false);
                open(false, last);
            }
            last = &session;
        }
    } else if (!profile.windows.empty()) {
        std::ranges::copy(profile.windows.back().frame, initial.frame);
        initial.maximized = profile.windows.back().maximized;
    }
    // Without windows of last time, the new window is the only one.
    const bool another = request.kind == Launch::NewWindow && last != &initial;
    if (request.kind == Launch::NewWindow && !another) url = std::exchange(asked, {});
    if (!alone && !safeMode) startWith(*last, true);
    // Where a rule or the setting sends it, once there is a window.
    std::string outside;
    if (!url.empty() && !profile.linkRouting.Empty()) outside = std::exchange(url, {});
    // A link a tab of another window shows already: that window comes up.
    HWND showing = nullptr;
    if (auto* window = url.empty() ? nullptr : switchToOpenTab(url, nullptr)) {
        showing = window->hwnd;
        url.clear();
    }
    if (!url.empty()) {
        auto& tabs = last->tabs;
        const auto place = [last](size_t i) { return i < last->containers.size() ? last->containers[i] : 0; };
        std::vector<LoadedTab> open;
        for (size_t i = 0; i < tabs.size(); ++i) open.push_back({ int64_t(i) + 1, tabs[i].url, place(i), true, 0 });
        if (const auto shown = FindOpenTab(open, url, 0, ParseSwitchToOpen(profile.tabPreferences.switchToOpen))) last->selected = size_t(shown - 1);
        else if (last->selected < tabs.size() && !place(last->selected) && (tabs[last->selected].url.empty() || tabs[last->selected].url == "summit:home"))
            tabs[last->selected].url = std::move(url);
        else {
            last->selected = tabs.size();
            tabs.push_back({ std::move(url) });
        }
    }
    pip = std::make_unique<PictureInPicture>(*this);
    translation = std::make_unique<Translation>(*this);
    live = std::make_unique<LiveFolders>(*this);
    if (!appID.empty() ? !webApps->open(appID) : privateOnly ? !openAsked(true, asked) : !open(false, last) && windows.empty()) throw std::runtime_error("Unable to open Summit.");
    if (!alone && !windows.empty()) openStartPins(*windows.back());
    if (showing) SetForegroundWindow(showing);
    if (!outside.empty() && !routeOutside(outside)) openOutside(*windows.back(), outside);
    // The pages to open at every start load behind the shown one.
    if (!(profile.restoreSession && profile.startUnloaded))
        for (const auto& tab : windows.back()->tabs)
            if (!alone && tab->unloaded() && std::ranges::find(profile.startPages, tab->record.url) != profile.startPages.end()) tab->load();
    if (another) openAsked(false, asked);
    startMemorySaver();
    updateEnergySaver();
    applyBusyTabs();
    pictures = std::make_unique<PagePictures>();
    if (std::exchange(picturesLeftOver, false)) pictures->forget();
    if (std::exchange(clearingGivenUp, false)) onMain([] {
        if (shared && !shared->windows.empty())
            showMessage(shared->windows.back()->hwnd, L"Some website data you asked Summit to clear is still there.\n\n"
                L"Summit tried again at its last three starts and could not finish. To try once more, open Settings, choose History and data, and clear it there.",
                L"Summit", MB_ICONWARNING);
    });
    if (startup.entry) startup.record(path.parent_path());
    // The content blocker starts once the windows exist; their pages wait
    // for its lists (holdNavigation, #599).
    startBlockerService();
    restoring = false;
    for (const auto& window : windows | std::views::reverse) offerCrashReport(*window);
    if (firstRun) onMain([] {
        if (shared && !shared->windows.empty()) shared->runSetup(*shared->windows.back());
    });
    // Sync stays unlocked across restarts: its first tick asks when to sync.
    if (sync) setSyncTimer(USER_TIMER_MINIMUM);
    openSentTabs(*this);
    schedule();
    mcp = std::make_unique<McpService>(*this);
    if (profile.mcpEnabled) mcp->apply();
    // Not while the first page loads.
    SetTimer(nullptr, 0, 5000, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        writeJumpList();
    });
    updateTimer = SetTimer(nullptr, 0, UpdateCheckDelaySeconds(true) * 1000, [](HWND, UINT, UINT_PTR, DWORD) {
        if (application) application->check();
    });
    WKViewRunMessageLoop([](MSG* message) {
        if (!message->hwnd) return false;
        if (preferencesMessage(*message) || PanelDialog::key(*message)) return true;
        if (application->pip && application->pip->key(*message)) return true;
        if (MediaPanel::key(*message) || DownloadPanel::key(*message) || TabCard::key(*message) || GroupPanel::key(*message)) return true;
        if (ReplaceBar::owns(message->hwnd)) return ReplaceBar::key(*message);
        if (ResponsiveBar::owns(message->hwnd)) return ResponsiveBar::key(*message);
        auto root = GetAncestor(message->hwnd, GA_ROOT);
        for (const auto& window : application->windows)
            if (window->hwnd == root || window->palette->list == root || (window->preview.frame && window->preview.frame == root)) return window->handle(*message);
        return false;
    });
    return 0;
}

// Keep the browser's engine pages mapped while all three helpers check
// their imports in parallel. Setup waits for the whole set before it
// switches the launcher to this version.
static bool checkRuntime()
{
    auto value = adopt(WKStringCreateWithUTF8CString("Summit"));
    if (!value || WKStringGetLength(value.get()) != 6) return false;
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!length || length >= std::size(path)) return false;
    auto directory = fs::path(path).parent_path();
    constexpr const wchar_t* programs[] = {
        L"WebKitWebProcess.exe", L"WebKitNetworkProcess.exe", L"WebKitGPUProcess.exe"
    };
    HANDLE children[std::size(programs)] {};
    DWORD count = 0;
    for (auto* name : programs) {
        auto executable = directory / name;
        std::wstring command = L"\"" + executable.wstring() + L"\" --check-runtime";
        STARTUPINFOW info { sizeof(info) };
        PROCESS_INFORMATION process {};
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW, nullptr, directory.c_str(), &info, &process))
            break;
        CloseHandle(process.hThread);
        children[count++] = process.hProcess;
    }
    bool finished = count && WaitForMultipleObjects(count, children, TRUE, 120000) == WAIT_OBJECT_0;
    bool valid = finished && count == std::size(programs);
    for (DWORD i = 0; i < count; ++i) {
        DWORD status;
        if (!GetExitCodeProcess(children[i], &status) || status) valid = false;
        if (!finished && WaitForSingleObject(children[i], 0) == WAIT_TIMEOUT)
            TerminateProcess(children[i], 1);
        CloseHandle(children[i]);
    }
    return valid;
}

static int launch(bool& again)
{
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    const auto request = launchRequest(count, args);
    // The request points into it.
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> kept(args, LocalFree);
    const std::wstring argument = request.kind == Launch::Ordinary ? request.address : L"";
    // Setup invokes the versioned executable directly. Check the loader
    // and a WebKit call before opening the profile, taking the instance
    // mutex or forwarding a launch to an older, still-running browser.
    if (argument == L"--check-runtime") return checkRuntime() ? 0 : 1;
    if (argument == L"--prepare-blocker") return prepareBlocker() ? 0 : 1;
    const std::wstring removes = request.kind == Launch::RemoveWebApp ? request.address : L"";
    std::unique_ptr<void, decltype(&CloseHandle)> lock(
        CreateMutexW(nullptr, FALSE, browserMutex), CloseHandle);
    if (!lock) return 1;
    bool running = GetLastError() == ERROR_ALREADY_EXISTS;
    // One without a window is starting, or finishes its work after the last
    // one closed: this start takes over when it is gone.
    for (int i = 0; running && i < 300; ++i) {
        if (HWND existing = FindWindowW(windowClass, nullptr))
            if (const auto answer = forwardLaunch(existing, request); answer != Forward::Gone) return answer == Forward::Taken ? 0 : 1;
        Sleep(50);
        lock.reset();
        lock.reset(CreateMutexW(nullptr, FALSE, browserMutex));
        if (!lock) return 1;
        running = GetLastError() == ERROR_ALREADY_EXISTS;
    }
    if (running) return 1;
    if (!removes.empty()) return WebApps::removeAlone(removes);
    std::unique_ptr<void, decltype(&CloseHandle)> inUse(
        CreateMutexW(nullptr, FALSE, L"Local\\SummitUsing-app-" SUMMIT_WVERSION), CloseHandle);
    if (!inUse) return 1;
    // Also with Shift held down, as on air/OS.
    Application::safeMode = request.safe || (request.kind == Launch::Ordinary && !*request.address && GetAsyncKeyState(VK_SHIFT) < 0);
    Application app;
    const int status = app.run(request);
    again = app.startAgain;
    return status;
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    wchar_t trace[2] {};
    if (GetEnvironmentVariableW(L"SUMMIT_STARTUP_TRACE", trace, 2) == 1 && *trace == L'1')
        summit::win::startup.entry = summit::win::startup.now();
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    OleInitialize(nullptr);
    INITCOMMONCONTROLSEX controls { sizeof(controls), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES };
    InitCommonControlsEx(&controls);
    int status = 1;
    try {
        bool again = false;
        status = summit::win::launch(again);
        // Its locks are free now.
        wchar_t path[32768];
        if (again && GetModuleFileNameW(nullptr, path, std::size(path)) < std::size(path)) ShellExecuteW(nullptr, L"open", path, nullptr, nullptr, SW_SHOWNORMAL);
    } catch (const std::exception& error) {
        MessageBoxA(nullptr, error.what(), "Summit", MB_ICONERROR);
    }
    OleUninitialize();
    return status;
}
