#include "Browser.h"
#include "Extensions.h"
#include "Sync.h"
#include "core/ContentBlockerService.h"
#include "core/UpdateCheck.h"
#include <commctrl.h>
#include <ctime>
#include <dxgi1_2.h>
#include <fstream>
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
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKWebsiteDataStoreConfigurationRef.h>
#include <WebKit/WKWebsiteDataStoreRef.h>

namespace summit::win {
static Application* application;

// Startup.ps1 compares these FILETIMEs with the process creation times.
// DLL loading and CRT initialization precede even the first mark. Only
// emit timings on request, once the initial page has been scheduled.
static struct StartupTimes {
    uint64_t entry {}, profile {}, context {}, services {}, window {};

    static uint64_t now()
    {
        FILETIME time;
        GetSystemTimePreciseAsFileTime(&time);
        return uint64_t(time.dwHighDateTime) << 32 | time.dwLowDateTime;
    }

    void record(const fs::path& directory)
    {
        window = now();
        auto file = directory / (L"Startup-" + std::to_wstring(GetCurrentProcessId()) + L".txt");
        std::ofstream(file) << entry << ' ' << profile << ' ' << context << ' ' << services << ' ' << window << '\n';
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
        if (!_wcsicmp(suffix.c_str(), L".htm") || !_wcsicmp(suffix.c_str(), L".html"))
            return fileURL(path);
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
    auto executable = fs::path(path).replace_filename(L"SummitUpdate.exe");
    std::wstring command = L"\"" + executable.wstring() + L"\"";
    if (automatic) command += L" --automatic";
    STARTUPINFOW startup { sizeof(STARTUPINFOW) };
    PROCESS_INFORMATION process {};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
            executable.parent_path().c_str(), &startup, &process)) {
        if (!automatic) MessageBoxW(window, L"Unable to start the updater.", L"Summit", MB_ICONERROR);
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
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
    path = fs::path(local) / L"Summit" / L"Profile.json";
    CoTaskMemFree(local);
    fs::create_directories(path.parent_path() / L"Data");
    auto loaded = Profile::LoadOrRestore(path);
    profile = std::move(loaded.profile);
    writable = loaded.writable;
    if (!loaded.error.empty())
        MessageBoxW(nullptr, wide(loaded.error).c_str(), L"Summit profile", MB_ICONWARNING);
    SetSearchEngine(profile.searchEngine, profile.searchEngineFallback);
    application = this;
    if (startup.entry) startup.profile = startup.now();
    context = adopt(WKContextCreateWithConfiguration(adopt(WKContextConfigurationCreate()).get()));
    preferences = adopt(WKPreferencesCreate());
    WKPreferencesSetDeveloperExtrasEnabled(preferences.get(), true);
    WKPreferencesSetTabsToLinks(preferences.get(), true);
    WKPreferencesSetFullScreenEnabled(preferences.get(), true);
    if (useLocalPainting()) {
        // Use conservative layer promotion on a software display. Disabling
        // compositing altogether would also turn off CSS view transitions.
        WKPreferencesSetAcceleratedDrawingEnabled(preferences.get(), false);
        WKPreferencesSetExperimentalFeatureForKey(preferences.get(), false, wkString(L"UseGPUProcessForDOMRenderingEnabled").get());
    }
    if (startup.entry) startup.context = startup.now();
    startBlocker();
    if (writable) sync = std::make_unique<WinSync>(*this);
    if (writable) extensions = std::make_unique<WinExtensions>(*this);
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
    cleanUpDownloads();
    ContentBlockerService::Shared().Stop();
    if (saveTimer) KillTimer(nullptr, saveTimer);
    if (updateTimer) KillTimer(nullptr, updateTimer);
    if (syncTimer) KillTimer(nullptr, syncTimer);
    windows.clear();
    extensions.reset();
    sync.reset();
    if (auto error = writer.Flush(); !error.empty())
        MessageBoxW(nullptr, wide(error).c_str(), L"Summit profile", MB_ICONWARNING);
    application = nullptr;
}

WKWebsiteDataStoreRef Application::dataStore(bool privateMode)
{
    if (privateMode && !privateStore)
        privateStore = adopt(WKWebsiteDataStoreCreateNonPersistentDataStore());
    if (!privateMode && !store) {
        auto options = adopt(WKWebsiteDataStoreConfigurationCreate());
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
    }
    return privateMode ? privateStore.get() : store.get();
}

Owned<WKPageConfigurationRef> Application::configuration(bool privateMode)
{
    auto config = adopt(WKPageConfigurationCreate());
    WKPageConfigurationSetWebsiteDataStore(config.get(), dataStore(privateMode));
    WKPageConfigurationSetContext(config.get(), context.get());
    WKPageConfigurationSetPreferences(config.get(), preferences.get());
    if (sync && !privateMode) sync->configure(config.get());
    return config;
}

Window* Application::open(bool privateMode, const WindowSession* session)
{
    // Start the selected page's processes while Win32 creates the first
    // window. Home is native and the other tabs have no views yet.
    if (restoring && windows.empty() && !privateMode && session && session->selected < session->tabs.size()) {
        const auto& url = session->tabs[session->selected].url;
        if (!url.empty() && url != "summit:home")
            WKContextWarmInitialProcess(context.get());
        // Asking the configured store for its process starts it. Otherwise
        // it waits for the web process to initialize and request a connection.
        // The first navigation still owns DNS and the actual request.
        if (url.starts_with("https://") || url.starts_with("http://"))
            WKWebsiteDataStoreGetNetworkProcessIdentifier(dataStore(false));
    }
    auto window = std::make_unique<Window>(*this, privateMode);
    auto* result = window.get();
    windows.push_back(std::move(window));
    if (privateMode) ContentBlockerService::Shared().SetPrivateSessions(true);
    if (!result->create(session)) {
        std::erase_if(windows, [result](auto& item) { return item.get() == result; });
        return nullptr;
    }
    return result;
}

void Application::closed(Window* window)
{
    bool wasPrivate = window->privateMode;
    std::erase_if(windows, [window](auto& item) { return item.get() == window; });
    if (wasPrivate && std::ranges::none_of(windows, [](auto& w) { return w->privateMode; })) {
        privateStore.reset();
        ContentBlockerService::Shared().SetPrivateSessions(false);
    }
    if (windows.empty()) quitAfterDownloads();
    else schedule();
}

// Coalesce navigation, title and selection changes before copying the profile.
// The writer serializes and atomically replaces it on a separate thread.
void Application::schedule()
{
    if (!writable || restoring || saveTimer) return;
    saveTimer = SetTimer(nullptr, 0, 900, [](HWND, UINT, UINT_PTR timer, DWORD) {
        if (application && application->saveTimer == timer) application->save();
    });
}

void Application::save()
{
    if (saveTimer) KillTimer(nullptr, saveTimer);
    saveTimer = 0;
    if (!writable || restoring) return;
    std::vector<WindowSession> sessions;
    for (const auto& window : windows)
        if (!window->privateMode && !window->closing && !window->tabs.empty())
            sessions.push_back(window->session());
    if (!profile.restoreSession) profile.windows.clear();
    else if (!sessions.empty()) profile.windows = std::move(sessions);
    writer.Schedule(profile, path);
}

void Application::check()
{
    if (updateTimer) KillTimer(nullptr, updateTimer);
    if (profile.checkForUpdates && std::ranges::any_of(windows, [](auto& w) { return !w->privateMode; })) {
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
    updateTimer = SetTimer(nullptr, 0, UpdateCheckDelaySeconds(false) * 1000, [](HWND, UINT, UINT_PTR, DWORD) {
        if (application) application->check();
    });
}

int Application::run(std::wstring_view argument)
{
    WNDCLASSEXW type { sizeof(type) };
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = Window::proc;
    type.hIcon = LoadIconW(type.hInstance, MAKEINTRESOURCEW(1));
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = windowClass;
    if (!RegisterClassExW(&type)) throw std::runtime_error("Unable to register the Summit window.");
    restoring = true;
    auto url = externalURL(argument);
    // Select an incoming link before restoring views. Otherwise launching
    // from another app starts the old page and immediately hides it.
    WindowSession initial;
    WindowSession* last = &initial;
    if (profile.restoreSession) {
        for (auto& session : profile.windows) {
            if (session.tabs.empty()) continue;
            if (last != &initial) open(false, last);
            last = &session;
        }
    }
    if (!url.empty()) {
        auto& tabs = last->tabs;
        if (last->selected < tabs.size() && (tabs[last->selected].url.empty() || tabs[last->selected].url == "summit:home"))
            tabs[last->selected] = { std::move(url) };
        else {
            last->selected = tabs.size();
            tabs.push_back({ std::move(url) });
        }
    }
    if (!open(false, last) && windows.empty()) throw std::runtime_error("Unable to open Summit.");
    if (startup.entry) startup.record(path.parent_path());
    restoring = false;
    schedule();
    updateTimer = SetTimer(nullptr, 0, UpdateCheckDelaySeconds(true) * 1000, [](HWND, UINT, UINT_PTR, DWORD) {
        if (application) application->check();
    });
    WKViewRunMessageLoop([](MSG* message) {
        if (!message->hwnd) return false;
        auto root = GetAncestor(message->hwnd, GA_ROOT);
        for (const auto& window : application->windows)
            if (window->hwnd == root || window->suggestions == root) return window->handle(*message);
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

static int launch()
{
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    std::wstring argument = count == 2 ? args[1] : L"";
    LocalFree(args);
    // Setup invokes the versioned executable directly. Check the loader
    // and a WebKit call before opening the profile, taking the instance
    // mutex or forwarding a launch to an older, still-running browser.
    if (argument == L"--check-runtime") return checkRuntime() ? 0 : 1;
    std::unique_ptr<void, decltype(&CloseHandle)> lock(
        CreateMutexW(nullptr, FALSE, browserMutex), CloseHandle);
    if (!lock) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = nullptr;
        for (int i = 0; !existing && i < 100; ++i) {
            existing = FindWindowW(windowClass, nullptr);
            if (!existing) Sleep(30);
        }
        return existing && forwardLaunch(existing, argument.c_str()) ? 0 : 1;
    }
    std::unique_ptr<void, decltype(&CloseHandle)> inUse(
        CreateMutexW(nullptr, FALSE, L"Local\\SummitUsing-app-" SUMMIT_WVERSION), CloseHandle);
    if (!inUse) return 1;
    return Application().run(argument);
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
        status = summit::win::launch();
    } catch (const std::exception& error) {
        MessageBoxA(nullptr, error.what(), "Summit", MB_ICONERROR);
    }
    OleUninitialize();
    return status;
}
