#include "ui/Containers.h"
#include "ui/CaptureIndicator.h"
#include "ui/LossAlert.h"
#include "ui/SecretVault.h"
#include "ui/SyncStores.h"
#include "ui/AppNetwork.h"
#include "ui/LinkPrivacyService.h"
#include "core/ClosedPipe.h"
#include "core/TabHygiene.h"
#include "core/SharedTabs.h"
#include "core/TabOrganizer.h"
#include "core/SiteForgetting.h"
#include "core/SiteDefaults.h"
#include "ui/CrashReporter.h"
#include "ui/PrivateWindowLock.h"
#include "ui/BrowserWindow.h"
#include "ui/CloseQuestionWindow.h"
#include "ui/MemorySaverService.h"
#include "ui/LinkRouter.h"
#if SUMMIT_MODERN_WEBKIT
#include "ui/DevToolsWindow.h"
#include "ui/DownloadPlaces.h"
#include "ui/HaikuExit.h"
#endif
#include "ui/PreferencesWindow.h"
#include "ui/DefaultBrowser.h"
#include <thread>
#include "ui/SharedProfile.h"
#include "ui/Messages.h"
#include "ui/FeatureMessages.h"
#if SUMMIT_MODERN_WEBKIT
#include "ui/WebApps.h"
#endif
#include "ui/ExtensionPermissionPrompt.h"
#include "ui/ExtensionController.h"
#include "ui/ExtensionTiming.h"
#include "ui/StallTrace.h"
#include "ui/ExtensionInstaller.h"
#include "ui/ExtensionManager.h"
#include "ui/ExtensionShortcuts.h"
#include "ui/ExtensionShortcutsWindow.h"
#include "ui/ExtensionUpdater.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionPackage.h"
#if SUMMIT_MODERN_WEBKIT
#include "ui/DownloadList.h"
#include "ui/DownloadListener.h"
#include "ui/McpService.h"
#include "ui/McpApproval.h"
#include "ui/SitePermissions.h"
#include "ui/BookmarkImport.h"
#include "ui/FileWork.h"
#include "ui/BrowserImportWindow.h"
#include "ui/UpdateChecker.h"
#include "ui/PageTranslation.h"
#include "ui/SafeBrowsingService.h"
#include "core/CertificateRevocations.h"
#include "core/ContentBlockerService.h"
#include "ui/ContentBlockerPlatformHaiku.h"
#include "ui/ExtensionNamespaces.h"
#include "ui/PrivacyStatsService.h"
#include "ui/ContentBlockerPreferences.h"
// Browser profiles (#157).
#include "ui/Profiles.h"
#include "ui/TorService.h"
// Energy Saver and the task manager (#626, #640).
#include "ui/PageWatcher.h"
#include "ui/PowerSource.h"
#include "ui/TaskManagerWindow.h"
#include "core/EnergySaver.h"
#include "core/Tor.h"
#include "core/Bangs.h"
#include "core/FirstRun.h"
#include "core/ExtensionPrivacy.h"
#include "core/LinkPrivacy.h"
#include "core/ExtensionPackage.h"
#include <Mime.h>
#include <nlohmann/json.hpp>
#endif
#include "core/Address.h"
#include "core/BuildTarget.h"
#include "core/Fingerprinting.h"
#include "core/UserAgent.h"
#include "core/ProfileLock.h"
#include "core/Protocol.h"
#include "core/ExtensionProxyStart.h"
#include "core/QuitClearing.h"
#include "core/SpaceLock.h"
#include "core/Spelling.h"
#include "core/TestingSwitches.h"
#include "ui/Vpn.h"
#include "ui/OffTheRecord.h"
#include "ui/WatchedKeyStore.h"
#include "core/RequestOtr.h"
#include <fs_info.h>
#include <Accelerant.h>
#include <Alert.h>
#include <Application.h>
#include <Entry.h>
#include <AppFileInfo.h>
#include <File.h>
#include <Resources.h>
#include <Invoker.h>
#include <MessageRunner.h>
#include <Notification.h>
#include <FindDirectory.h>
#if SUMMIT_MODERN_WEBKIT && defined(SUMMIT_WEB_USER)
#include <KeyStore.h>
#include <cerrno>
#include <pwd.h>
#endif
#include <Path.h>
#include <Roster.h>
#include <strings.h>
#include <Screen.h>
#include <OS.h>
#include <image.h>
#include <unistd.h>
#include <fcntl.h>
#if !SUMMIT_MODERN_WEBKIT
#include <WebPage.h>
#include <WebSettings.h>
#endif
#include <WebKit/WebKitDiagnostics.h>
#include <filesystem>
#include <functional>
#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <tuple>
#include <utility>
#include <string_view>
#include <string>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/stat.h>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <sstream>
#include <sys/time.h>
#include <netdb.h>

// The argument of a start after an update (UpdateChecker.h): reopen the last
// session's windows and tabs even when Preferences say to start afresh.
static constexpr const char* kRestoreSessionArgument = "--restore-session";
// Safe Mode (#628): one new window, no session restored, extensions off.
static constexpr const char* kSafeModeArgument = "--safe-mode";
// A click on a notification an extension showed starts Summit with this, the
// extension, the notification, its title and its buttons' titles
// (BWebKitContext::ExtensionNotificationClicked).
static constexpr const char* kExtensionNotificationClickArgument = "--summit-extension-notification-click";
static constexpr uint32 kExtensionNotificationChoice = 'senc';
static constexpr uint32 kReleaseDownloadContexts = 'srdc';
// The network lock's notice (#419): go on without the VPN, or wait for it.
static constexpr uint32 kNetworkLockContinue = 'nlgo';
static constexpr uint32 kNetworkLockWait = 'nlwt';
// A download that lost its connection is continued (DownloadRetry).
static constexpr uint32 kRetryDownload = 'srdr';
// The user's answer to management.uninstall()'s or uninstallSelf()'s question.
static constexpr uint32 kManagementUninstallAnswer = 'smua';

#if SUMMIT_MODERN_WEBKIT && SUMMIT_AIROS && defined(__x86_64__)
static void SelectIntelGraphics(const std::filesystem::path& resources)
{
    // The packaged engine normally renders through Zink. On i915 the system
    // Mesa can use Iris directly, avoiding the Vulkan readback cost per frame.
    if (getenv("__EGL_VENDOR_LIBRARY_FILENAMES") || getenv("__EGL_VENDOR_LIBRARY_DIRS"))
        return;
    accelerant_device_info device {};
    if (BScreen().GetDeviceInfo(&device) != B_OK || strcmp(device.chipset, "i915"))
        return;

    constexpr const char* driver = "/boot/system/data/airos/non-packaged/amdgpu/lib/libEGL_mesa.so.0";
    constexpr const char* bundled = "/boot/system/lib/summit-webkit/mesa/egl_vendor.d/50_mesa.json";
    const auto native = resources / "i915-egl.json";
    if (access(driver, R_OK) || access(native.c_str(), R_OK) || access(bundled, R_OK))
        return;
    // The system manifest names Mesa by soname, which resolves back to the
    // bundled copy via libEGL's rpath. Our manifest names the system library
    // by absolute path. GLVND can still try the bundled vendor if it fails.
    setenv("__EGL_VENDOR_LIBRARY_FILENAMES", (native.string() + ":" + bundled).c_str(), 0);
}
#endif

#if SUMMIT_MODERN_WEBKIT && defined(SUMMIT_WEB_USER)
// summit#522: web processes run as the package's summitweb account, which
// file modes keep out of the system key store (air/OS's keystore_server
// makes its folder 0700 and its database 0600). The server runs on demand:
// on the first launch after an update of air/OS, it is started here so that
// it secures a store an older version left readable before any web process
// starts. Listing keyrings neither unlocks one nor reads a key.
static bool PrivateKeyStore()
{
    BPath path;
    if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) != B_OK || path.Append("system/keystore") != B_OK)
        return false;
    const std::filesystem::path directory(path.Path());
    auto ready = [&] {
        struct stat info;
        return !lstat(directory.c_str(), &info) && S_ISDIR(info.st_mode)
            && info.st_uid == geteuid() && (info.st_mode & 0777) == 0700
            && !lstat((directory / "keystore_database").c_str(), &info) && S_ISREG(info.st_mode)
            && info.st_uid == geteuid() && (info.st_mode & 0777) == 0600 && info.st_nlink == 1;
    };
    if (ready()) return true;
    // At first boot the server's signature may not be in the MIME database
    // yet: start the installed server by its path.
    entry_ref server;
    if (find_directory(B_SYSTEM_SERVERS_DIRECTORY, &path) != B_OK
        || path.Append("keystore_server") != B_OK || get_ref_for_path(path.Path(), &server) != B_OK)
        return false;
    const status_t launch = be_roster->Launch(&server);
    if (launch != B_OK && launch != B_ALREADY_RUNNING)
        return false;
    uint32 cookie = 0;
    BString name;
    return BKeyStore().GetNextKeyring(cookie, name) == B_OK && ready();
}
#endif

class SummitApp : public BApplication {
public:
    explicit SummitApp(status_t& status) : BApplication("application/x-vnd.Kunanyi-Summit", &status) {}
    void DispatchMessage(BMessage* message, BHandler* handler) override
    {
        summit::StallScope scope("app", message ? message->what : 0);
#if SUMMIT_MODERN_WEBKIT
        // What the last run left to be cleared goes first (#819): whatever
        // else is asked for waits, for ten seconds at most.
        if (fHoldForClearing && message && handler == this && message->what != B_WEBKIT_WEBSITE_DATA_SIZES
            && message->what != B_WEBKIT_WEBSITE_DATA_REMOVED && message->what != B_QUIT_REQUESTED && message->what != kLeftOverDue
            && message->what != B_PULSE && message->what != B_READY_TO_RUN) {
            if (auto* held = DetachCurrentMessage()) fHeldMessages.push_back(held);
            return;
        }
        // Before a shutdown or reboot the registrar asks each application to
        // quit, and a negative answer cancels the shutdown. Summit's quit
        // takes several turns that each answer "not yet" (QuitRequested), so
        // the registrar's request is kept, not answered: Summit quits, or
        // answers no when a page keeps its window open.
        if (message && message->what == B_QUIT_REQUESTED && message->GetBool("_shutdown_", false)) {
            QuitForShutdown(DetachCurrentMessage());
            return;
        }
        // Browser profiles (#157): File › Quit quits every profile's
        // Summit; closing the last window, only this one (ProfilesQuit).
        if (message && message->what == B_QUIT_REQUESTED && !fQuitting && !fDownloadPromptPending)
            fQuitScope = message->GetBool("summit:background", false) ? QuitScope::Background
                : message->GetBool("summit:last_window", false) ? QuitScope::LastWindow
                : message->GetBool("summit:profiles", false) ? QuitScope::OtherProfile : QuitScope::User;
        // Started again (its icon) while running without windows (#148):
        // its windows open, then the application comes forward.
        if (message && message->what == B_SILENT_RELAUNCH && fBackground) LeaveBackground();
#endif
        BApplication::DispatchMessage(message, handler);
    }
#if SUMMIT_MODERN_WEBKIT
    void AppActivated(bool) override { summit::KeptAboveWindowsLook(); }
#endif
    void ArgvReceived(int32 argc, char** argv) override
    {
#if SUMMIT_MODERN_WEBKIT
        // A click on one of Summit's notifications (SitePermissionService).
        if (argc >= 2 && !std::strcmp(argv[1], summit::kNotificationClickArgument)) {
            if (const char* trace = std::getenv("SUMMIT_PERMISSION_TRACE"); trace && !std::strcmp(trace, "1"))
                std::fprintf(stderr, "Summit permissions: click arguments argc=%d %s %s\n", static_cast<int>(argc),
                    argc > 2 ? argv[2] : "", argc > 3 ? argv[3] : "");
        }
        // Browser profiles (#157): Summit is B_MULTIPLE_LAUNCH, so a click
        // on a notification starts a Summit, which hands it to the one that
        // has the notification's profile (LockProfile; "--profile DIR" ends
        // the arguments of Summit's own notifications).
        if (argc == 5 && !std::strcmp(argv[1], summit::PageWatcher::kClickArgument) && !std::strcmp(argv[3], "--profile")) {
            BMessage open(summit::kPageWatch);
            open.AddString("name", argv[2]);
            if (fShared) PostMessage(&open);
            else {
                fProfile = argv[4];
                fForwardedStarts.emplace_back(argv, argv + argc);
                // When this start keeps the profile.
                fClickedWatch = argv[2];
            }
            return;
        }
        if (!fShared && argc >= 2 && (!std::strcmp(argv[1], summit::kNotificationClickArgument)
                || !std::strcmp(argv[1], kExtensionNotificationClickArgument))) {
            if (argc >= 6 && !std::strcmp(argv[argc - 2], "--profile")) fProfile = argv[argc - 1];
            fForwardedStarts.emplace_back(argv, argv + argc);
            return;
        }
        if ((argc == 4 || (argc == 6 && !std::strcmp(argv[4], "--profile")))
            && !std::strcmp(argv[1], summit::kNotificationClickArgument)) {
            const bool privateContext = !std::strcmp(argv[2], "private");
            auto& service = privateContext ? fPrivateSitePermissions : fSitePermissions;
            if (service) service->NotificationClicked(std::strtoull(argv[3], nullptr, 10));
            return;
        }
        if (argc >= 4 && !std::strcmp(argv[1], kExtensionNotificationClickArgument)) {
            std::vector<std::string> buttons;
            for (int32 i = 5; i < std::min<int32>(argc, 7); ++i) buttons.push_back(argv[i]);
            ExtensionNotificationClicked(argv[2], argv[3], argc > 4 ? argv[4] : "", buttons);
            return;
        }
#endif
        // A start while Summit quits is made again once this instance is
        // gone (RunApplication): opening it in a closing window would lose it.
        if (fQuitting) {
            fRelaunch = true;
            for (int32 i = 1; i < argc; ++i) fRelaunchArguments.push_back(argv[i]);
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        // Which application a link comes from (#715): told by the start
        // that hands its pages over, else the one that started this Summit.
        const auto* current = CurrentMessage();
        std::string source = current ? current->GetString("source", "") : "";
        if (source.empty() && fWindows.empty()) source = summit::StartingApplication();
#endif
        for (int32 i = 1; i < argc; ++i) {
            std::string argument = argv[i];
#if SUMMIT_MODERN_WEBKIT
            if (argument == summit::kRoutedArgument) {
                source = summit::kRoutedArgument;
                continue;
            }
#endif
            // Only the start's own: a running Summit keeps its profile.
            if (argument == "--profile" && i + 1 < argc) {
                ++i;
                if (!fShared) fProfile = argv[i];
                continue;
            }
#if SUMMIT_MODERN_WEBKIT
            // Browser profiles (#157): File › New Window in Profile of a
            // profile whose Summit runs.
            if (argument == summit::kNewWindowArgument) {
                if (fWindows.empty()) fNewWindowRequested = true;
                else {
                    summit::BrowserWindowOptions options;
                    options.frame = CascadedFrame();
                    OpenWindow(options);
                }
                continue;
            }
            // WebDriver (summitdriver) starts Summit, or hands this to the
            // copy already running, with the socket to open for it.
            if (argument == "--automation" && i + 1 < argc) {
                fAutomation = argv[++i];
                if (fWebKitContext) StartAutomation();
                continue;
            }
            if (argument == "--app" && i + 1 < argc) {
                if (!fWindows.empty()) OpenWebApp(argv[++i]);
                else fPendingWebApps.push_back(argv[++i]);
                continue;
            }
#endif
            if (argument == summit::testing::kTestingArgument) continue; // GateTestingSwitches
            if (argument == kRestoreSessionArgument) {
                if (fWindows.empty()) fRestoreAfterUpdate = true;
                continue;
            }
            // No first-run setup (#647), for scripts and test profiles.
            if (argument == "--no-first-run") {
                fNoFirstRun = true;
                continue;
            }
            // Safe Mode (#628): only for the start that opens the windows.
            if (argument == kSafeModeArgument) {
                if (fWindows.empty()) fSafeMode = true;
                continue;
            }
#if SUMMIT_MODERN_WEBKIT
            if (fWindows.empty()) fURLSource = source;
            if (!fWindows.empty() && OpenRoutedLink(argument, source)) continue;
#endif
            if (!fWindows.empty()) OpenInNormalWindow(argument);
            else fURLs.push_back(argument);
        }
#if SUMMIT_MODERN_WEBKIT
        // Pages or a window asked for while running without windows (#148).
        if (fBackground && (!fURLs.empty() || fNewWindowRequested || !fPendingWebApps.empty())) LeaveBackground();
#endif
    }
    void RefsReceived(BMessage* message) override
    {
#if SUMMIT_MODERN_WEBKIT
        // A web app's launcher (Deskbar, Tracker) opens the app.
        {
            BMessage others(*message);
            others.RemoveName("refs");
            entry_ref ref;
            bool any = false;
            for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; ++i) {
                if (const auto app = summit::WebAppOfLauncher(ref); !app.empty() && !fQuitting) {
                    if (!fWindows.empty()) OpenWebApp(app);
                    else fPendingWebApps.push_back(app);
                } else {
                    others.AddRef("refs", &ref);
                    any = true;
                }
            }
            if (!any) return;
            *message = others;
        }
#endif
        if (fQuitting) {
            fRelaunch = true;
            entry_ref ref;
            for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; ++i)
                if (const auto url = summit::RefURL(ref); !url.empty()) fRelaunchArguments.push_back(url);
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        // Bookmark files' links go where the rules say (#715).
        if (!fWindows.empty()) {
            BMessage others(*message);
            others.RemoveName("refs");
            entry_ref ref;
            for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; ++i)
                if (const auto url = summit::RefURL(ref); url.empty() || !OpenRoutedLink(url, message->GetString("source", ""))) others.AddRef("refs", &ref);
            if (!others.HasRef("refs")) return;
            *message = others;
        } else if (fURLSource.empty()) fURLSource = summit::StartingApplication();
#endif
        if (!fWindows.empty()) {
            if (FrontNormalWindow().IsValid()) FrontNormalWindow().SendMessage(message);
            else {
                entry_ref ref;
                for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; ++i)
                    if (const auto url = summit::RefURL(ref); !url.empty()) OpenInNormalWindow(url);
            }
        } else {
            entry_ref ref;
            for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; ++i)
                if (const auto url = summit::RefURL(ref); !url.empty()) fURLs.push_back(url);
        }
#if SUMMIT_MODERN_WEBKIT
        if (fBackground && (!fURLs.empty() || !fPendingWebApps.empty())) LeaveBackground();
#endif
    }
    void ReadyToRun() override
    {
        // If Summit is the system's browser, keep the system pointed at the
        // installed Summit (registrar round trips: off the startup path).
        std::thread(summit::RefreshDefaultBrowserHint).detach();
        SUMMIT_EXTENSION_TIMING("browser ready to run");
        // Safe Mode (#628): Shift held while Summit starts (not a start
        // after an update, nor WebDriver's).
        if (!fRestoreAfterUpdate && fAutomation.empty() && (modifiers() & B_SHIFT_KEY)) fSafeMode = true;
        if (fSafeMode) std::fprintf(stderr, "Summit: Safe Mode: extensions off, the last session kept\n");
        if (fProfile.empty()) {
            BPath path;
            status_t status = find_directory(B_USER_SETTINGS_DIRECTORY, &path);
            if (status == B_OK) status = path.Append(
#if SUMMIT_MODERN_WEBKIT
                "SummitModern"
#else
                "Summit"
#endif
            );
            if (status != B_OK) {
                StartupError("Could not locate your settings folder: " + std::string(std::strerror(status)));
                return;
            }
            fProfile = path.Path();
            fDefaultProfile = true;
        }
        std::error_code error;
#if SUMMIT_MODERN_WEBKIT
        // Without symbolic links: the network process may only open its own
        // folders, and keeps no cookie or site data in one reached through a link.
        fProfile = std::filesystem::absolute(fProfile, error);
        if (!error) fProfile = std::filesystem::weakly_canonical(fProfile, error);
        if (error) {
            StartupError("Could not resolve the profile folder: " + error.message());
            return;
        }
#endif
#if SUMMIT_MODERN_WEBKIT && defined(SUMMIT_WEB_USER)
        const bool created =
#endif
            std::filesystem::create_directories(fProfile, error);
        if (error) {
            StartupError("Could not open the profile folder:\n" + fProfile.string() + "\n\n" + error.message());
            return;
        }
#if SUMMIT_MODERN_WEBKIT && defined(SUMMIT_WEB_USER)
        // summit#522: web processes run as the summitweb account, which may
        // not enter the profile: everything in it is read and written by
        // this process and the network process. A profile folder is made
        // private (0700) when it is new, empty, the default one or a Summit
        // profile; the mode of any other folder passed with --profile is
        // left alone, and Summit does not start with it.
        {
            struct stat info;
            std::error_code ignored;
            const bool ours = created || fDefaultProfile || std::filesystem::is_empty(fProfile, ignored)
                || std::filesystem::is_regular_file(fProfile / "profile.json", ignored);
            if (stat(fProfile.c_str(), &info) || !S_ISDIR(info.st_mode) || info.st_uid != geteuid()
                || ((info.st_mode & 0077) && (!ours || chmod(fProfile.c_str(), 0700)))) {
                StartupError("Summit needs a private profile folder owned by the current user (mode 0700):\n" + fProfile.string());
                return;
            }
        }
        // The web processes switch to the account and check that it cannot
        // enter this folder (WebProcessMainHaiku.cpp).
        if (setenv("SUMMIT_REQUIRE_WEB_USER", fProfile.c_str(), 1)) {
            StartupError("Could not request the Summit web process account.");
            return;
        }
        // Mesa's shader cache for the web processes: a folder the account
        // owns, which this process and the GPU process never read. Without
        // one each web process compiled its shaders again (the first page
        // came 0.2-0.3 s later in an air/OS VM). Only root makes entries in
        // the cache folder above it.
        if (const passwd* account = getpwnam("summitweb"); account && account->pw_uid) {
            BPath cache;
            struct stat info;
            if (find_directory(B_USER_CACHE_DIRECTORY, &cache) == B_OK && cache.Append("summitweb") == B_OK
                && (!mkdir(cache.Path(), 0700) || errno == EEXIST) && !lstat(cache.Path(), &info) && S_ISDIR(info.st_mode)
                && (info.st_uid == account->pw_uid || !lchown(cache.Path(), account->pw_uid, account->pw_gid))
                && !chmod(cache.Path(), 0700))
                setenv("SUMMIT_WEB_CACHE", cache.Path(), 1);
        }
#endif
        if (!LockProfile()) return;
#if SUMMIT_MODERN_WEBKIT && defined(SUMMIT_WEB_USER)
        if (!PrivateKeyStore())
            std::fputs("Summit: could not check that the system key store is private (an air/OS update secures it)\n", stderr);
#endif
#if SUMMIT_MODERN_WEBKIT
        // Browser profiles (#157): which one this is, of which default
        // profile; it runs now, so the default one need not reopen it.
        {
            const auto [base, id] = summit::BrowserProfiles::Locate(fProfile);
            summit::SetCurrentProfile(base, id);
            summit::SetReopenProfile(false);
        }
#endif
        app_info info; GetAppInfo(&info); BPath executable(&info.ref);
        auto resources = std::filesystem::path(executable.Path()).parent_path() / "resources";
        if (!std::filesystem::exists(resources / "start.html", error))
            resources = "/boot/system/data/Summit";
        const auto home = resources / "start.html";
#if SUMMIT_MODERN_WEBKIT && SUMMIT_AIROS && defined(__x86_64__)
        SelectIntelGraphics(resources);
#endif
        fShared = std::make_shared<summit::SharedProfile>(fProfile / "profile.json");
        fShared->AddListener(BMessenger(this));
        fShared->OnTrouble([app = BMessenger(this)](const std::string& error) {
            BMessage trouble(summit::kSavingTrouble);
            trouble.AddString("error", error.c_str());
            app.SendMessage(&trouble);
        });
        // Summit's own connections (#625): the user's switches, before any
        // of them can run.
        summit::SetOwnConnectionChoices(fShared->Read([](const summit::Profile& profile) { return profile.services; }));
#if SUMMIT_MODERN_WEBKIT
        // A new profile's first-run setup (#647) comes first: until it is
        // done, none of them is made.
        {
            const char* mcp = std::getenv("SUMMIT_MCP");
            const summit::firstrun::Start start { fNoFirstRun, !fAutomation.empty(), mcp && !std::strcmp(mcp, "1"), false };
            const auto reason = fShared->Read([&](const summit::Profile& profile) { return summit::firstrun::SkipReason(profile, start); });
            fFirstRunPending = reason.empty();
            summit::HoldOwnConnections(fFirstRunPending);
            if (reason != "done" && !reason.empty()) std::fprintf(stderr, "Summit: first-run setup skipped (%s)\n", reason.c_str());
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        // The debugging server (Preferences › Developer) starts before the
        // engine, so that its log has the engine processes' output.
        ApplyMcpSettings();
        if (!PrepareBundledFonts())
            std::fputs("Summit: could not prepare bundled fonts, using the installed fonts\n", stderr);
        status_t initialization = BWebKitInitialize();
        if (initialization != B_OK) {
            StartupError("Could not initialize WebKit: " + std::string(std::strerror(initialization)));
            return;
        }
        fWebKitInitialized = true;
        fWebKitContext = std::make_shared<BWebKitContext>((fProfile / "WebKit").c_str());
        if (fWebKitContext->InitCheck() != B_OK) {
            StartupError("Could not open the WebKit profile: " + std::string(std::strerror(fWebKitContext->InitCheck())));
            return;
        }
        ReadSavedExtensionProxies();
        // Before sync, the lists and all else that asks for something.
        GiveAppNetworkSettings();
        // Set up encryption before any page can request a passkey.
        summit::vault::InstallEngineSealer();
        if (fAutomation.empty()) {
            auto stores = summit::SyncStores(fShared->Forms(), summit::CurrentProfileID() == summit::BrowserProfiles::kDefaultID);
            stores.wake = [target = BMessenger(this)] {
                BMessage pulse(kSyncPulse);
                target.SendMessage(&pulse, static_cast<BHandler*>(nullptr), 0);
            };
            auto helper = std::filesystem::path(executable.Path()).parent_path() / "summit-rclone";
            if (!std::filesystem::exists(helper, error)) helper = resources / "summit-rclone";
            fShared->StartSync(helper, std::move(stores));
            // Tabs sent here that wait since the last run (#725) open with
            // the first window, without a notification before it is there.
            fAnnouncedSentTabs = fShared->Read([](const summit::Profile& profile) {
                std::set<std::string> ids;
                for (const auto& sent : profile.sentTabs) ids.insert(sent.id);
                return ids;
            });
            // An earlier unlock is kept (Stores::protect): sync goes on
            // without asking for the sync password again, and once the
            // primary password is given when the vault had to wait for it.
            if (fShared->Sync()) {
                fShared->Sync()->Resume();
                summit::vault::OnUnlock([target = BMessenger(this)] {
                    BMessage resume(kResumeSync);
                    target.SendMessage(&resume, static_cast<BHandler*>(nullptr), 0);
                });
            }
            ScheduleSync();
        }
        summit::vault::KeepPasswordFor([shared = fShared] {
            return shared->Read([](const summit::Profile& profile) { return profile.spaceLocks.spaces.empty(); }) ? std::string()
                : std::string("Turn off the locks of your spaces first.");
        });
        // Install the route before any subscription worker can run. No
        // direct fallback, even while Tor is starting or missing (#417).
        fUpdatesThroughTor = TorSettings().updatesThroughTor;
        if (fUpdatesThroughTor) StartTor();
        // Fraudulent and malicious website warnings (#150): the block lists
        // check navigations from the first page on.
        // The CRLSet goes where the network process can read it.
        summit::SafeBrowsingService::Shared().Start(fProfile / "SafeBrowsing", NetworkFilesDirectory());
        // Trackers and ads (#318): the lists compiled at an earlier start
        // apply from the first page; the sites the user excepted are given
        // to each context with its other site settings.
        {
            auto [level, sitesOff, pageSitesOff, webFonts, fontSites] = fShared->Read([](const summit::Profile& profile) {
                return std::make_tuple(profile.contentBlocking, profile.contentBlockingOff, profile.BlockerSitesOff(), profile.webFonts,
                    profile.WebFontSites());
            });
            auto& blocker = summit::ContentBlockerService::Shared();
            blocker.SetPlatform(summit::MakeContentBlockerPlatformHaiku());
            blocker.SetSitesOff(sitesOff);
            blocker.SetPageSitesOff(std::move(pageSitesOff));
            // Web fonts the user blocks (#639), before the first conversion.
            blocker.SetWebFonts(webFonts, fontSites);
            // Not for WebDriver's sessions, as Safari's automation windows
            // have no content blockers: test pages load as they are written
            // (Interop runs), whatever a filter list matches in them.
            if (fAutomation.empty())
                blocker.Start(fProfile / "ContentBlocker",
                    summit::contentblocker::ParseLevel(level).value_or(summit::contentblocker::Level::Standard));
        }
        // What the protections did (#342), counted for normal windows only.
        summit::PrivacyStatsService::Shared().Start(fProfile / "privacy-stats.json");
        // Tracking parameters and redirects (#324, #326), and the proxy,
        // secure DNS, GPC and partitioning of every session (#325, #327,
        // #329, #338), from the first page on.
        summit::LinkPrivacyService::Shared().Start(fProfile / "LinkPrivacy", BMessenger(this));
        GiveLinkPrivacyChoices();
        fWebKitContext->SetNavigationFilter(summit::LinkPrivacyService::Shared().Filter(false));
        StartForgetting();
        BWebKitContext::SetExtensionProxyHandler([messenger = BMessenger(this)](const std::string& regular, const std::string& regularName,
                const std::string& privateValue, const std::string& privateName) {
            BMessage changed(kExtensionProxyChanged);
            changed.AddString("regular", regular.c_str());
            changed.AddString("regular_extension", regularName.c_str());
            changed.AddString("private", privateValue.c_str());
            changed.AddString("private_extension", privateName.c_str());
            messenger.SendMessage(&changed);
        });
        // Privacy settings extensions control (#378): the user's own values,
        // and those in force when an extension changes one.
        BWebKitContext::SetExtensionPrivacyHandler([messenger = BMessenger(this)](const std::string& regular, const std::string& privateValues) {
            BMessage changed(kExtensionPrivacyChanged);
            changed.AddString("regular", regular.c_str());
            changed.AddString("private", privateValues.c_str());
            messenger.SendMessage(&changed);
        });
        GiveExtensionPrivacyDefaults();
        // history.onVisitRemoved for Summit's own Clear History and for
        // browsingData (#386).
        fShared->SetHistoryRemovedHook([context = std::weak_ptr<BWebKitContext>(fWebKitContext)](bool all, const std::vector<std::string>& urls) {
            if (auto live = context.lock())
                live->NotifyHistoryChanged("removed", nlohmann::json({{"allHistory", all}, {"urls", urls}}).dump().c_str());
        });
        // bookmarks.onImportBegan / onImportEnded around Summit's own
        // import, with the import's changes reported between them (#386).
        fShared->SetBookmarkImportHook([shared = fShared.get(), context = std::weak_ptr<BWebKitContext>(fWebKitContext)](bool began) {
            auto live = context.lock();
            if (!live) return;
            if (!began) summit::BrowserWindow::ReportBookmarkChangesFor(*shared, *live);
            live->NotifyBookmarksChanged(began ? "importBegan" : "importEnded", "", "");
        });
        summit::Containers::Shared().SetConfigure([this](BWebKitContext& context, uint32 container) {
            GiveSessionSettings(context, false, container);
        });
        GiveNetworkSettings();
        WatchVpn();
        initialization = ListenForDownloads(fWebKitContext, false);
        if (initialization != B_OK) {
            StartupError("Could not initialize downloads: " + std::string(std::strerror(initialization)));
            return;
        }
        // A failed download keeps its partial file for Retry to continue in;
        // the list of downloads is kept in the profile.
        fWebKitContext->SetKeepFailedDownloads(true);
        // Before any window (an extension's downloads.download at start-up,
        // #385); each window sets the same folder again.
        GiveDownloadDirectory(*fWebKitContext);
        summit::DownloadList::Default().Open(fProfile / "downloads.json");
        // Media that earlier versions' web processes left in /tmp when they
        // were killed (#428); the engine now removes a media file's name as
        // soon as it makes it.
        {
            std::error_code ignored;
            for (auto entry = std::filesystem::directory_iterator("/tmp", ignored);
                !ignored && entry != std::filesystem::directory_iterator(); entry.increment(ignored))
                if (entry->path().filename().string().starts_with("summit-media-")) std::filesystem::remove(entry->path(), ignored);
        }
        fSitePermissions = std::make_unique<summit::SitePermissionService>(fWebKitContext, false, fProfile / "Favicons",
            [this](const std::string& permission, const std::string& origin, std::optional<bool> allowed, int64 until) {
                SaveSitePermission(permission, origin, allowed, until);
            });
        // A "this visit" answer that ends (#344) gives back the saved one.
        fSitePermissions->SetBlockNotifications([this] {
            return fShared->Read([](const summit::Profile& profile) { return profile.blockNotificationRequests; });
        });
        fSitePermissions->SetSavedValue([this](const std::string& permission, const std::string& origin) {
            return fShared->Read([&](const summit::Profile& profile) {
                const auto origins = profile.sitePermissions.find(permission);
                if (origins == profile.sitePermissions.end()) return int32(-1);
                const auto found = origins->second.find(origin);
                return found == origins->second.end() ? int32(-1) : SitePermissionValue(permission, found->second);
            });
        });
        AddHandler(fSitePermissions.get());
        fPageWatcher = std::make_unique<summit::PageWatcher>(fShared,
            [this](uint32 container) { return container ? summit::Containers::Shared().Context(container) : fWebKitContext; },
            [this] { return !fQuitting && (!HasTorWindows() || std::any_of(fWindows.begin(), fWindows.end(), [](const auto& window) { return !window.tor; })); },
            [this] { UpdateClosedSites(); ScheduleForgetting(); });
        AddHandler(fPageWatcher.get());
        fPageWatcher->Schedule();
        if (!fClickedWatch.empty()) {
            BMessage open(summit::kPageWatch);
            open.AddString("name", std::exchange(fClickedWatch, {}).c_str());
            PostMessage(&open);
        }
        fSitePermissions->SetExtensionNames([this](const std::string& origin) { return ExtensionName(origin); });
        fWebKitContext->SetPermissionListener(BMessenger(fSitePermissions.get()));
        // readingList, power, system, fontSettings, browserSettings and
        // contentSettings for extensions (#394, #395); site choices as
        // Preferences › Site Permissions makes them.
        fNamespaces = std::make_unique<summit::ExtensionNamespaces>(fShared, fWebKitContext,
            [this](const std::string& permission, const std::string& origin, int32 state) {
                BMessage change(summit::kSitePermissionChange);
                change.AddString("permission", permission.c_str());
                change.AddString("origin", origin.c_str());
                change.AddInt32("state", state);
                PostMessage(&change);
            });
        fPermissionPrompts = std::make_unique<summit::ExtensionPermissionPrompt>(
            [context = std::weak_ptr<BWebKitContext>(fWebKitContext)](const std::string& identifier, bool allowed) {
                if (auto liveContext = context.lock())
                    liveContext->RespondToExtensionPermissionRequest(identifier.c_str(), allowed);
            });
        AddHandler(fPermissionPrompts.get());
        initialization = fWebKitContext->SetExtensionPermissionListener(BMessenger(fPermissionPrompts.get()));
        if (initialization == B_NOT_SUPPORTED) {
            RemoveHandler(fPermissionPrompts.get());
            fPermissionPrompts.reset();
        } else if (initialization != B_OK) {
            StartupError("Could not initialize extension permissions: " + std::string(std::strerror(initialization)));
            return;
        }
        if (fPermissionPrompts) {
            initialization = fWebKitContext->SetExtensionActionListener(BMessenger(this));
            if (initialization != B_OK) {
                StartupError("Could not initialize extension actions: " + std::string(std::strerror(initialization)));
                return;
            }
            // Extensions change tabs and windows by asking this application.
            initialization = fWebKitContext->SetBrowserCommandListener(BMessenger(this));
            if (initialization != B_OK && initialization != B_NOT_SUPPORTED) {
                StartupError("Could not initialize extension tab commands: " + std::string(std::strerror(initialization)));
                return;
            }
        }
        // WebDriver's browsing contexts are opened as browser commands too.
        if (!fAutomation.empty()) StartAutomation();
#else
        setenv("CURL_COOKIE_JAR_PATH", (fProfile / "cookies.sqlite").c_str(), 1);
        BWebPage::InitializeOnce();
        fWebKitInitialized = true;
        BWebPage::SetCacheModel(B_WEBKIT_CACHE_MODEL_WEB_BROWSER);
        BWebSettings::SetPersistentStoragePath((fProfile / "WebKit").c_str());
#endif
        if (!std::filesystem::exists(home, error)) {
            std::fprintf(stderr, "Summit: missing start page at %s\n", home.c_str());
        }
        fStartURL = summit::FileURL(home.string());
#if SUMMIT_MODERN_WEBKIT
        TrustSavedCertificates(*fWebKitContext);
        GiveSitePermissions(*fWebKitContext);
        GiveFingerprintingScriptSites(*fWebKitContext);
        GiveRequestOtrSites();
        ApplySpellChecking();
        // Firefox's containers: a context for each, before windows restore
        // their tabs in them; last run's temporary ones go first (#634).
        PrepareTemporaryContainers();
        summit::Containers::Shared().SetEarlierNames(fShared->Read([](const summit::Profile& profile) { return profile.earlierContainerNames; }));
        if (fWebKitContext->SetContainerListener(BMessenger(this)) == B_OK)
            SyncContainers();
        // Those with a history of their own (#1318), before anything is
        // visited or cleared.
        std::vector<uint32_t> lasting;
        for (const auto& info : summit::Containers::Shared().List())
            if (!info.temporary) lasting.push_back(info.id);
        fShared->OpenContainerHistories(lasting);
        ResolveContainerRules();
        // The profile's pins (#1030), with the containers' names.
        fShared->LoadPins(&summit::ContainerNameOf);
#endif
        fShared->Read([](const summit::Profile& profile) { profile.ApplySearchSettings(); });
        // !bangs (#624): Kagi's list, read from the executable's resources
        // the first time a bang is typed.
        summit::bangs::SetListLoader([] {
            app_info info;
            if (be_app->GetAppInfo(&info) != B_OK) return std::string();
            BFile executable(&info.ref, B_READ_ONLY);
            BResources resources(&executable);
            size_t size = 0;
            const auto* bytes = static_cast<const char*>(resources.LoadResource('RAWT', "bangs", &size));
            return bytes && size ? std::string(bytes, size) : std::string();
        });
#if SUMMIT_MODERN_WEBKIT
        // Before a window, a page or an extension: all of them wait for it.
        ClearLeftOver();
        if (!fHoldForClearing) FinishStarting();
    }
    void FinishStarting()
    {
        // Safe Mode (#628): extensions are off until the user turns them
        // back on (the notice the start's window shows says so).
        fSafeModeExtensionsOff = fSafeMode && fPermissionPrompts;
        fAwaitingStartupPage = fPermissionPrompts && fURLs.empty() && fPendingWebApps.empty()
            && fAutomation.empty() && !fRestoreAfterUpdate && !fNewWindowRequested && !fSafeMode
            && summit::ExtensionCatalog(fProfile / "Extensions").MayOverrideStartup();
        if (!fAwaitingStartupPage)
#endif
            OpenStartupWindows({});
#if SUMMIT_MODERN_WEBKIT
        if (fPermissionPrompts && std::exchange(fClearingGivenUp, false)) {
            (new BAlert("Clear data", "Some website data you asked Summit to clear is still there.\n\n"
                "Summit tried again at its last three starts and could not finish. To try once more, open "
                "Settings, choose History and data, and clear it there.", "OK", nullptr, nullptr, B_WIDTH_AS_USUAL,
                B_WARNING_ALERT))->Go(nullptr);
        }
        if (fPermissionPrompts) {
            fExtensions = std::make_unique<summit::ExtensionController>(fWebKitContext, fProfile / "Extensions",
                [this] { RefreshExtensions(); });
            AddHandler(fExtensions.get());
            fExtensions->SetBlockingNoticeObserver([this](const std::string& normal, const std::string& inPrivate) {
                for (const auto& record : fWindows) {
                    BMessage notice(summit::kBlockingNotice);
                    // No extension works in a Tor window.
                    notice.AddString("text", record.tor ? "" : (record.privateBrowsing ? inPrivate : normal).c_str());
                    record.messenger.SendMessage(&notice);
                }
            });
            // Not in Safe Mode until the user turns them back on (#628).
            if (!fSafeModeExtensionsOff) fExtensions->Start();
            fInstaller = std::make_unique<summit::ExtensionInstaller>(fWebKitContext, fProfile / "Extensions",
                [this](summit::InstalledExtension entry, std::string baseURL, std::string error, bool installed, std::string newTabURL,
                    std::string sidebarURL, std::string sidebarTitle, const BMessage* loaded) {
                    const auto searchID = "extension:" + entry.identifier;
                    fExtensions->AddLoaded(std::move(entry), std::move(baseURL), std::move(error), installed, std::move(newTabURL),
                        std::move(sidebarURL), std::move(sidebarTitle), loaded);
                    if (installed) {
                        for (const auto& engine : summit::SearchEngines()) {
                            if (engine.id != searchID || !engine.requestsDefault) continue;
                            const auto question = "Use " + engine.name + " as your default search engine?";
                            auto* prompt = new BAlert("Search engine", question.c_str(), "Keep current", "Use search engine");
                            auto* answer = new BMessage('srDf');
                            answer->AddString("search_engine", engine.id.c_str());
                            answer->AddString("template", engine.urlTemplate.c_str());
                            prompt->SetShortcut(0, B_ESCAPE);
                            prompt->Go(new BInvoker(answer, this));
                            break;
                        }
                    }
                    // The installer receives fresh installs only. Startup restores the saved sidebar.
                    if (installed && loaded && loaded->GetBool("sidebar_open_at_install", false)) {
                        BMessage open(summit::kOpenSidebarOnApp);
                        open.AddMessenger("window", FrontNormalWindow());
                        open.AddString("identifier", loaded->GetString("extension_identifier", ""));
                        open.AddString("url", loaded->GetString("sidebar_url", ""));
                        open.AddString("title", loaded->GetString("sidebar_title", ""));
                        PostMessage(&open);
                    }
                }, [this] { RefreshExtensions(); });
            fInstaller->SetDeveloperMode([this] {
                return fShared->Read([](const summit::Profile& profile) { return profile.extensionDeveloperMode; });
            });
            AddHandler(fInstaller.get());
            fInstaller->Start();
            // New versions from the extensions' stores (Extensions › Check for Updates).
            fExtensionUpdates = std::make_unique<summit::ExtensionUpdater>(fWebKitContext, fProfile / "Extensions", *fExtensions,
                [this] { RefreshExtensions(); });
            AddHandler(fExtensionUpdates.get());
            if (!fSafeModeExtensionsOff) fExtensionUpdates->Start();
            // chrome.management's events and runtime.onUpdateAvailable (#388, #390).
            fExtensions->SetLifecycleObserver([this](const char* event, const summit::ExtensionController::Entry& entry) {
                ExtensionLifecycle(event, entry);
            });
            fExtensionUpdates->SetUpdateAvailableObserver([this](const std::string& identifier, const std::string& version) {
                if (fWebKitContext)
                    fWebKitContext->NotifyExtensionsChanged("update_available", identifier.c_str(),
                        nlohmann::json { { "version", version } }.dump().c_str());
            });
        }
        // File › Check for Updates… and the daily check (Preferences › General).
        fUpdates = std::make_unique<summit::UpdateChecker>(
            [shared = fShared, daily = summit::CurrentProfileID() == summit::BrowserProfiles::kDefaultID] {
                // Browser profiles (#157): one Summit of several looks daily.
                return shared->Read([daily](const summit::Profile& profile) {
                    return summit::UpdateChecker::Settings { daily && profile.checkForUpdates, profile.lastUpdateCheck };
                });
            },
            [shared = fShared](int64_t when) {
                shared->Change([when](summit::Profile& profile) -> uint32 {
                    profile.lastUpdateCheck = when;
                    return summit::SharedProfile::kUpdateCheckChanged;
                });
            },
            [this] {
                BRect frame;
                if (!fWindows.empty() && fWindows.front().messenger.LockTarget()) {
                    frame = fWindows.front().window->Frame();
                    fWindows.front().window->Unlock();
                }
                return frame;
            });
        AddHandler(fUpdates.get());
        fUpdates->Start();
#endif
    }
    void MessageReceived(BMessage* message) override
    {
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::VpnService::kVpnChanged) {
            VpnChanged(*message);
            return;
        }
        if (message->what == summit::kKeyStoreAsks) {
            for (const auto& window : fWindows) window.messenger.SendMessage(message);
            return;
        }
        if (message->what == kNetworkLockContinue) {
            fNetworkLockWaived = true;
            SetNetworkPaused({});
            return;
        }
        if (message->what == kNetworkLockWait) return;
        if (message->what == kLeftOverDue) {
            if (fHoldForClearing) std::fprintf(stderr, "Summit: the engine does not answer, starting without the clearing\n");
            StopHolding();
            return;
        }
        if (message->what == summit::kProxyScriptChoice) {
            ProxyScriptChosen(*message);
            return;
        }
        if (message->what == summit::kSafeModeRestore || message->what == summit::kSafeModeExtensions) {
            SafeModeMessage(message->what);
            return;
        }
        if (summit::HandleTranslationContextMessage(message)) return;
        if (ProfilesMessage(message)) return;
        if (message->what == summit::kCrashReportReady || message->what == summit::kCrashReportAnswered) {
            // Every window: any of its tabs may have shown the crashed process.
            for (int32 i = 0; BWindow* window = WindowAt(i); ++i)
                if (dynamic_cast<summit::BrowserWindow*>(window)) BMessenger(window).SendMessage(message);
            return;
        }
        // The Deskbar capture indicator (#439).
        if (message->what == summit::kCaptureTabsChanged) {
            fCaptureIndicator.WindowChanged(*message);
            return;
        }
        if (message->what == summit::kCaptureIndicatorRegister) {
            fCaptureIndicator.Registered(*message);
            return;
        }
        if (message->what == kReleaseDownloadContexts) {
            ReleaseRetiredPrivateContexts();
            return;
        }
        if (message->what == kRetryDownload) {
            const uint64 identifier = message->GetUInt64("identifier", 0);
            const auto entry = summit::DownloadList::Default().Find(identifier);
            // Unless it was resumed, paused, cancelled or removed meanwhile.
            if (entry && entry->state == summit::DownloadStatus::State::Failed && entry->reconnecting) {
                fprintf(stderr, "Summit: continuing download %llu (%s) from %llu bytes, try %u\n", (unsigned long long)identifier,
                    entry->filename.c_str(), (unsigned long long)entry->received, fDownloadRetries[identifier].attempts);
                ResumeDownload(identifier, FrontWindow(entry->privateBrowsing, entry->tor));
            }
            return;
        }
#endif
        // Summit started again without arguments (its icon) while quitting.
        if (message->what == B_SILENT_RELAUNCH && fQuitting) {
            fRelaunch = true;
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (message->what == kExtensionNotificationChoice) {
            // The last button is the notification itself.
            const int32 which = message->GetInt32("which", -1);
            const int32 buttons = message->GetInt32("buttons", 0);
            if (fWebKitContext && which >= 0 && which <= buttons)
                fWebKitContext->ExtensionNotificationClicked(message->GetString("extension", ""), message->GetString("notification", ""),
                    which < buttons ? which : -1);
            return;
        }
        if (message->what == summit::kSavingTrouble) {
            TellSavingTrouble(message->GetString("error", ""));
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (ContainersMessage(message)) return;
        if (message->what == B_WEBKIT_CONTAINERS_CHANGED) {
            // An extension made, changed or removed a container: a context
            // for a new one, and the windows redraw their tabs (and close
            // those of a removed one).
            if (fWebKitContext && !fQuitting) SyncContainers();
            // A removed container's rules, and the choice of it for new tabs, go (#634, #635).
            if (!strcmp(message->GetString("event", ""), "removed")) ForgetContainer(message->GetUInt32("container", 0));
            // Nothing of an older one that had its number.
            else if (!strcmp(message->GetString("event", ""), "created")) ForgetContainerRecords(message->GetUInt32("container", 0));
            ResolveContainerRules();
            SendPreferencesState();
            BMessage changed(summit::kContainersChanged);
            changed.AddString("event", message->GetString("event", ""));
            changed.AddUInt32("container", message->GetUInt32("container", 0));
            for (const auto& window : fWindows) window.messenger.SendMessage(&changed);
            return;
        }
#endif
        if (message->what == B_WEBKIT_EXTENSION_ACTIONS_CHANGED) {
            for (const auto& window : fWindows) window.messenger.SendMessage(message);
            // Loads, unloads and changed keys: the commands' shortcuts again.
            RefreshExtensionCommands();
            return;
        }
        if (message->what == B_WEBKIT_EXTENSION_COMMANDS) {
            ExtensionCommandsReceived(*message);
            return;
        }
        if (message->what == summit::kShowExtensionShortcuts || message->what == summit::kExtensionSetShortcut
            || message->what == summit::kExtensionShortcutsClosed || message->what == summit::kExtensionCheckUpdates
            || message->what == summit::kExtensionSetAutoUpdate || message->what == summit::kExtensionApproveUpdate) {
            ExtensionSettingsMessage(*message);
            return;
        }
        if (message->what == B_WEBKIT_BROWSER_COMMAND || message->what == B_WEBKIT_BROWSER_COMMAND_CANCELLED) {
            BrowserCommand(message);
            return;
        }
        if (message->what == summit::kShowExtensions) {
            // A store page's Manage Extension names the extension to show.
            ShowExtensions(message->GetString("extension_identifier", ""));
            return;
        }
        if (message->what == summit::kDownloadCancel || message->what == summit::kDownloadPause) {
            // From a downloads panel; the download is in one of the contexts.
            const auto entry = summit::DownloadList::Default().Find(message->GetUInt64("identifier", 0));
            if (!entry) return;
            if (!entry->engine) {
                // Paused: nothing downloads; cancelling removes its partial file.
                if (message->what == summit::kDownloadCancel) {
                    summit::DownloadList::Default().Discard(entry->identifier);
                    HoldDownloadContainers();
                }
                return;
            }
            auto stop = [&](BWebKitContext& context) {
                if (message->what == summit::kDownloadCancel) context.CancelDownload(entry->engine);
                else context.PauseDownload(entry->engine);
            };
            // The profile's context stops its containers' too.
            if (const auto session = entry->privateBrowsing ? entry->session.lock() : fWebKitContext) stop(*session);
            return;
        }
        if (message->what == summit::kDownloadResume) {
            BMessenger window;
            message->FindMessenger("window", &window);
            ResumeDownload(message->GetUInt64("identifier", 0), window);
            return;
        }
        if (message->what == summit::kBrowseExtensionStore || message->what == summit::kExtensionStoreInstall) {
            BMessenger sender;
            if (fQuitting || fWindows.empty() || !fInstaller || !fExtensions
                || message->FindMessenger("window", &sender) != B_OK) return;
            const bool fromManager = sender == fExtensionWindow;
            const bool fromBrowser = std::any_of(fWindows.begin(), fWindows.end(), [&](const auto& window) {
                return window.messenger == sender;
            });
            if (!fromManager && !fromBrowser) return;
            const std::string url = message->GetString("url", "");
            if (message->what == summit::kBrowseExtensionStore) {
                if (url == summit::kChromeExtensionStore || url == summit::kFirefoxExtensionStore) OpenInNormalWindow(url);
                return;
            }
            ShowExtensions();
            if (fExtensions->IsReady() && !fInstaller->IsBusy()) fInstaller->ImportStoreURL(url);
            else (new BAlert("Extensions", "Please finish the current extension operation before starting another installation.",
                "OK"))->Go(nullptr);
            return;
        }
        // An extension package dropped on a window (#734): the question of
        // the Extensions window, as for one chosen there.
        if (message->what == summit::kDropExtension) {
            entry_ref ref;
            if (fQuitting || !fInstaller || !fExtensions || message->FindRef("refs", &ref) != B_OK) return;
            const BPath path(&ref);
            if (path.InitCheck() != B_OK) return;
            ShowExtensions();
            if (fExtensions->IsReady() && !fInstaller->IsBusy()) fInstaller->Import(path.Path());
            else (new BAlert("Extensions", "Please finish the current extension operation before starting another installation.",
                "OK"))->Go(nullptr);
            return;
        }
        if (message->what == summit::kOpenExtensionOptions) {
            const std::string extension = message->GetString("extension_identifier", "");
            if (fExtensions) {
                for (const auto& entry : fExtensions->Entries()) {
                    if (entry.installation.identifier == extension && entry.loaded && !entry.optionsInTab) {
                        ShowEmbeddedOptions(extension);
                        return;
                    }
                }
            }
            if (auto window = FrontNormalWindow(); window.IsValid()) window.SendMessage(message);
            return;
        }
        if (message->what == summit::kExtensionSiteAccess) {
            const char* identifier = nullptr;
            const char* changes = nullptr;
            static uint64 siteAccessRequest = 0;
            if (fWebKitContext && message->FindString("extension_identifier", &identifier) == B_OK
                && message->FindString("changes", &changes) == B_OK)
                fWebKitContext->SetExtensionHostAccess(identifier, changes, BMessenger(this), ++siteAccessRequest);
            return;
        }
        if (message->what == B_WEBKIT_EXTENSION_HOST_ACCESS) {
            if (fExtensionWindow.IsValid()) {
                BMessage state(summit::kExtensionSiteAccessState);
                state.AddString("extension_identifier", message->GetString("extension_identifier", ""));
                state.AddString("json", message->GetString("json", ""));
                state.AddInt32("error", message->GetInt32("error", B_ERROR));
                fExtensionWindow.SendMessage(&state, static_cast<BHandler*>(nullptr), 0);
            }
            return;
        }
        if (message->what == summit::kExtensionSetPinned) {
            // From a toolbar button's menu or the Extensions window.
            const char* identifier = nullptr;
            bool pinned = true;
            if (!fShared || message->FindString("extension_identifier", &identifier) != B_OK || !*identifier
                || message->FindBool("pinned", &pinned) != B_OK) return;
            const std::string id = identifier;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                const bool changed = profile.SetExtensionActionPinned(id, pinned);
                return changed ? summit::SharedProfile::kExtensionsPinnedChanged : 0;
            });
            RefreshExtensions();
            return;
        }
        if (message->what == summit::kExtensionSetPrivate) {
            BMessenger sender;
            const char* identifier = nullptr;
            bool allowed = false;
            // Only the Extensions window, or a test driver where one is allowed.
            static const bool synthesis = [] {
                const char* value = std::getenv("SUMMIT_ENABLE_INPUT_SYNTHESIS");
                return value && !std::strcmp(value, "1");
            }();
            const bool fromManager = message->FindMessenger("window", &sender) == B_OK && sender == fExtensionWindow;
            if (!fExtensions || !(fromManager || synthesis)
                || message->FindString("extension_identifier", &identifier) != B_OK
                || message->FindBool("allowed", &allowed) != B_OK) return;
            fExtensions->SetAllowPrivateBrowsing(identifier, allowed);
            RefreshExtensions();
            return;
        }
        if (message->what == summit::kExtensionSelected || message->what == summit::kExtensionApprove
            || message->what == summit::kExtensionCancel || message->what == summit::kExtensionEnable
            || message->what == summit::kExtensionRemove || message->what == summit::kExtensionManagerClosed) {
            BMessenger sender;
            if (!fInstaller || !fExtensions || message->FindMessenger("window", &sender) != B_OK || sender != fExtensionWindow) return;
            uint64 generation = 0;
            message->FindUInt64("generation", &generation);
            if (message->what == summit::kExtensionManagerClosed) {
                fExtensionWindow = {};
                // The window may close before the first import snapshot has
                // reached it. Closing the owning manager cancels its current
                // import even when that window still has an older generation.
                fInstaller->Cancel(fInstaller->Generation());
                return;
            }
            if (fWindows.empty()) return;
            if (message->what == summit::kExtensionSelected && fExtensions->IsReady() && !fInstaller->IsBusy()) {
                entry_ref ref;
                if (message->FindRef("refs", &ref) == B_OK) {
                    BPath path(&ref);
                    if (path.InitCheck() == B_OK) fInstaller->Import(path.Path());
                }
            } else if (message->what == summit::kExtensionApprove) {
                bool files = false;
                if (message->FindBool("allow_files", &files) == B_OK) fInstaller->Approve(generation, files, false);
            } else if (message->what == summit::kExtensionCancel) fInstaller->Cancel(generation);
            else if (!fInstaller->IsBusy()) {
                const char* identifier = nullptr;
                if (message->FindString("extension_identifier", &identifier) == B_OK) {
                    if (message->what == summit::kExtensionRemove) {
                        // Clear the old pin flag. Summit remembers the action's placement across reinstalls.
                        if (fExtensions->Remove(identifier) && fShared) {
                            const std::string id = identifier;
                            fShared->Change([&](summit::Profile& profile) -> uint32 {
                                return profile.unpinnedExtensions.erase(id) ? uint32(summit::SharedProfile::kExtensionsPinnedChanged) : 0;
                            });
                        }
                    }
                    else {
                        bool enabled = false;
                        if (message->FindBool("enabled", &enabled) == B_OK) {
                            // Turned on again by the user after Summit turned it off (#447): stays on.
                            if (enabled)
                                fExtensions->ModifyInstallation(identifier, [](summit::InstalledExtension& record) {
                                    if (!record.blockReason.empty()) record.blockOverridden = true;
                                });
                            fExtensions->SetEnabled(identifier, enabled);
                        }
                    }
                }
            }
            RefreshExtensions();
            return;
        }
        if (message->what == B_WEBKIT_DOWNLOAD_STARTED || message->what == B_WEBKIT_DOWNLOAD_PROGRESS
            || message->what == B_WEBKIT_DOWNLOAD_FINISHED) {
            // Only a context's listener can identify the source and lifetime
            // of a download. Untagged application messages have neither.
            return;
        }
        if (message->what == summit::kRegionalListsAnswer) {
            // The regional list offer's Turn On or No Thanks (#320).
            summit::ContentBlockerService::Shared().AnswerRegionalOffer(message->GetBool("accept", false));
            return;
        }
        if (message->what == 'cbnr') {
            // CheckBlockerNotice's answer: 0 turns Summit's blocker off.
            if (message->GetInt32("which", 1) == 0) {
                fShared->Change([](summit::Profile& profile) -> uint32 {
                    if (profile.contentBlocking == "off") return 0;
                    profile.contentBlocking = "off";
                    return summit::SharedProfile::kSettingsChanged;
                });
                summit::ContentBlockerService::Shared().SetLevel(summit::contentblocker::Level::Off);
                GiveBlockerLevel(summit::contentblocker::Level::Off);
                GiveExtensionPrivacyDefaults();
            }
            return;
        }
        if (message->what == summit::kExtensionOpenDownloadReply) {
            entry_ref ref;
            if (message->GetInt32("which", 0) == 1 && get_ref_for_path(message->GetString("path", ""), &ref) == B_OK)
                be_roster->Launch(&ref);
            return;
        }
        if (message->what == summit::kCloseWindowAnswer) {
            fWindowQuestion = BMessenger();
            StopAskingBefore(summit::Closing::Window, *message);
            BMessenger window;
            if (message->GetInt32("which", 0) != 1 || message->FindMessenger("window", &window) != B_OK) return;
            BMessage request(summit::kCloseWindowRequest);
            request.AddMessenger("window", window);
            PostMessage(&request);
            return;
        }
        if (message->what == summit::kDownloadQuitReply) {
            fDownloadPromptPending = false;
            StopAskingBefore(summit::Closing::Quit, *message);
            if (message->GetInt32("which", 0) == 1) {
                fDownloadQuitApproved = true;
                BMessage quit(B_QUIT_REQUESTED);
                quit.AddBool("summit:last_window", fQuitScope == QuitScope::LastWindow);
                quit.AddBool("summit:profiles", fQuitScope == QuitScope::OtherProfile);
                PostMessage(&quit);
            } else if (std::exchange(fUpdateRestart, false) && fUpdates) fUpdates->RestartCancelled();
            return;
        }
        if (message->what == summit::kWindowReadyToClose) {
            BMessenger sender;
            if (message->FindMessenger("window", &sender) != B_OK) return;
            auto record = std::find_if(fWindows.begin(), fWindows.end(), [&](const WindowRecord& window) { return window.messenger == sender; });
            if (record == fWindows.end()) return;
            const uint64 key = record->key;
#if SUMMIT_MODERN_WEBKIT
            fSharedStrip.Leave(key);
#endif
            const bool privateWindow = record->privateBrowsing && !record->tor;
            const bool torWindow = record->tor;
            fWindows.erase(record);
            UpdateScheduledConnections();
#if SUMMIT_MODERN_WEBKIT
            fCaptureIndicator.WindowClosed(sender);
#endif
            if (sender.LockTarget()) {
                BLooper* looper = nullptr;
                auto* window = dynamic_cast<summit::BrowserWindow*>(sender.Target(&looper));
                if (window) window->Quit();
                else if (looper) looper->Unlock();
            }
            // The last private window takes the private session with it.
            if (privateWindow && std::none_of(fWindows.begin(), fWindows.end(),
                    [](const WindowRecord& window) { return window.privateBrowsing && !window.tor; }))
                EndPrivateSession();
#if SUMMIT_MODERN_WEBKIT
            // The last Tor window ends the browsing session (#330).
            if (torWindow && std::none_of(fWindows.begin(), fWindows.end(), [](const WindowRecord& window) { return window.tor; }))
                EndTorSession();
#endif
            ScheduleFreeMemoryRelease();
            if (fQuitting) {
                SUMMIT_QUIT_TRACE("window closed, %zu left", fWindows.size());
                // Quitting keeps every window's tabs for the next start.
                fClosedWhileQuitting.push_back(key);
                if (fWindows.empty() && fQuitScope == QuitScope::Background && !fShutdownRequest) EnterBackground();
                else if (fWindows.empty()) PostMessage(B_QUIT_REQUESTED);
                else CloseNextWindow();
            } else if (!fWindows.empty()) {
                // A window closed on its own: its tabs are not reopened.
                fShared->RemoveWindowSession(key);
                fShared->SaveSoon();
            } else PostMessage(B_QUIT_REQUESTED);
            return;
        }
        if (message->what == summit::kWindowCloseCancelled) {
            if (!fQuitting) return;
            SUMMIT_QUIT_TRACE("a window stayed open; not quitting");
            if (fShutdownRequest) {
                // The page's choice cancels the shutdown, as for any
                // application that does not quit.
                BMessage reply(B_REPLY);
                reply.AddBool("result", false);
                reply.AddInt32("thread", Thread());
                fShutdownRequest->SendReply(&reply);
                fShutdownRequest.reset();
            }
            // A page kept its window open: Summit keeps running, without the
            // windows that already closed.
            fQuitting = false;
            fDownloadQuitApproved = false;
            for (auto key : fClosedWhileQuitting) fShared->RemoveWindowSession(key);
            fClosedWhileQuitting.clear();
            fShared->SaveSoon();
            // What was started meanwhile opens here after all; an update
            // starts the next time.
            fRelaunch = false;
            if (std::exchange(fUpdateRestart, false) && fUpdates) fUpdates->RestartCancelled();
            for (const auto& argument : std::exchange(fRelaunchArguments, { })) OpenInNormalWindow(argument);
            return;
        }
        if (message->what == summit::kCloseWindowRequest) {
            BMessenger sender;
            if (fQuitting || message->FindMessenger("window", &sender) != B_OK) return;
            bool retained = false;
            for (auto& current : fWindows) {
                if (current.messenger != sender || !fSharedStrip.Contains(current.key)) continue;
                retained = std::any_of(fWindows.begin(), fWindows.end(), [&](const auto& peer) {
                    return peer.key != current.key && fSharedStrip.Contains(peer.key);
                });
                if (retained && !ShareTabs(*message, current.key)) return;
            }
            if (!retained && AskBeforeWindowCloses(sender, message->GetInt32("tabs", 0))) return;
            // Closing the last window quits, which keeps its tabs for next
            // time; not other profiles' Summits (#157).
            if (fWindows.size() <= 1) {
                BMessage quit(B_QUIT_REQUESTED);
                quit.AddBool("summit:last_window", true);
                // Push messages (#148): Summit keeps running without windows.
                if (KeepRunningForNotifications()) quit.AddBool("summit:background", true);
                PostMessage(&quit);
                return;
            }
            BMessage request(summit::kRequestWindowClose);
            request.AddBool("quitting", false);
            sender.SendMessage(&request);
            return;
        }
#endif
        if (message->what == summit::kWindowActivated) {
            BMessenger sender;
            if (message->FindMessenger("window", &sender) != B_OK) return;
            auto record = std::find_if(fWindows.begin(), fWindows.end(), [&](const WindowRecord& window) { return window.messenger == sender; });
            if (record != fWindows.end()) std::rotate(fWindows.begin(), record, record + 1);
            return;
        }
        // Deskbar's "New window" (Summit.rdef's B_SUPPORTS_NEW_WINDOW flag).
        if (message->what == summit::kSystemNewWindow) {
            // As a start during the quit: Summit comes back once it is gone.
            if (fQuitting) {
                fRelaunch = true;
                return;
            }
#if SUMMIT_MODERN_WEBKIT
            // Running on without windows (#148): as a start with --new-window.
            if (fBackground) {
                fNewWindowRequested = true;
                LeaveBackground();
                return;
            }
#endif
            summit::BrowserWindowOptions options;
            if (!fWindows.empty()) options.frame = CascadedFrame();
            OpenWindow(options);
            return;
        }
        if (message->what == summit::kNewWindow) {
            summit::BrowserWindowOptions options;
            const char* url = nullptr;
            for (int32 i = 0; message->FindString("url", i, &url) == B_OK; ++i) options.urls.push_back(url);
            message->FindRect("frame", &options.frame);
            options.privateBrowsing = message->GetBool("private", false);
#if SUMMIT_MODERN_WEBKIT
            options.tor = message->GetBool("tor", false);
            if (options.tor) options.privateBrowsing = true;
            options.newPage = message->GetUInt64("new_page", 0);
            options.newPageURL = message->GetString("new_page_url", "about:blank");
            options.container = message->GetUInt32("container", 0);
            options.popup = options.newPage && message->GetBool("popup", false);
            if (const char* space = nullptr; message->FindString("owner_space", &space) == B_OK) options.ownerSpace = space;
            options.smallWindow = message->GetBool("small", false);
            if (options.smallWindow && !options.frame.IsValid()) options.frame = summit::SmallWindowFrame();
            if (fQuitting) {
                if (options.newPage) BWebKitView::DeclineNewPage(options.newPage);
                return;
            }
#endif
            if (!options.frame.IsValid() && !fWindows.empty()) options.frame = CascadedFrame();
            OpenWindow(options);
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kReopenClosedWindow) {
            if (fQuitting) return;
            summit::BrowserWindowOptions options;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                auto& closed = profile.closedSessions;
                auto last = std::find_if(closed.rbegin(), closed.rend(), [&](const auto& session) { return session.window && summit::spacelock::MayShow(profile, session); });
                if (last == closed.rend()) return 0;
                // Not outside a container that is gone.
                std::erase_if(last->tabs, [](const auto& page) { return summit::ContainerOf(page) && !summit::Containers::Shared().Context(summit::ContainerOf(page)); });
                options.session = summit::ReopenedWindow(std::move(last->tabs));
                closed.erase(std::next(last).base());
                return summit::SharedProfile::kClosedSessionsChanged;
            });
            if (options.session.tabs.empty()) return;
            // A pin that was removed since does not come back.
            fShared->AdoptPins(options.session, &summit::ContainerNameOf, false);
            options.frame = CascadedFrame();
            OpenWindow(options);
            if (fWebKitContext) fWebKitContext->NotifySessionsChanged();
            return;
        }
        // Another browser's open tabs (#726): a window as a saved one, its
        // tabs load when they are first shown.
        if (message->what == summit::kOpenImportedWindow) {
            if (fQuitting) return;
            summit::BrowserWindowOptions options;
            const char* url = nullptr;
            for (int32 i = 0; message->FindString("url", i, &url) == B_OK; ++i) {
                options.session.tabs.push_back({url, message->GetString("title", i, "")});
                // Pinned tabs come first, as everywhere.
                if (message->GetBool("pinned", i, false) && options.session.pinned == size_t(i)) {
                    ++options.session.pinned;
                    options.session.pinTargets.push_back(url);
                }
            }
            if (options.session.tabs.empty()) return;
            options.session.selected = std::min<size_t>(std::max<int32>(0, message->GetInt32("selected", 0)), options.session.tabs.size() - 1);
            fShared->AdoptPins(options.session, &summit::ContainerNameOf, true);
            if (!fWindows.empty()) options.frame = CascadedFrame();
            OpenWindow(options);
            // What the import says is not left behind the new window.
            BMessenger report;
            if (message->FindMessenger("report", &report) == B_OK) report.SendMessage(summit::kOpenImportedWindow);
            return;
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kImportPlace) {
            const bool open = message->GetBool("open", false) && !fQuitting && !FrontNormalWindow().IsValid();
            if (open) {
                summit::BrowserWindowOptions options;
                options.frame = CascadedFrame();
                OpenWindow(options);
            }
            BMessage reply(B_REPLY);
            reply.AddMessenger("window", FrontNormalWindow());
            reply.AddBool("opened", open);
            message->SendReply(&reply);
            return;
        }
        // Arc's open tabs (#1039), or taking them back out of every window.
        if (message->what == summit::kImportedTabs) {
            if (fQuitting) return;
            if (!message->HasString("url")) {
                BMessage asked(summit::kImportedTabsDone);
                BMessenger waiting;
                asked.AddInt64("import", message->GetInt64("import", 0));
                asked.AddInt32("windows", int32(std::count_if(fWindows.begin(), fWindows.end(), [](const auto& window) { return !window.privateBrowsing; })));
                if (message->FindMessenger("done", &waiting) == B_OK) waiting.SendMessage(&asked);
                for (const auto& window : fWindows) if (!window.privateBrowsing) window.messenger.SendMessage(message);
                return;
            }
            if (!FrontNormalWindow().IsValid()) {
                summit::BrowserWindowOptions options;
                options.frame = CascadedFrame();
                OpenWindow(options);
            }
            FrontNormalWindow().SendMessage(message);
            return;
        }
#endif
        if (message->what == summit::kShowPreferences) {
            // An alert's other buttons ("which" above 0) only close it (OwnConnectionsUI.h).
            if (message->GetInt32("which", 0) == 0) ShowPreferences(message->GetString("tab", nullptr), message->GetString("setting", nullptr));
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kCheckForUpdates) {
            if (fUpdates && !fQuitting) fUpdates->Check(true);
            return;
        }
        if (message->what == summit::kUpdateRestart) {
            // As Quit does (pages may still ask about unsaved work), then
            // the new build starts with this profile's windows and tabs.
            if (fQuitting) return;
            fUpdateRestart = true;
            PostMessage(B_QUIT_REQUESTED);
            return;
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        if (message->what == kManagementUninstallAnswer) {
            ManagementUninstallAnswered(*message);
            return;
        }
#endif
        if (message->what == summit::kOpenPageInTab) {
            if (const char* url = message->GetString("url", nullptr); url && *url && !fQuitting) OpenInNormalWindow(url);
            return;
        }
        if (message->what == summit::kMakeDefaultBrowser || message->what == summit::kDefaultBrowserState) {
            // From Preferences (or summitctl); kDefaultBrowserState only asks.
            std::string error;
            if (message->what == summit::kMakeDefaultBrowser) summit::MakeDefaultBrowser(error);
            BMessage state = DefaultBrowserState();
            if (!error.empty()) state.AddString("error", error.c_str());
            if (fPreferences.IsValid()) fPreferences.SendMessage(&state);
            if (message->IsSourceWaiting()) message->SendReply(&state);
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        // Reconnect after a change of bridges (#330-#332, #417).
        if (message->what == summit::kPreferencesChanged && message->HasString("tor_settings")) {
            auto json = nlohmann::json::parse(message->GetString("tor_settings", "{}"), nullptr, false);
            if (!json.is_object()) return;
            const auto before = TorSettings();
            const auto settings = summit::tor::FromJSON(json);
            SaveTorSettings(settings);
            const bool connection = before.bridges != settings.bridges || before.customBridges != settings.customBridges;
            fUpdatesThroughTor = settings.updatesThroughTor;
            if (!fUpdatesThroughTor) summit::SetAppUpdateTor(false);
            if (HasTorWindows() || fUpdatesThroughTor) {
                if (connection || !fTor || (fUpdatesThroughTor && !before.updatesThroughTor && !HasTorWindows()))
                    StartTor();
                else GiveUpdateNetworkSettings();
            } else StopUnusedTor();
            ForwardTorState();
            return;
        }
#endif
        if (message->what == 'srDf') {
            if (message->GetInt32("which", 0) == 1) {
                for (const auto& engine : summit::SearchEngines()) {
                    if (engine.id == message->GetString("search_engine", "") && engine.urlTemplate == message->GetString("template", "")) {
                        BMessage change(summit::kPreferencesChanged);
                        change.AddString("search_engine", engine.id.c_str());
                        PostMessage(&change);
                        break;
                    }
                }
            }
            return;
        }
        if (message->what == summit::kCheckProxyTimeZone) {
            BMessenger target;
            if (message->FindMessenger("target", &target) != B_OK || !target.IsTargetLocal()) return;
            const auto container = message->GetUInt32("container", 0);
            summit::network::ProxySettings proxy;
            if (fShared && fNetworkPaused.empty() && !fExtensionProxy) {
                proxy = fShared->Read([&](const summit::Profile& profile) {
                    auto it = profile.containerProxies.find(container);
                    return it == profile.containerProxies.end() ? profile.network.proxy : it->second;
                });
            }
            BMessage reply(summit::kCheckProxyTimeZone);
            reply.AddUInt32("generation", message->GetUInt32("generation", 0));
            std::thread([target, proxy, reply]() mutable {
                reply.AddString("zone", summit::network::CheckProxyTimeZone(proxy).c_str());
                target.SendMessage(&reply);
            }).detach();
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kFirstRunDone) {
            FirstRunDone(*message);
            return;
        }
#endif
        if ((message->what == summit::kPreferencesChanged && (message->HasBool("own_connections_enabled")
                || message->HasString("own_connection") || message->HasBool("own_connections_answer")))
            || message->what == summit::kOwnConnectionsAnswer) {
            // Summit's own connections (#625): Preferences › Privacy, and the
            // notice's Allow or Keep Off.
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                const auto before = profile.services;
                if (bool enabled = true; message->FindBool("own_connections_enabled", &enabled) == B_OK)
                    profile.services.enabled = enabled;
                if (const char* id = nullptr; message->FindString("own_connection", &id) == B_OK && id)
                    summit::SetOwnConnectionOn(profile.services, id, message->GetBool("own_connection_on", true));
                if (bool allow = false; message->FindBool("own_connections_answer", &allow) == B_OK
                    || message->FindBool("allow", &allow) == B_OK)
                    summit::AnswerPendingOwnConnections(profile.services, allow);
                // In force before the windows hear of it: live folders ask at once.
                summit::SetOwnConnectionChoices(profile.services);
                return profile.services == before ? 0 : summit::SharedProfile::kSettingsChanged;
            });
            // The notice goes once answered in Preferences.
            if (message->HasBool("own_connections_answer"))
                for (const auto& window : fWindows) {
                    BMessage dismiss(summit::kDismissWindowNotice);
                    dismiss.AddString("if_text", fOwnConnectionsNotice.c_str());
                    window.messenger.SendMessage(&dismiss);
                }
            SendPreferencesState();
            return;
        }
        if (message->what == summit::kPreferencesChanged) {
            const char* home = nullptr;
            const char* style = nullptr;
            const char* engine = nullptr;
            bool bar = false, restore = true;
            const bool hasHome = message->FindString("home_url", &home) == B_OK && home;
            const bool hasBar = message->FindBool("show_bookmarks_bar", &bar) == B_OK;
            bool vertical = false;
            const bool hasVertical = message->FindBool("vertical_tabs", &vertical) == B_OK;
            bool vpnButton = true;
            const bool hasVpnButton = message->FindBool("show_vpn_button", &vpnButton) == B_OK;
            bool websiteColors = false;
            const bool hasWebsiteColors = message->FindBool("website_colors", &websiteColors) == B_OK;
            const bool hasRestore = message->FindBool("restore_session", &restore) == B_OK;
            const bool hasStyle = message->FindString("interface_style", &style) == B_OK && style;
            const bool hasEngine = message->FindString("search_engine", &engine) == B_OK && engine;
            const char* userAgent = nullptr;
            const bool hasUserAgent = message->FindString("user_agent", &userAgent) == B_OK && userAgent;
            bool mcpEnabled = false, mcpLocal = false;
            int32 mcpPort = 0;
            const bool hasMcpEnabled = message->FindBool("mcp_enabled", &mcpEnabled) == B_OK;
            const bool hasMcpLocal = message->FindBool("mcp_local_only", &mcpLocal) == B_OK;
            bool mcpPrivate = false, automationAllowed = false;
            const bool hasMcpPrivate = message->FindBool("mcp_private_windows", &mcpPrivate) == B_OK;
            bool mcpAsk = false;
            const bool hasMcpAsk = message->FindBool("mcp_ask_clients", &mcpAsk) == B_OK;
            const bool forgetMcpClients = message->GetBool("mcp_forget_clients", false);
            const bool hasAutomationAllowed = message->FindBool("automation_allowed", &automationAllowed) == B_OK;
            bool extensionDeveloperMode = false;
            const bool hasExtensionDeveloperMode = message->FindBool("extension_developer_mode", &extensionDeveloperMode) == B_OK;
            const bool hasMcpPort = message->FindInt32("mcp_port", &mcpPort) == B_OK && mcpPort > 0 && mcpPort < 65536;
            const bool newMcpToken = message->GetBool("mcp_new_token", false);
            const char* autoplay = nullptr;
            bool spelling = true, savePasswords = true;
            const bool hasAutoplay = message->FindString("autoplay", &autoplay) == B_OK && autoplay;
            const bool hasSpelling = message->FindBool("spell_checking", &spelling) == B_OK;
            const char* spellingLanguage = nullptr;
            const bool hasSpellingLanguage = message->FindString("spelling_language", &spellingLanguage) == B_OK && spellingLanguage
                && std::strlen(spellingLanguage) < 64;
            const bool hasSavePasswords = message->FindBool("save_passwords", &savePasswords) == B_OK;
            bool preventTracking = true;
            const bool hasPreventTracking = message->FindBool("prevent_cross_site_tracking", &preventTracking) == B_OK;
            bool fingerprinting = true;
            const bool hasFingerprinting = message->FindBool("fingerprinting_protection", &fingerprinting) == B_OK;
            bool blendIn = true;
            const bool hasBlendIn = message->FindBool("fingerprinting_blend_in", &blendIn) == B_OK;
            bool httpsFirst = true;
            const bool hasHttpsFirst = message->FindBool("https_first", &httpsFirst) == B_OK;
            bool httpsOnly = false, preloadPages = true, vpnLock = false;
            const bool hasHttpsOnly = message->FindBool("https_only", &httpsOnly) == B_OK;
            const bool hasPreloadPages = message->FindBool("preload_pages", &preloadPages) == B_OK;
            bool deviceAccess = true;
            const bool hasDeviceAccess = message->FindBool("device_access", &deviceAccess) == B_OK;
            const char* webrtcPolicy = nullptr;
            const bool hasWebRTCPolicy = message->FindString("webrtc_ip_policy", &webrtcPolicy) == B_OK && webrtcPolicy;
            const bool hasVpnLock = message->FindBool("vpn_network_lock", &vpnLock) == B_OK;
            const char* contentBlocking = nullptr;
            const bool hasContentBlocking = message->FindString("content_blocking", &contentBlocking) == B_OK && contentBlocking
                && summit::contentblocker::ParseLevel(contentBlocking);
            // Web fonts on every site without its own choice (#639).
            const char* webFonts = nullptr;
            const bool hasWebFonts = message->FindString("web_fonts", &webFonts) == B_OK && webFonts
                && (!std::strcmp(webFonts, "allow") || !std::strcmp(webFonts, "third-party"));
            bool checkForUpdates = true;
            const bool hasCheckForUpdates = message->FindBool("check_for_updates", &checkForUpdates) == B_OK;
            // Preferences › Browsing › Accessibility (#118) and Memory (#116).
            std::vector<std::pair<const char*, bool summit::Profile::*>> flags {
                { "caret_browsing", &summit::Profile::caretBrowsing }, { "reduce_motion", &summit::Profile::reduceMotion },
                { "increase_contrast", &summit::Profile::increaseContrast }, { "unload_when_memory_is_low", &summit::Profile::unloadWhenMemoryIsLow },
                { "freeze_hidden_tabs", &summit::Profile::freezeHiddenTabs },
                { "override_colors", &summit::Profile::overrideColors },
                { "record_download_origin", &summit::Profile::recordDownloadOrigin },
                { "ask_download_place", &summit::Profile::askDownloadPlace },
                // Shift+right-click shows Summit's menu (#638).
                { "shift_context_menu", &summit::Profile::shiftContextMenu },
                // Busy background tabs (#640).
                { "busy_tab_warnings", &summit::Profile::busyTabWarnings },
                { "background_notifications", &summit::Profile::backgroundNotifications },
                // Preferences › Privacy: the start page's privacy statistics (#342).
                { "show_privacy_stats", &summit::Profile::showPrivacyStats },
                // Tracking parameters, tracking redirects, bounce trackers and
                // forgetting sites (#324, #326, #328).
                { "remove_tracking_parameters", &summit::Profile::removeTrackingParameters },
                { "skip_tracking_redirects", &summit::Profile::skipTrackingRedirects }, { "skip_amp", &summit::Profile::skipAMP },
                { "forget_bounce_trackers", &summit::Profile::forgetBounceTrackers },
                { "forget_sites_on_close", &summit::Profile::forgetSitesOnClose },
                // Hardened mode (#456, #517).
                { "hardened_everywhere", &summit::Profile::hardenedEverywhere },
                { "harden_unfamiliar", &summit::Profile::hardenUnfamiliar } };
            // Preferences › Network and the network side of Privacy (#325,
            // #327, #329, #338), and History and Data's clear-on-quit (#328).
            const bool networkChange = ReadNetworkPreferences(*message);
            int32 minimumFontSize = 0;
            const bool hasMinimumFontSize = message->FindInt32("minimum_font_size", &minimumFontSize) == B_OK
                && minimumFontSize >= 0 && minimumFontSize <= 72;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                bool changed = false;
                for (const auto& [name, field] : flags) {
                    bool value = false;
                    if (message->FindBool(name, &value) == B_OK && profile.*field != value) {
                        profile.*field = value;
                        changed = true;
                    }
                }
                if (networkChange && ApplyNetworkPreferences(*message, profile)) changed = true;
                if (hasMinimumFontSize && profile.minimumFontSize != minimumFontSize) {
                    profile.minimumFontSize = minimumFontSize;
                    changed = true;
                }
                if (hasCheckForUpdates && profile.checkForUpdates != checkForUpdates) {
                    profile.checkForUpdates = checkForUpdates;
                    changed = true;
                }
                if (hasMcpEnabled && profile.mcpEnabled != mcpEnabled) { profile.mcpEnabled = mcpEnabled; changed = true; }
                if (hasMcpLocal && profile.mcpLocalOnly != mcpLocal) { profile.mcpLocalOnly = mcpLocal; changed = true; }
                if (hasMcpPrivate && profile.mcpPrivateWindows != mcpPrivate) { profile.mcpPrivateWindows = mcpPrivate; changed = true; }
                if (hasMcpAsk && profile.mcpAskClients != mcpAsk) { profile.mcpAskClients = mcpAsk; changed = true; }
                if (forgetMcpClients && !profile.mcpApprovedClients.empty()) { profile.mcpApprovedClients.clear(); changed = true; }
                if (hasAutomationAllowed && profile.automationAllowed != automationAllowed) {
                    profile.automationAllowed = automationAllowed;
                    changed = true;
                }
                if (hasExtensionDeveloperMode && profile.extensionDeveloperMode != extensionDeveloperMode) {
                    profile.extensionDeveloperMode = extensionDeveloperMode;
                    changed = true;
                }
                if (hasMcpPort && profile.mcpPort != mcpPort) { profile.mcpPort = mcpPort; changed = true; }
#if SUMMIT_MODERN_WEBKIT
                if (newMcpToken) { profile.mcpToken = summit::McpService::NewToken(); changed = true; }
#else
                (void)newMcpToken;
#endif
                // Checked by Preferences before they send it (#954).
                if (const char* folder = nullptr; message->FindString("download_folder", &folder) == B_OK && profile.downloadFolder != folder) {
                    profile.downloadFolder = folder;
                    changed = true;
                }
                if (hasHome && profile.homeURL != summit::Trim(home)) { profile.homeURL = summit::Trim(home); changed = true; }
                if (hasVertical && profile.verticalTabs != vertical) { profile.verticalTabs = vertical; changed = true; }
                if (hasBar && profile.showBookmarksBar != bar) { profile.showBookmarksBar = bar; changed = true; }
                if (hasVpnButton && profile.showVpnButton != vpnButton) { profile.showVpnButton = vpnButton; changed = true; }
                if (hasWebsiteColors && profile.useWebsiteColors != websiteColors) { profile.useWebsiteColors = websiteColors; changed = true; }
                if (hasRestore && profile.restoreSession != restore) { profile.restoreSession = restore; changed = true; }
                if (message->HasBool("recent_tab_order")) {
                    profile.recentTabOrder = message->GetBool("recent_tab_order", false);
                    changed = true;
                }
                // Tabs (#632, #633, #645).
                if (message->HasBool("tabs_return_to_opener")) {
                    auto& tabs = profile.tabPreferences;
                    const auto before = tabs;
                    tabs.shareAcrossWindows = message->GetBool("share_tabs", tabs.shareAcrossWindows);
                    tabs.returnToOpener = message->GetBool("tabs_return_to_opener", false);
                    tabs.hoverCards = message->GetBool("tabs_hover_cards", tabs.hoverCards);
                    tabs.switcherCards = message->GetBool("tabs_switcher_cards", tabs.switcherCards);
                    tabs.unreadBadges = message->GetBool("tabs_unread_badges", true);
                    tabs.closeUnusedHours = summit::CloseUnusedHours(message->GetInt32("tabs_close_unused_hours", 0));
                    tabs.pinnedClose = summit::PinnedCloseName(summit::ParsePinnedClose(message->GetString("tabs_pinned_close", "")));
                    tabs.switchToOpen = summit::SwitchToOpenName(summit::ParseSwitchToOpen(message->GetString("tabs_switch_to_open", tabs.switchToOpen.c_str())));
                    tabs.linkPreviewClick = summit::PreviewClickName(summit::ParsePreviewClick(message->GetString("tabs_preview_click", "")));
                    changed = changed || tabs != before;
                }
                if (int32 lock = 0; message->FindInt32("lock_private_windows", &lock) == B_OK && lock >= 0 && lock <= 24 * 60
                    && profile.lockPrivateWindowsMinutes != lock) {
                    profile.lockPrivateWindowsMinutes = lock;
                    changed = true;
                }
                if (bool saver = true; message->FindBool("lock_private_on_saver", &saver) == B_OK
                    && profile.lockPrivateWindowsOnScreenSaver != saver) {
                    profile.lockPrivateWindowsOnScreenSaver = saver;
                    changed = true;
                }
                if (int32 close = 0; message->FindInt32("close_private_windows", &close) == B_OK && close >= 0 && close <= 7 * 24 * 60
                    && profile.closePrivateWindowsMinutes != close) {
                    profile.closePrivateWindowsMinutes = close;
                    changed = true;
                }
                if (hasStyle && profile.interfaceStyle != style) { profile.interfaceStyle = style; changed = true; }
                if (hasUserAgent && profile.userAgent != summit::FindUserAgentPreset(userAgent).id) {
                    profile.userAgent = summit::FindUserAgentPreset(userAgent).id;
                    changed = true;
                }
                if (hasAutoplay && profile.autoplay != autoplay && (!std::strcmp(autoplay, "allow")
                    || !std::strcmp(autoplay, "block-audio") || !std::strcmp(autoplay, "block"))) { profile.autoplay = autoplay; changed = true; }
                if (hasSpelling && profile.spellChecking != spelling) { profile.spellChecking = spelling; changed = true; }
                if (hasSpellingLanguage && profile.spellingLanguage != spellingLanguage) {
                    profile.spellingLanguage = spellingLanguage;
                    changed = true;
                }
                if (hasSavePasswords && profile.savePasswords != savePasswords) { profile.savePasswords = savePasswords; changed = true; }
                if (hasPreventTracking && profile.preventCrossSiteTracking != preventTracking) {
                    profile.preventCrossSiteTracking = preventTracking;
                    changed = true;
                }
                if (hasHttpsFirst && profile.httpsFirst != httpsFirst) { profile.httpsFirst = httpsFirst; changed = true; }
                if (hasHttpsOnly && profile.httpsOnly != httpsOnly) { profile.httpsOnly = httpsOnly; changed = true; }
                if (hasPreloadPages && profile.preloadPages != preloadPages) { profile.preloadPages = preloadPages; changed = true; }
                if (hasDeviceAccess && profile.deviceAccess != deviceAccess) { profile.deviceAccess = deviceAccess; changed = true; }
                if (hasWebRTCPolicy && profile.webrtcIPPolicy != webrtcPolicy) {
                    const std::string value = webrtcPolicy;
                    if (value == "default" || value == "default_public_and_private_interfaces" || value == "default_public_interface_only"
                        || value == "disable_non_proxied_udp") {
                        profile.webrtcIPPolicy = value;
                        changed = true;
                    }
                }
                if (hasVpnLock && profile.vpnNetworkLock != vpnLock) { profile.vpnNetworkLock = vpnLock; changed = true; }
                if (hasBlendIn && profile.fingerprintingBlendIn != blendIn) { profile.fingerprintingBlendIn = blendIn; changed = true; }
                if (hasFingerprinting && profile.fingerprintingProtection != fingerprinting) {
                    profile.fingerprintingProtection = fingerprinting;
                    changed = true;
                }
                if (hasContentBlocking && profile.contentBlocking != contentBlocking) {
                    profile.contentBlocking = contentBlocking;
                    changed = true;
                }
                if (hasWebFonts && profile.webFonts != webFonts) {
                    profile.webFonts = webFonts;
                    changed = true;
                }
                if (hasEngine && profile.ChooseSearchEngine(engine)) changed = true;
                // #624: !bangs and private windows' engine.
                if (bool bangs = true; message->FindBool("bangs", &bangs) == B_OK && profile.bangs != bangs) { profile.bangs = bangs; changed = true; }
                if (bool ai = true; message->FindBool("bangs_ai", &ai) == B_OK && profile.bangsAI != ai) { profile.bangsAI = ai; changed = true; }
                if (const char* id = nullptr; message->FindString("private_search_engine", &id) == B_OK && id && profile.privateSearchEngine != id
                    && std::strlen(id) < 64) {
                    profile.privateSearchEngine = id;
                    changed = true;
                }
                if (changed) profile.ApplySearchSettings();
                // Memory Saver (#735).
                if (const char* mode = nullptr; message->FindString("memory_saver", &mode) == B_OK && mode) {
                    const std::string name = summit::memory::ModeName(summit::memory::ParseMode(mode));
                    if (profile.memorySaver != name) { profile.memorySaver = name; changed = true; }
                }
                // Energy Saver (#626).
                if (const char* mode = nullptr; message->FindString("energy_saver", &mode) == B_OK && mode) {
                    const std::string name = summit::energy::ModeName(summit::energy::ParseMode(mode));
                    if (profile.energySaver != name) { profile.energySaver = name; changed = true; }
                }
                if (int32 minutes = 0; message->FindInt32("unload_unused_minutes", &minutes) == B_OK && minutes >= 0
                    && minutes <= 7 * 24 * 60 && profile.unloadUnusedMinutes != minutes) {
                    profile.unloadUnusedMinutes = minutes;
                    changed = true;
                }
                if (const char* text = nullptr; message->FindString("keep_awake_sites", &text) == B_OK && text) {
                    auto sites = summit::energy::SiteList(text);
                    if (profile.keepAwakeSites != sites) { profile.keepAwakeSites = std::move(sites); changed = true; }
                }
                return changed ? summit::SharedProfile::kSettingsChanged : 0;
            });
            // Frozen tabs wake at once when freezing is turned off (#617).
            if (message->HasBool("freeze_hidden_tabs"))
                for (const auto& record : fWindows) record.messenger.SendMessage(summit::kCheckFreezing);
#if SUMMIT_MODERN_WEBKIT
            UpdateEnergySaver();
            if (hasAutoplay) {
                const auto setting = fShared->Read([](const summit::Profile& profile) { return profile.autoplay; });
                for (const auto& context : {fWebKitContext, fPrivateContext, fTorContext})
                    if (context) context->SetSitePermission("autoplay", "*", AutoplayValue(setting));
                for (const auto& [token, visit] : fOffTheRecord) visit.context->SetSitePermission("autoplay", "*", AutoplayValue(setting));
            }
            if (hasSpelling || hasSpellingLanguage) ApplySpellChecking();
            // Tor windows keep tracking prevention and fingerprinting
            // protection on whatever is chosen here (#462).
            // The extensions' view of them (#378); applied in the other contexts with what extensions control.
            if (hasSavePasswords || hasPreventTracking || hasFingerprinting || hasContentBlocking || hasWebRTCPolicy) GiveExtensionPrivacyDefaults();
            if (hasPreventTracking || hasFingerprinting || hasBlendIn) ApplyExtensionPrivacy();
            GiveLinkPrivacyChoices();
            if (message->HasString("download_folder") || message->HasBool("ask_download_place")) GiveDownloadDirectories();
            if (networkChange) GiveNetworkSettings();
            if (hasVpnLock || hasBlendIn) WatchVpn();
            if ((hasHttpsOnly || message->HasBool("hardened_everywhere") || hasBlendIn || hasFingerprinting) && !networkChange) GiveNetworkSettings();
            if (hasWebFonts) {
                auto [global, sites] = fShared->Read([](const summit::Profile& profile) {
                    return std::make_pair(profile.webFonts, profile.WebFontSites());
                });
                summit::ContentBlockerService::Shared().SetWebFonts(global, sites);
            }
            if (hasContentBlocking) {
                ApplyExtensionPrivacy();
                if (fTorContext) fTorContext->SetSitePermission("content-blocker", "*", TorBlockerLevelValue(contentBlocking));
                CheckBlockerNotice();
            }
#endif
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kRouteLink) {
            if (!fQuitting) OpenRoutedLink(message->GetString("url", ""), {}, false);
            return;
        }
        if (message->what == summit::kOpenInMainWindow) {
            if (!fQuitting) OpenInMainWindow(*message);
            return;
        }
        if (message->what == summit::kShareTabs) {
            if (!fQuitting) ShareTabs(*message);
            return;
        }
        if (message->what == summit::kTransferTab) {
            TransferTab(*message);
            return;
        }
        if (message->what == summit::kTorStateChanged) { TorStateReceived(*message); return; }
        if (message->what == summit::kTorPageAction) {
            const std::string action = message->GetString("action", "");
            if (action == "retry" && (HasTorWindows() || fUpdatesThroughTor)) StartTor();
            else if (action == "state") ForwardTorState();
            else if (action == "install" && fTorInstalling.empty()) {
                fTorInstalling = "Starting…";
                fTorInstallError.clear();
                summit::InstallTorComponent(BMessenger(this));
                ForwardTorState();
            }
            return;
        }
        if (message->what == summit::kTorInstallProgress) {
            fTorInstalling = message->GetString("text", "");
            ForwardTorState();
            return;
        }
        if (message->what == summit::kTorInstallDone) {
            fTorInstalling.clear();
            fTorInstallError = message->GetString("error", "");
            if (fTorInstallError.empty() && (HasTorWindows() || fUpdatesThroughTor)) StartTor();
            else ForwardTorState();
            return;
        }
        if (message->what == summit::kNewTorCircuitOnApp) { NewTorCircuitOnApp(*message); return; }
        if (message->what == summit::kOpenWebApp) {
            OpenWebApp(message->GetString("id", ""));
            return;
        }
        if (message->what == summit::kRemoveWebApp) {
            const std::string id = message->GetString("id", "");
            std::optional<summit::WebApp> removed;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                auto found = std::find_if(profile.webApps.begin(), profile.webApps.end(), [&](const auto& app) { return app.id == id; });
                if (found == profile.webApps.end()) return 0;
                removed = *found;
                profile.webApps.erase(found);
                return summit::SharedProfile::kSettingsChanged;
            });
            if (removed) summit::RemoveWebAppFiles(*removed);
            return;
        }
        if (message->what == summit::kProtocolHandlerRemove) {
            const std::string scheme = message->GetString("scheme", "");
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                return profile.RemoveProtocolHandler(scheme) ? summit::SharedProfile::kSettingsChanged : 0;
            });
            SendPreferencesState();
            return;
        }
        if (message->what == summit::kShieldsApplied) {
            // The shield panel's change came before this and is handled: the
            // window reloads its tab now that the contexts have the choices.
            BMessenger window;
            if (message->FindMessenger("reply_to", &window) == B_OK) window.SendMessage(message);
            return;
        }
        if (message->what == summit::kSitePermissionChange) {
            // From Preferences › Site Permissions: "state" 1 allows, 0 blocks, -1 forgets.
            const std::string permission = message->GetString("permission", ""), origin = message->GetString("origin", "");
            const int32 state = message->GetInt32("state", -1);
            // A site's protections, from the shield panel (#319) and
            // Preferences › Privacy: "shields", "content-blocker" (0 off, 1
            // Standard, 2 Aggressive), "cross-site-cookies", "cookie-notices",
            // "javascript", "https-only", and "forget" for all of them. A
            // private window's choices ("private") are its session's alone,
            // also fingerprinting protection's (a normal window's is below).
            const bool privateWindow = message->GetBool("private", false);
            // "Always allow" to open a scheme's links in its application
            // (#437): only removed here (Allow keeps it, Block removes it).
            // A muted site (#730): Allow and Remove let it be heard again.
            if (permission == "sound") {
                fShared->Change([&](summit::Profile& profile) -> uint32 {
                    return summit::SetSiteMuted(profile.mutedSites, origin, state == 0) ? summit::SharedProfile::kSettingsChanged : 0;
                });
                SendPreferencesState();
                return;
            }
            if (permission.starts_with("open-links:")) {
                if (state != 1)
                    fShared->Change([&](summit::Profile& profile) -> uint32 {
                        return profile.AllowExternalApplication(permission.substr(11), origin, false) ? summit::SharedProfile::kSettingsChanged : 0;
                    });
                SendPreferencesState();
                return;
            }
            if (permission == "shields" || permission == "content-blocker" || permission == "cross-site-cookies"
                || permission == "cookie-notices" || permission == "javascript" || permission == "https-only" || permission == "hardened"
                || permission == "link-tracking" || permission == "forget-on-close" || permission == "user-agent"
                || permission == "web-fonts" || permission == "reader" || permission == "compatibility"
                || permission == "forget" || (permission == "fingerprinting" && privateWindow)) {
                ChangeShieldChoice(*message, permission, origin, state);
                return;
            }
            if (permission == "fingerprinting") {
                // Preferences › Privacy and the shield panel (#319):
                // fingerprinting protection off for a site (0) or on again
                // (-1), from the site's next load. A private window's choice
                // is ChangeShieldChoice's, above.
                const std::string site = summit::CrossSiteCookieSite(origin);
                if (site.empty()) return;
                fShared->Change([&](summit::Profile& profile) -> uint32 {
                    const bool changed = state == 0 ? profile.fingerprintingOff.insert(site).second
                        : profile.fingerprintingOff.erase(site) > 0;
                    return changed ? summit::SharedProfile::kSettingsChanged : 0;
                });
                // Not in private windows (#463), which keep their own choices.
                if (fWebKitContext) fWebKitContext->SetSitePermission("fingerprinting", site.c_str(), state == 0 ? 0 : -1);
                SendPreferencesState();
                return;
            }
            // "until" (#344): when it lapses, seconds since 1970; 0 or none for never.
            SaveSitePermission(permission, origin, state < 0 ? std::nullopt : std::optional<bool>(state > 0), message->GetInt64("until", 0));
            SendPreferencesState();
            return;
        }
#endif
        if (message->what == summit::kClearHistoryRequest) {
            // A time range (Preferences › History and Data) forgets only its visits.
            const int64 since = message->GetInt64("since", 0);
            // And what was typed in forms then (#149), first: the change
            // announced below shows it in Preferences.
            // "container" (#1318): only its own history, or with 0 only the
            // shared one.
            const std::optional<uint32_t> only = message->HasUInt32("container")
                ? std::optional<uint32_t>(message->GetUInt32("container", 0)) : std::nullopt;
            fShared->ClearForms(since, only);
            if (only.value_or(0)) fShared->ClearOwnHistory(*only, since, BMessenger());
            else if (since > 0) fShared->ForgetHistorySince(since, BMessenger(), !only);
            else fShared->ClearHistory(BMessenger(), true, !only);
#if SUMMIT_MODERN_WEBKIT
            if (!only.value_or(0)) ClearBounces(since);
#endif
            BMessage cleared(summit::kDataCleared);
            cleared.AddInt32("kind", summit::kClearHistoryRequest);
            fPreferences.SendMessage(&cleared);
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kAnswerPermissionPrompt) {
            const int32 which = message->GetInt32("which", 1), device = message->GetInt32("device_index", 0);
            const bool shareAudio = message->GetBool("share_audio", true);
            // "duration" (#344): SitePermissionService::Duration, -1 the prompt's default.
            const int32 duration = message->GetInt32("duration", -1);
            bool answered = false;
            for (auto* service : { fSitePermissions.get(), fPrivateSitePermissions.get(), fTorSitePermissions.get() }) {
                if (!answered && service) answered = service->AnswerOpenPrompt(which, device, shareAudio, duration);
            }
            for (const auto& [token, visit] : fOffTheRecord)
                if (!answered && visit.permissions) answered = visit.permissions->AnswerOpenPrompt(which, device, shareAudio, duration);
            BMessage reply(B_REPLY);
            reply.AddBool("answered", answered);
            message->SendReply(&reply);
            return;
        }
        if (message->what == summit::kSiteDataSizesRequest) {
            // The sites of the profile and of every container, sizes added
            // up, as Firefox lists them (B_WEBKIT_WEBSITE_DATA_SIZES below).
            BMessenger reply;
            if (message->FindMessenger("reply", &reply) == B_OK && fWebKitContext) {
                fSizeReplies[++fNextDataRequest] = reply;
                fStoreRequests.Issue(fNextDataRequest, fWebKitContext, [this](BWebKitContext& context, uint64 identifier) {
                    context.FetchWebsiteDataSizes(B_WEBKIT_DATA_COOKIES | B_WEBKIT_DATA_CACHE | B_WEBKIT_DATA_LOCAL_STORAGE
                        | B_WEBKIT_DATA_INDEXED_DB | B_WEBKIT_DATA_SERVICE_WORKERS, BMessenger(this), identifier);
                });
            }
            return;
        }
        if (message->what == B_WEBKIT_WEBSITE_DATA_SIZES) {
#if SUMMIT_MODERN_WEBKIT
            if (ContainerDataAnswered(*message)) return;
#endif
            auto request = fStoreRequests.Reply(*message);
            if (!request) return;
            if (auto bounces = fBounceClearings.find(request->key); bounces != fBounceClearings.end()) {
                const auto [since, quitting, note] = bounces->second;
                fBounceClearings.erase(bounces);
                std::set<std::string> withData;
                for (const auto& [site, size] : request->sizes) withData.insert(site);
                // The time kept says nothing of the range.
                fBounces.ClearSince(since, withData, since > 0 ? since - 1 : std::time(nullptr));
                fBouncesDirty = true;
                SaveBounces();
                if (note) fPendingClears->Finished(note);
                if (quitting) QuitClearingAnswered();
                return;
            }
            if (auto range = fSiteRanges.find(request->key); range != fSiteRanges.end()) {
                auto asked = std::move(range->second);
                fSiteRanges.erase(range);
                // Without the cookies' dates a site used before may look new.
                if (!request->error.empty()) {
                    BMessage cleared(summit::kDataCleared);
                    cleared.AddInt32("kind", summit::kClearSiteDataRequest);
                    cleared.AddString("error", request->error.c_str());
                    fPreferences.SendMessage(&cleared);
                    return;
                }
                for (const auto& [site, size] : request->sizes) asked.uses.try_emplace(summit::RegistrableDomain(site));
                for (const auto& [domain, date] : request->cookies) asked.uses[summit::RegistrableDomain(domain)].At(date);
                ClearSiteRange(asked);
                return;
            }
            if (request->key == fQuitSizesKey && fQuitSizesKey) {
                fQuitSizesKey = 0;
                std::vector<std::string> withData;
                for (const auto& [site, size] : request->sizes) withData.push_back(site);
                const auto sites = summit::forgetting::SitesToClear(withData, fQuitClearKept);
                if (sites.empty()) {
                    QuitClearingAnswered();
                    return;
                }
                fDataRequests[++fNextDataRequest] = kQuitClearing;
                fStoreRequests.Issue(fNextDataRequest, fWebKitContext, [&](BWebKitContext& context, uint64 identifier) {
                    context.RemoveWebsiteDataOfSites(fQuitClearTypes, sites, BMessenger(this), identifier);
                });
                return;
            }
            auto reply = fSizeReplies.find(request->key);
            if (reply == fSizeReplies.end()) return;
            BMessage sizes(B_WEBKIT_WEBSITE_DATA_SIZES);
            sizes.AddUInt64("identifier", 0);
            if (!request->error.empty()) sizes.AddString("error", request->error.c_str());
            for (const auto& [site, size] : request->sizes) {
                sizes.AddString("site", site.c_str());
                sizes.AddUInt64("size", size);
            }
            reply->second.SendMessage(&sizes);
            fSizeReplies.erase(reply);
            return;
        }
        if (message->what == summit::kClearCacheRequest || message->what == summit::kClearSiteDataRequest) {
            // Extensions keep their own storage; only websites' is removed.
            const uint32 types = message->what == summit::kClearCacheRequest ? B_WEBKIT_DATA_CACHE
                : B_WEBKIT_DATA_COOKIES | B_WEBKIT_DATA_LOCAL_STORAGE | B_WEBKIT_DATA_INDEXED_DB | B_WEBKIT_DATA_SERVICE_WORKERS
                    | B_WEBKIT_DATA_TRACKING_RECORDS;
            // Chosen sites of the Site data list: all they keep, caches too.
            std::vector<std::string> sites;
            const char* site = nullptr;
            for (int32 i = 0; message->FindString("site", i, &site) == B_OK; ++i) sites.push_back(site);
            const int64 since = message->GetInt64("since", 0);
            // What was typed into forms stays: it goes with the history (#1321).
            // A time range goes by site (#1007): what is known of the sites
            // first, then ClearSiteRange.
            if (message->what == summit::kClearSiteDataRequest && sites.empty() && since > 0) {
                fSiteRanges[++fNextDataRequest] = { since, message->GetBool("used_before", false),
                    fShared->Read([](const summit::Profile& profile) { return summit::forgetting::UsesOf(profile.history); }) };
                fStoreRequests.Issue(fNextDataRequest, fWebKitContext, [this](BWebKitContext& context, uint64 identifier) {
                    context.FetchWebsiteDataUses(BMessenger(this), identifier);
                });
                return;
            }
            if (message->what == summit::kClearSiteDataRequest) {
                // Since Last Visit's pages are site data: a page's scripts see its marks.
                fShared->SinceLastVisit().ForgetSiteData(sites, sites.empty() ? since * 1000 : 0);
                // And the record of sites that only passed the user on
                // (without chosen sites: once the engine has answered).
                for (const auto& site : sites) fBounces.Remove(site);
                fBouncesDirty = true;
                SaveBounces();
            }
            std::vector<std::string> visited;
            if (since > 0) {
                const auto hosts = fShared->HostsVisitedSince(since);
                visited.assign(hosts.begin(), hosts.end());
            }
            // From the profile's store and every container's, as Firefox
            // clears them all.
            Clear(message->what, { sites.empty() ? types : types | B_WEBKIT_DATA_CACHE, sites, std::max<int64>(since, 0), visited });
            if (message->what == summit::kClearSiteDataRequest && sites.empty()) fClearBouncesAfter[fNextDataRequest] = std::max<int64>(since, 0);
            return;
        }
        if (message->what == summit::kUpdateLinkPrivacyLists) {
            summit::LinkPrivacyService::Shared().UpdateNow();
            return;
        }
        if (message->what == kExtensionProxyChanged) {
            ExtensionProxyChanged(*message);
            return;
        }
        if (message->what == kExtensionPrivacyChanged) {
            // Blend in's language follows fingerprinting protection in force (#472).
            auto protection = [this] {
                return fShared->Read([](const summit::Profile& profile) {
                    return std::pair(summit::FingerprintingProtectionInForce(profile, false), summit::FingerprintingProtectionInForce(profile, true));
                });
            };
            const auto before = protection();
            summit::SetExtensionPrivacyValues(message->GetString("regular", ""), message->GetString("private", ""));
            ApplyExtensionPrivacy();
            // Not when nothing changed, as at each start: every session would
            // load a proxy script again.
            if (protection() != before) GiveNetworkSettings();
            // Windows read the WebRTC policy in force again (#339).
            fShared->Change([](summit::Profile&) -> uint32 { return summit::SharedProfile::kSettingsChanged; });
            SendPreferencesState(); // Which extension controls what (#449).
            return;
        }
        if (message->what == summit::kLockPrivateWindows) {
            LockPrivateWindows();
            return;
        }
        if (message->what == B_SOME_APP_LAUNCHED) {
            // Locked spaces (#1377) too.
            if (!strcasecmp(message->GetString("be:signature", ""), "application/x-vnd.Haiku.screenblanker") && fShared)
                fShared->Change([](summit::Profile& profile) -> uint32 {
                    return profile.spaceLocks.withScreen && summit::spacelock::LockAll(profile) ? summit::SharedProfile::kSettingsChanged : 0;
                });
            if (const char* signature = message->GetString("be:signature", "");
                !strcasecmp(signature, "application/x-vnd.Haiku.screenblanker")
                && fShared->Read([](const summit::Profile& profile) { return profile.lockPrivateWindowsOnScreenSaver; })
                && !fPrivateLock.IsValid()) {
                std::fprintf(stderr, "Summit: the screen saver started: locking private windows\n");
                LockPrivateWindows();
            }
            return;
        }
        if ((message->what == summit::kUnlockWindow || message->what == summit::kClosePrivateWindows)
            && !message->IsSourceRemote() && fPrivateLock.IsValid()) {
            UnlockPrivateWindows(message->what == summit::kClosePrivateWindows);
            return;
        }
        if (message->what == kForgettingPulse) {
            fForgettingRunner.reset();
            fForgettingDue = 0;
            ForgettingPulse();
            ScheduleForgetting();
            return;
        }
        if (message->what == kResumeSync) {
            if (!fQuitting && fShared && fShared->Sync()) fShared->Sync()->Resume();
            return;
        }
        if (message->what == kSyncPulse) {
            fSyncRunner.reset();
            if (!fQuitting && fShared && fShared->Sync()) {
                if (auto url = fShared->Sync()->TakeAuthorizationURL(); !url.empty()) OpenInNormalWindow(url, true);
                if (fShared->PulseSync() & summit::sync::Preferences) ApplySyncedPreferences();
                OfferSentTabs(true);
                ScheduleSync();
            }
            return;
        }
        if (message->what == summit::kPageLeft) {
            BMessenger page;
            if (message->FindMessenger("view", &page) == B_OK) EndPageQuestions(&page);
            return;
        }
        if (message->what == summit::kPageMoved) {
            BMessenger from, to;
            if (message->FindMessenger("view", &from) == B_OK && message->FindMessenger("to", &to) == B_OK)
                ForSitePermissions([&](auto& service) { service.PageMoved(from, to); });
            return;
        }
        if (message->what == summit::kPagesReleased) {
            EndPageQuestions(nullptr);
            ScheduleFreeMemoryRelease();
            return;
        }
        if (message->what == kReleaseFreeMemory) {
            fFreeMemoryRelease.reset();
            if (fQuitting) return;
            fLastFreeMemoryRelease = system_time();
#ifdef B_WEBKIT_HAS_RELEASE_FREE_MEMORY
            BWebKitReleaseFreeMemory();
#endif
            return;
        }
        if (message->what == kMemoryCheck) {
            // One check for the application (#621); the windows look at
            // their tabs only when memory is short.
            if (!fQuitting && summit::BrowserWindow::MemoryIsShort())
                for (const auto& record : fWindows) record.messenger.SendMessage(summit::kCheckMemory);
            // Pages that load without their proxy script do so in this network only.
            if (!fQuitting && (!fPassedScripts[0].empty() || !fPassedScripts[1].empty()) && summit::NetworkIdentity() != fPassedScriptsNetwork) {
                for (auto& scripts : fPassedScripts) scripts.clear();
                GiveNetworkSettings();
            }
            // Every 10 s the windows' Energy Saver and busy-tab checks, every
            // 30 s the power source (#626, #640).
            ++fEnergyTicks;
            if (!fQuitting && fEnergyTicks % 6 == 0) UpdateEnergySaver();
            if (!fQuitting && fEnergyTicks % 2 == 0)
                for (const auto& record : fWindows) record.messenger.SendMessage(summit::kEnergyTick);
            // Memory Saver (#735), with the tabs the windows published at the tick before.
            if (!fQuitting && fEnergyTicks % 2 == 0) {
                const auto [mode, keepAwake] = fShared->Read([](const summit::Profile& profile) {
                    return std::pair { summit::memory::ParseMode(profile.memorySaver), profile.keepAwakeSites };
                });
                fMemorySaver.Tick(mode, keepAwake);
            }
            return;
        }
        if (message->what == summit::kShowTaskManager) {
            if (fTaskManager.LockTarget()) {
                BLooper* looper = nullptr;
                fTaskManager.Target(&looper);
                if (auto* window = dynamic_cast<BWindow*>(looper)) window->Activate();
                if (looper) looper->Unlock();
                return;
            }
            auto* window = new summit::TaskManagerWindow();
            fTaskManager = BMessenger(window);
            window->Show();
            return;
        }
        if (message->what == summit::kBounceSeen) {
            const int64 now = std::time(nullptr);
            if (const char* site = message->GetString("site", nullptr); site && *site) fBouncesDirty |= fBounces.Record(site, now);
            if (const char* site = message->GetString("interacted", nullptr); site && *site) {
                fBounces.Interacted(site, now);
                fBouncesDirty = true;
            }
            ScheduleForgetting();
            return;
        }
        if (message->what == summit::kOpenSites) {
            BMessenger window;
            if (message->FindMessenger("window", &window) != B_OK) return;
            // "kind": 0 a normal window, 1 private, 2 Tor; only normal
            // windows' sites are forgotten when closed (#328), every
            // window's end "this visit" permissions (#344).
            const int32 kind = message->GetInt32("kind", 0);
            auto& open = kind == 0 ? fOpenSites : fOtherOpenSites[kind];
            if (message->GetBool("closed", false)) open.erase(window);
            else {
                std::set<std::string> sites;
                const char* site = nullptr;
                for (int32 i = 0; message->FindString("site", i, &site) == B_OK; ++i) sites.insert(site);
                open[window] = std::move(sites);
            }
            if (kind == 0) UpdateClosedSites();
            EndSitePermissions();
            // A closed site is forgotten when its grace time is up.
            ScheduleForgetting();
            return;
        }
        if (message->what == summit::kForgetSite) {
            ForgetSite(message->GetString("site", ""), message->GetBool("private", false));
            return;
        }
        if (message->what == summit::kSiteStepDone || message->what == kSiteStepLate) {
            SiteStepAnswered(*message);
            return;
        }
        if (message->what == summit::kTrustCertificate) {
            const std::string host = message->GetString("host", ""), sha256 = message->GetString("sha256", "");
            if (host.empty() || sha256.empty()) return;
            // A choice made in a private or Tor window is that session's
            // only (the window gave it to its own context) and forgotten
            // with it (#409); a normal window's applies to private windows
            // too, never to Tor windows, and lapses after a week.
            if (!message->GetBool("private", false)) {
                for (const auto& context : {fWebKitContext, fPrivateContext})
                    if (context) context->AllowServerCertificate(host.c_str(), sha256.c_str());
                for (const auto& [token, visit] : fOffTheRecord) visit.context->AllowServerCertificate(host.c_str(), sha256.c_str());
                summit::TrustedCertificate certificate { host, sha256, message->GetString("subject", ""),
                    static_cast<int64_t>(std::time(nullptr)) };
                fShared->Change([&](summit::Profile& profile) -> uint32 {
                    return profile.TrustCertificate(certificate) ? summit::SharedProfile::kSettingsChanged : 0;
                });
            }
            return;
        }
        if (message->what == summit::kForgetCertificatesRequest) {
            for (const auto& context : {fWebKitContext, fPrivateContext, fTorContext})
                if (context) context->ForgetServerCertificates();
            for (const auto& [token, visit] : fOffTheRecord) visit.context->ForgetServerCertificates();
            fShared->Change([](summit::Profile& profile) -> uint32 {
                if (profile.trustedCertificates.empty()) return 0;
                profile.trustedCertificates.clear();
                return summit::SharedProfile::kSettingsChanged;
            });
            BMessage cleared(summit::kDataCleared);
            cleared.AddInt32("kind", summit::kForgetCertificatesRequest);
            fPreferences.SendMessage(&cleared);
            return;
        }
        if (message->what == B_WEBKIT_WEBSITE_DATA_REMOVED) {
#if SUMMIT_MODERN_WEBKIT
            if (ContainerDataAnswered(*message)) return;
#endif
            auto answered = fStoreRequests.Reply(*message);
            if (!answered) return;
            ClearingAnswered(answered->key, answered->error.empty());
            if (auto after = fClearBouncesAfter.find(answered->key); after != fClearBouncesAfter.end()) {
                const int64 since = after->second;
                fClearBouncesAfter.erase(after);
                ClearBounces(since);
            }
            auto request = fDataRequests.find(answered->key);
            if (request == fDataRequests.end()) return;
            if (request->second == kInternalForget || request->second == kQuitClearing || request->second == kSiteForget) {
                if (!answered->error.empty()) std::fprintf(stderr, "Summit: could not forget site data: %s\n", answered->error.c_str());
                const uint32 kind = request->second;
                fDataRequests.erase(request);
                if (kind == kSiteForget && !answered->error.empty() && !fSitesToStop.empty()) fSiteNotes.erase(fSitesToStop.front());
                if (kind == kQuitClearing) {
                    if (!answered->error.empty()) fQuitClearFailed = true;
                    QuitClearingAnswered();
                }
                if (kind == kSiteForget) NextSiteStep();
                return;
            }
            BMessage cleared(summit::kDataCleared);
            cleared.AddInt32("kind", request->second);
            if (!answered->error.empty()) cleared.AddString("error", answered->error.c_str());
            fDataRequests.erase(request);
            fPreferences.SendMessage(&cleared);
            return;
        }
#endif
        if (message->what == summit::kPageWatch) {
            if (message->HasString("name")) OpenWatchedPage(*message);
            else if (fPageWatcher) fPageWatcher->Schedule();
            return;
        }
        if (message->what == summit::kPreferencesUseCurrentPage) {
            if (!fWindows.empty()) FrontWindow().SendMessage(message);
            return;
        }
        if (message->what == summit::kPreferencesClosed) {
            BMessenger window;
            if (message->FindMessenger("window", &window) == B_OK && window == fPreferences) fPreferences = BMessenger();
            return;
        }
        if (message->what == summit::kProfileChanged) {
#if SUMMIT_MODERN_WEBKIT
            if (message->GetUInt32("changes", 0) & summit::SharedProfile::kSettingsChanged) {
                ApplyMcpSettings();
                // An unlocked space (#1377) falls shut by the same timer.
                ScheduleForgetting();
            }
            // readingList.onEntryAdded, ... (#394), for every change to the Reading List.
            if ((message->GetUInt32("changes", 0) & summit::SharedProfile::kReadingListChanged) && fNamespaces) fNamespaces->ReadingListChanged();
            if ((message->GetUInt32("changes", 0) & (summit::SharedProfile::kSettingsChanged | summit::SharedProfile::kShieldsChanged))
                && !message->GetBool("private", false)) {
                GiveLinkPrivacyChoices();
                UpdateClosedSites();
                fShared->Read([this](const summit::Profile& profile) { if (fQuitNote) fQuitNote->Keep(profile); });
            }
            if (message->GetUInt32("changes", 0) & (summit::SharedProfile::kHistoryChanged | summit::SharedProfile::kHistoryCleared
                    | summit::SharedProfile::kBookmarksChanged))
                UpdateFamiliarHosts();
            // Clear History: tracking prevention's records of the sites
            // visited and used are a copy of the history (#424).
            int64 since = 0;
            if ((message->GetUInt32("changes", 0) & summit::SharedProfile::kHistoryCleared)
                && message->FindInt64("history_since", &since) == B_OK && fWebKitContext)
                Clear(kInternalForget, { B_WEBKIT_DATA_TRACKING_RECORDS, {}, std::max<int64>(since, 0), {} });
#endif
            if (message->GetUInt32("changes", 0) & (summit::SharedProfile::kSettingsChanged | summit::SharedProfile::kHistoryChanged
                    | summit::SharedProfile::kUpdateCheckChanged))
                SendPreferencesState();
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kMcpRequest) {
            if (summit::McpRequestFromSummit(*message)) McpRequest(message);
            return;
        }
        if (message->what == summit::kMcpApprovalAnswer) {
            McpApprovalAnswer(*message);
            return;
        }
        if (message->what == kMcpExpireSessions) {
            // Idle MCP sessions end without another request too (#648):
            // their agent tabs close.
            summit::mcp::Clients::Shared().Expire(summit::mcp::SteadySeconds());
            return;
        }
        if (message->what == summit::kMcpStatus) {
            // The Preferences window's refresh: only the server's status, so
            // what is being typed in other fields is left alone.
            SendPreferencesState(true);
            return;
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        if (message->what == summit::kOpenDevToolsExtensionsOnApp || message->what == summit::kCreateDevToolsPanelOnApp) {
            // Extensions' devtools pages and panels: their views are made on
            // WebKit's application thread, the window they belong to locked.
            BMessenger target;
            if (message->FindMessenger("window", &target) != B_OK || !target.LockTarget()) {
                if (const uint64 command = message->GetUInt64("command", 0); command && fWebKitContext)
                    fWebKitContext->RespondToBrowserCommandWithData(command, B_ERROR, nullptr, "The developer tools have closed.");
                return;
            }
            BLooper* looper = nullptr;
            BHandler* handler = target.Target(&looper);
            if (message->what == summit::kOpenDevToolsExtensionsOnApp) {
                if (auto* window = dynamic_cast<summit::BrowserWindow*>(handler))
                    window->OpenDevToolsExtensionPages(message->GetInt64("tab", 0));
            } else if (auto* tools = dynamic_cast<summit::DevToolsWindow*>(handler))
                tools->AddExtensionPanel(*message);
            if (looper) looper->Unlock();
            return;
        }
        if (message->what == summit::kOpenSidebarOnApp) {
            // The extension's view is made on WebKit's application thread, with
            // the window locked, as an extension tab's is.
            BMessenger target;
            if (message->FindMessenger("window", &target) != B_OK || !target.LockTarget()) return;
            BLooper* looper = nullptr;
            if (auto* window = dynamic_cast<summit::BrowserWindow*>(target.Target(&looper)))
                window->ShowSidebar(message->GetString("identifier", ""), message->GetString("url", ""), message->GetString("title", ""));
            if (looper) looper->Unlock();
            return;
        }
        if (message->what == summit::kOffTheRecordRequest) {
            MakeOffTheRecordSession(*message);
            return;
        }
        if (message->what == summit::kOffTheRecordEnded) {
            EndOffTheRecordSession(message->GetUInt64("token", 0));
            return;
        }
#endif
        if (message->what == summit::kCreateTabOnApp) {
#if SUMMIT_MODERN_WEBKIT
            // A restored session asks for its extension pages before their
            // extensions have loaded; they are created once loading ends. A
            // Chrome extension's pages are chrome-extension: addresses.
            if (fExtensions && !fExtensions->IsReady() && fExtensions->CatalogError().empty()
                && summit::IsExtensionPageURL(message->GetString("url", ""))
                && fPendingExtensionTabs.size() < 64) {
                fPendingExtensionTabs.push_back(*message);
                return;
            }
#endif
            BMessenger target;
            const char* url = nullptr;
            bool select = true;
            message->FindBool("select", &select);
#if SUMMIT_MODERN_WEBKIT
            const int32 index = message->GetInt32("index", -1);
            const uint64 command = message->GetUInt64("command", 0);
            const int64 replaces = message->GetInt64("replaces", 0);
#endif
            if (message->FindMessenger("window", &target) != B_OK
                || message->FindString("url", &url) != B_OK || !target.LockTarget()) {
#if SUMMIT_MODERN_WEBKIT
                // An extension is waiting for this tab; do not leave it to time out.
                if (command && fWebKitContext)
                    fWebKitContext->RespondToBrowserCommand(command, B_ERROR, { }, "The browser window is not available.");
#endif
                return;
            }
            BLooper* looper = nullptr;
            auto* window = dynamic_cast<summit::BrowserWindow*>(target.Target(&looper));
#if SUMMIT_MODERN_WEBKIT
            if (!window && command && fWebKitContext)
                fWebKitContext->RespondToBrowserCommand(command, B_ERROR, { }, "The browser window is not available.");
#endif
            if (window) {
#if SUMMIT_MODERN_WEBKIT
                std::string extensionIdentifier;
                if (fExtensions) {
                    for (const auto& entry : fExtensions->Entries()) {
                        // Load receipts contain the canonical origin with its
                        // trailing slash, so a hostname prefix cannot match.
                        if (entry.loaded && !entry.baseURL.empty() && entry.baseURL.back() == '/'
                            && std::string_view(url).starts_with(entry.baseURL)) {
                            extensionIdentifier = entry.installation.identifier;
                            break;
                        }
                    }
                }
                window->CreateTab(url, select, extensionIdentifier.c_str(), index, command, replaces, 0, 0,
                    message->GetBool("with_opener", false));
#else
                window->CreateTab(url, select);
#endif
            }
            if (looper) looper->Unlock();
            return;
        }
        if (!fWindows.empty() && message->what == summit::kBrowserState) FrontWindow().SendMessage(message);
        else if (!fWindows.empty() && (message->what == summit::kNewTab || message->what == summit::kNavigate)) {
            // Pages from outside never open in a private window.
            if (FrontNormalWindow().IsValid()) FrontNormalWindow().SendMessage(message);
            else {
                summit::BrowserWindowOptions options;
                if (const char* url = nullptr; message->FindString("url", &url) == B_OK) options.urls.push_back(url);
                options.frame = CascadedFrame();
                OpenWindow(options);
            }
        } else BApplication::MessageReceived(message);
    }
    void AboutRequested() override { if (!fWindows.empty()) FrontWindow().SendMessage(B_ABOUT_REQUESTED); }
#if SUMMIT_MODERN_WEBKIT
    void Pulse() override
    {
        if (fWaitingForNativeUI) PostMessage(B_QUIT_REQUESTED);
    }
    bool QuitRequested() override
    {
        SUMMIT_QUIT_TRACE("quit requested (%zu windows%s)", fWindows.size(), fQuitting ? ", already quitting" : "");
        if (!fWindows.empty()) {
            if (fQuitting || fDownloadPromptPending) return false;
            // Running on without windows, downloads go on too.
            if (!fDownloadQuitApproved && fQuitScope != QuitScope::Background && AskBeforeQuitStopsDownloads()) return false;
            ProfilesQuit();
            // Windows close one at a time, so pages can ask about unsaved work.
            fQuitting = true;
            fClosedWhileQuitting.clear();
            CloseNextWindow();
            return false;
        }
        // Quitting for good: nothing opens windows again.
        fBackground = false;
        if (fWebKitContext) {
            fWebKitContext->SetExtensionActionListener({});
            fWebKitContext->SetBrowserCommandListener({});
            if (fExtensionWindow.IsValid()) fExtensionWindow.SendMessage(summit::kCloseExtensionManager);
            if (fShortcutsWindow.IsValid()) fShortcutsWindow.SendMessage(B_QUIT_REQUESTED);
            if (fInstaller) fInstaller->Shutdown();
            if (fExtensionUpdates) fExtensionUpdates->Shutdown();
            if (fExtensions) fExtensions->Shutdown();
            if (fExtensionWindows->load() || (fInstaller && fInstaller->HasPendingWork())
                || (fExtensionUpdates && fExtensionUpdates->HasPendingWork())
                || (fExtensions && fExtensions->HasPendingWork())) {
                fWaitingForNativeUI = true;
                SetPulseRate(100000);
                return false;
            }
            if (fInstaller) {
                RemoveHandler(fInstaller.get());
                fInstaller.reset();
            }
            if (fExtensions) {
                RemoveHandler(fExtensions.get());
                fExtensions.reset();
            }
            // After the controller, which may still report to it.
            if (fExtensionUpdates) {
                RemoveHandler(fExtensionUpdates.get());
                fExtensionUpdates.reset();
            }
            if (fPermissionPrompts) {
                fWebKitContext->CancelExtensionPermissionRequests();
                fPermissionPrompts->Shutdown();
                if (fPermissionPrompts->HasOpenWindows()) {
                    fWaitingForNativeUI = true;
                    SetPulseRate(100000);
                    return false;
                }
                RemoveHandler(fPermissionPrompts.get());
                fPermissionPrompts.reset();
            }
            if (fPageWatcher) {
                RemoveHandler(fPageWatcher.get());
                fPageWatcher.reset();
            }
            if (fPrivateContext) EndPrivateSession();
            CancelLeavingDownloads();
            ReleaseRetiredPrivateContexts();
            if (fWebKitContext->HasPendingDownloads() || !fRetiredPrivateContexts.empty()) {
                if (!fCancellingDownloads) {
                    // Paused, they are listed to be resumed the next time.
                    fCancellingDownloads = true;
                    fWebKitContext->PauseAllDownloads();
                }
                fWaitingForNativeUI = true;
                SetPulseRate(100000);
                return false;
            }
            // When Summit quits, clear (#328): waited for briefly, else
            // finished at the next start.
            // The same for what was being cleared already (Clear).
            if (fQuitClearing == QuitClearing::None) StartQuitClearing();
            if (fQuitClearing == QuitClearing::Started || !fClearings.empty() || !fBounceClearings.empty() || !fSiteRanges.empty()) {
                if (!fQuitClearDeadline) fQuitClearDeadline = system_time() + (fSiteRanges.empty() ? 800000 : 5000000);
                if (system_time() < fQuitClearDeadline) {
                    fWaitingForNativeUI = true;
                    SetPulseRate(100000);
                    return false;
                }
                // An older cookie may predate the earliest visit. Never infer
                // which sites are new from history alone if the store timed out.
                fSiteRanges.clear();
                // The rest stays noted, whatever is answered from here on.
                fClearings.clear();
                fSiteNotes.clear();
                // Not the record that goes with the cookies, which has no note.
                for (const auto& [request, since] : fClearBouncesAfter) fBounces.ClearSince(since);
                fBouncesDirty |= !fClearBouncesAfter.empty();
                fClearBouncesAfter.clear();
                fBounceClearings.clear();
            }
            SaveBounces();
            if (fUpdatesThroughTor) {
                summit::SetAppUpdateTor(true); // Wake workers before joining them.
                if (fTor) fTor->Stop();
            }
            summit::LinkPrivacyService::Shared().Stop();
            fForgettingRunner.reset();
            fSyncRunner.reset();
            fMemoryCheck.reset();
            fFreeMemoryRelease.reset();
            be_roster->StopWatching(BMessenger(this));
            BWebKitContext::SetExtensionProxyHandler(nullptr);
            BWebKitContext::SetExtensionPrivacyHandler(nullptr);
            summit::SafeBrowsingService::Shared().Stop();
            summit::ContentBlockerService::Shared().Stop();
            summit::PrivacyStatsService::Shared().Stop();
            SUMMIT_QUIT_TRACE("releasing the engine");
            fWebKitContext->SetContainerListener({});
            summit::Containers::Shared().Sync(nullptr);
            fWebKitContext.reset();
            SUMMIT_QUIT_TRACE("engine released");
            PostMessage(B_QUIT_REQUESTED);
            return false;
        }
        // load_image() workers still need to resume or cancel their helpers
        // and deliver completion on this loop after the context is released.
        if (BWebKitHasPendingNativeUI() || BWebKitHasPendingProcessLaunches()) {
            fWaitingForNativeUI = true;
            fNativeUIExitReady = false;
            SetPulseRate(100000); // Native pulse intervals use 100 ms granularity.
            return false;
        }
        fWaitingForNativeUI = false;
        SetPulseRate(0);
        if (!fNativeUIExitReady) {
            fNativeUIExitReady = true;
            PostMessage(B_QUIT_REQUESTED);
            return false;
        }
        SaveForQuit();
        // What the profile's thread has still to write is written once the
        // application has left the registrar (RunApplication), so that a new
        // start does not wait on a slow disk.
        SUMMIT_QUIT_TRACE("the application quits");
#if SUMMIT_MODERN_WEBKIT
        for (const auto& item : fDownloadListeners) RemoveHandler(item.second.get());
        fDownloadListeners.clear();
        fCaptureIndicator.Remove();
#endif
        return true;
    }
    void QuitForShutdown(BMessage* request)
    {
        SUMMIT_QUIT_TRACE("the system shuts down");
        fShutdownRequest.reset(request);
        // The registrar kills an application that has not quit after three
        // seconds: the windows and tabs are written first.
        std::string error;
        if (fShared && !fShared->Save(error)) std::fprintf(stderr, "Summit: could not save the profile: %s\n", error.c_str());
        // Nobody is there to answer the questions; one still open would
        // keep Summit from quitting.
        fDownloadQuitApproved = true;
        fDownloadPromptPending = false;
        for (auto* question : { &fWindowQuestion, &fDownloadQuestion })
            if (question->IsValid()) question->SendMessage(B_QUIT_REQUESTED);
        PostMessage(B_QUIT_REQUESTED);
    }
#endif
    bool WebKitInitialized() const { return fWebKitInitialized; }
    int ExitStatus() const { return fExitStatus; }
    std::shared_ptr<summit::SharedProfile> Profile() const { return fShared; }
    // Held until the profile's last save, after the application is gone.
    std::unique_ptr<summit::ProfileLock> TakeProfileLock() { return std::move(fProfileLock); }
    const std::filesystem::path& ProfileFolder() const { return fProfile; }
    // Whether Summit was started again while it quit, and with what.
    bool TakeRelaunch(std::vector<std::string>& arguments)
    {
        arguments = std::exchange(fRelaunchArguments, { });
#if SUMMIT_MODERN_WEBKIT
        if (std::exchange(fUpdateRestart, false)) {
            // The new build: this profile, with its windows and tabs.
            arguments.insert(arguments.begin(), {"--profile", fProfile.string(), kRestoreSessionArgument});
            fRelaunch = false;
            return true;
        }
        // Browser profiles (#157): what was started while this profile's
        // Summit quit opens in this profile again.
        if (fRelaunch && !fProfile.empty()) arguments.insert(arguments.begin(), {"--profile", fProfile.string()});
#endif
        return std::exchange(fRelaunch, false);
    }
private:
    // Safe Mode (#628): what is still off, with a button for each.
    void ShowSafeModeNotice()
    {
        const bool session = fShared->KeepingSavedWindows();
        if (!session && !fSafeModeExtensionsOff) return;
        BMessage notice(summit::kWindowNotice);
        std::string text = "Summit started in safe mode: ";
        if (fSafeModeExtensionsOff) text += session ? "extensions are off and the last session was not restored." : "extensions are off.";
        else text += "the last session was not restored.";
        notice.AddString("text", text.c_str());
        if (session) {
            notice.AddString("button", "Restore last session");
            BMessage restoreSession(summit::kSafeModeRestore);
            notice.AddMessage("reply", &restoreSession);
        }
        if (fSafeModeExtensionsOff) {
            notice.AddString("button", "Turn extensions back on");
            BMessage extensions(summit::kSafeModeExtensions);
            notice.AddMessage("reply", &extensions);
        }
        if (auto window = FrontNormalWindow(); window.IsValid()) window.SendMessage(&notice);
    }
    void SafeModeMessage(uint32 what)
    {
        if (what == summit::kSafeModeRestore && fShared->KeepingSavedWindows()) {
            // The windows of the last session, beside the Safe Mode one.
            const auto saved = fShared->SavedWindows();
            fShared->SetKeepSavedWindows(false);
            for (const auto& session : saved) {
                summit::BrowserWindowOptions options;
                options.session = session;
                OpenWindow(options);
            }
#if SUMMIT_MODERN_WEBKIT
            // The windows hold their containers now.
            summit::Containers::Shared().SetHeld(kSavedSessionHolder, {});
#endif
        }
#if SUMMIT_MODERN_WEBKIT
        if (what == summit::kSafeModeExtensions && fSafeModeExtensionsOff) {
            fSafeModeExtensionsOff = false;
            if (fExtensions) fExtensions->Start();
            if (fExtensionUpdates) fExtensionUpdates->Start();
        }
#endif
        ShowSafeModeNotice();
    }
    // The pages opened at every start (#728) but those a restored window has.
    std::vector<std::string> StartPages(const std::vector<summit::WindowSession>& saved)
    {
        if (fRestoreAfterUpdate) return {};
        auto pages = fShared->Read([](const summit::Profile& profile) { return profile.startPages; });
        std::erase_if(pages, [&](const std::string& page) {
            return std::any_of(saved.begin(), saved.end(), [&](const auto& session) {
                return std::any_of(session.tabs.begin(), session.tabs.end(), [&](const auto& tab) { return tab.url == page; });
            });
        });
        return pages;
    }
#if SUMMIT_MODERN_WEBKIT
    // Links the rules send somewhere (#715) leave the start's own pages.
    std::vector<std::string> TakeRoutedLinks()
    {
        std::vector<std::string> routed;
        if (!summit::LinkRules()->Empty() && fURLSource != summit::kRoutedArgument)
            for (const auto& url : fURLs) if (summit::PlaceOfLink(url, fURLSource, true)) routed.push_back(url);
        std::erase_if(fURLs, [&](const auto& url) { return std::find(routed.begin(), routed.end(), url) != routed.end(); });
        return routed;
    }
#endif
    void OpenStartupWindows(const std::string& startupURL)
    {
#if SUMMIT_MODERN_WEBKIT
        const auto routed = fSafeMode ? std::vector<std::string>() : TakeRoutedLinks();
#endif
        // Reopen every window of the last session unless Preferences say to
        // start afresh; pages named at the start open beside them (#94).
        const auto saved = fShared->SavedWindows();
        const bool restore = !fSafeMode && fAutomation.empty()
            && (fRestoreAfterUpdate || fShared->Read([](const summit::Profile& profile) { return profile.restoreSession; }));
        if (fSafeMode) {
            // Safe Mode (#628): one new window; the last session stays saved
            // (written back as it was) until the user restores it.
            fShared->SetKeepSavedWindows(!saved.empty());
            summit::BrowserWindowOptions options;
            options.urls = fURLs;
            OpenWindow(options);
#if SUMMIT_MODERN_WEBKIT
            // Its temporary containers stay for the session (#634).
            std::set<uint32> held;
            for (const auto& session : saved) held.insert(session.containers.begin(), session.containers.end());
            held.erase(0);
            summit::Containers::Shared().SetHeld(kSavedSessionHolder, std::move(held));
#endif
            ShowSafeModeNotice();
        } else if (!fAutomation.empty()) {
            // Started by WebDriver: the session opens its own windows, as
            // Safari's do; a Start Page beside them could take focus (#187).
        } else if (!fPendingWebApps.empty() && fURLs.empty() && !fRestoreAfterUpdate) {
            // Started from a web app's launcher: just the app.
            if (restore) LetSessionWait(saved);
            for (const auto& app : std::exchange(fPendingWebApps, {})) OpenWebApp(app);
            if (fWindows.empty()) {
                summit::BrowserWindowOptions options;
                OpenWindow(options);
            }
        } else if (!startupURL.empty() && fURLs.empty() && !fRestoreAfterUpdate && (saved.empty() || !restore)) {
            summit::BrowserWindowOptions options;
            options.urls = {startupURL};
            TakeLastPlace(options, saved);
            OpenWindow(options);
        } else if (saved.empty() || !restore) {
            summit::BrowserWindowOptions options;
            options.urls = StartPages({});
            options.urls.insert(options.urls.end(), fURLs.begin(), fURLs.end());
            bool elsewhere = false;
#if SUMMIT_MODERN_WEBKIT
            // Only a link that opens in a window of its own, a small one say.
            elsewhere = options.urls.empty() && !routed.empty() && summit::PlaceOfLink(routed.front(), fURLSource, true)->profile.empty();
#endif
            TakeLastPlace(options, saved);
            if (!elsewhere) OpenWindow(options);
        } else {
            // Tabs come back without loading (#728), but not after an
            // update: that start goes on where it was.
            const bool loadNone = !fRestoreAfterUpdate
                && fShared->Read([](const summit::Profile& profile) { return profile.startUnloaded; });
            for (const auto& session : saved) {
                summit::BrowserWindowOptions options;
                options.session = session;
                options.loadNone = loadNone;
                OpenWindow(options);
            }
            for (const auto& url : StartPages(saved)) OpenInNormalWindow(url);
            // An extension's start page: beside the session, not in place of
            // it (#978), and not again when a tab of it is on its site.
            if (!startupURL.empty() && fURLs.empty() && !fRestoreAfterUpdate
                && std::none_of(saved.begin(), saved.end(), [&](const auto& session) {
                    return std::any_of(session.tabs.begin(), session.tabs.end(), [&](const auto& tab) {
                        return tab.url == startupURL || summit::linkprivacy::SameSite(tab.url, startupURL);
                    });
                }))
                OpenInNormalWindow(startupURL);
            // A link opened while Summit was not running (or asked for while
            // the old build quit) goes in a new tab of the window in front,
            // the last one restored; the session keeps its tabs.
            for (const auto& url : fURLs) OpenInNormalWindow(url);
        }
#if SUMMIT_MODERN_WEBKIT
        for (const auto& url : routed) OpenRoutedLink(url, fURLSource);
        // The system may ask for access to saved sign-ins when Summit is
        // first installed or updated. Showing a full-screen window over the
        // keyring prompt leaves the user unable to see what sync awaits.
        summit::vault::Start();
        // Temporary containers (#634) no restored tab holds go.
        ScheduleTemporaryContainersCheck();
        // Browser profiles (#157): the default profile reopens the others
        // whose windows were open when Summit quit.
        if (restore && summit::CurrentProfileID() == summit::BrowserProfiles::kDefaultID) ReopenProfiles();
#endif
        // A damaged profile is said in the window, not in an alert that
        // holds every click until it is answered (#93).
        if (const auto notice = ProfileNotice(); !notice.empty()) {
            BMessage show(summit::kWindowNotice);
            show.AddString("text", notice.c_str());
            std::fprintf(stderr, "Summit: %s (%s)\n", notice.c_str(), fShared->LoadError().c_str());
            if (auto window = FrontNormalWindow(); window.IsValid()) window.SendMessage(&show);
            else if (auto front = FrontWindow(); front.IsValid()) front.SendMessage(&show);
        }
#if SUMMIT_MODERN_WEBKIT
        // First-run setup (#647): over the first window; it asks about
        // Summit's own connections, so the offers below wait for the next
        // start.
        if (fFirstRunPending) {
            BMessage show(summit::kShowFirstRun);
            show.AddBool("first", true);
            if (auto window = FrontNormalWindow(); window.IsValid()) window.SendMessage(&show);
            return;
        }
        // Trackers and ads (#320): the regional list for the system's
        // language is offered in the first window until the user answers
        // (not over a damaged profile's notice: at the next start).
        if (BMessage offer; ProfileNotice().empty() && summit::RegionalOfferNotice(offer))
            if (auto window = FrontNormalWindow(); window.IsValid()) window.SendMessage(&offer);
#endif
        // Summit's own connections (#625): a connection this version added
        // stays off until the user answers, in the first window (the
        // regional offer and a damaged profile's notice come first).
        if (const auto pending = summit::PendingOwnConnections(summit::CurrentOwnConnectionChoices()); !pending.empty()) {
            BMessage notice(summit::kWindowNotice);
            fOwnConnectionsNotice = summit::OwnConnectionsNotice(pending);
            notice.AddString("text", fOwnConnectionsNotice.c_str());
            for (const bool allow : { true, false }) {
                BMessage answer(summit::kOwnConnectionsAnswer);
                answer.AddBool("allow", allow);
                notice.AddString("button", allow ? "Allow" : "Keep off");
                notice.AddMessage("reply", &answer);
            }
            BMessage open(summit::kShowPreferences);
            open.AddString("tab", "privacy");
            notice.AddString("button", "Settings…");
            notice.AddMessage("reply", &open);
            if (auto window = FrontNormalWindow(); window.IsValid()) window.SendMessage(&notice);
        }
    }

#if SUMMIT_MODERN_WEBKIT
    // The first-run setup's choices (#647, FirstRunWindow): Summit's own
    // connections here, the rest as Preferences sends them (their effects
    // are the same), then the connections held until now may start.
    void FirstRunDone(const BMessage& message)
    {
        const bool recommended = message.GetBool("recommended", true);
        summit::firstrun::Choices choices;
        std::string storeURL;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            choices = summit::firstrun::Recommended(profile);
            if (!recommended) {
                choices.ownConnections = message.GetBool("own_connections", true);
                choices.ownConnectionsOff.clear();
                const char* id = nullptr;
                for (int32 i = 0; message.FindString("own_connection_off", i, &id) == B_OK; ++i) choices.ownConnectionsOff.insert(id);
            }
            // Only the connections and "done" here (the rest below).
            auto only = summit::firstrun::Recommended(profile);
            only.ownConnections = choices.ownConnections;
            only.ownConnectionsOff = choices.ownConnectionsOff;
            return summit::firstrun::Apply(profile, only) ? summit::SharedProfile::kSettingsChanged : 0;
        });
        summit::SetOwnConnectionChoices(fShared->Read([](const summit::Profile& profile) { return profile.services; }));
        const bool wasHeld = std::exchange(fFirstRunPending, false);
        summit::HoldOwnConnections(false);
        if (!recommended) {
            BMessage change(summit::kPreferencesChanged);
            if (const char* engine = message.GetString("search_engine", nullptr); engine && *engine)
                change.AddString("search_engine", engine);
            if (const char* level = message.GetString("content_blocking", nullptr); level && *level)
                change.AddString("content_blocking", level);
            change.AddBool("fingerprinting_protection", message.GetBool("fingerprinting", true));
            const std::string passwords = message.GetString("passwords", "summit");
            change.AddBool("save_passwords", passwords == "summit");
            PostMessage(&change);
            for (const auto& manager : summit::firstrun::PasswordManagers())
                if (passwords == manager.id) storeURL = manager.storeURL;
            if (message.GetBool("make_default", false)) {
                std::string error;
                if (summit::MakeDefaultBrowser(error) != B_OK)
                    std::fprintf(stderr, "Summit: could not become the default browser: %s\n", error.c_str());
            }
        }
        SendPreferencesState();
        // The lists a new profile needs, now rather than at their next turn.
        if (wasHeld) {
            summit::ContentBlockerService::Shared().UpdateNow();
            summit::SafeBrowsingService::Shared().UpdateNow();
            summit::LinkPrivacyService::Shared().UpdateNow();
        }
        if (!storeURL.empty()) OpenInNormalWindow(storeURL);
        std::fprintf(stderr, "Summit: first-run setup done (%s)\n", recommended ? "recommended" : "customised");
    }
#endif

    struct WindowRecord {
        BMessenger messenger;
        summit::BrowserWindow* window;
        uint64 key;
        bool privateBrowsing = false;
        // A private window with Tor (#330): privateBrowsing too, but its own session.
        bool tor = false;
        // A web app's window (#75), which links from elsewhere never open in.
        std::string webApp;
        // A pop-up or small window (#716): one page, no place for others.
        bool onePage = false;
    };
    // Most recently active first.
    std::vector<WindowRecord> fWindows;
#if SUMMIT_MODERN_WEBKIT
    summit::SharedTabs fSharedStrip;
    // Do not wait on another looper while holding a window lock. If one
    // is busy the application tries the entire operation on its next turn.
    bool ShareTabs(const BMessage& request, uint64 closing = 0)
    {
        std::vector<summit::BrowserWindow*> windows;
        for (auto& record : fWindows) {
            if (record.privateBrowsing || record.tor || !record.webApp.empty() || record.onePage) continue;
            if (record.messenger.LockTargetWithTimeout(0) != B_OK) {
                for (auto* window : windows) window->Unlock();
                BMessageRunner::StartSending(BMessenger(this), &request, 20000, 1);
                return false;
            }
            windows.push_back(record.window);
        }
        summit::BrowserWindow::ShareTabs(fSharedStrip, windows, request.GetUInt64("source", 0), closing);
        for (auto* window : windows) window->Unlock();
        // A page that couldn't leave its original window must stay open.
        return !closing || !fSharedStrip.Contains(closing);
    }
#endif
    // What the window says about a profile that cannot be saved, while it can't.
    std::string fSavingNotice;
    uint64 fNextWindowKey = 1;
    std::shared_ptr<summit::SharedProfile> fShared;
    std::string fStartURL;
    // The own connections' consent notice shown (#625).
    std::string fOwnConnectionsNotice;
    BMessenger fPreferences;
    bool fQuitting = false;
    bool fRelaunch = false;
    std::vector<std::string> fRelaunchArguments;
    std::vector<uint64> fClosedWhileQuitting;
    std::map<uint64, BMessenger> fDownloads;
    // Downloads whose place was looked at (#954).
    std::set<uint64> fDownloadPlacesSeen;
    // Downloads of the list that lost their connection and are continued by
    // themselves (DownloadLostConnection): tries without new data so far,
    // the bytes there were at the last one, and the timer of the next.
    struct DownloadRetry {
        unsigned attempts = 0;
        uint64 received = 0;
        std::unique_ptr<BMessageRunner> timer;
    };
    std::map<uint64, DownloadRetry> fDownloadRetries;
    bool fDownloadQuitApproved = false;
    bool fDownloadPromptPending = false;
    summit::MemorySaverService fMemorySaver;
    BMessenger fWindowQuestion, fDownloadQuestion;
    // The registrar's quit request of a system shutdown, until Summit quits
    // or a page keeps its window open.
    std::unique_ptr<BMessage> fShutdownRequest;

    BMessenger FrontWindow() const { return fWindows.empty() ? BMessenger() : fWindows.front().messenger; }
    // The most recently active window that is not private.
    BMessenger FrontNormalWindow() const
    {
        return FrontWindow(false, false);
    }
    // The frontmost window that takes tabs.
    BMessenger FrontWindow(bool privateBrowsing, bool tor) const
    {
        for (const auto& window : fWindows)
            if (window.privateBrowsing == privateBrowsing && window.tor == tor && window.webApp.empty() && !window.onePage) return window.messenger;
        return BMessenger();
    }
#if SUMMIT_MODERN_WEBKIT
    // The place the link rules (#715) name; false: it opens as usual.
    bool OpenRoutedLink(const std::string& url, const std::string& source, bool external = true)
    {
        if (source == summit::kRoutedArgument) return false;
        const auto place = summit::PlaceOfLink(url, source, external);
        if (!place) return false;
        if (!place->profile.empty()) {
            std::string error;
            return summit::StartProfile(place->profile, false, error, url) == B_OK;
        }
        if (place->target == summit::routing::Target::Tab) {
            if (auto window = FrontNormalWindow(); window.IsValid()) {
                BMessage open(summit::kNewTab);
                open.AddString("url", url.c_str());
                open.AddUInt32("container", place->container);
                if (place->space.empty()) open.AddBool("external", true);
                else open.AddString("space", place->space.c_str());
                window.SendMessage(&open);
                return true;
            }
        }
        summit::BrowserWindowOptions options;
        options.urls.push_back(url);
        options.container = place->container;
        options.session.space = place->space;
        options.privateBrowsing = place->target == summit::routing::Target::PrivateWindow;
        options.smallWindow = place->target == summit::routing::Target::SmallWindow;
        options.frame = options.smallWindow ? summit::SmallWindowFrame() : CascadedFrame();
        OpenWindow(options);
        return true;
    }
    // From a small window (#716), or a routed link: a tab in a main window of its kind.
    void OpenInMainWindow(const BMessage& request)
    {
        const char* url = request.GetString("url", "");
        summit::BrowserWindowOptions options;
        options.privateBrowsing = request.GetBool("private", false);
        options.tor = request.GetBool("tor", false);
        if (auto window = FrontWindow(options.privateBrowsing || options.tor, options.tor); window.IsValid()) {
            const bool background = request.GetBool("background", false);
            BMessage open(background ? summit::kOpenLinkInNewTab : summit::kNewTab);
            open.AddString("url", url);
            open.AddUInt32("container", request.GetUInt32("container", 0));
            window.SendMessage(&open);
            return;
        }
        options.urls.push_back(url);
        options.container = request.GetUInt32("container", 0);
        options.frame = CascadedFrame();
        OpenWindow(options);
    }
#endif
    // Tabs another device sent (#725) wait in the profile until a window has
    // opened them, also across a restart. The window opens each in the
    // background and says so (SyncTabsCommand). Without one there is a
    // notification (notify) whose click opens it, and the next ordinary
    // window does, so a missed notification loses nothing.
    void OfferSentTabs(bool notify)
    {
        // Without a profile that can be saved they would open every time.
        if (!fShared || !fShared->Writable()) return;
        const auto waiting = fShared->Read([](const summit::Profile& profile) { return profile.sentTabs; });
        if (waiting.empty()) return;
        auto window = FrontNormalWindow();
        for (const auto& sent : waiting) {
            const bool announced = fAnnouncedSentTabs.contains(sent.id);
            if (window.IsValid()) {
                BMessage arrived(summit::kSyncTabsCommand);
                arrived.AddString("action", "arrived");
                arrived.AddString("id", sent.id.c_str());
                arrived.AddString("url", sent.url.c_str());
                arrived.AddString("title", sent.title.c_str());
                arrived.AddString("from", sent.fromName.c_str());
                if (announced || !notify) arrived.AddBool("waited", true);
                window.SendMessage(&arrived);
                continue;
            }
            if (!notify || announced) continue;
            fAnnouncedSentTabs.insert(sent.id);
            BNotification notification(B_INFORMATION_NOTIFICATION);
            notification.SetGroup("Summit");
            notification.SetTitle(("Tab from " + (sent.fromName.empty() ? std::string("another device") : sent.fromName)).c_str());
            notification.SetContent((sent.title.empty() ? sent.url : sent.title).c_str());
            notification.SetMessageID(("summit:tab:" + sent.id).c_str());
            app_info info;
            if (GetAppInfo(&info) == B_OK) {
                notification.SetOnClickFile(&info.ref);
                // The Summit of this profile, not the default one's.
                notification.AddOnClickArg("--profile");
                notification.AddOnClickArg(fProfile.c_str());
                notification.AddOnClickArg(sent.url.c_str());
            }
            notification.Send();
        }
    }
    std::set<std::string> fAnnouncedSentTabs; // ids with a notification
    void OpenInNormalWindow(const std::string& url, bool syncAuthorization = false)
    {
        if (auto window = FrontNormalWindow(); window.IsValid()) {
            BMessage message(summit::kNewTab);
            message.AddString("url", url.c_str());
            if (syncAuthorization) message.AddBool("sync_authorization", true);
            // Its open tab will do (#731).
            else message.AddBool("external", true);
            window.SendMessage(&message);
            return;
        }
        summit::BrowserWindowOptions options;
        options.urls.push_back(url);
        options.frame = CascadedFrame();
        OpenWindow(options);
    }
#if SUMMIT_MODERN_WEBKIT
    status_t ListenForDownloads(const std::shared_ptr<BWebKitContext>& context, bool privateBrowsing, bool tor = false)
    {
        auto listener = std::make_unique<summit::DownloadListener>(privateBrowsing, context,
            [this, tor, session = std::weak_ptr<BWebKitContext>(context)](const BMessage& message, bool isPrivate, bool active) {
                // Each is continued only through the session it began in,
                // and goes to that kind of windows (#330).
                DownloadReceived(message, isPrivate, active, tor, session);
            });
        AddHandler(listener.get());
        const auto status = context->SetDownloadListener(BMessenger(listener.get()));
        if (status != B_OK) { RemoveHandler(listener.get()); return status; }
        fDownloadListeners.emplace(context.get(), std::move(listener));
        return B_OK;
    }
    void DownloadReceived(const BMessage& message, bool privateBrowsing, bool active, bool tor, const std::weak_ptr<BWebKitContext>& session)
    {
        // Cleanup runs on a later application turn, after this listener's
        // callback has returned. A retired private context cannot repopulate
        // either the public profile or a newer private session.
        if (message.what == B_WEBKIT_DOWNLOAD_FINISHED) PostMessage(kReleaseDownloadContexts);
        const uint64 identifier = message.GetUInt64("identifier", 0);
        if (!identifier) return;
        // Nobody asked for what a page looked at out of sight starts (#1376).
        if (BMessenger view; message.FindMessenger("view", &view) == B_OK && summit::PageWatcher::Owns(view)
            && !summit::DownloadList::Default().FindByEngine(identifier)) {
            if (const auto context = session.lock(); context && message.what != B_WEBKIT_DOWNLOAD_FINISHED) context->CancelDownload(identifier);
            return;
        }
        // Of an ended session only the downloads that were running still count.
        if (!active && !summit::DownloadList::Default().FindByEngine(identifier)) {
            if (message.what == B_WEBKIT_DOWNLOAD_STARTED)
                if (const auto ended = session.lock()) ended->CancelDownload(identifier);
            return;
        }
        BMessenger target;
        if (auto found = fDownloads.find(identifier); found != fDownloads.end()) target = found->second;
        if (!target.IsValid()) {
            BMessenger view;
            if (message.FindMessenger("view", &view) == B_OK) target = WindowOf(view);
        }
        // A view may already have closed, or a background extension may have
        // started this download. Choose a window only in its own context.
        if (std::none_of(fWindows.begin(), fWindows.end(), [&](const WindowRecord& window) {
                return window.messenger == target && window.privateBrowsing == privateBrowsing && window.tor == tor;
            })) {
            target = BMessenger();
            for (const auto& window : fWindows) if (window.privateBrowsing == privateBrowsing && window.tor == tor) {
                target = window.messenger;
                break;
            }
        }
        // A container tab's (#634): the containers share the profile's listener.
        uint32 container = 0;
        if (BMessenger view; message.what == B_WEBKIT_DOWNLOAD_STARTED && !privateBrowsing && message.FindMessenger("view", &view) == B_OK)
            container = summit::Containers::Shared().ContainerOf(view);
        if (auto change = summit::DownloadList::Default().Update(message, privateBrowsing, tor, session, active, container); change && fShared) {
            fShared->ChangeHistory(change->container, [&](summit::Profile& records) {
                return change->newVisit ? records.VisitDownload({change->url, change->title}, change->started)
                    : records.SetDownloadTitle(change->url, change->started, change->title);
            }, BMessenger());
            fShared->SaveSoon();
        }
        if (message.what == B_WEBKIT_DOWNLOAD_FINISHED
            && message.GetUInt32("result", B_WEBKIT_DOWNLOAD_FAILED) == B_WEBKIT_DOWNLOAD_SUCCEEDED)
            if (const char* path = message.GetString("path", nullptr); path && *path)
                update_mime_info(path, false, false, B_UPDATE_MIME_INFO_NO_FORCE);
        if (message.what == B_WEBKIT_DOWNLOAD_FINISHED) {
            fDownloads.erase(identifier);
            DownloadLostConnection(message);
        } else fDownloads[identifier] = target;
        if (message.what != B_WEBKIT_DOWNLOAD_PROGRESS) HoldDownloadContainers();
        // Its place is known a little after the start.
        if (const char* path = message.GetString("path", ""); target.IsValid() && fShared && *path && fDownloadPlacesSeen.insert(identifier).second) {
            // The chosen folder is gone or cannot be written to (#954).
            const auto choice = fShared->Read([](const summit::Profile& profile) { return summit::DownloadChoiceOf(profile); });
            if (const auto text = summit::DownloadPlaceNotice(choice, path); !text.empty()) {
                BMessage notice(summit::kWindowNotice);
                notice.AddString("text", text.c_str());
                target.SendMessage(&notice);
            }
        }
        if (message.what == B_WEBKIT_DOWNLOAD_FINISHED) fDownloadPlacesSeen.erase(identifier);
        if (target.IsValid()) {
            BMessage forwarded(message);
            target.SendMessage(&forwarded);
        }
    }
    // One private context serves every private window, as one private session
    // does in other browsers. It lives until the last private window closes.
    std::shared_ptr<BWebKitContext> PrivateContext()
    {
        if (fPrivateContext) return fPrivateContext;
        // Its pages are served by the normal profile's extensions: those
        // allowed in private windows work there with their own saved data.
        auto context = std::make_shared<BWebKitContext>(fWebKitContext);
        auto permissions = SetUpPrivateSession(context);
        if (!permissions) return nullptr;
        if (fPrivateSitePermissions) {
            RemoveHandler(fPrivateSitePermissions.get());
            fPrivateSitePermissions.reset();
        }
        fPrivateSitePermissions = std::move(permissions);
        // Private windows never ask to visit off the record (#345).
        context->SetSitePermission("request-otr", "*", 0);
        fPrivateContext = std::move(context);
        GivePrivateSessionsToBlocker();
        return fPrivateContext;
    }
    // Private and Tor windows block at least at Standard (#463): at Off the
    // blocker's lists are in use while any private or Tor session is open
    // (#559); the normal context's "*" 0 leaves them off for its pages.
    void GivePrivateSessionsToBlocker()
    {
        summit::ContentBlockerService::Shared().SetPrivateSessions(fPrivateContext || fTorContext || !fOffTheRecord.empty());
        // What was answered in windows of a kind goes with the last of them.
        auto end = [](summit::BrowsingKind kind) {
            summit::ContentBlockerService::Shared().WindowsClosed(kind);
            summit::SafeBrowsingService::Shared().WindowsClosed(kind);
        };
        if (!fPrivateContext && fOffTheRecord.empty()) end(summit::BrowsingKind::Private);
        if (!fTorContext) end(summit::BrowsingKind::Tor);
    }
    // Those of every kind of window.
    template<typename Do> void ForSitePermissions(Do run)
    {
        for (auto* service : { fSitePermissions.get(), fPrivateSitePermissions.get(), fTorSitePermissions.get() })
            if (service) run(*service);
        for (const auto& [token, visit] : fOffTheRecord)
            if (visit.permissions) run(*visit.permissions);
    }
    void EndPageQuestions(const BMessenger* page)
    {
        ForSitePermissions([page](auto& service) { service.PageLeft(page); });
    }
    // The name of the loaded extension with this origin, or nothing.
    std::string ExtensionName(const std::string& origin) const
    {
        if (fExtensions)
            for (const auto& entry : fExtensions->Entries())
                if (entry.loaded && entry.baseURL == origin + "/") return entry.installation.name;
        return {};
    }
    // What a private session's context is given (private windows', and an
    // off-the-record visit's, #345): its downloads, the trusted
    // certificates, the profile's refusals, a prompt service of its own (the
    // result) and the private network settings. Nothing when it failed.
    std::unique_ptr<summit::SitePermissionService> SetUpPrivateSession(const std::shared_ptr<BWebKitContext>& context)
    {
        if (context->InitCheck() != B_OK || ListenForDownloads(context, true) != B_OK) return nullptr;
        context->SetKeepFailedDownloads(true);
        GiveDownloadDirectory(*context);
        TrustSavedCertificates(*context);
        // Saved refusals apply in private windows too (#463); what is
        // answered there is forgotten with the session.
        GiveSitePermissions(*context, 1);
        auto permissions = std::make_unique<summit::SitePermissionService>(context, true, fProfile / "Favicons",
            [](const std::string&, const std::string&, std::optional<bool>, int64) { });
        // Private windows keep the profile's refusals (GiveSitePermissions).
        permissions->SetBlockNotifications([this] {
            return fShared->Read([](const summit::Profile& profile) { return profile.blockNotificationRequests; });
        });
        permissions->SetSavedValue([this](const std::string& permission, const std::string& origin) {
            return fShared->Read([&](const summit::Profile& profile) {
                const auto origins = profile.sitePermissions.find(permission);
                if (origins == profile.sitePermissions.end()) return int32(-1);
                const auto found = origins->second.find(origin);
                return found == origins->second.end() || found->second ? int32(-1) : SitePermissionValue(permission, false);
            });
        });
        AddHandler(permissions.get());
        permissions->SetExtensionNames([this](const std::string& origin) { return ExtensionName(origin); });
        context->SetPermissionListener(BMessenger(permissions.get()));
        if (!fPrivateContext && fOffTheRecord.empty()) fPassedScripts[1].clear();
        GiveSessionSettings(*context, true, 0);
        return permissions;
    }
    // The contexts of private sessions: the private windows' and each
    // off-the-record visit's (#345), for the settings they share.
    std::vector<std::shared_ptr<BWebKitContext>> PrivateSessionContexts() const
    {
        std::vector<std::shared_ptr<BWebKitContext>> contexts;
        if (fPrivateContext) contexts.push_back(fPrivateContext);
        for (const auto& [token, visit] : fOffTheRecord) contexts.push_back(visit.context);
        // An ended one whose downloads still run.
        for (const auto& context : fRetiredPrivateContexts)
            if (!fEndedTorSessions.contains(context.get())) contexts.push_back(context);
        return contexts;
    }
    // Off-the-record visits (#345, ui/OffTheRecord.h): a window asks for a
    // session for a tab's visit to a site. Its context is a private one,
    // fresh for each visit (also in a container's tab), with the private
    // windows' settings; the engine keeps its pages on the site.
    void MakeOffTheRecordSession(const BMessage& message)
    {
        BMessenger window;
        if (message.FindMessenger("window", &window) != B_OK) return;
        const std::string site = message.GetString("site", "");
        BMessage ready(summit::kOffTheRecordReady);
        ready.AddInt64("tab", message.GetInt64("tab", 0));
        ready.AddString("url", message.GetString("url", ""));
        ready.AddString("site", site.c_str());
        uint64 token = 0;
        if (!site.empty() && fWebKitContext && !fQuitting) {
            auto context = std::make_shared<BWebKitContext>(fWebKitContext);
            if (auto permissions = SetUpPrivateSession(context)) {
                GiveFingerprintingScriptSites(*context);
                // Its pages keep to the site; another site's is handed back.
                context->SetSitePermission("request-otr", "*", 2);
                context->SetSitePermission("request-otr", site.c_str(), 1);
                // The private session's shield choices for the site, if any.
                if (const auto shieldSite = summit::CrossSiteCookieSite(message.GetString("url", "")); !shieldSite.empty())
                    GiveShieldPolicies(*context, shieldSite, fShared->ShieldChoices(shieldSite, true));
                token = ++fNextOffTheRecord;
                summit::AddOffTheRecordContext(token, context);
                fOffTheRecord.emplace(token, OffTheRecordSession { context, std::move(permissions) });
                GivePrivateSessionsToBlocker();
                ApplyExtensionPrivacy();
                std::fprintf(stderr, "Summit: off-the-record session %llu made\n", static_cast<unsigned long long>(token));
            }
        }
        ready.AddUInt64("token", token);
        window.SendMessage(&ready);
    }
    // A visit ended (its last tab left the site or closed): its cookies,
    // storage and cache go with its context, once its last download has
    // ended, as a private session's do.
    void EndOffTheRecordSession(uint64 token)
    {
        summit::RemoveOffTheRecordContext(token);
        auto found = fOffTheRecord.find(token);
        if (found == fOffTheRecord.end()) return;
        auto session = std::move(found->second);
        fOffTheRecord.erase(found);
        GivePrivateSessionsToBlocker();
        if (auto listener = fDownloadListeners.find(session.context.get()); listener != fDownloadListeners.end())
            listener->second->Deactivate();
        if (session.permissions) RemoveHandler(session.permissions.get());
        SessionDownloadsLeave(session.context);
        fRetiredPrivateContexts.push_back(std::move(session.context));
        ReleaseRetiredPrivateContexts();
        std::fprintf(stderr, "Summit: off-the-record session %llu ended\n", static_cast<unsigned long long>(token));
    }
    // The sites that ask before a visit whether to go off the record: Brave's
    // list (resources/request-otr) and the profile's request-otr.json.
    void GiveRequestOtrSites()
    {
        std::string text;
        app_info info;
        if (GetAppInfo(&info) == B_OK) {
            BFile executable(&info.ref, B_READ_ONLY);
            BResources resources(&executable);
            size_t size = 0;
            if (const auto* bytes = static_cast<const char*>(resources.LoadResource('RAWT', "request-otr", &size)); bytes && size)
                text.assign(bytes, size);
        }
        auto hosts = summit::requestotr::ParseList(text);
        if (std::ifstream file(fProfile / "request-otr.json"); file) {
            std::string own((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            if (own.size() < 4 * 1024 * 1024)
                for (auto& host : summit::requestotr::ParseList(own)) hosts.push_back(std::move(host));
        }
        for (const auto& host : hosts) fWebKitContext->SetSitePermission("request-otr", host.c_str(), 1);
        summit::SetAsksForOffTheRecord(hosts, true);
        std::fprintf(stderr, "Summit: %zu sites offer an off-the-record visit\n", hosts.size());
    }
    // Tor windows (#330): one context for all of them, a session of its own
    // (not the private windows'), without extensions; its traffic goes only
    // to Summit's tor, and to nothing before tor is connected.
    std::shared_ptr<BWebKitContext> TorContext()
    {
        if (fTorContext) return fTorContext;
        auto context = std::make_shared<BWebKitContext>(nullptr, true);
        if (context->InitCheck() != B_OK || ListenForDownloads(context, true, true) != B_OK) return nullptr;
        context->SetKeepFailedDownloads(true);
        GiveSitePermissions(*context, -1);
        GiveFingerprintingScriptSites(*context);
        if (fTorSitePermissions) {
            RemoveHandler(fTorSitePermissions.get());
            fTorSitePermissions.reset();
        }
        fTorSitePermissions = std::make_unique<summit::SitePermissionService>(context, true, fProfile / "Favicons",
            [](const std::string&, const std::string&, std::optional<bool>, int64) { });
        fTorSitePermissions->SetTor(true);
        AddHandler(fTorSitePermissions.get());
        fTorSitePermissions->SetExtensionNames([this](const std::string& origin) { return ExtensionName(origin); });
        context->SetPermissionListener(BMessenger(fTorSitePermissions.get()));
        fTorContext = std::move(context);
        GivePrivateSessionsToBlocker();
        fTorSecret = summit::tor::NewSecret();
        fTorGenerations.clear();
        GiveTorNetworkSettings();
        fTorContext->SetNavigationFilter(summit::LinkPrivacyService::Shared().Filter(true));
        // HTTPS-Only (#343): always in Tor windows (onion sites are exempt).
        fTorContext->SetSitePermission("https-only", "*", 1);
        // Hardened mode (#456): no JIT, WebAssembly, WebGL or WebGPU, as Tor
        // Browser's "Safer" level.
        fTorContext->SetSitePermission("hardened", "*", 1);
        // Tor windows never ask to visit off the record (#345).
        fTorContext->SetSitePermission("request-otr", "*", 0);
        return fTorContext;
    }
    // tor's SOCKS port once it is connected; until then a loopback port
    // nothing listens on (discard), so that every load fails.
    void GiveTorNetworkSettings()
    {
        if (fTorContext) GiveTorNetworkSettings(*fTorContext, fTorSecret, fTorGenerations);
        // Ended sessions whose downloads still run.
        for (const auto& context : fRetiredPrivateContexts)
            if (const auto ended = fEndedTorSessions.find(context.get()); ended != fEndedTorSessions.end())
                GiveTorNetworkSettings(*context, ended->second.first, ended->second.second);
    }
    void GiveTorNetworkSettings(BWebKitContext& context, const std::string& secret, const std::map<std::string, int>& generations)
    {
        uint16 port = 0;
        if (fTor && fTor->Current().phase == summit::TorService::Phase::Ready) port = fTor->Current().socksPort;
        auto json = nlohmann::json::parse(summit::tor::EngineSettingsJSON(port ? port : 9, secret, generations));
        // The preload list only: what a Tor window learns stays in memory (#407).
        if (const auto preload = HSTSPreloadFile(); !preload.empty()) json["hsts"] = {{"preload", preload}};
        json["ct"] = CertificateSettings();
        context.SetNetworkSettings(json.dump().c_str());
    }
    // While only Tor windows are open, what Summit asks for by a schedule waits
    // (#831). Without a window it stays as it was: the last one may have been
    // Tor's.
    void UpdateScheduledConnections() const
    {
        if (!fWindows.empty())
            summit::SetOnlyTorWindows(std::all_of(fWindows.begin(), fWindows.end(), [](const WindowRecord& window) { return window.tor; }));
    }
    bool HasTorWindows() const
    {
        return std::any_of(fWindows.begin(), fWindows.end(), [](const WindowRecord& window) { return window.tor; });
    }
    std::filesystem::path TorSettingsPath() const { return fProfile / "Tor" / "settings.json"; }
    summit::tor::Settings TorSettings() const
    {
        std::ifstream file(TorSettingsPath());
        auto json = nlohmann::json::parse(file, nullptr, false);
        return summit::tor::FromJSON(json.is_discarded() ? nlohmann::json() : json);
    }
    void SaveTorSettings(const summit::tor::Settings& settings)
    {
        std::error_code error;
        std::filesystem::create_directories(TorSettingsPath().parent_path(), error);
        std::filesystem::permissions(TorSettingsPath().parent_path(), std::filesystem::perms::owner_all,
            std::filesystem::perm_options::replace, error);
        const auto temporary = TorSettingsPath().string() + ".tmp";
        {
            std::ofstream file(temporary, std::ios::trunc);
            file << summit::tor::ToJSON(settings).dump(2);
            if (!file.flush()) return;
        }
        std::rename(temporary.c_str(), TorSettingsPath().c_str());
    }
    void GiveUpdateNetworkSettings()
    {
        if (!fUpdatesThroughTor || !fTor) return;
        using Phase = summit::TorService::Phase;
        const auto state = fTor->Current();
        summit::SetAppUpdateTor(true, state.phase == Phase::Ready ? state.socksPort : 0,
            state.phase == Phase::Starting || state.phase == Phase::Connecting);
    }
    void StartTor()
    {
        if (fUpdatesThroughTor) summit::SetAppUpdateTor(true, 0, true);
        if (!fTor) fTor = std::make_unique<summit::TorService>(fProfile, BMessenger(this));
        fTor->Start(TorSettings());
        GiveTorNetworkSettings();
    }
    void StopUnusedTor()
    {
        if (!fTor || fUpdatesThroughTor || HasTorWindows()) return;
        for (const auto& [identifier, session] : fLeavingDownloads)
            if (const auto entry = summit::DownloadList::Default().Find(identifier); entry && entry->tor) return;
        fTor->Stop();
    }
    void EndTorSession()
    {
        fShared->ClearTorSession();
        // Its cookies, cache and storage are only in memory: they go with
        // the context, once its last download has ended; so does tor.
        SessionDownloadsLeave(fTorContext);
        if (!fTorContext) {
            StopUnusedTor();
            return;
        }
        if (auto found = fDownloadListeners.find(fTorContext.get()); found != fDownloadListeners.end()) found->second->Deactivate();
        fEndedTorSessions[fTorContext.get()] = { fTorSecret, fTorGenerations };
        fRetiredPrivateContexts.push_back(std::move(fTorContext));
        GivePrivateSessionsToBlocker();
        ReleaseRetiredPrivateContexts();
        StopUnusedTor();
        fTorGenerations.clear();
        fTorSecret.clear();
    }
    nlohmann::json TorStateJSON() const
    {
        auto state = fTor ? fTor->Current().ToJSON() : summit::TorService::State {}.ToJSON();
        state["installing"] = fTorInstalling;
        state["installError"] = fTorInstallError;
        state["installed"] = !summit::TorService::ComponentDirectory().empty();
        state["settings"] = summit::tor::ToJSON(TorSettings());
        return state;
    }
    void SendTorState(const BMessenger& window) const
    {
        BMessage state(summit::kTorStateChanged);
        state.AddString("state", TorStateJSON().dump().c_str());
        window.SendMessage(&state);
    }
    void ForwardTorState()
    {
        for (const auto& window : fWindows)
            if (window.tor) SendTorState(window.messenger);
        if (fPreferences.IsValid()) SendTorState(fPreferences);
    }
    void TorStateReceived(const BMessage&)
    {
        GiveUpdateNetworkSettings();
        // The engine uses tor's port before any window loads again.
        GiveTorNetworkSettings();
        ForwardTorState();
    }
    // File › New Tor Connection for This Site: new circuits for the page's
    // site (the engine keys them by registrable domain), then the page reloads.
    void NewTorCircuitOnApp(const BMessage& message)
    {
        BMessenger window;
        if (message.FindMessenger("window", &window) != B_OK || !fTorContext) return;
        const std::string host = summit::linkprivacy::HostOf(message.GetString("url", ""));
        if (host.empty()) return;
        fTorGenerations[host] = ++fTorCircuitCounter;
        GiveTorNetworkSettings();
        BMessage reload(summit::kNewTorCircuit);
        reload.AddInt64("reload_tab", message.GetInt64("tab", 0));
        window.SendMessage(&reload);
    }
    // Where the engine looks for dictionaries (TextCheckerHaiku): the
    // profile's Dictionaries folder, then data/hunspell and data/myspell.
    std::vector<std::string> SpellingDirectories() const
    {
        std::vector<std::string> result{(fProfile / "Dictionaries").string()};
        for (auto which : {B_USER_NONPACKAGED_DATA_DIRECTORY, B_USER_DATA_DIRECTORY, B_SYSTEM_NONPACKAGED_DATA_DIRECTORY,
                B_SYSTEM_DATA_DIRECTORY}) {
            BPath path;
            if (find_directory(which, &path) != B_OK) continue;
            result.push_back(std::string(path.Path()) + "/hunspell");
            result.push_back(std::string(path.Path()) + "/myspell");
        }
        return result;
    }
    // The system's preferred languages ("de", "en_AU"), from the Locale
    // preferences' settings (BLocaleRoster is in liblocale, which Summit
    // does not link).
    static std::vector<std::string> SystemLanguages()
    {
        std::vector<std::string> result;
        BPath path;
        BFile file;
        BMessage settings;
        if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) == B_OK && path.Append("Locale settings") == B_OK
            && file.SetTo(path.Path(), B_READ_ONLY) == B_OK && settings.Unflatten(&file) == B_OK) {
            const char* language = nullptr;
            for (int32 i = 0; settings.FindString("language", i, &language) == B_OK && language; ++i)
                result.push_back(language);
        }
        return result;
    }
    // Keep fontconfig's system/user configuration and add Summit's emoji and
    // metric-compatible fonts. FONTCONFIG_FILE is inherited by WebProcess, before Skia creates
    // its font manager. No system font installation or configuration changes.
    bool PrepareBundledFonts()
    {
#if SUMMIT_MODERN_WEBKIT && defined(SUMMIT_WEB_USER)
        // The web processes' account cannot read the profile: the air/OS
        // package installs the fonts and their configuration (which includes
        // the system's) where every account can read them (summit#522).
        const char* packaged = "/boot/system/data/Summit/Fonts/fonts.conf";
        return !access(packaged, R_OK) && !setenv("FONTCONFIG_FILE", packaged, 1);
#else
        app_info info;
        if (GetAppInfo(&info) != B_OK) return false;
        BFile executable(&info.ref, B_READ_ONLY);
        BResources resources(&executable);
        const auto directory = fProfile / "Fonts";
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) return false;
        auto store = [](const std::filesystem::path& path, const void* data, size_t size) {
            if (!data || !size) return false;
            BFile existing(path.c_str(), B_READ_ONLY);
            off_t length = 0;
            bool matches = existing.GetSize(&length) == B_OK && length == static_cast<off_t>(size);
            std::vector<char> chunk(65536);
            for (size_t offset = 0; matches && offset < size;) {
                size_t count = std::min(chunk.size(), size - offset);
                matches = existing.Read(chunk.data(), count) == static_cast<ssize_t>(count)
                    && !std::memcmp(chunk.data(), static_cast<const char*>(data) + offset, count);
                offset += count;
            }
            if (matches) return true;
            const auto temporary = path.string() + ".tmp-" + std::to_string(getpid());
            BFile output(temporary.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
            bool written = output.InitCheck() == B_OK
                && output.Write(data, size) == static_cast<ssize_t>(size) && output.Sync() == B_OK;
            output.Unset();
            if (written && !std::rename(temporary.c_str(), path.c_str())) return true;
            std::remove(temporary.c_str());
            return false;
        };
        // The fonts (11 MB) were read from the executable and compared with
        // the profile's copies at every launch, before the engine started
        // (0.4 s or more from an SD card when cold, #219). The copies are
        // checked the whole way only when this executable (by its time and
        // size) is not the one that wrote them, or a copy's size is wrong.
        constexpr std::pair<const char*, const char*> fonts[] = { { "emoji-font", "Noto-COLRv1.ttf" },
            { "emoji-license", "OFL.txt" }, { "emoji-text-font", "NotoEmoji.ttf" },
            { "emoji-text-license", "NotoEmoji-OFL.txt" },
            { "Liberation-OFL", "Liberation-OFL.txt" },
            { "LiberationMono-Bold", "LiberationMono-Bold.ttf" },
            { "LiberationMono-BoldItalic", "LiberationMono-BoldItalic.ttf" },
            { "LiberationMono-Italic", "LiberationMono-Italic.ttf" },
            { "LiberationMono-Regular", "LiberationMono-Regular.ttf" },
            { "LiberationSans-Bold", "LiberationSans-Bold.ttf" },
            { "LiberationSans-BoldItalic", "LiberationSans-BoldItalic.ttf" },
            { "LiberationSans-Italic", "LiberationSans-Italic.ttf" },
            { "LiberationSans-Regular", "LiberationSans-Regular.ttf" },
            { "LiberationSerif-Bold", "LiberationSerif-Bold.ttf" },
            { "LiberationSerif-BoldItalic", "LiberationSerif-BoldItalic.ttf" },
            { "LiberationSerif-Italic", "LiberationSerif-Italic.ttf" },
            { "LiberationSerif-Regular", "LiberationSerif-Regular.ttf" } };
        std::string stamp;
        {
            struct stat status;
            time_t modified = 0;
            off_t length = 0;
            if (executable.GetStat(&status) == B_OK) {
                modified = status.st_mtime;
                length = status.st_size;
            }
            stamp = std::to_string(modified) + " " + std::to_string(length) + "\n";
        }
        const auto stampPath = directory / "copied-from";
        bool current = [&] {
            std::ifstream stampFile(stampPath);
            std::string previous((std::istreambuf_iterator<char>(stampFile)), std::istreambuf_iterator<char>());
            if (previous != stamp) return false;
            for (const auto& [name, file] : fonts) {
                int32 id = 0;
                size_t size = 0;
                std::error_code sizeError;
                if (!resources.GetResourceInfo('RAWT', name, &id, &size)
                    || std::filesystem::file_size(directory / file, sizeError) != size || sizeError)
                    return false;
            }
            return true;
        }();
        if (!current) {
            for (const auto& [name, file] : fonts) {
                size_t size = 0;
                const void* data = resources.LoadResource('RAWT', name, &size);
                if (!store(directory / file, data, size)) return false;
            }
            std::ofstream(stampPath, std::ios::trunc) << stamp;
        }
        BPath system;
        if (find_directory(B_SYSTEM_SETTINGS_DIRECTORY, &system) != B_OK) return false;
        // A web app launched by Summit inherits this environment too. Remember
        // the original config so its new profile does not include an old
        // profile's generated file (or recursively include itself).
        const char* inherited = std::getenv("SUMMIT_BASE_FONTCONFIG_FILE");
        if (!inherited) inherited = std::getenv("FONTCONFIG_FILE");
        // Else the system's configuration (HaikuPorts' Fontconfig, on R1/beta6
        // and air/OS), and without one the configuration the engine's own
        // Fontconfig carries (lib/summit-webkit/etc/fonts, beside the
        // libWebKit loaded here). Haiku's minimum images (the arm64 nightly,
        // #314) have no Fontconfig: only Summit's emoji fonts were found, so
        // pages showed digits and no letters.
        std::string base = inherited && *inherited ? inherited : std::string(system.Path()) + "/fonts/fonts.conf";
        // Those images' only monospaced font is Noto Mono, which Fontconfig's
        // own aliases do not name (preferred, a strong binding: Skia takes
        // nothing weaker for a generic family).
        std::string extra;
        if (!(inherited && *inherited) && access(base.c_str(), R_OK)) {
            image_info image;
            int32 cookie = 0;
            while (get_next_image_info(B_CURRENT_TEAM, &cookie, &image) == B_OK) {
                const std::filesystem::path library(image.name);
                if (library.filename() != "libWebKit.so.1") continue;
                const auto engine = library.parent_path().parent_path() / "etc/fonts/fonts.conf";
                if (!access(engine.c_str(), R_OK)) {
                    base = engine.string();
                    extra = "<alias><family>monospace</family><prefer><family>Noto Mono</family></prefer></alias>\n";
                }
                break;
            }
        }
        auto xml = [](const std::string& value) {
            std::string escaped;
            for (char c : value) {
                if (c == '&') escaped += "&amp;";
                else if (c == '<') escaped += "&lt;";
                else if (c == '>') escaped += "&gt;";
                else escaped += c;
            }
            return escaped;
        };
        const std::string configuration = "<?xml version=\"1.0\"?>\n"
            "<!DOCTYPE fontconfig SYSTEM \"urn:fontconfig:fonts.dtd\">\n<fontconfig>\n"
            "<include ignore_missing=\"yes\">" + xml(base) + "</include>\n"
            "<dir>" + xml(directory.string()) + "</dir>\n"
            "<alias><family>emoji</family><prefer><family>Noto Color Emoji</family></prefer></alias>\n"
            + extra + "</fontconfig>\n";
        const auto configPath = directory / "fonts.conf";
        if (!store(configPath, configuration.data(), configuration.size())) return false;
        return !setenv("SUMMIT_BASE_FONTCONFIG_FILE", base.c_str(), 1)
            && !setenv("FONTCONFIG_FILE", configPath.c_str(), 1);
#endif
    }
    // Spell checking (#66) with the en_US dictionary Summit carries, copied
    // to the profile's Dictionaries folder, or one installed in data/hunspell:
    // the one chosen in Preferences, else each field/page's language, with
    // the system language as fallback (#110).
    // SUMMIT_SPELLING_LANGUAGES names others first ("de_DE,en_US").
    void ApplySpellChecking()
    {
        const bool enabled = fShared->Read([](const summit::Profile& profile) { return profile.spellChecking; });
        const auto directory = fProfile / "Dictionaries";
        std::error_code error;
        if (enabled) {
            std::filesystem::create_directories(directory, error);
            app_info info;
            if (be_app->GetAppInfo(&info) == B_OK) {
                BFile file(&info.ref, B_READ_ONLY);
                BResources resources(&file);
                for (const char* name : { "en_US.aff", "en_US.dic" }) {
                    const std::string resource = "dictionary-" + std::string(name);
                    const auto target = directory / name;
                    // The copy is checked by size before the resource (0.5 MB)
                    // is read (#219).
                    int32 id = 0;
                    size_t expected = 0;
                    if (resources.GetResourceInfo('RAWT', resource.c_str(), &id, &expected)
                        && std::filesystem::exists(target, error) && std::filesystem::file_size(target, error) == expected) continue;
                    size_t size = 0;
                    const void* data = resources.LoadResource('RAWT', resource.c_str(), &size);
                    if (!data || !size || (std::filesystem::exists(target, error) && std::filesystem::file_size(target, error) == size)) continue;
                    BFile out(target.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
                    if (out.InitCheck() == B_OK) out.Write(data, size);
                }
            }
        }
        const char* override = std::getenv("SUMMIT_SPELLING_LANGUAGES");
        const auto chosen = fShared->Read([](const summit::Profile& profile) { return profile.spellingLanguage; });
        const std::string languages = override ? std::string(override)
            : summit::SpellingLanguages(chosen, SystemLanguages(), summit::SpellingDictionaries(SpellingDirectories()));
        BWebKitSetSpellChecking(enabled, languages.c_str(), directory.c_str(), (directory / "words.txt").c_str(), chosen.empty() && !override);
    }
    // The engine's value of a saved decision: for autoplay, allowed means
    // media play by themselves (0) and blocked that they wait for the user
    // (2); the others are allowed (1) or blocked (0).
    static int32 SitePermissionValue(const std::string& permission, bool allowed)
    {
        if (permission == "autoplay") return allowed ? 0 : 2;
        return allowed ? 1 : 0;
    }
    // Media that start by themselves, for sites without their own choice.
    static int32 AutoplayValue(const std::string& setting)
    {
        return setting == "allow" ? 0 : setting == "block" ? 2 : 1;
    }
    // ---- Link privacy, network settings and forgetting sites (#324-#329, #338) ----
    static constexpr uint32 kExtensionPrivacyChanged = 'epvc';
    static constexpr uint32 kSyncPulse = 'cypl';
    static constexpr uint32 kResumeSync = 'cyrs';
    void ApplySyncedPreferences()
    {
        const auto autoplay = fShared->Read([](const summit::Profile& profile) {
            profile.ApplySearchSettings();
            return AutoplayValue(profile.autoplay);
        });
        for (const auto& context : {fWebKitContext, fPrivateContext, fTorContext})
            if (context) context->SetSitePermission("autoplay", "*", autoplay);
        for (const auto& [token, visit] : fOffTheRecord) visit.context->SetSitePermission("autoplay", "*", autoplay);
        ApplySpellChecking();
        GiveExtensionPrivacyDefaults();
        ApplyExtensionPrivacy();
        GiveNetworkSettings();
        CheckBlockerNotice();
        ResolveContainerRules();
    }
    static constexpr uint32 kExtensionProxyChanged = 'expx', kForgettingPulse = 'fgpl', kInternalForget = 'fgin', kSiteForget = 'fgsi', kSiteStepLate = 'fgsl', kMemoryCheck = 'amem',
        kReleaseFreeMemory = 'rfrm';
    // The choices the navigation filter follows (#324, #326).
    void GiveLinkPrivacyChoices()
    {
        if (!fShared) return;
#ifdef B_WEBKIT_HAS_LINK_ROUTER
        BWebKitView::SetLinkRouter(summit::RoutesPageLink);
#endif
        auto choices = fShared->Read([](const summit::Profile& profile) {
            summit::LinkPrivacyService::Choices choices;
            choices.removeParameters = profile.removeTrackingParameters;
            choices.skipRedirects = profile.skipTrackingRedirects;
            choices.skipAMP = profile.skipAMP;
            choices.bounces = profile.forgetBounceTrackers;
            for (const auto& [site, entry] : profile.siteShields)
                if (entry.linkTrackingKept || entry.off) choices.sitesKept.insert(site);
            return choices;
        });
        summit::LinkPrivacyService::Shared().SetChoices(std::move(choices));
#if SUMMIT_MODERN_WEBKIT
        // Where links open, and names rewritten (#715).
        auto [rules, spaces] = fShared->Read([](const summit::Profile& profile) {
            return std::pair { profile.linkRouting, summit::OrderedSpaces(profile.spaces, profile.spaceContainers) };
        });
        summit::SetLinkRules(std::move(rules), std::move(spaces));
#endif
    }
#if SUMMIT_MODERN_WEBKIT
    // Temporary containers at start (#634): last run's are removed with
    // their data; those the last session's tabs are in, when it is to be
    // restored (or kept, in Safe Mode), are made again, empty, under the
    // same names.
    void PrepareTemporaryContainers()
    {
        auto& containers = summit::Containers::Shared();
        const auto old = fShared->Read([](const summit::Profile& profile) { return profile.temporaryContainers; });
        std::set<uint32> fresh;
        if (!old.empty()) {
            std::vector<BWebKitContainer> engine;
            fWebKitContext->GetContainers(engine);
            const bool keep = fSafeMode || (fAutomation.empty()
                && (fRestoreAfterUpdate || fShared->Read([](const summit::Profile& profile) { return profile.restoreSession; })));
            std::set<uint32> referenced;
            if (keep)
                for (const auto& session : fShared->SavedWindows()) referenced.insert(session.containers.begin(), session.containers.end());
            std::map<uint32_t, uint32_t> remap;
            for (const uint32 id : old) {
                auto found = std::find_if(engine.begin(), engine.end(), [&](const BWebKitContainer& entry) { return entry.identifier == id; });
                if (found == engine.end()) continue;
                uint32 made = 0;
                if (referenced.count(id)
                    && fWebKitContext->CreateContainer(found->name.c_str(), found->color.c_str(), found->icon.c_str(), &made) == B_OK) {
                    remap[id] = made;
                    fresh.insert(made);
                    fTemporaryMade[made] = system_time();
                } else remap[id] = 0;
                if (const status_t removed = fWebKitContext->RemoveContainer(id); removed != B_OK) {
                    std::fprintf(stderr, "Summit: could not remove temporary container %u: %s\n", unsigned(id), std::strerror(removed));
                    // The list could not be saved: still a temporary one, for the next start.
                    if (HasContainer(id)) fresh.insert(id);
                }
            }
            fShared->RemapSavedContainers(remap);
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                profile.temporaryContainers.assign(fresh.begin(), fresh.end());
                return summit::SharedProfile::kSettingsChanged;
            });
        }
        containers.SetTemporary(fresh, BMessenger(this));
    }
    // The website rules with the containers there are now: their names, by
    // which the rules sync, and a container for a rule from another device
    // that waited for one of its name (#683). The navigation filter gets them.
    void ResolveContainerRules()
    {
        std::vector<summit::NamedContainer> containers;
        for (const auto& info : summit::Containers::Shared().List())
            if (!info.temporary) containers.push_back({ info.id, info.name });
        std::vector<summit::ContainerRule> rules;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            const bool changed = summit::ResolveContainerRules(profile.containerRules, containers);
            rules = profile.containerRules;
            return changed ? summit::SharedProfile::kSettingsChanged : 0;
        });
        summit::Containers::Shared().SetRules(std::move(rules));
    }
    bool HasContainer(uint32 container) const
    {
        std::vector<BWebKitContainer> engine;
        if (!fWebKitContext || fWebKitContext->GetContainers(engine) != B_OK) return false;
        return std::any_of(engine.begin(), engine.end(), [&](const BWebKitContainer& entry) { return entry.identifier == container; });
    }
    // The list again; the names containers had go into the profile.
    void SyncContainers()
    {
        auto& containers = summit::Containers::Shared();
        containers.Sync(fWebKitContext);
        // Outside the profile's lock.
        auto names = containers.EarlierNames();
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            if (profile.earlierContainerNames == names) return 0;
            profile.earlierContainerNames = std::move(names);
            return summit::SharedProfile::kSettingsChanged;
        });
    }
    // What is remembered of a container's pages, its closed tabs and what only it used.
    void ForgetContainerRecords(uint32 container)
    {
        fShared->SinceLastVisit().ForgetContainer(container);
        bool closed = false;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            closed = profile.ForgetContainers([&](uint32_t gone) { return gone == container; });
            return closed ? summit::SharedProfile::kClosedSessionsChanged | summit::SharedProfile::kSettingsChanged : 0;
        });
        // The network process empties its file at about the same time and may
        // write that; SharedProfile removes it at the next start.
        std::error_code ignored;
        std::filesystem::remove(NetworkFilesDirectory() / ("hsts-container-" + std::to_string(container) + ".txt"), ignored);
        if (closed && fWebKitContext) fWebKitContext->NotifySessionsChanged();
    }
    // A container that is gone: its rules, the choice of it for new tabs,
    // and its place in the list of temporary ones.
    void ForgetContainer(uint32 container)
    {
        if (!container) return;
        fTemporaryMade.erase(container);
        fShared->ForgetContainerHistory(container);
        ForgetContainerRecords(container);
        std::vector<summit::ContainerRule> rules;
        std::set<uint32> temporary;
        bool wasTemporary = false;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            const auto before = profile.containerRules.size();
            std::erase_if(profile.containerRules, [&](const summit::ContainerRule& rule) { return rule.container == container; });
            bool changed = before != profile.containerRules.size();
            if (profile.newTabContainer == int64_t(container)) {
                profile.newTabContainer = summit::kNewTabsNoContainer;
                changed = true;
            }
            const auto was = profile.temporaryContainers.size();
            std::erase(profile.temporaryContainers, container);
            wasTemporary = was != profile.temporaryContainers.size();
            changed = changed || wasTemporary;
            rules = profile.containerRules;
            temporary.insert(profile.temporaryContainers.begin(), profile.temporaryContainers.end());
            return changed ? summit::SharedProfile::kSettingsChanged : 0;
        });
        summit::Containers::Shared().SetRules(std::move(rules));
        summit::Containers::Shared().SetTemporary(temporary, BMessenger(this));
        // One that the person deleted leaves the copy beside the profile as
        // well, once the windows have closed its tabs.
        if (!wasTemporary) {
            BMessage save(kSaveWithoutContainer);
            fContainerSave = std::make_unique<BMessageRunner>(BMessenger(this), &save, 2000000, 1);
        }
        // Its downloads cannot go on without it.
        for (const auto& entry : summit::DownloadList::Default().AllEntries()) {
            if (entry.container != container) continue;
            if (entry.engine && fWebKitContext) fWebKitContext->CancelDownload(entry.engine);
            else if (entry.CanContinue()) summit::DownloadList::Default().ResumeFailed(entry.identifier, "Its container has been removed");
        }
    }
    // A temporary container stays while a download of its tabs runs, or is
    // paused, also when the last of them has closed.
    void HoldDownloadContainers()
    {
        summit::Containers::Shared().SetHeld(kDownloadsHolder, summit::DownloadList::Default().HeldContainers());
    }
    // A new temporary container (#634): a random name and colour; then
    // the window's message ("then") goes back to it ("reply") with it.
    void NewTemporaryContainer(const BMessage& message)
    {
        BMessenger reply;
        BMessage then;
        if (message.FindMessenger("reply", &reply) != B_OK || message.FindMessage("then", &then) != B_OK) return;
        const uint32 container = MakeTemporaryContainer();
        // None could be made (containers off): New Tab still opens a tab,
        // without one; a page asked for in one does not open elsewhere.
        if (!container && (then.what != summit::kNewTab || then.HasString("url"))) return;
        then.RemoveName("container");
        then.AddUInt32("container", container);
        reply.SendMessage(&then);
    }
    uint32 MakeTemporaryContainer()
    {
        if (!fWebKitContext || fQuitting) return 0;
        std::random_device random;
        // Unlike any other container's name.
        std::set<std::string> names;
        for (const auto& info : summit::Containers::Shared().List()) names.insert(info.name);
        std::string name;
        for (int attempt = 0; attempt < 20 && (name.empty() || names.count(name)); ++attempt) name = summit::TemporaryContainerName(random());
        const std::string color = summit::TemporaryContainerColor(random());
        uint32 container = 0;
        if (const status_t status = fWebKitContext->CreateContainer(name.c_str(), color.c_str(), summit::kTemporaryContainerIcon, &container);
            status != B_OK) {
            std::fprintf(stderr, "Summit: could not make a temporary container: %s\n", std::strerror(status));
            return 0;
        }
        fTemporaryMade[container] = system_time();
        std::set<uint32> temporary;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            profile.temporaryContainers.push_back(container);
            temporary.insert(profile.temporaryContainers.begin(), profile.temporaryContainers.end());
            return summit::SharedProfile::kSettingsChanged;
        });
        auto& containers = summit::Containers::Shared();
        containers.SetTemporary(temporary, BMessenger(this));
        // Its context now, so the window can open the tab at once.
        containers.Sync(fWebKitContext);
        // Unused if the window never opens the tab.
        ScheduleTemporaryContainersCheck();
        return container;
    }
    // The MCP server's "containers" tool.
    void McpContainers(BMessage* message, const nlohmann::json& request)
    {
        using json = nlohmann::json;
        const std::string what = request.value("do", "list");
        const uint32 container = request.value("container", 0u);
        auto ask = [&](const char* manage, std::initializer_list<const char*> strings) {
            BMessage change(summit::kManageContainers);
            change.AddString("action", manage);
            change.AddUInt32("container", container);
            for (const char* key : strings)
                if (request.contains(key)) change.AddString(key, request.value(key, "").c_str());
            ManageContainers(change);
        };
        if (what == "create" || what == "update" || what == "remove") {
            if (what == "create") {
                // Its identifier: the one that is new afterwards.
                std::set<uint32> before;
                for (const auto& info : summit::Containers::Shared().List()) before.insert(info.id);
                ask("create", {"name", "color", "icon"});
                SyncContainers();
                for (const auto& info : summit::Containers::Shared().List())
                    if (!before.count(info.id)) { summit::McpReply(message, {{"container", info.id}}); return; }
                summit::McpReplyError(message, "no container was made (name, color and icon are Firefox's)");
                return;
            }
            fContainerChangeFailed = false;
            ask(what.c_str(), {"name", "color", "icon"});
            if (fContainerChangeFailed) summit::McpReplyError(message, "the containers were not changed (an unknown container, or a full disk)");
            else summit::McpReply(message, {{"ok", true}});
            return;
        }
        if (what == "temporary") {
            const uint32 made = MakeTemporaryContainer();
            if (!made) { summit::McpReplyError(message, "no temporary container was made"); return; }
            BMessage open(summit::kNewTab);
            if (request.contains("url")) open.AddString("url", request.value("url", "").c_str());
            open.AddUInt32("container", made);
            if (auto window = FrontNormalWindow(); window.IsValid()) window.SendMessage(&open);
            summit::McpReply(message, {{"container", made}});
            return;
        }
        if (what == "rule") {
            BMessage change(summit::kManageContainers);
            change.AddString("action", "rule");
            change.AddString("host", request.value("host", "").c_str());
            change.AddUInt32("container", container);
            ManageContainers(change);
        } else if (what == "new_tabs") {
            BMessage change(summit::kManageContainers);
            change.AddString("action", "new_tabs");
            change.AddInt64("value", request.value("value", int64_t(0)));
            ManageContainers(change);
        } else if (what == "check") {
            RemoveUnusedTemporaryContainers();
        } else if (what == "site_choice") {
            BMessage change(summit::kSitePermissionChange);
            change.AddString("permission", request.value("permission", "").c_str());
            change.AddString("origin", request.value("site", "").c_str());
            change.AddInt32("state", request.value("state", -1));
            PostMessage(&change);
            summit::McpReply(message, {{"ok", true}});
            return;
        } else if (what != "list") {
            summit::McpReplyError(message, "do is list, create, update, remove, temporary, rule, new_tabs, check or site_choice");
            return;
        }
        json result = fShared->Read([](const summit::Profile& profile) {
            json rules = json::array();
            // container 0: waits for a container of that name (#683).
            for (const auto& rule : profile.containerRules)
                rules.push_back({{"host", rule.host}, {"container", rule.container}, {"name", rule.name}});
            return json{{"rules", rules}, {"newTabContainer", profile.newTabContainer}, {"temporaryContainers", profile.temporaryContainers}};
        });
        result["containers"] = json::array();
        for (const auto& info : summit::Containers::Shared().List())
            result["containers"].push_back({{"id", info.id}, {"name", info.name}, {"color", info.color}, {"icon", info.icon},
                {"temporary", info.temporary}, {"ownHistory", fShared->HasOwnHistory(info.id)}});
        result["held"] = json::array();
        for (const auto& held : summit::Containers::Shared().Held()) result["held"].push_back(held);
        summit::McpReply(message, result);
    }
    void SaveWithoutContainer()
    {
        if (std::exchange(fContainerSave, nullptr) && fShared) fShared->SaveRemoval();
    }
    void ScheduleTemporaryContainersCheck()
    {
        // A moment later: a tab moved to another window is held again by then.
        BMessage check(kRemoveUnusedTemporaryContainers);
        fTemporaryCheck = std::make_unique<BMessageRunner>(BMessenger(this), &check, 3000000, 1);
    }
    // Temporary containers no tab or closed tab holds any more go, with
    // their data (the engine removes it; contextualIdentities.onRemoved).
    void RemoveUnusedTemporaryContainers()
    {
        fTemporaryCheck.reset();
        // Not while windows are to open with their tabs: at the start, and
        // running in the background (their sessions are kept to reopen).
        if (fQuitting || fBackground || fAwaitingStartupPage || !fWebKitContext) return;
        auto& containers = summit::Containers::Shared();
        const auto temporary = fShared->Read([](const summit::Profile& profile) { return profile.temporaryContainers; });
        // Times in seconds; one made in the last 10 s is kept for now.
        constexpr int64 kGrace = 10;
        const int64 now = system_time() / 1000000;
        std::vector<std::pair<uint32_t, int64_t>> made;
        for (const auto& [id, when] : fTemporaryMade) made.emplace_back(id, when / 1000000);
        const auto unused = summit::UnusedTemporaryContainers(temporary, containers.Held(), made, now, kGrace);
        bool waiting = false;
        for (const auto& [id, when] : made)
            if (!std::count(unused.begin(), unused.end(), id) && now - when < kGrace) waiting = true;
        for (const uint32 id : unused) {
            std::fprintf(stderr, "Summit: removing temporary container %u\n", unsigned(id));
            // B_WEBKIT_CONTAINERS_CHANGED follows: ForgetContainer.
            // On a full disk it stays, with its data, and is tried again.
            if (fWebKitContext->RemoveContainer(id) != B_OK && !HasContainer(id)) ForgetContainer(id);
        }
        // One made a moment ago that no tab holds yet: looked at again.
        if (waiting) ScheduleTemporaryContainersCheck();
    }
    bool ContainersMessage(BMessage* message)
    {
        switch (message->what) {
            case summit::kNewTemporaryContainer: NewTemporaryContainer(*message); return true;
            case summit::kTemporaryContainersCheck: ScheduleTemporaryContainersCheck(); return true;
            case kRemoveUnusedTemporaryContainers: RemoveUnusedTemporaryContainers(); return true;
            case kSaveWithoutContainer: SaveWithoutContainer(); return true;
            case summit::kManageContainers: ManageContainers(*message); return true;
        }
        return false;
    }
    // Preferences › Containers (#634, #635), and the tab menu's Always Open
    // This Site in ▸.
    void ManageContainers(const BMessage& message)
    {
        if (!fWebKitContext) return;
        const std::string action = message.GetString("action", "");
        const uint32 container = message.GetUInt32("container", 0);
        // The engine changes nothing when it cannot save the list (#1056).
        auto report = [&](status_t status) {
            if (status == B_OK) return true;
            fContainerChangeFailed = true;
            std::fprintf(stderr, "Summit: containers: %s failed: %s\n", action.c_str(), std::strerror(status));
            if (action != "create" && !HasContainer(container)) return false;
            const std::string text = std::string("Summit could not ") + (action == "create" ? "create" : action == "remove" ? "delete" : "change")
                + " the container. The disk may be full.";
            (new BAlert("Containers", text.c_str(), "OK", nullptr, nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go(nullptr);
            return false;
        };
        if (action == "create") {
            uint32 made = 0;
            report(fWebKitContext->CreateContainer(message.GetString("name", ""), message.GetString("color", "blue"),
                message.GetString("icon", "circle"), &made));
            // The import (#1364) waits for it, to open tabs in it.
            if (message.IsSourceWaiting()) {
                SyncContainers();
                BMessage reply(B_REPLY);
                reply.AddUInt32("container", made);
                const_cast<BMessage&>(message).SendReply(&reply);
            }
        } else if (action == "update") {
            if (!report(fWebKitContext->UpdateContainer(container, message.GetString("name", nullptr), message.GetString("color", nullptr),
                message.GetString("icon", nullptr)))) return;
            // A temporary container renamed by the user is kept.
            fTemporaryMade.erase(container);
            std::set<uint32> temporary;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                const auto was = profile.temporaryContainers.size();
                std::erase(profile.temporaryContainers, container);
                temporary.insert(profile.temporaryContainers.begin(), profile.temporaryContainers.end());
                return was != profile.temporaryContainers.size() ? summit::SharedProfile::kSettingsChanged : 0;
            });
            summit::Containers::Shared().SetTemporary(temporary, BMessenger(this));
        } else if (action == "remove") {
            report(fWebKitContext->RemoveContainer(container));
        } else if (action == "own_history" || action == "end_own_history") {
            const auto error = action == "own_history" ? fShared->GiveOwnHistory(container)
                : fShared->EndOwnHistory(container, message.GetBool("merge", false));
            if (!error.empty())
                (new BAlert("Containers", ("Summit could not change the container's history: " + error).c_str(), "OK", nullptr, nullptr,
                    B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go(nullptr);
        } else if (action == "rule") {
            const std::string host = summit::ContainerRuleHost(message.GetString("host", ""));
            if (host.empty()) return;
            // Not a temporary container: it would not last.
            if (container && summit::Containers::Shared().IsTemporary(container)) return;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                return summit::SetContainerRule(profile.containerRules, host, container) ? summit::SharedProfile::kSettingsChanged : 0;
            });
            ResolveContainerRules();
        } else if (action == "new_tabs") {
            const int64 value = message.GetInt64("value", summit::kNewTabsNoContainer);
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                if (profile.newTabContainer == value) return 0;
                profile.newTabContainer = value;
                return summit::SharedProfile::kSettingsChanged;
            });
        } else if (action == "sizes" || action == "clear_data") {
            BMessenger reply;
            if (message.FindMessenger("reply", &reply) != B_OK) return;
            const uint64 request = ++fNextContainerDataRequest;
            const bool clearing = action == "clear_data";
            auto& pending = fContainerDataRequests[request];
            pending.reply = reply;
            pending.clearing = clearing;
            constexpr uint32 types = B_WEBKIT_DATA_COOKIES | B_WEBKIT_DATA_CACHE | B_WEBKIT_DATA_LOCAL_STORAGE | B_WEBKIT_DATA_INDEXED_DB
                | B_WEBKIT_DATA_SERVICE_WORKERS;
            std::vector<std::pair<uint32, std::shared_ptr<BWebKitContext>>> stores;
            for (const auto& info : summit::Containers::Shared().List())
                if (auto context = summit::Containers::Shared().Context(info.id); context && (!clearing || info.id == container))
                    stores.emplace_back(info.id, std::move(context));
            pending.remaining = int(stores.size());
            if (stores.empty()) {
                fContainerDataRequests.erase(request);
                if (!clearing) {
                    BMessage none(summit::kContainerDataSizes);
                    reply.SendMessage(&none);
                }
                return;
            }
            for (const auto& [id, context] : stores) {
                const uint64 identifier = kContainerDataTag | (request << 32) | id;
                if (clearing) context->RemoveWebsiteData(types | B_WEBKIT_DATA_TRACKING_RECORDS, BMessenger(this), identifier);
                else context->FetchWebsiteDataSizes(types, BMessenger(this), identifier);
            }
            return;
        }
        SendPreferencesState();
    }
    // The answers of ManageContainers' requests.
    bool ContainerDataAnswered(const BMessage& message)
    {
        const uint64 identifier = message.GetUInt64("identifier", 0);
        if ((identifier & kContainerDataTag) == 0) return false;
        auto found = fContainerDataRequests.find((identifier & ~kContainerDataTag) >> 32);
        if (found == fContainerDataRequests.end()) return true;
        auto& pending = found->second;
        const uint32 container = uint32(identifier);
        uint64 total = 0;
        for (int32 i = 0; message.HasString("site", i); ++i) total += message.GetUInt64("size", i, 0);
        pending.sizes[container] += total;
        if (--pending.remaining > 0) return true;
        const BMessenger reply = pending.reply;
        const bool clearing = pending.clearing;
        const auto sizes = pending.sizes;
        fContainerDataRequests.erase(found);
        if (clearing) {
            // Measured again for the list.
            BMessage again(summit::kManageContainers);
            again.AddString("action", "sizes");
            again.AddMessenger("reply", reply);
            ManageContainers(again);
            return true;
        }
        BMessage answer(summit::kContainerDataSizes);
        for (const auto& [id, size] : sizes) {
            answer.AddUInt32("container", id);
            answer.AddUInt64("size", size);
        }
        reply.SendMessage(&answer);
        return true;
    }
    struct ContainerDataRequest {
        BMessenger reply;
        bool clearing = false;
        int remaining = 0;
        std::map<uint32, uint64> sizes;
    };
    static constexpr uint64 kContainerDataTag = uint64(1) << 62;
    std::map<uint64, ContainerDataRequest> fContainerDataRequests;
    uint64 fNextContainerDataRequest = 0;
#endif
    // "Load Without the Proxy" on the page of a proxy script that cannot be
    // loaded: until the network changes or Summit quits; private windows
    // ask for themselves, and again after the last one closed.
    static std::string ScriptOf(const summit::network::ProxySettings& proxy)
    {
        return proxy.mode != "pac" ? std::string() : proxy.pacScript.empty() ? summit::Trim(proxy.pacURL) : proxy.pacScript;
    }
    void PassScript(summit::network::ProxySettings& proxy, bool privateSession) const
    {
        if (!fPassedScripts[privateSession].count(ScriptOf(proxy))) return;
        proxy = {};
        proxy.mode = "none";
    }
    void ProxyScriptChosen(const BMessage& message)
    {
        const bool privateSession = message.GetBool("private", false);
        const std::string script = message.GetString("script", "");
        if (message.GetBool("without", false) && !script.empty()) {
            // The other kind's choice was made in this network too, or ended.
            const auto network = summit::NetworkIdentity();
            if (network != fPassedScriptsNetwork) for (auto& scripts : fPassedScripts) scripts.clear();
            fPassedScriptsNetwork = network;
            fPassedScripts[privateSession].insert(script);
        }
        // New settings load the script again at once.
        ++fScriptAttempt;
        GiveNetworkSettings();
        for (const auto& record : fWindows)
            if (record.privateBrowsing == privateSession && !record.tor) record.messenger.SendMessage(summit::kProxyScriptAgain);
    }
    // A session's network settings (proxy, secure DNS, GPC, partitioning) and
    // navigation filter: the profile's, a container's own proxy, or an
    // extension's proxy (#329). An explicit private route takes precedence.
    void GiveSessionSettings(BWebKitContext& context, bool privateSession, uint32 container)
    {
        if (!fShared) return;
        const auto& extension = privateSession ? fExtensionPrivateProxy : fExtensionProxy;
        auto choices = fShared->Read([&](const summit::Profile& profile) {
            auto choices = profile.network;
            if (auto found = profile.containerProxies.find(container); container && found != profile.containerProxies.end())
                choices.proxy = found->second;
            if (privateSession && profile.OwnPrivateProxy()) choices.proxy = profile.privateProxy;
            else if (extension) choices.proxy = *extension;
            return choices;
        });
        std::optional<summit::SessionProxyScript> script;
        PassScript(choices.proxy, privateSession);
        if (choices.proxy.mode == "pac") {
            script.emplace();
            script->script = ScriptOf(choices.proxy);
            if (choices.proxy.pacScript.empty()) script->address = script->script;
            if (extension) {
                script->from = summit::network::ProxyScriptFrom::Extension;
                script->name = privateSession ? fExtensionPrivateProxyName : fExtensionProxyName;
            }
        }
        summit::SetSessionProxyScript(&context, script);
        summit::SetSessionProxy(&context, choices.proxy);
        auto json = nlohmann::json::parse(summit::network::EngineSettingsJSON(choices, fNameServers, privateSession, !privateSession && !container));
        if (script) json["proxy"]["attempt"] = fScriptAttempt;
        // HSTS (#407): the profile's and each container's hosts in a file,
        // a private session's in memory only.
        nlohmann::json hsts;
        if (const auto preload = HSTSPreloadFile(); !preload.empty()) hsts["preload"] = preload;
        if (!privateSession)
            hsts["store"] = (NetworkFilesDirectory() / (container ? "hsts-container-" + std::to_string(container) + ".txt" : std::string("hsts.txt"))).string();
        json["hsts"] = hsts;
        json["ct"] = CertificateSettings();
        // The network lock (#419).
        if (!fNetworkPaused.empty()) json["paused"] = fNetworkPaused;
        // Blend in (#472): with fingerprinting protection on, the session's
        // pages see en-US as the only language (navigator.languages, Intl,
        // Accept-Language), as Tor windows do. Translation stays per page.
        if (fShared->Read([&](const summit::Profile& profile) {
                return profile.fingerprintingBlendIn && summit::FingerprintingProtectionInForce(profile, privateSession);
            })) {
            json["blendIn"] = true;
            if (choices.proxy.mode != "pac") {
                const auto zone = choices.proxy.Manual() ? summit::network::ProxyTimeZone(choices.proxy.exitLocation) : fVpnTimeZone;
                if (!zone.empty()) json["timeZone"] = zone;
            }
        }
        context.SetNetworkSettings(json.dump().c_str());
        context.SetNavigationFilter(summit::LinkPrivacyService::Shared().Filter(privateSession, container));
        // HTTPS-Only mode (#343): every site's pages, unless the user went on
        // to a site's http pages (its own 0, BrowserWindow::ContinueOverHttp).
        const bool httpsOnly = fShared->Read([](const summit::Profile& profile) { return profile.httpsOnly; });
        context.SetSitePermission("https-only", "*", httpsOnly ? 1 : -1);
        // Tor sets its own unconditional restriction. Private sessions
        // never learn which hosts are in the regular browsing history.
        if (&context != fTorContext.get()) {
            const bool hardened = fShared->Read([](const summit::Profile& profile) {
                return profile.hardenedEverywhere || profile.hardenUnfamiliar;
            });
            context.SetSitePermission("hardened", "*", hardened ? 1 : -1);
        }
    }
    void UpdateFamiliarHosts()
    {
        if (!fWebKitContext) return;
        auto next = fShared->Read([](const summit::Profile& profile) { return profile.FamiliarHosts(); });
        if (next == fFamiliarHosts) return;
        // Container contexts read their owner's site policies.
        for (const auto& host : fFamiliarHosts)
            if (!next.contains(host)) fWebKitContext->SetSitePermission("hardened", ("/" + host).c_str(), -1);
        for (const auto& host : next)
            if (!fFamiliarHosts.contains(host)) fWebKitContext->SetSitePermission("hardened", ("/" + host).c_str(), 0);
        fFamiliarHosts = std::move(next);
    }
    // The files the network process reads and writes: the HSTS preload list
    // (#407), the HSTS stores, Certificate Transparency's log list (#408),
    // the TLS roots and the CRLSet. On air/OS the network process may only
    // use its data store's folder (restrict_team(), #523), so they live in a
    // folder inside it. Profiles from before kept them in the profile folder:
    // the HSTS stores are moved and the copies of resources removed.
    std::filesystem::path NetworkFilesDirectory()
    {
        const auto directory = fProfile / "WebKit" / "Network";
        if (fNetworkFilesReady) return directory;
        fNetworkFilesReady = true;
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        std::vector<std::filesystem::path> moved, removed;
        for (std::filesystem::directory_iterator it(fProfile, error), end; !error && it != end; it.increment(error)) {
            std::error_code ignored;
            const auto name = it->path().filename().string();
            if (!it->is_regular_file(ignored)) continue;
            if (name == "hsts.txt" || (name.starts_with("hsts-container-") && name.ends_with(".txt"))) moved.push_back(it->path());
            else if (name == "hsts-preload.bin" || name == "ct-logs.cnf" || name == "tls-roots.pem") removed.push_back(it->path());
        }
        for (const auto& path : moved) {
            std::error_code ignored;
            if (!std::filesystem::exists(directory / path.filename(), ignored)) std::filesystem::rename(path, directory / path.filename(), ignored);
        }
        for (const auto& path : removed) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
        return directory;
    }
    std::string HSTSPreloadFile()
    {
        if (!fHSTSPreloadChecked) fHSTSPreload = ResourceFile("hsts-preload", "hsts-preload.bin");
        fHSTSPreloadChecked = true;
        return fHSTSPreload;
    }
    nlohmann::json CertificateSettings()
    {
        if (!fTLSRoots) {
            const char* test = std::getenv("WEBKIT_TLS_CAFILE_PEM");
            fTLSRoots = test && *test ? test : ResourceFile("tls-roots", "tls-roots.pem");
        }
        return { { "logs", CTLogListFile() }, { "roots", *fTLSRoots },
            { "revocations", (NetworkFilesDirectory() / summit::revocations::kFile).string() } };
    }
    std::string CTLogListFile()
    {
        // SUMMIT_CT_LOG_LIST (a testing switch): another list, such as one
        // tools/ct-log-list.py made without an operator or with an old date.
        if (const char* test = std::getenv("SUMMIT_CT_LOG_LIST"); test && *test && !fCTLogListChecked) fCTLogList = test;
        if (!fCTLogListChecked && fCTLogList.empty()) fCTLogList = ResourceFile("ct-logs", "ct-logs.cnf");
        fCTLogListChecked = true;
        return fCTLogList;
    }
    std::string ResourceFile(const char* resource, const char* fileName)
    {
        app_info info;
        if (GetAppInfo(&info) != B_OK) return {};
        BFile executable(&info.ref, B_READ_ONLY);
        BResources resources(&executable);
        size_t size = 0;
        const auto* data = static_cast<const char*>(resources.LoadResource('RAWT', resource, &size));
        if (!data || !size) return {};
        const auto directory = NetworkFilesDirectory();
        const auto path = directory / fileName;
        std::string existing;
        if (std::ifstream in(path, std::ios::binary); in) existing.assign(std::istreambuf_iterator<char>(in), {});
        if (existing.size() != size || std::memcmp(existing.data(), data, size)) {
            const auto temporary = directory / (std::string(fileName) + ".new");
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            if (!out.write(data, size)) return {};
            out.close();
            std::error_code error;
            std::filesystem::rename(temporary, path, error);
            if (error) return {};
        }
        return path.string();
    }
    // The network lock (#419): Proton VPN went down while the lock is on, so
    // every session but Tor's stops loading until it is back, or the user
    // goes on without it (kNetworkLockContinue).
    void WatchVpn()
    {
        if (!fShared) return;
        auto [lock, blendIn] = fShared->Read([](const summit::Profile& profile) {
            return std::pair { profile.vpnNetworkLock, profile.fingerprintingBlendIn };
        });
        if (!lock && !fNetworkPaused.empty()) SetNetworkPaused({});
        const bool watch = lock || blendIn;
        if (watch == fWatchingVpn) return;
        fWatchingVpn = watch;
        if (watch) summit::VpnService::Default().AddListener(BMessenger(this));
        else {
            summit::VpnService::Default().RemoveListener(BMessenger(this));
            fVpnTimeZone.clear();
        }
    }
    void VpnChanged(const BMessage& message)
    {
        if (!fWatchingVpn) return;
        const auto state = summit::VpnService::Default().State();
        auto zone = state.Up() ? summit::network::VpnTimeZone(state.exitCountry, state.city) : std::string();
        if (state.Up() && state.exitCountry.empty()) zone = summit::network::ProtonServerTimeZone(state.server);
        const bool changed = zone != fVpnTimeZone;
        fVpnTimeZone = std::move(zone);
        const auto wasPaused = fNetworkPaused;
        if (state.Up()) {
            fNetworkLockWaived = false;
            if (!fNetworkPaused.empty()) SetNetworkPaused({});
        } else if (message.GetBool("exit_changed", false) && !fNetworkLockWaived
            && fShared->Read([](const summit::Profile& profile) { return profile.vpnNetworkLock; }))
            SetNetworkPaused("Proton VPN is off: Summit paused loading pages until it is connected again.");
        if (changed && wasPaused == fNetworkPaused && fShared->Read([](const summit::Profile& profile) { return profile.fingerprintingBlendIn; }))
            GiveNetworkSettings();
    }
    void SetNetworkPaused(const std::string& reason)
    {
        if (reason == fNetworkPaused) return;
        fNetworkPaused = reason;
        GiveNetworkSettings();
        BMessage notice(summit::kWindowNotice);
        if (!reason.empty()) {
            notice.AddString("text", reason.c_str());
            notice.AddString("button", "Load without VPN");
            BMessage go(kNetworkLockContinue);
            notice.AddMessage("reply", &go);
            notice.AddString("button", "Wait");
            BMessage wait(kNetworkLockWait);
            notice.AddMessage("reply", &wait);
        } else {
            notice.what = summit::kDismissWindowNotice;
        }
        for (int32 i = 0; BWindow* window = WindowAt(i); ++i)
            if (dynamic_cast<summit::BrowserWindow*>(window)) BMessenger(window).SendMessage(&notice);
    }
    // Those of Summit's own requests.
    void GiveAppNetworkSettings()
    {
        fNameServers = summit::SystemNameServers();
        auto choices = fShared->Read([](const summit::Profile& profile) { return profile.network; });
        if (fExtensionProxy) choices.proxy = *fExtensionProxy;
        PassScript(choices.proxy, false);
        summit::SetAppNetwork(choices, fNameServers, fNetworkPaused);
    }
    void GiveNetworkSettings()
    {
        if (!fShared) return;
        UpdateFamiliarHosts();
        GiveAppNetworkSettings();
        if (fWebKitContext) GiveSessionSettings(*fWebKitContext, false, 0);
        for (const auto& context : PrivateSessionContexts()) GiveSessionSettings(*context, true, 0);
        for (const auto& info : summit::Containers::Shared().List())
            if (auto context = summit::Containers::Shared().Context(info.id)) GiveSessionSettings(*context, false, info.id);
    }
    // Preferences › Network, the network side of Privacy and History and
    // Data's clear-on-quit, in a kPreferencesChanged message.
    static bool ReadNetworkPreferences(const BMessage& message)
    {
        for (const char* name : { "global_privacy_control", "partition_network_state", "private_proxy", "proxy_mode", "secure_dns_mode", "has_clear_on_quit",
                 "container_proxy_id" })
            if (message.HasData(name, B_ANY_TYPE)) return true;
        return false;
    }
    static bool ApplyNetworkPreferences(const BMessage& message, summit::Profile& profile)
    {
        if (const char* address = message.GetString("private_proxy", nullptr)) {
            const auto proxy = summit::network::PrivateProxy(address);
            if (!proxy || *proxy == profile.privateProxy) return false;
            profile.privateProxy = *proxy;
            return true;
        }
        auto before = profile.network;
        const auto beforeQuit = std::pair(profile.clearOnQuit, profile.clearFormsOnQuit);
        auto beforeContainers = profile.containerProxies;
        bool flag = false;
        if (message.FindBool("global_privacy_control", &flag) == B_OK) profile.network.gpc = flag;
        if (message.FindBool("partition_network_state", &flag) == B_OK) profile.network.partition = flag;
        auto readProxy = [&](summit::network::ProxySettings& proxy) {
            const char* text = nullptr;
            if (message.FindString("proxy_mode", &text) == B_OK && text
                && (!std::strcmp(text, "system") || !std::strcmp(text, "none") || !std::strcmp(text, "manual") || !std::strcmp(text, "pac")))
                proxy.mode = text;
            if (message.FindString("proxy_pac", &text) == B_OK && text && std::strlen(text) < 4096) {
                proxy.pacURL = summit::Trim(text);
                proxy.pacScript.clear();
            }
            if (proxy.mode == "pac" && proxy.pacURL.empty() && proxy.pacScript.empty()) proxy.mode = "system";
            for (auto [name, field] : { std::pair { "proxy_http", &summit::network::ProxySettings::http },
                     std::pair { "proxy_https", &summit::network::ProxySettings::https },
                     std::pair { "proxy_socks", &summit::network::ProxySettings::socks },
                     std::pair { "proxy_exit", &summit::network::ProxySettings::exitLocation },
                     std::pair { "proxy_bypass", &summit::network::ProxySettings::bypass } })
                if (message.FindString(name, &text) == B_OK && text && std::strlen(text) < 4096) proxy.*field = summit::Trim(text);
            if (message.FindBool("proxy_socks_resolves", &flag) == B_OK) proxy.socksResolves = flag;
        };
        // A container's own proxy (Preferences › Network › Containers), or the profile's.
        if (uint32 container = message.GetUInt32("container_proxy_id", 0)) {
            if (message.GetBool("container_proxy_default", false)) profile.containerProxies.erase(container);
            else {
                auto proxy = profile.containerProxies.count(container) ? profile.containerProxies[container] : profile.network.proxy;
                readProxy(proxy);
                profile.containerProxies[container] = proxy;
            }
        } else
            readProxy(profile.network.proxy);
        const char* text = nullptr;
        if (message.FindString("secure_dns_mode", &text) == B_OK && text
            && (!std::strcmp(text, "off") || !std::strcmp(text, "automatic") || !std::strcmp(text, "provider") || !std::strcmp(text, "custom")))
            profile.network.dns.mode = text;
        if (message.FindString("secure_dns_provider", &text) == B_OK && text && summit::network::FindSecureDNSProvider(text))
            profile.network.dns.provider = text;
        if (message.FindString("secure_dns_nextdns", &text) == B_OK && text && std::strlen(text) < 64)
            profile.network.dns.nextDNSId = summit::Trim(text);
        if (message.FindString("secure_dns_custom", &text) == B_OK && text && std::strlen(text) < 2048)
            profile.network.dns.customURL = summit::Trim(text);
        if (message.GetBool("has_clear_on_quit", false)) {
            profile.clearOnQuit.clear();
            profile.clearFormsOnQuit = message.GetBool("clear_forms_on_quit", profile.clearFormsOnQuit);
            for (int32 i = 0; message.FindString("clear_on_quit", i, &text) == B_OK; ++i)
                if (!std::strcmp(text, "history") || !std::strcmp(text, "cache") || !std::strcmp(text, "cookies") || !std::strcmp(text, "downloads"))
                    profile.clearOnQuit.insert(text);
        }
        return !(before == profile.network) || beforeQuit != std::pair(profile.clearOnQuit, profile.clearFormsOnQuit) || beforeContainers != profile.containerProxies;
    }
    void ExtensionProxyChanged(const BMessage& message)
    {
        for (const bool privateSession : { false, true })
            fReportedProxy[privateSession] = { message.GetString(privateSession ? "private" : "regular", ""),
                message.GetString(privateSession ? "private_extension" : "regular_extension", "") };
        if (ChooseExtensionProxy()) GiveNetworkSettings();
        SendPreferencesState();
    }
    // What the engine reports, or what an extension that does not run yet had
    // set when Summit last ran (core/ExtensionProxyStart.h). True for a change.
    bool ChooseExtensionProxy()
    {
        const auto old = std::make_tuple(fExtensionProxy, fExtensionPrivateProxy, fExtensionProxyName, fExtensionPrivateProxyName, fExtensionProxyFailed);
        for (const bool privateSession : { false, true }) {
            const auto& [text, name] = fReportedProxy[privateSession];
            const auto* saved = summit::network::SavedProxyInForce(fSavedProxies, privateSession, text.empty() ? std::string() : name);
            const auto value = saved ? saved->value : nlohmann::json::parse(text, nullptr, false);
            auto& proxy = privateSession ? fExtensionPrivateProxy : fExtensionProxy;
            proxy = value.is_object() ? summit::network::ProxyFromExtension(value) : std::nullopt;
            (privateSession ? fExtensionPrivateProxyName : fExtensionProxyName) = !proxy ? "" : saved ? saved->name : name;
            if (privateSession) continue;
            fExtensionProxyFailed = proxy && saved && saved->state == summit::network::SavedExtensionProxy::State::Failed;
        }
        return old != std::tie(fExtensionProxy, fExtensionPrivateProxy, fExtensionProxyName, fExtensionPrivateProxyName, fExtensionProxyFailed);
    }
    // At the start, before a page or anything of Summit's own asks for something.
    void ReadSavedExtensionProxies()
    {
        std::vector<summit::InstalledExtension> installed;
        std::string error;
        if (fSafeMode || !fAutomation.empty() || !summit::ExtensionCatalog(fProfile / "Extensions").Load(installed, error)) return;
        for (const auto& extension : installed) {
            if (!extension.enabled) continue;
            auto value = summit::network::SavedProxyValue(nlohmann::json::parse(
                ReadSmallFile(fProfile / "WebKit" / "WebExtensions" / extension.identifier / "State.json"), nullptr, false));
            if (!value.is_object()) continue;
            fSavedProxies.push_back({ extension.name, extension.installationOrder, true, extension.allowPrivateBrowsing, {}, std::move(value) });
            fSavedProxyIDs.push_back(extension.identifier);
        }
        ChooseExtensionProxy();
    }
    // The extensions as they load, fail to, or are turned off or removed.
    void UpdateSavedExtensionProxies()
    {
        if (fSavedProxies.empty() || !fExtensions) return;
        using State = summit::network::SavedExtensionProxy::State;
        for (size_t i = 0; i < fSavedProxies.size(); ++i) {
            auto& saved = fSavedProxies[i];
            const auto& entries = fExtensions->Entries();
            const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.installation.identifier == fSavedProxyIDs[i]; });
            // Not listed yet, before the catalogue is read.
            if (entry == entries.end()) {
                if (fExtensions->IsReady()) saved.enabled = false;
                continue;
            }
            saved.enabled = entry->installation.enabled;
            saved.inPrivate = entry->installation.allowPrivateBrowsing;
            saved.state = entry->loaded ? State::Running : !entry->error.empty() ? State::Failed : State::Waiting;
            // From here on the engine has its value, also when it is turned off and on.
            if (entry->loaded) saved.value = nullptr;
        }
        if (ChooseExtensionProxy()) {
            GiveNetworkSettings();
            SendPreferencesState();
        }
    }
    // Forget when closed (#328) and bounce trackers (#326).
    void StartForgetting()
    {
        const auto text = ReadSmallFile(fProfile / "bounce-sites.json");
        if (!text.empty()) fBounces = summit::forgetting::Bounces::FromJSON(nlohmann::json::parse(text, nullptr, false));
        fBounces.Expire(std::time(nullptr));
        ScheduleForgetting();
        // Memory, for all windows (BrowserWindow::MemoryIsShort()): every
        // 5 s, once for the application rather than once per window (#621).
        BMessage check(kMemoryCheck);
        fMemoryCheck = std::make_unique<BMessageRunner>(BMessenger(this), &check, 5000000);
        // Energy Saver's state from the start (#626).
        UpdateEnergySaver();
        // The screen saver starting locks private and Tor windows (#430).
        be_roster->StartWatching(BMessenger(this), B_REQUEST_LAUNCHED);
    }
    static std::string ReadSmallFile(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file) return {};
        std::stringstream text;
        text << file.rdbuf();
        return text.str().size() > (8 << 20) ? std::string() : text.str();
    }
    void SaveBounces()
    {
        if (!fBouncesDirty) return;
        fBouncesDirty = false;
        const auto path = fProfile / "bounce-sites.json", temporary = fProfile / "bounce-sites.json.new";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file << fBounces.ToJSON().dump();
            if (!file) return;
        }
        std::error_code ignored;
        std::filesystem::rename(temporary, path, ignored);
    }
    // Clear the history or website data: the record of the sites used and
    // passed through, from since on (0: all of it). The sites that still have
    // something stored stay known as used, or their sign-ins would go with
    // the next page that redirects through them; so the engine is asked first.
    // Noted until it is done, as the engine may not answer before Summit has
    // quit. The clearing at a quit has that one's own note.
    // note: the one of a run before, which this goes on with.
    void ClearBounces(int64 since, bool quitting = false, uint64 note = 0)
    {
        if (!fWebKitContext) return;
        since = std::max<int64>(since, 0);
        if (!quitting && !note && fPendingClears) {
            summit::quitclearing::Pending::Clearing noted;
            noted.kinds = { kBounceRecord };
            noted.since = since;
            note = fPendingClears->Started(std::move(noted));
        }
        fBounceClearings[++fNextDataRequest] = { since, quitting, note };
        fStoreRequests.Issue(fNextDataRequest, fWebKitContext, [this](BWebKitContext& context, uint64 identifier) {
            context.FetchWebsiteDataSizes(B_WEBKIT_DATA_COOKIES | B_WEBKIT_DATA_LOCAL_STORAGE | B_WEBKIT_DATA_INDEXED_DB
                | B_WEBKIT_DATA_SERVICE_WORKERS, BMessenger(this), identifier);
        });
    }
    std::set<std::string> OpenSites(int32 kind = 0) const
    {
        std::set<std::string> open;
        if (kind == 0)
            for (const auto& [window, sites] : fOpenSites) open.insert(sites.begin(), sites.end());
        else if (auto other = fOtherOpenSites.find(kind); other != fOtherOpenSites.end())
            for (const auto& [window, sites] : other->second) open.insert(sites.begin(), sites.end());
        return open;
    }
    // Permissions that end (#344): timed answers saved in the profile whose
    // time is up (also while Summit was not running: Profile::Load drops
    // those), and each service's "this visit" ones whose site's tabs closed.
    void EndSitePermissions()
    {
        const int64 now = std::time(nullptr);
        const bool due = fShared->Read([&](const summit::Profile& profile) {
            for (const auto& [permission, untils] : profile.sitePermissionUntil)
                for (const auto& [origin, until] : untils)
                    if (until <= now) return true;
            return false;
        });
        if (due) {
            std::vector<std::tuple<std::string, std::string, bool>> ended;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                ended = profile.DropExpiredSitePermissions(now);
                return ended.empty() ? 0 : summit::SharedProfile::kSettingsChanged;
            });
            for (const auto& [permission, origin, allowed] : ended) {
                if (fWebKitContext) fWebKitContext->SetSitePermission(permission.c_str(), origin.c_str(), -1);
                if (!allowed)
                    for (const auto& context : PrivateSessionContexts()) context->SetSitePermission(permission.c_str(), origin.c_str(), -1);
            }
            if (!ended.empty()) SendPreferencesState();
        }
        if (fSitePermissions) fSitePermissions->EndVisits(OpenSites(0), now);
        if (fPrivateSitePermissions) fPrivateSitePermissions->EndVisits(OpenSites(1), now);
        if (fTorSitePermissions) fTorSitePermissions->EndVisits(OpenSites(2), now);
    }
    void UpdateClosedSites()
    {
        auto open = OpenSites();
        if (fPageWatcher && !fPageWatcher->Site().empty()) open.insert(fPageWatcher->Site());
        fShared->Read([&](const summit::Profile& profile) {
            fClosedSites.Update(open, std::time(nullptr), [&](const std::string& site) {
                auto found = profile.siteShields.find(site);
                const bool kept = found != profile.siteShields.end() && found->second.keepSignedIn;
                const bool marked = found != profile.siteShields.end() && found->second.forgetOnClose;
                return profile.forgetSitesOnClose ? !kept : marked;
            });
            return 0;
        });
    }
    // Removes what sites keep (cookies, storage, caches) from the profile's
    // store and every container's.
    void ForgetSitesData(const std::vector<std::string>& sites, uint32 kind = kInternalForget)
    {
        if (sites.empty() || !fWebKitContext) return;
        // Since Last Visit's pages of the sites are their data too.
        fShared->SinceLastVisit().ForgetSiteData(sites, 0);
        // And whether the user was seen to use them.
        for (const auto& site : sites) fBounces.Remove(site);
        fBouncesDirty = true;
        SaveBounces();
        // The other two are noted already: kSitesToForget, fSiteNotes.
        Clear(kind, { B_WEBKIT_DATA_ALL, sites, 0, {} }, kind == kInternalForget);
    }
    // What the engine is asked to clear, in the profile's store and every
    // container's.
    struct EngineClearing {
        uint32 types = 0;
        std::vector<std::string> sites;     // empty: every site
        int64 since = 0;
        std::vector<std::string> visited;   // with since: the sites visited then
    };
    // Among the kinds of a noted clearing: Summit's own record, not the engine's data.
    static constexpr const char* kBounceRecord = "bounces";
    static constexpr std::pair<const char*, uint32> kDataKinds[] = { { "cookies", B_WEBKIT_DATA_COOKIES }, { "cache", B_WEBKIT_DATA_CACHE },
        { "local-storage", B_WEBKIT_DATA_LOCAL_STORAGE }, { "indexed-db", B_WEBKIT_DATA_INDEXED_DB },
        { "service-workers", B_WEBKIT_DATA_SERVICE_WORKERS }, { "tracking-records", B_WEBKIT_DATA_TRACKING_RECORDS } };
    // Noted for the next start until the engine has answered.
    // The cookies and data of a time range, by site (SiteForgetting.h): what
    // the history says of the sites, and once the engine answered, their
    // cookies' dates and the sites that have data. One decision for the
    // profile and every container.
    struct SiteRange {
        int64 since = 0;
        bool usedBefore = false;
        summit::forgetting::SiteUses uses;
    };
    void ClearSiteRange(const SiteRange& range)
    {
        auto [kept, permissions] = fShared->Read([](const summit::Profile& profile) {
            std::set<std::string> kept;
            for (const auto& [site, shields] : profile.siteShields)
                if (shields.keepSignedIn) kept.insert(site);
            std::vector<std::pair<std::string, std::string>> permissions;
            for (const auto& [permission, origins] : profile.sitePermissions)
                for (const auto& [origin, allowed] : origins) permissions.emplace_back(permission, origin);
            return std::pair(std::move(kept), std::move(permissions));
        });
        const auto sites = summit::forgetting::SitesToClearSince(range.uses, range.since, range.usedBefore, kept);
        for (const auto& [permission, saved] : permissions) {
            if (summit::forgetting::ClearsPermission(sites, saved))
                SaveSitePermission(permission, saved, std::nullopt);
        }
        if (sites.empty()) {
            ClearBounces(range.since);
            BMessage cleared(summit::kDataCleared);
            cleared.AddInt32("kind", summit::kClearSiteDataRequest);
            fPreferences.SendMessage(&cleared);
            return;
        }
        fShared->SinceLastVisit().ForgetSiteData(sites, 0);
        for (const auto& site : sites) fBounces.Remove(site);
        fBouncesDirty = true;
        SaveBounces();
        Clear(summit::kClearSiteDataRequest, { B_WEBKIT_DATA_COOKIES | B_WEBKIT_DATA_CACHE | B_WEBKIT_DATA_LOCAL_STORAGE | B_WEBKIT_DATA_INDEXED_DB
            | B_WEBKIT_DATA_SERVICE_WORKERS | B_WEBKIT_DATA_TRACKING_RECORDS, sites, 0, {} });
        fClearBouncesAfter[fNextDataRequest] = range.since;
    }
    void Clear(uint32 kind, const EngineClearing& clearing, bool note = true)
    {
        fDataRequests[++fNextDataRequest] = kind;
        if (note && fPendingClears) {
            summit::quitclearing::Pending::Clearing noted;
            noted.forget = clearing.types == B_WEBKIT_DATA_ALL;
            if (!noted.forget)
                for (const auto& [name, type] : kDataKinds) if (clearing.types & type) noted.kinds.insert(name);
            noted.sites = { clearing.sites.begin(), clearing.sites.end() };
            noted.visited = { clearing.visited.begin(), clearing.visited.end() };
            noted.since = clearing.since;
            noted.until = std::time(nullptr);
            fClearings[fNextDataRequest] = fPendingClears->Started(std::move(noted));
        }
        IssueClearing(fNextDataRequest, clearing);
    }
    void IssueClearing(uint64 request, const EngineClearing& clearing)
    {
        fStoreRequests.Issue(request, fWebKitContext, [&](BWebKitContext& context, uint64 identifier) {
            if (!clearing.sites.empty())
                context.RemoveWebsiteDataOfSites(clearing.types, clearing.sites, BMessenger(this), identifier);
            // A time range: cookies and caches by their times, the storage of
            // the sites visited then.
            else if (clearing.since > 0)
                context.RemoveWebsiteDataSince(clearing.types, clearing.since, clearing.visited, BMessenger(this), identifier);
            else
                context.RemoveWebsiteData(clearing.types, BMessenger(this), identifier);
        });
    }
    // What failed stays noted: the next start asks again.
    void ClearingAnswered(uint64 request, bool cleared)
    {
        const auto noted = fClearings.find(request);
        if (noted == fClearings.end()) return;
        if (cleared) fPendingClears->Finished(noted->second);
        fClearings.erase(noted);
    }
    void SiteForgotten(const std::string& site)
    {
        const auto noted = fSiteNotes.find(site);
        if (noted == fSiteNotes.end()) return;
        fPendingClears->Finished(noted->second);
        fSiteNotes.erase(noted);
    }
    // The forgetting pulse (#328, #326, #344, #430) ran every 5 s. It now
    // runs when something is due (#621): a closed site's grace time, a timed
    // permission's end, private windows' lock or close time without input,
    // the bounce check (every 10 minutes while sites wait) and the name
    // servers' check (every minute).
    void ScheduleForgetting()
    {
        if (!fShared) return;
        const int64 now = std::time(nullptr);
        int64 due = fLastNameServerCheck + 60;
        if (const int64 closed = fClosedSites.NextDue()) due = std::min(due, closed);
        if (fBounces.WaitingCount()) due = std::min(due, fLastBounceCheck + 600);
        const auto [lockMinutes, closeMinutes, permissionsEnd] = fShared->Read([](const summit::Profile& profile) {
            int64 end = 0;
            for (const auto& [permission, untils] : profile.sitePermissionUntil)
                for (const auto& [origin, until] : untils)
                    if (!end || until < end) end = until;
            return std::tuple { profile.lockPrivateWindowsMinutes, profile.closePrivateWindowsMinutes, end };
        });
        if (permissionsEnd) due = std::min(due, permissionsEnd);
        // Locked spaces (#1377), by the system's time without input.
        if (const int64 lock = LockUnusedSpaces()) due = std::min(due, std::max(lock, now + 5));
        // "This visit" answers end 10 s after their site's last tab closes.
        const std::pair<summit::SitePermissionService*, int> visits[] = {
            { fSitePermissions.get(), 0 }, { fPrivateSitePermissions.get(), 1 }, { fTorSitePermissions.get(), 2 } };
        for (const auto& [service, kind] : visits)
            if (service)
                if (const int64 end = service->NextVisitEnd(OpenSites(kind), now)) due = std::min(due, end);
        if (std::any_of(fWindows.begin(), fWindows.end(), [](const auto& record) { return record.privateBrowsing || record.tor; })) {
            // Looked at again 5 s later at the soonest, as before, while
            // windows asked to close have not yet.
            const int64 idle = idle_time() / 1000000;
            if (closeMinutes > 0) due = std::min(due, now + std::max<int64>(5, int64(closeMinutes) * 60 - idle));
            if (lockMinutes > 0 && !fPrivateLock.IsValid()) due = std::min(due, now + std::max<int64>(5, int64(lockMinutes) * 60 - idle));
        }
        due = std::max(due, now + 1);
        if (fForgettingRunner && fForgettingDue && fForgettingDue <= due) return;
        BMessage pulse(kForgettingPulse);
        fForgettingRunner = std::make_unique<BMessageRunner>(BMessenger(this), &pulse, bigtime_t(due - now) * 1000000, 1);
        fForgettingDue = due;
    }
    // When to look again, 0 without one that is unlocked.
    int64 LockUnusedSpaces()
    {
        int64 next = 0;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            const int64 now = std::time(nullptr);
            if (!summit::spacelock::NextLock(profile)) return 0;
            summit::spacelock::Used(profile, now - idle_time() / 1000000);
            const bool locked = summit::spacelock::LockUnused(profile, now);
            next = summit::spacelock::NextLock(profile);
            return locked ? summit::SharedProfile::kSettingsChanged : 0;
        });
        return next;
    }
    // Sync is serviced when its worker asks (Stores::wake, also when it
    // finishes) or its next automatic sync is due; every second only while
    // it works. It was serviced every 5 s with the forgetting pulse (#621).
    void ScheduleSync()
    {
        fSyncRunner.reset();
        if (fQuitting || !fShared || !fShared->Sync()) return;
        const auto delay = fShared->Sync()->NextPulseDelay();
        if (!delay) return;
        const int64 milliseconds = std::min<int64>(delay->count(), 24LL * 3600 * 1000);
        BMessage pulse(kSyncPulse);
        fSyncRunner = std::make_unique<BMessageRunner>(BMessenger(this), &pulse, milliseconds > 0 ? milliseconds * 1000 : 1000000, 1);
    }
    // Closed and unloaded tabs leave free memory with the allocators of the
    // browser and the network process, which kept it (#620). It is given
    // back 5 s after the last page of a burst goes, at most every 30 s
    // (BWebKitReleaseFreeMemory(); performance.md, 17 December 2026).
    void ScheduleFreeMemoryRelease()
    {
        if (fQuitting) return;
        bigtime_t delay = 5000000;
        if (fLastFreeMemoryRelease) delay = std::max(delay, fLastFreeMemoryRelease + 30000000 - system_time());
        BMessage release(kReleaseFreeMemory);
        fFreeMemoryRelease = std::make_unique<BMessageRunner>(BMessenger(this), &release, delay, 1);
    }
    void ForgettingPulse()
    {
        const int64 now = std::time(nullptr);
        EndSitePermissions();
        // Private and Tor windows lock after the chosen time without input,
        // and close after the longer one (#430).
        const auto [lockMinutes, closeMinutes] = fShared->Read([](const summit::Profile& profile) {
            return std::pair { profile.lockPrivateWindowsMinutes, profile.closePrivateWindowsMinutes };
        });
        const bigtime_t idle = idle_time();
        if (closeMinutes > 0 && idle >= static_cast<bigtime_t>(closeMinutes) * 60 * 1000000) {
            if (std::any_of(fWindows.begin(), fWindows.end(), [](const auto& record) { return record.privateBrowsing || record.tor; })) {
                std::fprintf(stderr, "Summit: closing private windows after %d minutes without input\n", closeMinutes);
                UnlockPrivateWindows(true);
            }
        } else if (lockMinutes > 0 && !fPrivateLock.IsValid() && idle >= static_cast<bigtime_t>(lockMinutes) * 60 * 1000000)
            LockPrivateWindows();
        if (auto due = fClosedSites.Due(now); !due.empty()) {
            // A site open again in another window meanwhile stays.
            const auto open = OpenSites();
            std::erase_if(due, [&](const std::string& site) { return open.count(site) > 0; });
            for (const auto& site : due) std::fprintf(stderr, "Summit: forgetting %s (its last tab closed)\n", site.c_str());
            ForgetSitesData(due);
        }
        // The system's name servers decide automatic secure DNS: a network
        // or VPN change is followed within a minute.
        if (now - fLastNameServerCheck >= 60) {
            fLastNameServerCheck = now;
            if (summit::SystemNameServers() != fNameServers) GiveNetworkSettings();
        }
        if (now - fLastBounceCheck >= 600) {
            fLastBounceCheck = now;
            fBounces.Expire(now);
            fBouncesDirty = true;
            const bool enabled = fShared->Read([](const summit::Profile& profile) { return profile.forgetBounceTrackers; });
            if (enabled && fWebKitContext) {
                auto used = fShared->Read([](const summit::Profile& profile) {
                    std::set<std::string> sites(profile.crossSiteCookieSites.begin(), profile.crossSiteCookieSites.end());
                    for (const auto& [site, entry] : profile.siteShields)
                        if (entry.keepSignedIn) sites.insert(site);
                    return sites;
                });
                used.merge(OpenSites());
                for (const auto& site : fBounces.DueUnused(now, used)) {
                    // Tracking prevention's own record of the user's clicks
                    // and keys in the site's pages (a sign-in provider).
                    fWebKitContext->HadUserInteraction(site.c_str(), [this, site](bool interacted) {
                        const int64 when = std::time(nullptr);
                        fBouncesDirty = true;
                        if (interacted) {
                            fBounces.Interacted(site, when);
                            return;
                        }
                        fBounces.Forgotten(site);
                        std::fprintf(stderr, "Summit: forgetting %s (a site only bounced through)\n", site.c_str());
                        ForgetSitesData({ site });
                    });
                }
            }
        }
        SaveBounces();
    }
    // Forget This Site… (#328): all the site keeps, its history and typed
    // values, and its permissions and protection choices. Saved passwords
    // stay (they are not site data).
    // Forget This Site: its pages end in every window, then what is kept of
    // them for Back and its workers, then its data; its tabs load again last.
    // One site at a time.
    void BeginSiteStep(int32 step)
    {
        fSiteStep = step;
        BMessage message(summit::kSiteStep);
        message.AddInt32("step", step);
        message.AddUInt64("token", ++fSiteToken);
        message.AddString("site", fSitesToStop.front().c_str());
        if (step == summit::kSiteProcesses) fSiteProcesses.clear();
        for (const int32 process : fSiteProcesses) message.AddInt32("process", process);
        fSiteWindows.clear();
        for (const auto& record : fWindows)
            if (!record.privateBrowsing && record.messenger.SendMessage(&message) == B_OK) fSiteWindows.push_back(record.messenger);
        if (step == summit::kSiteStart) return;
        // A window that is busy, or closes, is not waited for.
        BMessage late(kSiteStepLate);
        late.AddUInt64("token", fSiteToken);
        fSiteTimer = std::make_unique<BMessageRunner>(BMessenger(this), &late, fSiteWindows.empty() ? 1 : 2000000, 1);
    }
    void SiteStepAnswered(const BMessage& message)
    {
        if (fSitesToStop.empty() || message.GetUInt64("token", 0) != fSiteToken) return;
        int32 process = 0;
        for (int32 i = 0; message.FindInt32("process", i, &process) == B_OK; ++i) fSiteProcesses.insert(process);
        if (message.what != kSiteStepLate) {
            BMessenger window;
            message.FindMessenger("window", &window);
            std::erase(fSiteWindows, window);
            if (!fSiteWindows.empty()) return;
        }
        fSiteTimer.reset();
        ++fSiteToken;
        if (fSiteStep == summit::kSiteProcesses) BeginSiteStep(summit::kSiteStop);
        else NextSiteStep();
    }
    void NextSiteStep()
    {
        if (fSitesToStop.empty()) return;
        const std::vector<std::string> sites { fSitesToStop.front() };
        const int32 step = ++fSiteStep;
        const auto issue = [&](const std::function<void(BWebKitContext&, uint64)>& request) {
            fDataRequests[++fNextDataRequest] = kSiteForget;
            fStoreRequests.Issue(fNextDataRequest, fWebKitContext, request);
        };
        if (fWebKitContext && step == summit::kSiteStop + 1) {
            // The engine lets go of the pages it keeps for Back only as a
            // whole: with the caches, here for a time in which nothing was
            // stored.
            const int64 later = std::time(nullptr) + 1;
            issue([&](BWebKitContext& context, uint64 identifier) {
                context.RemoveWebsiteDataSince(B_WEBKIT_DATA_CACHE, later, { }, BMessenger(this), identifier);
            });
        } else if (fWebKitContext && step == summit::kSiteStop + 2) {
            issue([&](BWebKitContext& context, uint64 identifier) {
                context.RemoveWebsiteDataOfSites(B_WEBKIT_DATA_SERVICE_WORKERS, sites, BMessenger(this), identifier);
            });
        } else if (fWebKitContext && step == summit::kSiteStop + 3) ForgetSitesData(sites, kSiteForget);
        else {
            BeginSiteStep(summit::kSiteStart);
            fSitesToStop.pop_front();
            if (std::find(fSitesToStop.begin(), fSitesToStop.end(), sites.front()) == fSitesToStop.end()) SiteForgotten(sites.front());
            if (!fSitesToStop.empty()) BeginSiteStep(summit::kSiteProcesses);
        }
    }
    void ForgetSite(const std::string& host, bool privateWindow)
    {
        // The shield names the page's host ("mail.example.com"); its data,
        // history and exceptions are kept by site (example.com), and all of
        // the site's go, as in Firefox's Forget About This Site (#407: its
        // HSTS entries were left behind).
        const std::string site = summit::RegistrableDomain(host);
        if (site.empty()) return;
        fSitesToStop.push_back(site);
        // A private window's sites are written nowhere.
        if (!privateWindow && fPendingClears && !fSiteNotes.contains(site)) {
            summit::quitclearing::Pending::Clearing noted;
            noted.forget = true;
            noted.sites = { site };
            noted.until = std::time(nullptr);
            fSiteNotes[site] = fPendingClears->Started(std::move(noted));
        }
        if (fSitesToStop.size() == 1) BeginSiteStep(summit::kSiteProcesses);
        fShared->ForgetSiteHistory(site, BMessenger());
        std::vector<std::string> forgottenHosts;
        std::set<std::string> shieldHosts { host, site };
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            auto ofSite = [&](const std::string& key) {
                if (summit::RegistrableDomain(key) != site) return false;
                shieldHosts.insert(key);
                return true;
            };
            bool changed = std::erase_if(profile.siteShields, [&](const auto& entry) { return ofSite(entry.first); }) > 0;
            changed |= std::erase_if(profile.crossSiteCookieSites, ofSite) > 0;
            changed |= std::erase_if(profile.contentBlockingOff, ofSite) > 0;
            changed |= std::erase_if(profile.fingerprintingOff, ofSite) > 0;
            // Its certificate exceptions too (#409).
            changed |= std::erase_if(profile.trustedCertificates, [&](const auto& certificate) {
                if (summit::RegistrableDomain(certificate.host) != site) return false;
                forgottenHosts.push_back(certificate.host);
                return true;
            }) > 0;
            for (auto& [permission, origins] : profile.sitePermissions)
                changed |= std::erase_if(origins, [&](const auto& entry) { return summit::RegistrableDomain(entry.first) == site; }) > 0;
            return changed ? summit::SharedProfile::kSettingsChanged | summit::SharedProfile::kShieldsChanged : 0;
        });
        for (const auto& context : { fWebKitContext, fPrivateContext, fTorContext })
            if (context)
                for (const auto& host : forgottenHosts) context->ForgetServerCertificates(host.c_str());
        for (const auto& context : { fWebKitContext, fPrivateContext, fTorContext })
            if (context)
                for (const char* policy : { "content-blocker", "cross-site-cookies", "fingerprinting", "cookie-notices", "annoyances",
                         "javascript", "https-only", "hardened" })
                    for (const auto& name : shieldHosts)
                        context->SetSitePermission(policy, name.c_str(), -1);
        // Its own user agent (#639) and web fonts.
        for (const auto& context : { fWebKitContext, fPrivateContext })
            if (context)
                for (const auto& name : shieldHosts) context->SetSiteUserAgent(name.c_str(), nullptr);
        {
            auto [webFonts, fontSites] = fShared->Read([](const summit::Profile& profile) {
                return std::make_pair(profile.webFonts, profile.WebFontSites());
            });
            summit::ContentBlockerService::Shared().SetWebFonts(webFonts, fontSites);
        }
        fBounces.Remove(site);
        fBouncesDirty = true;
        SaveBounces();
        // Its zoom, handlers, statistics, icons, downloads and the profile's
        // backup copies (#425, #426).
        fShared->ForgetSite(site, BMessenger());
        const auto ofSite = [&](const summit::DownloadList::Entry& entry) {
            return summit::RegistrableDomain(entry.url) == site || summit::RegistrableDomain(entry.requestURL) == site;
        };
        for (const auto& entry : summit::DownloadList::Default().AllEntries())
            if (entry.state == summit::DownloadStatus::State::Paused && ofSite(entry)) summit::DownloadList::Default().Discard(entry.identifier);
        for (const auto& [privateBrowsing, tor] : { std::pair(false, false), std::pair(true, false), std::pair(true, true) })
            summit::DownloadList::Default().ClearFinished(privateBrowsing, tor, ofSite);
        HoldDownloadContainers();
        GiveLinkPrivacyChoices();
        SendPreferencesState();
    }
    // When Summit quits, clear (#328): history and downloads at once; the
    // engine's data (and the sites whose tabs closed in the grace period)
    // within the quit's budget. What was not cleared then, or after a crash
    // all of it, goes at the next start (#819, core/QuitClearing.h).
    bool StartQuitClearing()
    {
        if (fQuitClearing != QuitClearing::None || !fShared || !fWebKitContext) return false;
        fQuitClearing = QuitClearing::Done;
        const auto work = fShared->Read([this](const summit::Profile& profile) {
            if (fQuitNote) fQuitNote->Keep(profile);
            return summit::quitclearing::WorkOf(profile);
        });
        auto waiting = fClosedSites.Due(std::numeric_limits<int64>::max());
        if (!waiting.empty()) {
            std::ofstream file(fProfile / kSitesToForget, std::ios::binary | std::ios::trunc);
            file << nlohmann::json(waiting).dump();
        }
        // Forget This Site was still ending pages; its sites are noted.
        waiting.insert(waiting.end(), fSitesToStop.begin(), fSitesToStop.end());
        fSitesToStop.clear();
        if (work.choices.empty() && waiting.empty()) return false;
        if (!ClearNow(work, waiting)) {
            ClearingDone();
            return false;
        }
        fQuitClearing = QuitClearing::Started;
        fQuitClearDeadline = system_time() + 800000;
        return true;
    }
    // False when the engine has nothing to clear.
    bool ClearNow(const summit::quitclearing::Work& work, const std::vector<std::string>& sites)
    {
        if (work.Has("history")) fShared->ClearHistory(BMessenger());
        if (work.Has("forms")) {
            fShared->ClearForms(0);
            fShared->FlushForms(); // before the note of it goes
        }
        if (work.Has("downloads")) summit::DownloadList::Default().ClearFinished(false);
        const uint32 types = summit::forgetting::QuitDataTypes(work.choices);
        if (types || !sites.empty()) IssueQuitClearing({ { "types", types }, { "kept", work.kept }, { "sites", sites } });
        if (work.Has("history") || (types & B_WEBKIT_DATA_COOKIES)) {
            // Last, when the engine has cleared what it was asked to.
            fQuitClearBounces = true;
            if (!fQuitClearRemaining) {
                ++fQuitClearRemaining;
                QuitClearingAnswered();
            }
        }
        return fQuitClearRemaining;
    }
    void IssueQuitClearing(const nlohmann::json& pending)
    {
        const uint32 types = pending.value("types", 0u);
        std::vector<std::string> sites = pending.value("sites", std::vector<std::string>());
        std::set<std::string> kept = pending.value("kept", std::set<std::string>());
        // A quit right after the start: what that clears counts too.
        if (!fLeftOver) {
            fQuitClearRemaining = 0;
            fQuitClearFailed = false;
        }
        if (!sites.empty()) {
            ++fQuitClearRemaining;
            ForgetSitesData(sites, kQuitClearing);
        }
        if (!types) return;
        // Since Last Visit's pages go with the cookies (the kept sites' stay).
        if (types & B_WEBKIT_DATA_COOKIES)
            fShared->SinceLastVisit().ForgetSiteData({}, 0, std::vector<std::string>(kept.begin(), kept.end()));
        ++fQuitClearRemaining;
        if (kept.empty()) {
            fDataRequests[++fNextDataRequest] = kQuitClearing;
            fStoreRequests.Issue(fNextDataRequest, fWebKitContext, [&](BWebKitContext& context, uint64 identifier) {
                context.RemoveWebsiteData(types, BMessenger(this), identifier);
            });
        } else {
            // The sites kept signed in keep theirs: which sites have data first.
            fQuitClearTypes = types;
            fQuitClearKept = kept;
            fQuitSizesKey = ++fNextDataRequest;
            fStoreRequests.Issue(fQuitSizesKey, fWebKitContext, [this, types](BWebKitContext& context, uint64 identifier) {
                context.FetchWebsiteDataSizes(types, BMessenger(this), identifier);
            });
        }
    }
    void QuitClearingAnswered()
    {
        if (fQuitClearRemaining && --fQuitClearRemaining) return;
        if (std::exchange(fQuitClearBounces, false)) {
            ++fQuitClearRemaining;
            ClearBounces(0, true);
            return;
        }
        ClearingDone();
    }
    void ClearingDone()
    {
        // What failed stays noted: the next start tries it again.
        const bool failed = std::exchange(fQuitClearFailed, false);
        std::error_code ignored;
        if (failed && fPendingClears) {
            // The next starts try these with the other clearings, and count.
            const auto sites = nlohmann::json::parse(ReadSmallFile(fProfile / kSitesToForget), nullptr, false);
            summit::quitclearing::Pending::Clearing clearing;
            clearing.forget = true;
            if (sites.is_array())
                for (const auto& site : sites)
                    if (site.is_string() && !site.get_ref<const std::string&>().empty()) clearing.sites.insert(site.get<std::string>());
            if (!clearing.sites.empty()) fPendingClears->Started(std::move(clearing));
        }
        if (!failed || fPendingClears) std::filesystem::remove(fProfile / kSitesToForget, ignored);
        fLeftOver = false;
        if (fQuitClearing != QuitClearing::None) {
            if (failed) {
                fSiteNotes.clear();
                fQuitClearing = QuitClearing::Done;
                return;
            }
            if (fQuitNote) fQuitNote->End();
            while (!fSiteNotes.empty()) SiteForgotten(std::string(fSiteNotes.begin()->first));
            fQuitClearing = QuitClearing::Done;
            return;
        }
        if (!failed) fShared->Read([this](const summit::Profile& profile) { if (fQuitNote) fQuitNote->Cleared(profile); });
        StopHolding();
    }
    // At the start: the note of what is to be cleared, from here on, and what
    // the last run left over.
    void ClearLeftOver()
    {
        const auto path = fProfile / "clear-on-quit.json";
        auto sites = nlohmann::json::parse(ReadSmallFile(fProfile / kSitesToForget), nullptr, false);
        // A version before #819 noted the engine's types, and the sites here.
        if (const auto old = nlohmann::json::parse(ReadSmallFile(path), nullptr, false); old.is_object() && old.contains("types")
            && old["types"].is_number_unsigned()) {
            auto choices = nlohmann::json::array();
            for (const char* choice : { "cookies", "cache" }) {
                const uint32 types = summit::forgetting::QuitDataTypes({ choice });
                if ((old["types"].get<uint32>() & types) == types) choices.push_back(choice);
            }
            if (!sites.is_array()) sites = old.value("sites", nlohmann::json::array());
            std::ofstream(path, std::ios::binary | std::ios::trunc) << nlohmann::json { { "choices", choices },
                { "kept", old.value("kept", nlohmann::json::array()) } }.dump();
        }
        fQuitNote.emplace(path);
        const auto left = fShared->Read([this](const summit::Profile& profile) { return fQuitNote->Begin(profile); });
        std::vector<std::string> waiting;
        if (sites.is_array())
            for (const auto& site : sites) if (site.is_string()) waiting.push_back(site.get<std::string>());
        // What it was asked to clear, and ended before that was done.
        fPendingClears.emplace(fProfile / "clear-at-start.json");
        auto unfinished = fPendingClears->Left();
        // Of a history that was cleared: only what the redirects went through.
        for (auto item = unfinished.begin(); item != unfinished.end();) {
            if (!item->second.kinds.contains(kBounceRecord)) { ++item; continue; }
            ClearBounces(item->second.since, false, item->first);
            item = unfinished.erase(item);
        }
        fClearingGivenUp = fQuitNote->GivenUp() || !fPendingClears->GivenUp().empty();
        if (!left && waiting.empty() && unfinished.empty()) return;
        std::fprintf(stderr, "Summit: clearing what the last run was to clear\n");
        fLeftOver = true;
        for (const auto& [number, clearing] : unfinished) {
            EngineClearing again { clearing.forget ? B_WEBKIT_DATA_ALL : 0, { clearing.sites.begin(), clearing.sites.end() }, clearing.since,
                { clearing.visited.begin(), clearing.visited.end() } };
            for (const auto& [name, type] : kDataKinds) if (clearing.kinds.contains(name)) again.types |= type;
            // Another version's kinds, or sites to keep, which this one never notes.
            if (!again.types || !clearing.kept.empty()) {
                fPendingClears->Finished(number);
                continue;
            }
            ++fQuitClearRemaining;
            fDataRequests[++fNextDataRequest] = kQuitClearing;
            fClearings[fNextDataRequest] = number;
            if (again.sites.empty() && (again.types & B_WEBKIT_DATA_COOKIES)) fClearBouncesAfter[fNextDataRequest] = again.since;
            IssueClearing(fNextDataRequest, again);
        }
        if (!ClearNow(left.value_or(summit::quitclearing::Work {}), waiting)) {
            ClearingDone();
            return;
        }
        fHoldForClearing = true;
        BMessage due(kLeftOverDue);
        fLeftOverDue = std::make_unique<BMessageRunner>(BMessenger(this), &due, 10000000, 1);
    }
    void StopHolding()
    {
        if (!std::exchange(fHoldForClearing, false)) return;
        fLeftOverDue.reset();
        if (!fQuitting) FinishStarting();
        for (auto* message : std::exchange(fHeldMessages, {})) {
            DispatchMessage(message, this);
            delete message;
        }
    }
    static constexpr const char* kSitesToForget = "forget-at-start.json";
    static constexpr uint32 kLeftOverDue = 'fgld';
    std::optional<summit::quitclearing::Note> fQuitNote;
    std::optional<summit::quitclearing::Pending> fPendingClears;
    std::map<uint64, uint64> fClearings;            // a request -> its note
    std::map<uint64, SiteRange> fSiteRanges;        // a request for the sites' uses -> the time range
    std::map<std::string, uint64> fSiteNotes;       // Forget This Site, until its pages load again
    bool fLeftOver = false, fHoldForClearing = false, fQuitClearFailed = false, fClearingGivenUp = false;
    std::unique_ptr<BMessageRunner> fLeftOverDue;
    std::vector<BMessage*> fHeldMessages;
    enum class QuitClearing { None, Started, Done };
    static constexpr uint32 kQuitClearing = 'fgqt';
    QuitClearing fQuitClearing = QuitClearing::None;
    bigtime_t fQuitClearDeadline = 0;
    int fQuitClearRemaining = 0;
    bool fQuitClearBounces = false;
    uint64 fQuitSizesKey = 0;
    uint32 fQuitClearTypes = 0;
    std::set<std::string> fQuitClearKept;
    summit::forgetting::ClosedSites fClosedSites;
    summit::forgetting::Bounces fBounces;
    std::deque<std::string> fSitesToStop;
    std::set<int32> fSiteProcesses;
    std::vector<BMessenger> fSiteWindows;
    std::unique_ptr<BMessageRunner> fSiteTimer;
    uint64 fSiteToken = 0;
    int32 fSiteStep = 0;
    bool fBouncesDirty = false;
    int64 fLastBounceCheck = 0, fLastNameServerCheck = 0;
    std::map<BMessenger, std::set<std::string>> fOpenSites;
    // Private (1) and Tor (2) windows' sites, for their "this visit" permissions (#344).
    std::map<int32, std::map<BMessenger, std::set<std::string>>> fOtherOpenSites;
    std::unique_ptr<BMessageRunner> fForgettingRunner, fSyncRunner, fMemoryCheck, fFreeMemoryRelease;
#if SUMMIT_MODERN_WEBKIT
    // Energy Saver (#626): the memory check's ticks, whether it saves now;
    // the task manager (#640).
    uint64 fEnergyTicks = 0;
    std::optional<bool> fEnergySaving;
    BMessenger fTaskManager;
    void UpdateEnergySaver()
    {
        const auto mode = summit::energy::ParseMode(fShared->Read([](const summit::Profile& profile) { return profile.energySaver; }));
        // SUMMIT_ON_BATTERY=1 (or 0) pretends to run on battery (on mains): tests.
        auto power = summit::ReadPowerState();
        if (const char* value = getenv("SUMMIT_ON_BATTERY"); value && *value) {
            power.known = true;
            power.onBattery = *value == '1';
        }
        const bool saving = summit::energy::Saving(mode, power);
        if (fEnergySaving == saving) return;
        fEnergySaving = saving;
        summit::energy::SetSavingNow(saving);
#ifdef B_WEBKIT_HAS_LOW_POWER_MODE
        BWebKitSetLowPowerMode(saving);
#endif
        std::fprintf(stderr, "Summit: Energy Saver %s (%s%s)\n", saving ? "saves" : "does not save", summit::energy::ModeName(mode),
            power.known ? (power.onBattery ? ", on battery" : ", on mains") : ", no battery");
    }
#endif
    bigtime_t fLastFreeMemoryRelease = 0;
    int64 fForgettingDue = 0;
    // Shown while private and Tor windows are locked (#430).
    BMessenger fPrivateLock;
    void LockPrivateWindows()
    {
        bool any = false;
        for (const auto& record : fWindows)
            if (record.privateBrowsing || record.tor) {
                record.messenger.SendMessage(summit::kLockWindow);
                any = true;
            }
        if (any && !fPrivateLock.IsValid()) fPrivateLock = summit::ShowPrivateWindowLock(BMessenger(this));
    }
    void UnlockPrivateWindows(bool close)
    {
        for (const auto& record : fWindows)
            if (record.privateBrowsing || record.tor) record.messenger.SendMessage(close ? B_QUIT_REQUESTED : summit::kUnlockWindow);
        if (fPrivateLock.IsValid()) fPrivateLock.SendMessage(B_QUIT_REQUESTED);
        fPrivateLock = BMessenger();
    }
    std::set<std::string> fFamiliarHosts;
    std::vector<std::string> fNameServers;
    std::optional<summit::network::ProxySettings> fExtensionProxy, fExtensionPrivateProxy;
    std::string fHSTSPreload;
    bool fHSTSPreloadChecked = false;
    std::string fCTLogList;
    std::optional<std::string> fTLSRoots;
    bool fCTLogListChecked = false;
    bool fNetworkFilesReady = false;
    std::string fNetworkPaused, fVpnTimeZone;
    bool fWatchingVpn = false, fNetworkLockWaived = false;
    std::string fExtensionProxyName, fExtensionPrivateProxyName;
    bool fExtensionProxyFailed = false; // its extension could not be loaded
    std::pair<std::string, std::string> fReportedProxy[2]; // the value and its extension's name; [1]: private windows
    std::vector<summit::network::SavedExtensionProxy> fSavedProxies;
    std::vector<std::string> fSavedProxyIDs;
    // Proxy scripts that normal [0] and private [1] windows go on without,
    // and the network they do so in.
    std::set<std::string> fPassedScripts[2];
    std::string fPassedScriptsNetwork;
    int fScriptAttempt = 0;
    // windows: 0 normal windows, 1 private ones, -1 Tor windows: those
    // start with no saved answers, and every protection on with no site
    // excepted (#462), as in Tor Browser.
    void GiveSitePermissions(BWebKitContext& context, int windows = 0)
    {
        if (!fShared) return;
        fShared->Read([&](const summit::Profile& profile) {
            // Private windows keep the profile's refusals but not what it
            // allowed (#463): a site asks there again, and nothing saved
            // tells it the private session is the profile's. Tor windows
            // (windows < 0) take none of them (#462).
            if (windows >= 0)
                for (const auto& [permission, origins] : profile.sitePermissions)
                    for (const auto& [origin, allowed] : origins)
                        if (windows != 1 || !allowed)
                        context.SetSitePermission(permission.c_str(), origin.c_str(), SitePermissionValue(permission, allowed));
            context.SetSitePermission("autoplay", "*", AutoplayValue(profile.autoplay));
            GiveCrossSiteSettings(context, profile, windows);
            return 0;
        });
    }
    void GiveDownloadDirectory(BWebKitContext& context)
    {
        summit::GiveDownloadPlace(context, fShared ? fShared->Read([](const summit::Profile& profile) { return summit::DownloadChoiceOf(profile); })
            : summit::DownloadChoice {});
    }
    void GiveDownloadDirectories()
    {
        for (const auto& context : { fWebKitContext, fPrivateContext, fTorContext })
            if (context) GiveDownloadDirectory(*context);
        for (const auto& [token, visit] : fOffTheRecord) GiveDownloadDirectory(*visit.context);
    }
    // The user's privacy choices extensions see (chrome.privacy, #378).
    void GiveExtensionPrivacyDefaults()
    {
        if (!fShared) return;
        BWebKitContext::SetExtensionPrivacyDefaults(fShared->Read([](const summit::Profile& profile) {
            return summit::ExtensionPrivacyDefaults(profile);
        }));
    }
    // What extensions control, over the user's choices (#378): cross-site
    // tracking prevention, fingerprinting protection and tracker blocking of
    // normal and private windows. Passwords and AutoFill read theirs when
    // used (core/ExtensionPrivacy.h).
    void ApplyExtensionPrivacy()
    {
        if (!fShared) return;
        fShared->Read([&](const summit::Profile& profile) {
            // Off-the-record visits' contexts (#345) as private windows'.
            std::vector<std::pair<std::shared_ptr<BWebKitContext>, int>> contexts { {fWebKitContext, 0} };
            for (const auto& context : PrivateSessionContexts()) contexts.emplace_back(context, 1);
            for (const auto& [context, windows] : contexts) {
                if (!context) continue;
                context->SetSitePermission("cross-site-tracking", "*", summit::PreventCrossSiteTrackingInForce(profile, windows) ? 1 : 0);
                context->SetSitePermission("fingerprinting", "*", summit::FingerprintingProtectionInForce(profile, windows) ? 1 : 0);
                context->SetSitePermission("fingerprinting-blend", "*", profile.fingerprintingBlendIn ? 1 : 0);
                const auto level = summit::contentblocker::ParseLevel(summit::ContentBlockingInForce(profile, windows));
                if (!level) continue;
                context->SetSitePermission("content-blocker", "*", static_cast<int32>(*level));
                if (!windows) summit::ContentBlockerService::Shared().SetLevel(*level);
            }
            return 0;
        });
    }
    // Preferences › Privacy (#141): cross-site tracking prevention and the
    // sites whose third parties keep their cookies.
    static void GiveCrossSiteSettings(BWebKitContext& context, const summit::Profile& profile, int windows = 0)
    {
        if (windows < 0) {
            context.SetSitePermission("cross-site-tracking", "*", 1);
            context.SetSitePermission("content-blocker", "*", TorBlockerLevelValue(profile.contentBlocking));
            context.SetSitePermission("fingerprinting", "*", 1);
            return;
        }
        const bool privateWindows = windows == 1;
        auto inForce = [&](bool (*function)(const summit::Profile&, bool), bool own) { return windows < 0 ? own : function(profile, privateWindows); };
        context.SetSitePermission("cross-site-tracking", "*", inForce(summit::PreventCrossSiteTrackingInForce, profile.preventCrossSiteTracking) ? 1 : 0);
        // Private windows: no site's protections turned down in normal
        // windows are down there (#463); the windows' own choices apply.
        if (!privateWindows)
            for (const auto& site : profile.crossSiteCookieSites)
                context.SetSitePermission("cross-site-cookies", site.c_str(), 1);
        // The sites Summit's content blocker is off for (#318).
        if (!privateWindows)
            for (const auto& site : profile.contentBlockingOff)
                context.SetSitePermission("content-blocker", site.c_str(), 0);
        // The blocker's level for sites without their own, and every site's
        // shield choices (#319).
        context.SetSitePermission("content-blocker", "*", BlockerLevelValue(windows < 0 ? profile.contentBlocking : summit::ContentBlockingInForce(profile, privateWindows)));
        for (const auto& site : profile.ShieldSites())
            for (const auto& [policy, state] : summit::ShieldSitePolicies(profile.ShieldChoices(site)))
                if (state >= 0 && !privateWindows) context.SetSitePermission(policy.c_str(), site.c_str(), state);
        // The sites' own user agents (#639); private windows choose their own.
        if (!privateWindows)
            for (const auto& [site, entry] : profile.siteShields)
                if (const char* agent = summit::SiteUserAgent(entry.UserAgentChoice())) context.SetSiteUserAgent(site.c_str(), agent);
        // Fingerprinting protection and the sites it is off for (#322, #323).
        context.SetSitePermission("fingerprinting", "*", inForce(summit::FingerprintingProtectionInForce, profile.fingerprintingProtection) ? 1 : 0);
        context.SetSitePermission("fingerprinting-blend", "*", profile.fingerprintingBlendIn ? 1 : 0);
        if (!privateWindows)
            for (const auto& site : profile.fingerprintingOff)
                context.SetSitePermission("fingerprinting", site.c_str(), 0);
    }
    // Known fingerprinting scripts (#323): the list built into Summit
    // (resources/fingerprinting/script-sites.txt), for every context.
    void GiveFingerprintingScriptSites(BWebKitContext& context)
    {
        app_info info;
        if (GetAppInfo(&info) != B_OK) return;
        BFile executable(&info.ref, B_READ_ONLY);
        BResources resources(&executable);
        size_t size = 0;
        const auto* text = static_cast<const char*>(resources.LoadResource('RAWT', "fingerprinting-script-sites", &size));
        if (!text || !size) return;
        context.SetFingerprintingScriptHosts(summit::fingerprinting::ParseScriptSites(std::string_view(text, size)));
    }
    // The engine's value of a blocker level ("content-blocker" "*").
    static int32 BlockerLevelValue(const std::string& level)
    {
        return static_cast<int32>(summit::contentblocker::ParseLevel(level).value_or(summit::contentblocker::Level::Standard));
    }
    // Tor windows block at the user's level, but never less than Standard.
    static int32 TorBlockerLevelValue(const std::string& level)
    {
        return std::max(BlockerLevelValue(level), static_cast<int32>(summit::contentblocker::Level::Standard));
    }
    // The blocker's level changed: the contexts block by it on sites
    // without their own (#319).
    void GiveBlockerLevel(summit::contentblocker::Level level)
    {
        if (fWebKitContext) fWebKitContext->SetSitePermission("content-blocker", "*", static_cast<int32>(level));
        // Private and Tor windows block at least at the Standard level (#463, #462).
        auto contexts = PrivateSessionContexts();
        contexts.push_back(fTorContext);
        for (const auto& context : contexts)
            if (context) context->SetSitePermission("content-blocker", "*", std::max(static_cast<int32>(level), static_cast<int32>(summit::contentblocker::Level::Standard)));
    }
    // A site's protections changed in a shield panel or in Preferences ›
    // Privacy (#319): the choices after the change are saved and given to
    // both contexts. A private window's ("private") are kept for the private
    // session only and given to the private context; a change in a normal
    // window applies there too, also to private choices of the site.
    void ChangeShieldChoice(const BMessage& message, const std::string& permission, const std::string& origin, int32 state)
    {
        const std::string site = summit::CrossSiteCookieSite(origin);
        if (site.empty() || !fShared) return;
        const auto change = [&](summit::SiteShieldChoices& choices) { summit::ApplyShieldChange(choices, permission, state); };
        if (message.GetBool("private", false)) {
            const auto choices = fShared->ChangePrivateShieldChoices(site, change, true);
            if (choices)
                for (const auto& context : PrivateSessionContexts()) GiveShieldPolicies(*context, site, *choices);
            return;
        }
        summit::SiteShieldChoices choices;
        std::set<std::string> sitesOff, pageSitesOff;
        std::string webFonts;
        std::map<std::string, std::string> fontSites;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            choices = profile.ShieldChoices(site);
            change(choices);
            const bool changed = profile.SetShieldChoices(site, choices);
            sitesOff = profile.contentBlockingOff;
            pageSitesOff = profile.BlockerSitesOff();
            webFonts = profile.webFonts;
            fontSites = profile.WebFontSites();
            // Settings: Preferences › Privacy lists the sites.
            return changed ? summit::SharedProfile::kSettingsChanged | summit::SharedProfile::kShieldsChanged : 0;
        });
        summit::ContentBlockerService::Shared().SetSitesOff(sitesOff);
        summit::ContentBlockerService::Shared().SetPageSitesOff(std::move(pageSitesOff));
        summit::ContentBlockerService::Shared().SetWebFonts(webFonts, fontSites);
        // "Forget this site's choices" forgets "Always for this site" of its
        // embedded players and posts too (#469), and a visit despite the
        // blocked page warning (#636).
        if (permission == "forget") {
            summit::ContentBlockerService::Shared().SetEmbedsAllowed(site, false);
            summit::ContentBlockerService::Shared().SetPageAllowed(site, summit::BrowsingKind::Ordinary, false);
        }
        if (fWebKitContext) GiveShieldPolicies(*fWebKitContext, site, choices);
        // Private and Tor windows keep their own choices (#463, #462).
    }
    // Every policy of a site's choices, -1 for those it has none of, so that
    // a change back to the default reaches the engine too.
    static void GiveShieldPolicies(BWebKitContext& context, const std::string& site, const summit::SiteShieldChoices& choices)
    {
        for (const auto& [policy, state] : summit::ShieldSitePolicies(choices))
            context.SetSitePermission(policy.c_str(), site.c_str(), state);
        // The site's own user agent (#639), or none.
        // Compatibility mode (#628) sends the default one.
        context.SetSiteUserAgent(site.c_str(), summit::SiteUserAgent(choices.shields.UserAgentChoice()));
    }
    // A decision from a prompt or from Preferences: saved, and given to the
    // normal and private contexts (a private window's own answers are not;
    // Tor windows have only their own, #462).
    void SaveSitePermission(const std::string& permission, const std::string& origin, std::optional<bool> allowed, int64 until = 0)
    {
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            return profile.SetSitePermission(permission, origin, allowed, until) ? summit::SharedProfile::kSettingsChanged : 0;
        });
        const int32 value = allowed ? SitePermissionValue(permission, *allowed) : -1;
        if (fWebKitContext) fWebKitContext->SetSitePermission(permission.c_str(), origin.c_str(), value);
        // Private windows take refusals only (#463).
        if (!(allowed && *allowed))
            for (const auto& context : PrivateSessionContexts()) context->SetSitePermission(permission.c_str(), origin.c_str(), value);
    }
    // Certificates the user trusted despite failed verification (saved in
    // the profile) are given to each context when it is created.
    // Those older than a week are dropped (#409), as Chrome lets them lapse.
    void TrustSavedCertificates(BWebKitContext& context)
    {
        if (!fShared) return;
        const auto now = static_cast<int64_t>(std::time(nullptr));
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            const bool expired = std::erase_if(profile.trustedCertificates, [&](const auto& certificate) {
                return summit::TrustedCertificateExpired(certificate, now);
            }) > 0;
            for (const auto& certificate : profile.trustedCertificates)
                context.AllowServerCertificate(certificate.host.c_str(), certificate.sha256.c_str());
            return expired ? summit::SharedProfile::kSettingsChanged : 0;
        });
    }
#endif
    void EndPrivateSession()
    {
        fShared->ClearPrivateSession();
#if SUMMIT_MODERN_WEBKIT
        if (fPrivateContext) fDownloadListeners.at(fPrivateContext.get())->Deactivate();
        SessionDownloadsLeave(fPrivateContext);
        if (!fPrivateContext) return;
        // Its cookies, cache and storage are only in memory: releasing the
        // context forgets them, once its last download has ended.
        fRetiredPrivateContexts.push_back(std::move(fPrivateContext));
        GivePrivateSessionsToBlocker();
        ReleaseRetiredPrivateContexts();
#endif
    }
    // The questions before closing (#729). None in automation, when the
    // system shuts down, or for a close nobody asked for (tabs is 0).
    bool AskBeforeWindowCloses(const BMessenger& sender, int32 tabs)
    {
        if (tabs < 2 || !fAutomation.empty() || fShutdownRequest) return false;
        if (fWindowQuestion.IsValid()) return true;
        auto record = std::find_if(fWindows.begin(), fWindows.end(), [&](const WindowRecord& window) { return window.messenger == sender; });
        if (record == fWindows.end()) return false;
        summit::ClosingState state;
        state.tabs = size_t(tabs);
        state.windows = fWindows.size();
        state.lastWindow = fWindows.size() == 1;
        state.privateWindow = record->privateBrowsing;
        state.reopensWindows = true;
        const auto question = fShared->Read([&](const summit::Profile& profile) {
            return summit::AskBeforeClosing(summit::Closing::Window, state, profile);
        });
        if (!question) return false;
        BMessage answer(summit::kCloseWindowAnswer);
        answer.AddMessenger("window", sender);
        fWindowQuestion = summit::AskCloseQuestion(*question, BMessenger(this), answer, QuestionParent(sender));
        return true;
    }
    bool AskBeforeQuitStopsDownloads()
    {
        if (!fAutomation.empty() || fShutdownRequest) return false;
        summit::ClosingState state;
        for (const auto& entry : summit::DownloadList::Default().AllEntries())
            if (entry.state == summit::DownloadStatus::State::Active) ++state.downloads;
        auto question = fShared->Read([&](const summit::Profile& profile) {
            return summit::AskBeforeClosing(summit::Closing::Quit, state, profile);
        });
        if (!question) return false;
        // Those that can't go on where they stopped.
        if (const auto lost = DownloadsLostOnQuit(); !lost.empty()) question->text = lost;
        // Downloads belong to the application, not to one window.
        fDownloadPromptPending = true;
        fDownloadQuestion = summit::AskCloseQuestion(*question, BMessenger(this), BMessage(summit::kDownloadQuitReply),
            fWindows.empty() ? nullptr : QuestionParent(fWindows.front().messenger));
        return true;
    }
    static BWindow* QuestionParent(const BMessenger& messenger)
    {
        BLooper* looper = nullptr;
        messenger.Target(&looper);
        return dynamic_cast<BWindow*>(looper);
    }
    void StopAskingBefore(summit::Closing closing, const BMessage& answer)
    {
        if (!answer.GetBool("stop", false)) return;
        fShared->Change([&](summit::Profile& profile) -> uint32 {
            summit::StopAsking(closing, profile);
            return summit::SharedProfile::kSettingsChanged;
        });
    }
    // What quitting would cost the downloads in progress, to ask about it
    // first; empty when nothing (they are paused and resume next time).
    std::string DownloadsLostOnQuit() const
    {
        size_t restarting = 0, cancelled = 0;
        for (const auto& entry : summit::DownloadList::Default().AllEntries()) {
            if (entry.state != summit::DownloadStatus::State::Active) continue;
            if (entry.privateBrowsing) ++cancelled;
            else if (entry.received && !entry.acceptsRanges) ++restarting;
        }
        if (!restarting && !cancelled) return {};
        std::string text;
        if (cancelled)
            text = cancelled == 1 ? "A download of a private window is still in progress: quitting cancels it."
                : "Downloads of private windows are still in progress: quitting cancels them.";
        if (restarting) {
            if (!text.empty()) text += " ";
            text += restarting == 1
                ? "A download is still in progress whose server cannot resume it: quitting pauses it, but it will have to start over."
                : std::to_string(restarting) + " downloads are still in progress whose servers cannot resume them: quitting "
                    "pauses them, but they will have to start over.";
        }
        return text;
    }
    // Downloads go on whatever happens to the page or tab they came from;
    // one whose connection went dead or broke (the engine fails a download
    // that gets no data for a while) is continued by itself, after a short
    // wait that grows with each try that brings nothing new: from where it
    // stopped, or from the start when its server cannot send the rest (the
    // engine then writes the whole file over the partial one). After the
    // last try it stays failed, to be retried from the panel.
    void DownloadLostConnection(const BMessage& finished)
    {
        const auto entry = summit::DownloadList::Default().FindByEngine(finished.GetUInt64("identifier", 0));
        if (!entry) return;
        const bool lost = entry->state == summit::DownloadStatus::State::Failed
            && summit::IsConnectionFailure(finished.GetString("error_domain", ""), finished.GetInt32("error", 0));
        if (!lost) {
            fDownloadRetries.erase(entry->identifier);
            return;
        }
        auto& retry = fDownloadRetries[entry->identifier];
        if (entry->received > retry.received || !retry.attempts) {
            retry.attempts = 0;
            retry.received = entry->received;
        }
        const double delay = summit::DownloadRetryDelay(retry.attempts);
        if (delay < 0) {
            fprintf(stderr, "Summit: download %llu (%s) lost its connection %u times without getting further; it stays failed\n",
                (unsigned long long)entry->identifier, entry->filename.c_str(), retry.attempts);
            fDownloadRetries.erase(entry->identifier);
            return;
        }
        ++retry.attempts;
        fprintf(stderr, "Summit: download %llu (%s) lost its connection at %llu bytes (%s); continuing it in %.0f s\n",
            (unsigned long long)entry->identifier, entry->filename.c_str(), (unsigned long long)entry->received,
            finished.GetString("error_description", ""), delay);
        BMessage tick(kRetryDownload);
        tick.AddUInt64("identifier", entry->identifier);
        retry.timer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, bigtime_t(delay * 1e6), 1);
        summit::DownloadList::Default().SetReconnecting(entry->identifier, true);
    }
    // The last private (or Tor) window closed, or an off-the-record visit
    // ended: its downloads leave the list and finished files stay. One still
    // running goes on in its session, which is kept for it, and leaves when
    // it ends; not when Summit quits.
    void SessionDownloadsLeave(const std::shared_ptr<BWebKitContext>& session)
    {
        for (const uint64 identifier : summit::DownloadList::Default().SessionEnded(session))
            fLeavingDownloads[identifier] = session;
        if (fQuitting) CancelLeavingDownloads();
    }
    void CancelLeavingDownloads()
    {
        for (const auto& [identifier, session] : fLeavingDownloads) {
            const auto entry = summit::DownloadList::Default().Find(identifier);
            if (!entry) continue;
            if (entry->engine) session->CancelDownload(entry->engine);
            else if (entry->state == summit::DownloadStatus::State::Paused) summit::DownloadList::Default().Discard(identifier);
            else summit::DownloadList::Default().SetReconnecting(identifier, false);
        }
        for (const auto& context : fRetiredPrivateContexts)
            if (context->HasPendingDownloads()) context->CancelAllDownloads();
    }
    // Continues a paused or failed download of the list in its partial file
    // (or afresh), in the session it began in. Without that session it does
    // not go on: never in another one.
    void ResumeDownload(uint64 identifier, const BMessenger& window)
    {
        const auto entry = summit::DownloadList::Default().Find(identifier);
        if (!entry || entry->state == summit::DownloadStatus::State::Active) return;
        const auto context = entry->privateBrowsing || entry->tor ? entry->session.lock()
            : entry->container ? summit::Containers::Shared().Context(entry->container) : fWebKitContext;
        if (!context) {
            summit::DownloadList::Default().ResumeFailed(identifier, entry->tor ? "Its Tor session has ended"
                : entry->privateBrowsing ? "Its private session has ended"
                : entry->container && !fQuitting ? "Its container has been removed" : "Summit is quitting");
            return;
        }
        const std::string& url = entry->requestURL.empty() ? entry->url : entry->requestURL;
        uint64 engine = 0;
        // One that ended starts afresh.
        const bool continues = entry->CanContinue();
        const status_t status = context->ResumeDownload(url.c_str(), entry->partial ? entry->path.c_str() : "",
            continues ? entry->validator.c_str() : "", continues ? entry->expected : -1, window.IsValid() ? window : FrontWindow(entry->privateBrowsing, entry->tor), &engine);
        if (status != B_OK) {
            summit::DownloadList::Default().ResumeFailed(identifier, "Could not resume: " + std::string(std::strerror(status)));
            return;
        }
        summit::DownloadList::Default().Resumed(identifier, engine);
    }
    void ReleaseRetiredPrivateContexts()
    {
#if SUMMIT_MODERN_WEBKIT
        bool ended = false;
        std::erase_if(fLeavingDownloads, [&](const auto& item) {
            if (!summit::DownloadList::Default().RemoveEnded(item.first)) return false;
            fDownloadRetries.erase(item.first);
            return ended = true;
        });
        std::erase_if(fRetiredPrivateContexts, [this](const std::shared_ptr<BWebKitContext>& context) {
            if (context->HasPendingDownloads() || std::any_of(fLeavingDownloads.begin(), fLeavingDownloads.end(),
                    [&](const auto& item) { return item.second == context; })) return false;
            fEndedTorSessions.erase(context.get());
            if (auto found = fDownloadListeners.find(context.get()); found != fDownloadListeners.end()) {
                RemoveHandler(found->second.get());
                fDownloadListeners.erase(found);
            }
            return true;
        });
        if (ended) StopUnusedTor();
#endif
    }
    // The browser window that owns a page view.
    BMessenger WindowOf(const BMessenger& view) const
    {
        BLooper* looper = nullptr;
        if (!view.IsValid() || !view.Target(&looper) || !looper) return BMessenger();
        for (const auto& window : fWindows)
            if (static_cast<BLooper*>(window.window) == looper) return window.messenger;
        return BMessenger();
    }
    BRect CascadedFrame() const
    {
        BRect frame;
        if (!fWindows.empty() && fWindows.front().messenger.LockTarget()) {
            frame = fWindows.front().window->Frame().OffsetByCopy(24, 24);
            fWindows.front().window->Unlock();
        }
        return frame;
    }
#if SUMMIT_MODERN_WEBKIT
    // Brings a web app's window forward, or opens it at its start address.
    void OpenWebApp(const std::string& id)
    {
        for (const auto& record : fWindows) {
            if (record.webApp != id) continue;
            if (record.window->Lock()) {
                record.window->Activate();
                record.window->Unlock();
            }
            return;
        }
        const auto start = fShared->Read([&](const summit::Profile& profile) {
            const auto* app = profile.FindWebApp(id);
            return app ? app->startURL : std::string();
        });
        if (start.empty()) {
            (new BAlert("Summit", "This web app is no longer installed. Remove its launcher, or install the site again "
                "with File › Install as app….", "OK", nullptr, nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go(nullptr);
            return;
        }
        summit::BrowserWindowOptions options;
        options.webApp = id;
        options.urls.push_back(start);
        options.frame = CascadedFrame();
        OpenWindow(options);
    }
    // A tab dragged out of its window (#68): to the browser window under the
    // drop point (of the same kind, private or not), or to a new window there.
    void TransferTab(const BMessage& message)
    {
        BMessenger source;
        if (message.FindMessenger("window", &source) != B_OK) return;
        const int64 id = message.GetInt64("id", 0);
        const bool privateTab = message.GetBool("private", false);
        const bool torTab = message.GetBool("tor", false);
        BPoint where;
        BMessenger target;
        if (message.FindMessenger("target", &target) != B_OK && message.FindPoint("where", &where) == B_OK) {
            for (const auto& record : fWindows) {
                // Not a web app's window, which shows only its own pages.
                if (record.messenger == source || record.privateBrowsing != privateTab || record.tor != torTab || !record.webApp.empty() || record.onePage) continue;
                // status_t: B_OK (0) is success. Testing it as a bool kept every locked
                // window locked for good (#273).
                if (record.window->LockWithTimeout(200000) != B_OK) continue;
                const bool under = record.window->Frame().Contains(where) && !record.window->IsHidden();
                record.window->Unlock();
                if (under) { target = record.messenger; break; }
            }
        }
        if (message.GetBool("main", false)) target = FrontWindow(privateTab || torTab, torTab);
        if (!target.IsValid()) {
            // A window's only tab dropped outside every window stays put.
            if (message.GetBool("last", false)) return;
            summit::BrowserWindowOptions options;
            options.empty = true;
            options.privateBrowsing = privateTab;
            options.tor = torTab;
            BRect frame = CascadedFrame();
            if (message.FindPoint("where", &where) == B_OK) frame.OffsetTo(where - BPoint(80, 12));
            // On the screen, title bar and all.
            const BRect screen = BScreen().Frame();
            frame.OffsetTo(std::clamp(frame.left, screen.left + 5, std::max(screen.left + 5, screen.right - frame.Width() - 5)),
                std::clamp(frame.top, screen.top + 30, std::max(screen.top + 30, screen.bottom - frame.Height() - 5)));
            options.frame = frame;
            if (auto* window = OpenWindow(options)) target = BMessenger(window);
        }
        if (!target.IsValid()) return;
        BMessage detach(summit::kDetachTab);
        detach.AddInt64("id", id);
        detach.AddMessenger("target", target);
        if (const std::string space = message.GetString("space", ""); !space.empty()) detach.AddString("space", space.c_str());
        source.SendMessage(&detach);
    }
#endif
#if SUMMIT_MODERN_WEBKIT
    // Haiku's notifications have no buttons of their own: a click on one that
    // has buttons offers them, and the notification itself.
    void ExtensionNotificationClicked(const std::string& extension, const std::string& notification, const std::string& title,
        const std::vector<std::string>& buttons)
    {
        if (!fWebKitContext) return;
        if (buttons.empty()) {
            fWebKitContext->ExtensionNotificationClicked(extension.c_str(), notification.c_str());
            return;
        }
        BMessage choice(kExtensionNotificationChoice);
        choice.AddString("extension", extension.c_str());
        choice.AddString("notification", notification.c_str());
        choice.AddInt32("buttons", static_cast<int32>(buttons.size()));
        // Named for its extension: anything can start Summit with these arguments.
        std::string name = extension;
        if (fExtensions)
            for (const auto& entry : fExtensions->Entries())
                if (entry.installation.identifier == extension) name = entry.installation.name;
        const std::string text = summit::ExtensionDisplayText(name) + "\n\n"
            + (title.empty() ? std::string("Its notification offers:") : summit::ExtensionDisplayText(title));
        const std::string first = summit::ExtensionDisplayText(buttons[0]),
            second = buttons.size() > 1 ? summit::ExtensionDisplayText(buttons[1]) : std::string();
        auto* alert = new BAlert("Notification", text.c_str(), first.c_str(),
            buttons.size() > 1 ? second.c_str() : "Open", buttons.size() > 1 ? "Open" : nullptr,
            B_WIDTH_AS_USUAL, B_INFO_ALERT);
        alert->Go(new BInvoker(new BMessage(choice), this));
    }
#endif
    summit::BrowserWindow* OpenWindow(summit::BrowserWindowOptions options)
    {
        if (fSessionWaits && !options.privateBrowsing && !options.tor && options.webApp.empty() && !options.popup
            && !options.extensionPopup && !options.smallWindow) {
            auto* front = OpenWaitingSession();
            // Its windows do for an empty one, and take the pages as tabs.
            if (front && !options.newPage && !options.container && !options.empty && options.session.tabs.empty()) {
                for (const auto& url : options.urls) OpenInNormalWindow(url);
                return front;
            }
        }
#if SUMMIT_MODERN_WEBKIT
        if (options.tor) options.privateBrowsing = true;
        auto context = options.tor ? TorContext() : options.privateBrowsing ? PrivateContext() : fWebKitContext;
        if (!context) {
            if (options.newPage) BWebKitView::DeclineNewPage(options.newPage);
            (new BAlert("Summit", options.tor ? "Could not open a Tor window." : "Could not open a private window.", "OK", nullptr, nullptr,
                B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go(nullptr);
            return nullptr;
        }
#else
        options.privateBrowsing = false;
#endif
        options.key = fNextWindowKey++;
#if SUMMIT_MODERN_WEBKIT
        // A Tor window starts with tor's state: while tor runs, its first
        // pages load at once rather than waiting for the state message.
        if (options.tor && fTor) {
            const auto phase = fTor->Current().phase;
            if (phase != summit::TorService::Phase::Stopped && phase != summit::TorService::Phase::Failed)
                options.torState = TorStateJSON().dump();
        }
#endif
        auto* window = new summit::BrowserWindow(fShared, fStartURL, options
#if SUMMIT_MODERN_WEBKIT
            , context, bool(fPermissionPrompts)
#endif
        );
        // windows.create({focused: false}): behind the window that has the
        // focus, as in Chrome.
        BWindow* behind = nullptr;
        if (!options.focused)
            for (const auto& other : fWindows)
                if (other.window && other.window->IsActive()) { behind = other.window; break; }
        fWindows.insert(fWindows.begin(), {BMessenger(window), window, options.key, options.privateBrowsing, options.tor, options.webApp,
            options.popup || options.extensionPopup || options.smallWindow});
        UpdateScheduledConnections();
#if SUMMIT_MODERN_WEBKIT
        if (!fExtensionTheme.IsEmpty()) window->PostMessage(&fExtensionTheme);
#endif
        window->Show();
        if (behind && window->Lock()) {
            window->SendBehind(behind);
            window->Unlock();
        }
#if SUMMIT_MODERN_WEBKIT
        if (options.tor) {
            // tor starts with the first Tor window, and again after it failed.
            const auto phase = fTor ? fTor->Current().phase : summit::TorService::Phase::Stopped;
            if (phase == summit::TorService::Phase::Stopped || phase == summit::TorService::Phase::Failed) StartTor();
            else SendTorState(BMessenger(window));
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        // The daemon thread of a new direct window clones the frame buffer over
        // the application's app_server link before its first DirectConnected(),
        // while app_server waits for that, half a second at most. This thread
        // held the link creating the next window, so with several windows to
        // restore one of them lost its daemon at every launch and its pages
        // drew through app_server for good (#97). The next window waits.
        window->WaitForDirectConnection(300000);
#endif
        SUMMIT_EXTENSION_TIMING("browser window shown");
#if SUMMIT_MODERN_WEBKIT
        OfferSentTabs(false);
#endif
        return window;
    }
    void CloseNextWindow()
    {
        if (fWindows.empty()) return;
        BMessage request(summit::kRequestWindowClose);
        request.AddBool("quitting", true);
        fWindows.front().messenger.SendMessage(&request);
    }
    // tab: the Preferences tab to show ("sites", "developer"...), or null.
    void ShowPreferences(const char* tab = nullptr, const char* setting = nullptr)
    {
        BMessage show(summit::kShowPreferences);
        if (tab) show.AddString("tab", tab);
        if (setting) show.AddString("setting", setting);
        if (fPreferences.IsValid()) {
            fPreferences.SendMessage(&show);
            return;
        }
        summit::PreferencesState state = fShared->Read([](const summit::Profile& profile) {
            return summit::PreferencesState { profile.homeURL, profile.showBookmarksBar, profile.verticalTabs, profile.interfaceStyle,
                profile.searchEngine, profile.history.size(), { }, profile.trustedCertificates.size(),
                profile.mcpEnabled, profile.mcpPort, profile.mcpLocalOnly, profile.checkForUpdates,
                profile.lastUpdateCheck, profile.autoplay, profile.spellChecking, profile.savePasswords };
        });
        state.historyCount = HistoryCount();
        state.webKitDirectory = fProfile / "WebKit";
        state.recentTabOrder = fShared->Read([](const summit::Profile& profile) { return profile.recentTabOrder; });
        {
            const auto tabs = fShared->Read([](const summit::Profile& profile) { return profile.tabPreferences; });
            state.shareAcrossWindows = tabs.shareAcrossWindows;
            state.returnToOpener = tabs.returnToOpener;
            state.unreadBadges = tabs.unreadBadges;
            state.closeUnusedHours = tabs.closeUnusedHours;
            state.pinnedClose = tabs.pinnedClose;
            state.linkPreviewClick = tabs.linkPreviewClick;
            state.switchToOpen = tabs.switchToOpen;
            state.hoverCards = tabs.hoverCards;
            state.switcherCards = tabs.switcherCards;
        }
        state.backgroundNotifications = fShared->Read([](const summit::Profile& profile) { return profile.backgroundNotifications; });
        std::tie(state.mcpPrivateWindows, state.automationAllowed) = fShared->Read([](const summit::Profile& profile) {
            return std::make_pair(profile.mcpPrivateWindows, profile.automationAllowed);
        });
        std::tie(state.mcpAskClients, state.mcpApprovedClients) = fShared->Read([](const summit::Profile& profile) {
            return std::make_pair(profile.mcpAskClients, int32(profile.mcpApprovedClients.size()));
        });
        state.extensionDeveloperMode = fShared->Read([](const summit::Profile& profile) { return profile.extensionDeveloperMode; });
        state.profile = fShared;
        state.userAgent = fShared->Read([](const summit::Profile& profile) { return profile.userAgent; });
        state.spellingLanguage = fShared->Read([](const summit::Profile& profile) { return profile.spellingLanguage; });
        state.aids = fShared->Read([](const summit::Profile& profile) {
            return summit::BrowsingAids { profile.caretBrowsing, profile.reduceMotion, profile.increaseContrast,
                profile.minimumFontSize, profile.unloadWhenMemoryIsLow, profile.overrideColors, profile.recordDownloadOrigin,
                profile.shiftContextMenu, profile.energySaver, profile.unloadUnusedMinutes, profile.keepAwakeSites, profile.busyTabWarnings, profile.freezeHiddenTabs, profile.memorySaver,
                profile.downloadFolder, profile.askDownloadPlace };
        });
        state.dictionaries = summit::SpellingDictionaries(SpellingDirectories());
        fShared->Read([&](const summit::Profile& profile) {
            for (const auto& app : profile.webApps) state.webApps.emplace_back(app.id, app.name, app.startURL);
            return 0;
        });
        auto* window = new summit::PreferencesWindow(BMessenger(this), state);
        if (!fWindows.empty() && fWindows.front().messenger.LockTarget()) {
            const BRect front = fWindows.front().window->Frame();
            fWindows.front().window->Unlock();
            // Centred over the front window by hand: CenterIn() moves a window
            // that is still hidden to the monitor under the pointer, which on
            // a two-monitor desktop need not be the browser's.
            window->Lock();
            window->UpdateSizeLimits();
            const BRect frame = window->Frame();
            window->MoveTo(std::round(front.left + (front.Width() - frame.Width()) / 2),
                std::round(front.top + std::max(0.0f, (front.Height() - frame.Height()) / 2)));
            window->Unlock();
        }
        fPreferences = BMessenger(window);
        window->Show();
        // Once visible, MoveOnScreen fits to the browser's monitor even if
        // the pointer is on another one.
        if (fPreferences.LockTarget()) {
            window->MoveOnScreen();
            window->Unlock();
        }
        if (tab || setting) fPreferences.SendMessage(&show);
        BMessage browser = DefaultBrowserState();
        fPreferences.SendMessage(&browser);
        SendPreferencesState();
    }
    static BMessage DefaultBrowserState()
    {
        const auto browser = summit::QueryDefaultBrowser();
        BMessage state(summit::kDefaultBrowserState);
        state.AddBool("is_default", browser.isDefault);
        state.AddString("current", browser.current.c_str());
        return state;
    }
    // Repeated "site_permission", "site_origin" and "site_allowed" fields.
    static void AddSitePermissions(BMessage& state, const summit::Profile& profile)
    {
        state.AddBool("has_site_permissions", true);
        for (const auto& [permission, origins] : profile.sitePermissions)
            for (const auto& [origin, allowed] : origins) {
                state.AddString("site_permission", permission.c_str());
                state.AddString("site_origin", origin.c_str());
                state.AddBool("site_allowed", allowed);
                // When it lapses (#344), 0 for never.
                state.AddInt64("site_until", profile.SitePermissionUntil(permission, origin));
            }
        for (const auto& site : profile.mutedSites) {
            state.AddString("site_permission", "sound");
            state.AddString("site_origin", ("https://" + site).c_str());
            state.AddBool("site_allowed", false);
        }
        // Sites allowed to open a scheme's links in its application (#437).
        for (const auto& [scheme, origins] : profile.externalApplications)
            for (const auto& origin : origins) {
                state.AddString("site_permission", ("open-links:" + scheme).c_str());
                state.AddString("site_origin", origin.c_str());
                state.AddBool("site_allowed", true);
            }
    }
    // The pages of the shared history and the containers' own.
    size_t HistoryCount() const
    {
        return fShared->ReadHistories([](const auto& sources) {
            size_t count = 0;
            for (const auto& source : sources) count += source.history->size();
            return count;
        });
    }
    void SendPreferencesState(bool serverOnly = false)
    {
        if (!fPreferences.IsValid()) return;
        BMessage state(summit::kPreferencesState);
        if (!serverOnly) state.AddString("forms_synced", fShared->FormsSyncedText().c_str());
        if (!serverOnly) state.AddInt32("history_count", static_cast<int32>(HistoryCount()));
        if (!serverOnly) fShared->Read([&](const summit::Profile& profile) {
            state.AddString("home_url", profile.homeURL.c_str());
            state.AddBool("vertical_tabs", profile.verticalTabs);
            state.AddBool("show_bookmarks_bar", profile.showBookmarksBar);
            state.AddBool("show_vpn_button", profile.showVpnButton);
            state.AddBool("website_colors", profile.useWebsiteColors);
            state.AddBool("restore_session", profile.restoreSession);
            state.AddBool("recent_tab_order", profile.recentTabOrder);
            state.AddBool("share_tabs", profile.tabPreferences.shareAcrossWindows);
            state.AddBool("tabs_return_to_opener", profile.tabPreferences.returnToOpener);
            state.AddBool("tabs_unread_badges", profile.tabPreferences.unreadBadges);
            state.AddInt32("tabs_close_unused_hours", profile.tabPreferences.closeUnusedHours);
            state.AddString("tabs_pinned_close", profile.tabPreferences.pinnedClose.c_str());
            state.AddString("tabs_preview_click", profile.tabPreferences.linkPreviewClick.c_str());
            state.AddBool("tabs_hover_cards", profile.tabPreferences.hoverCards);
            state.AddBool("tabs_switcher_cards", profile.tabPreferences.switcherCards);
            state.AddString("tabs_switch_to_open", profile.tabPreferences.switchToOpen.c_str());
            state.AddBool("background_notifications", profile.backgroundNotifications);
            state.AddString("interface_style", profile.interfaceStyle.c_str());
            state.AddString("search_engine", profile.searchEngine.c_str());
            state.AddString("private_search_engine", profile.privateSearchEngine.c_str());
            state.AddBool("bangs", profile.bangs);
            state.AddBool("bangs_ai", profile.bangsAI);
            state.AddInt32("trusted_certificates", static_cast<int32>(profile.trustedCertificates.size()));
            state.AddBool("mcp_enabled", profile.mcpEnabled);
            state.AddInt32("mcp_port", profile.mcpPort);
            state.AddBool("mcp_local_only", profile.mcpLocalOnly);
            state.AddBool("mcp_private_windows", profile.mcpPrivateWindows);
            state.AddBool("mcp_ask_clients", profile.mcpAskClients);
            state.AddInt32("mcp_approved_clients", int32(profile.mcpApprovedClients.size()));
            state.AddBool("automation_allowed", profile.automationAllowed);
            state.AddBool("extension_developer_mode", profile.extensionDeveloperMode);
            state.AddBool("check_for_updates", profile.checkForUpdates);
            state.AddInt64("last_update_check", profile.lastUpdateCheck);
            state.AddBool("caret_browsing", profile.caretBrowsing);
            state.AddBool("reduce_motion", profile.reduceMotion);
            state.AddBool("increase_contrast", profile.increaseContrast);
            state.AddInt32("minimum_font_size", profile.minimumFontSize);
            state.AddBool("unload_when_memory_is_low", profile.unloadWhenMemoryIsLow);
            state.AddBool("freeze_hidden_tabs", profile.freezeHiddenTabs);
            state.AddBool("override_colors", profile.overrideColors);
            state.AddBool("record_download_origin", profile.recordDownloadOrigin);
            state.AddBool("ask_download_place", profile.askDownloadPlace);
            state.AddString("download_folder", profile.downloadFolder.c_str());
            state.AddBool("shift_context_menu", profile.shiftContextMenu);
            state.AddString("energy_saver", profile.energySaver.c_str());
            state.AddString("memory_saver", profile.memorySaver.c_str());
            state.AddInt32("unload_unused_minutes", profile.unloadUnusedMinutes);
            std::string sites;
            for (const auto& site : profile.keepAwakeSites) sites += (sites.empty() ? "" : ", ") + site;
            state.AddString("keep_awake_sites", sites.c_str());
            state.AddBool("busy_tab_warnings", profile.busyTabWarnings);
            AddSitePermissions(state, profile);
            state.AddBool("prevent_cross_site_tracking", profile.preventCrossSiteTracking);
            state.AddString("extension_privacy_controls", summit::ExtensionPrivacyControlSummary(profile).c_str());
            state.AddBool("https_first", profile.httpsFirst);
            state.AddBool("https_only", profile.httpsOnly);
            state.AddBool("hardened_everywhere", profile.hardenedEverywhere);
            state.AddBool("harden_unfamiliar", profile.hardenUnfamiliar);
            state.AddBool("preload_pages", profile.preloadPages);
            state.AddBool("device_access", profile.deviceAccess);
            state.AddString("webrtc_ip_policy", profile.webrtcIPPolicy.c_str());
            state.AddBool("vpn_network_lock", profile.vpnNetworkLock);
            state.AddBool("show_privacy_stats", profile.showPrivacyStats);
            // Summit's own connections (#625).
            state.AddBool("own_connections_enabled", profile.services.enabled);
            for (const auto& id : profile.services.off) state.AddString("own_connection_off", id.c_str());
            for (const auto* connection : summit::PendingOwnConnections(profile.services))
                state.AddString("own_connection_pending", connection->id);
            state.AddBool("has_cross_site_cookie_sites", true);
            for (const auto& site : profile.crossSiteCookieSites) state.AddString("cross_site_cookie_site", site.c_str());
            state.AddBool("fingerprinting_protection", profile.fingerprintingProtection);
            state.AddString("web_fonts", profile.webFonts.c_str());
            state.AddBool("fingerprinting_blend_in", profile.fingerprintingBlendIn);
            state.AddBool("has_fingerprinting_off", true);
            for (const auto& site : profile.fingerprintingOff) state.AddString("fingerprinting_off", site.c_str());
            // The sites with protection choices of their own (#319), one
            // message each, for Preferences › Privacy.
            state.AddBool("has_site_shields", true);
            for (const auto& site : profile.ShieldSites()) {
                const auto choices = profile.ShieldChoices(site);
                BMessage entry;
                entry.AddString("site", site.c_str());
                entry.AddBool("off", choices.shields.off);
                entry.AddString("blocking", choices.blockerOff ? "off" : choices.shields.blocking.c_str());
                entry.AddBool("scripts_off", choices.shields.scriptsOff);
                entry.AddBool("https_only", choices.shields.httpsOnly);
                entry.AddBool("cookie_notices_shown", choices.shields.cookieNoticesShown);
                entry.AddBool("cross_site_cookies", choices.crossSiteCookies);
                entry.AddBool("blocker_off", choices.blockerOff);
                entry.AddBool("fingerprinting_off", choices.fingerprintingOff);
                // #639.
                entry.AddString("user_agent", choices.shields.userAgent.c_str());
                entry.AddString("web_fonts", choices.shields.webFonts.c_str());
                entry.AddBool("reader_always", choices.shields.readerAlways);
                state.AddMessage("site_shields", &entry);
            }
            // #324-#329, #338.
            state.AddBool("remove_tracking_parameters", profile.removeTrackingParameters);
            state.AddBool("skip_tracking_redirects", profile.skipTrackingRedirects);
            state.AddBool("skip_amp", profile.skipAMP);
            state.AddBool("forget_bounce_trackers", profile.forgetBounceTrackers);
            state.AddBool("global_privacy_control", profile.network.gpc);
            state.AddBool("partition_network_state", profile.network.partition);
            state.AddBool("has_forgetting", true);
            state.AddBool("forget_sites_on_close", profile.forgetSitesOnClose);
            state.AddInt32("lock_private_windows", profile.lockPrivateWindowsMinutes);
            state.AddBool("lock_private_on_saver", profile.lockPrivateWindowsOnScreenSaver);
            state.AddInt32("close_private_windows", profile.closePrivateWindowsMinutes);
            for (const auto& choice : profile.clearOnQuit) state.AddString("clear_on_quit", choice.c_str());
            state.AddBool("clear_forms_on_quit", profile.clearFormsOnQuit);
            for (const auto& [site, entry] : profile.siteShields)
                if (entry.keepSignedIn) state.AddString("kept_site", site.c_str());
#if SUMMIT_MODERN_WEBKIT
            // Preferences › Containers (#634, #635).
            for (const auto& info : summit::Containers::Shared().List()) {
                BMessage container;
                container.AddUInt32("id", info.id);
                container.AddString("name", info.name.c_str());
                container.AddString("color", info.color.c_str());
                container.AddString("icon", info.icon.c_str());
                container.AddUInt32("rgb", info.rgb);
                container.AddBool("temporary", info.temporary);
                for (const auto& rule : profile.containerRules)
                    if (rule.container == info.id) container.AddString("site", rule.host.c_str());
                state.AddMessage("container", &container);
            }
            for (const auto& [name, hosts] : summit::WaitingContainerRules(profile.containerRules)) {
                BMessage waiting;
                waiting.AddString("name", name.c_str());
                for (const auto& host : hosts) waiting.AddString("site", host.c_str());
                state.AddMessage("waiting_rules", &waiting);
            }
            state.AddInt64("new_tab_container", profile.newTabContainer);
#endif
            state.AddBool("has_network", true);
            auto addProxy = [](BMessage& into, const summit::network::ProxySettings& proxy) {
                into.AddString("proxy_mode", proxy.mode.c_str());
                into.AddString("proxy_http", proxy.http.c_str());
                into.AddString("proxy_https", proxy.https.c_str());
                into.AddString("proxy_socks", proxy.socks.c_str());
                into.AddString("proxy_bypass", proxy.bypass.c_str());
                into.AddString("proxy_exit", proxy.exitLocation.c_str());
                into.AddBool("proxy_socks_resolves", proxy.socksResolves);
                into.AddString("proxy_pac", proxy.pacURL.c_str());
            };
            addProxy(state, profile.network.proxy);
            state.AddString("private_proxy", summit::network::PrivateProxyAddress(profile.privateProxy).c_str());
            for (const auto& info : summit::Containers::Shared().List()) {
                BMessage container;
                container.AddUInt32("id", info.id);
                container.AddString("name", info.name.c_str());
                if (auto found = profile.containerProxies.find(info.id); found != profile.containerProxies.end()) {
                    container.AddBool("own_proxy", true);
                    addProxy(container, found->second);
                }
                state.AddMessage("network_container", &container);
            }
            state.AddString("extension_proxy", fExtensionProxyName.c_str());
            state.AddBool("extension_proxy_failed", fExtensionProxyFailed);
            state.AddString("secure_dns_mode", profile.network.dns.mode.c_str());
            state.AddString("secure_dns_provider", profile.network.dns.provider.c_str());
            state.AddString("secure_dns_nextdns", profile.network.dns.nextDNSId.c_str());
            state.AddString("secure_dns_custom", profile.network.dns.customURL.c_str());
            {
                auto effective = profile.network;
                if (fExtensionProxy) effective.proxy = *fExtensionProxy;
                const auto resolved = summit::network::ResolveSecureDNS(effective.dns, fNameServers);
                const auto proxied = summit::network::ProxyFor(effective.proxy, "https://example.com/");
                const bool proxyResolves = proxied && !proxied->empty() && proxied->rfind("socks5://", 0) != 0;
                state.AddString("secure_dns_status", proxyResolves ? "the proxy resolves names" : resolved.description.c_str());
            }
            {
                const auto status = summit::LinkPrivacyService::Shared().CurrentStatus();
                state.AddInt32("link_privacy_rules", int32(status.query + status.clean + status.debounce));
                state.AddInt64("link_privacy_updated", status.updated);
            }
            state.AddBool("has_protocol_handlers", true);
            for (const auto& [scheme, handler] : profile.protocolHandlers) {
                state.AddString("protocol_scheme", scheme.c_str());
                state.AddString("protocol_target", handler.target.c_str());
            }
            for (const auto& [scheme, targets] : profile.declinedProtocolHandlers) {
                if (targets.empty() || profile.protocolHandlers.count(scheme)) continue;
                state.AddString("protocol_scheme", scheme.c_str());
                state.AddString("protocol_target", "Website registration declined");
            }
            return 0;
        });
#if SUMMIT_MODERN_WEBKIT
        // What the server is doing now, and how a client reaches it.
        if (fMcp) {
            state.AddString("mcp_status", fMcp->Status().c_str());
            state.AddString("mcp_endpoint", fMcp->Endpoint().c_str());
            state.AddString("mcp_configuration", fMcp->ClientConfiguration().c_str());
            state.AddBool("mcp_environment", std::getenv("SUMMIT_MCP") || std::getenv("SUMMIT_MCP_PORT") || std::getenv("SUMMIT_MCP_TOKEN"));
        } else state.AddString("mcp_status", "Off");
#endif
        fPreferences.SendMessage(&state);
    }
#if SUMMIT_MODERN_WEBKIT
    // The built-in debugging server follows the profile's settings, and the
    // environment's SUMMIT_MCP* overrides (McpService::Apply). Its token is
    // made when it is first turned on.
    void ApplyMcpSettings()
    {
        if (!fShared) return;
        auto settings = fShared->Read([](const summit::Profile& profile) {
            return summit::McpSettings { profile.mcpEnabled, static_cast<uint16>(profile.mcpPort), profile.mcpLocalOnly, profile.mcpToken,
                profile.mcpPrivateWindows, profile.mcpAskClients };
        });
        const char* forced = std::getenv("SUMMIT_MCP");
        const bool wanted = forced && *forced ? !std::strcmp(forced, "1") : settings.enabled;
        if (wanted && settings.token.empty() && !std::getenv("SUMMIT_MCP_TOKEN")) {
            settings.token = summit::McpService::NewToken();
            const std::string token = settings.token;
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                profile.mcpToken = token;
                return summit::SharedProfile::kSettingsChanged;
            });
        }
        if (!fMcp && !wanted) return;
        if (!fMcp) {
            fMcp = std::make_unique<summit::McpService>(BMessenger(this), fProfile);
            BMessage expire(kMcpExpireSessions);
            fMcpExpiry = std::make_unique<BMessageRunner>(BMessenger(this), &expire, bigtime_t(60) * 1000000);
        }
        // Clients allowed always (#648).
        summit::mcp::Clients::Shared().SetAlwaysApproved(fShared->Read([](const summit::Profile& profile) {
            return profile.mcpApprovedClients;
        }));
        fMcp->Apply(settings);
    }
    // The user's answer about an MCP client (#648, McpApproval.h).
    void McpApprovalAnswer(const BMessage& message)
    {
        const std::string session = message.GetString("session", "");
        const auto approval = static_cast<summit::mcp::Approval>(message.GetInt32("approval", 0));
        auto& clients = summit::mcp::Clients::Shared();
        const bool allowed = approval == summit::mcp::Approval::Once || approval == summit::mcp::Approval::ThirtyMinutes
            || approval == summit::mcp::Approval::Always;
        if (approval != summit::mcp::Approval::None) clients.Approve(session, approval, summit::mcp::SteadySeconds());
        if (approval == summit::mcp::Approval::Always && fShared)
            if (const auto caller = clients.Find(session)) {
                const std::string key = summit::mcp::Clients::ClientKey(*caller);
                fShared->Change([&](summit::Profile& profile) -> uint32 {
                    if (!profile.mcpApprovedClients.insert(key).second) return 0;
                    return summit::SharedProfile::kSettingsChanged;
                });
            }
        if (auto pending = fMcpApprovals.find(session); pending != fMcpApprovals.end()) {
            for (const auto& request : pending->second) summit::McpReply(request.get(), {{"allowed", allowed}});
            fMcpApprovals.erase(pending);
        }
    }
    std::map<std::string, std::vector<std::unique_ptr<BMessage>>> fMcpApprovals;
    static constexpr uint32 kMcpExpireSessions = 'mcex';
    std::unique_ptr<BMessageRunner> fMcpExpiry;
    // The MCP server's questions for the application thread (McpService.h).
    void McpRequest(BMessage* message)
    {
        using nlohmann::json;
        const json request = json::parse(message->GetString("request", "{}"), nullptr, false);
        const std::string action = request.is_object() ? request.value("action", "") : "";
        if (action == "approve_client") {
            // A new MCP client (#648): asked in a window; the answer comes as
            // kMcpApprovalAnswer and replies to this request.
            const std::string session = request.value("session", "");
            if (session.empty() || fMcpApprovals.size() >= 8 || summit::McpWaiting::Gone(session)) {
                summit::McpReply(message, {{"allowed", false}});
                return;
            }
            auto& waiting = fMcpApprovals[session];
            waiting.emplace_back(DetachCurrentMessage());
            if (waiting.size() > 1) return; // asked already
            (new summit::McpApprovalWindow(session, request.value("client", ""), request.value("address", ""), BMessenger(this)))->Show();
            return;
        }
        if (action == "state") {
            json state = {{"quitting", fQuitting}, {"windows", fWindows.size()}, {"privateSession", bool(fPrivateContext)},
                {"downloads", fDownloads.size()}, {"profile", fProfile.string()},
                {"extensionsReady", fExtensions && fExtensions->IsReady()}};
            if (fExtensions && !fExtensions->CatalogError().empty()) state["extensionCatalogError"] = fExtensions->CatalogError();
            if (fMcp) state["mcp"] = {{"status", fMcp->Status()}, {"endpoint", fMcp->Endpoint()}};
            summit::McpReply(message, state);
            return;
        }
        if (action == "downloads") {
            // The downloads panel's list and its buttons, for test scripts.
            const std::string what = request.value("do", "list");
            const uint64 identifier = request.value("id", uint64(0));
            auto& downloads = summit::DownloadList::Default();
            const auto entry = downloads.Find(identifier);
            if (what == "start") {
                const std::string url = request.value("url", "");
                const auto window = FrontNormalWindow();
                if (url.empty() || !window.IsValid()) { summit::McpReplyError(message, "start needs a url and a normal browser window"); return; }
                BMessage start(summit::kDownloadRetry);
                start.AddString("url", url.c_str());
                window.SendMessage(&start);
            } else if (what == "clear") downloads.ClearFinished(false);
            else if (what != "list") {
                if (!entry || (entry->privateBrowsing && !summit::McpPrivateWindowsAllowed())) {
                    summit::McpReplyError(message, "no download " + std::to_string(identifier) + " (ids are in list)");
                    return;
                }
                if (what == "pause" || what == "cancel") {
                    BMessage stop(what == "pause" ? summit::kDownloadPause : summit::kDownloadCancel);
                    stop.AddUInt64("identifier", identifier);
                    PostMessage(&stop);
                } else if (what == "resume" || (what == "retry" && entry->CanContinue()))
                    ResumeDownload(identifier, FrontWindow(entry->privateBrowsing, entry->tor));
                else if (what == "retry") {
                    const auto window = FrontWindow(entry->privateBrowsing, entry->tor);
                    if (!window.IsValid()) { summit::McpReplyError(message, "retry needs a browser window of the download's kind"); return; }
                    BMessage retry(summit::kDownloadRetry);
                    retry.AddString("url", (entry->requestURL.empty() ? entry->url : entry->requestURL).c_str());
                    retry.AddUInt64("identifier", identifier);
                    window.SendMessage(&retry);
                } else if (what == "remove") downloads.Remove(identifier);
                else { summit::McpReplyError(message, "unknown do: " + what); return; }
            }
            json list = json::array();
            for (const auto& item : downloads.AllEntries()) {
                // Private windows' downloads only when MCP may see them (#488).
                if (item.privateBrowsing && !summit::McpPrivateWindowsAllowed()) continue;
                static const char* const states[] = {"active", "paused", "succeeded", "failed", "cancelled"};
                json record = {{"id", item.identifier}, {"engine", item.engine}, {"state", states[int(item.state)]},
                    {"url", item.url}, {"requestURL", item.requestURL}, {"path", item.path}, {"filename", item.filename},
                    {"received", item.received}, {"expected", item.expected}, {"partial", item.partial},
                    {"interrupted", item.interrupted}, {"restarted", item.restarted}, {"reconnecting", item.reconnecting}, {"validator", item.validator},
                    {"acceptsRanges", item.acceptsRanges}, {"canResume", item.CanResume()}, {"private", item.privateBrowsing}, {"tor", item.tor}, {"container", item.container},
                    {"status", summit::DownloadStatusText(item.Status())}};
                if (!item.error.empty()) record["error"] = item.error;
                list.push_back(std::move(record));
            }
            summit::McpReply(message, {{"downloads", list}});
            return;
        }
        if (action == "extensions") {
            json list = json::array();
            if (fExtensions) {
                for (const auto& entry : fExtensions->Entries()) {
                    json item = {{"identifier", entry.installation.identifier}, {"name", entry.installation.name},
                        {"version", entry.installation.version}, {"enabled", entry.installation.enabled}, {"loaded", entry.loaded},
                        {"installed", entry.installed}, {"baseURL", entry.baseURL}, {"privateWindows", entry.installation.allowPrivateBrowsing},
                        {"fileURLs", entry.installation.allowFileURLs}, {"order", entry.installation.installationOrder}};
                    if (!entry.error.empty()) item["error"] = entry.error;
                    if (!entry.notice.empty()) item["notice"] = entry.notice;
                    if (!entry.newTabURL.empty()) item["newTabPage"] = entry.newTabURL;
                    item["pinned"] = fShared && fShared->Read([&](const summit::Profile& profile) {
                        return profile.ExtensionActionArea(entry.installation.identifier) != "menupanel";
                    });
                    list.push_back(item);
                }
            }
            summit::McpReply(message, {{"ready", fExtensions && fExtensions->IsReady()}, {"enabled", bool(fExtensions)},
                {"installerBusy", fInstaller && fInstaller->IsBusy()},
                {"installerStatus", fInstaller ? std::string(fInstaller->Snapshot().GetString("import_status", "")) : std::string()},
                {"extensions", list}});
            return;
        }
        if (action == "extension_install") {
            // MCP install_extension: a package or unpacked folder on disk,
            // approved without the review prompt (tests and fixtures).
            if (!fExtensions || !fInstaller) { summit::McpReplyError(message, "extensions are not available in this build"); return; }
            if (!fExtensions->IsReady() || fInstaller->IsBusy()) { summit::McpReplyError(message, "the extensions are busy (loading or installing)"); return; }
            const std::string path = request.value("path", "");
            if (path.empty()) { summit::McpReplyError(message, "path is required"); return; }
            if (!fInstaller->ImportApproved(path, request.value("fileURLs", false), request.value("privateWindows", false))) {
                summit::McpReplyError(message, "the installation could not start");
                return;
            }
            summit::McpReply(message, {{"path", path}, {"note", "installing in the background: poll extensions until installerBusy is false; "
                "the installer's last status is in installerStatus"}});
            return;
        }
        if (action == "extension_enable") {
            const std::string identifier = request.value("extension", "");
            if (!fExtensions || !fInstaller) { summit::McpReplyError(message, "extensions are not available in this build"); return; }
            if (!fExtensions->IsReady() || fInstaller->IsBusy()) { summit::McpReplyError(message, "the extensions are busy (loading or installing)"); return; }
            const bool done = fExtensions->SetEnabled(identifier, request.value("enabled", true));
            RefreshExtensions();
            if (!done) { summit::McpReplyError(message, "no extension " + identifier + " (or it already is that way)"); return; }
            summit::McpReply(message, {{"extension", identifier}, {"enabled", request.value("enabled", true)}, {"note", "loading or unloading continues in the background"}});
            return;
        }
        if (action == "bookmarks") {
            // Imports and exports as the File menu does, for test scripts.
            const std::string what = request.value("do", "list");
            const std::string path = request.value("path", "");
            if (what == "import") {
                const auto outcome = summit::ImportBookmarksFrom(*fShared, path, request.value("history", true));
                if (!outcome.ok) { summit::McpReplyError(message, outcome.message); return; }
                summit::McpReply(message, {{"message", outcome.message}, {"bookmarks", outcome.bookmarks},
                    {"history", outcome.history}, {"folder", outcome.folder}});
                return;
            }
            if (what == "export") {
                const auto [html, count] = summit::BookmarksFile(*fShared);
                const auto error = summit::WriteBookmarksFile(path, html);
                if (!error.empty()) { summit::McpReplyError(message, error); return; }
                summit::McpReply(message, {{"exported", count}, {"path", path}});
                return;
            }
            std::function<json(const summit::BookmarkNode&)> node = [&](const summit::BookmarkNode& item) {
                json result = {{"id", item.id}, {"title", item.title}};
                if (!item.metadata.description.empty()) result["description"] = item.metadata.description;
                if (!item.metadata.tags.empty()) result["tags"] = item.metadata.tags;
                if (!item.metadata.keywords.empty()) {
                    result["keywords"] = json::array();
                    for (const auto& keyword : item.metadata.keywords)
                        result["keywords"].push_back({{"name", keyword.name}, {"postData", keyword.postData}, {"charset", keyword.charset}});
                }
                if (item.separator) result["separator"] = true;
                else if (!item.folder) result["url"] = item.url;
                else {
                    result["children"] = json::array();
                    for (const auto& child : item.children) result["children"].push_back(node(child));
                }
                return result;
            };
            summit::McpReply(message, fShared->Read([&](const summit::Profile& profile) {
                return json{{"bookmarks", profile.bookmarks.Count()}, {"folders", profile.bookmarks.FolderCount()},
                    {"separators", profile.bookmarks.SeparatorCount()},
                    {"bar", node(profile.bookmarks.Bar())}, {"other", node(profile.bookmarks.Other())}};
            }));
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        if (action == "containers") {
            McpContainers(message, request);
            return;
        }
#endif
        if (action == "preferences") {
            json preferences = fShared->Read([ownHistories = fShared->OwnHistories()](const summit::Profile& profile) {
                json sites = json::object();
                // Timed answers (#344) as {"allowed", "until"}.
                for (const auto& [permission, origins] : profile.sitePermissions)
                    for (const auto& [origin, allowed] : origins) {
                        const int64 until = profile.SitePermissionUntil(permission, origin);
                        if (until > 0) sites[permission][origin] = {{"allowed", allowed}, {"until", until}};
                        else sites[permission][origin] = allowed;
                    }
                json handlers = json::object();
                for (const auto& [scheme, handler] : profile.protocolHandlers) handlers[scheme] = handler.target;
                json certificates = json::array();
                for (const auto& certificate : profile.trustedCertificates) certificates.push_back(certificate.host);
                return json{{"homeURL", profile.homeURL}, {"searchEngine", profile.searchEngine}, {"restoreSession", profile.restoreSession},
                    {"interfaceStyle", profile.interfaceStyle}, {"verticalTabs", profile.verticalTabs}, {"showBookmarksBar", profile.showBookmarksBar},
                    {"bookmarks", profile.bookmarks.Count()}, {"history", profile.history.size()}, {"containersWithOwnHistory", ownHistories}, {"siteZoom", profile.siteZoom},
                    {"sitePermissions", sites}, {"protocolHandlers", handlers}, {"trustedCertificates", certificates},
                    {"privacy", {{"preventCrossSiteTracking", profile.preventCrossSiteTracking},
                        {"crossSiteCookieSites", profile.crossSiteCookieSites},
                        {"fingerprintingProtection", profile.fingerprintingProtection},
                        {"fingerprintingOff", profile.fingerprintingOff}}},
                    {"mcp", {{"enabled", profile.mcpEnabled}, {"port", profile.mcpPort}, {"localOnly", profile.mcpLocalOnly}}},
                    {"updates", {{"dailyCheck", profile.checkForUpdates}, {"lastCheck", profile.lastUpdateCheck}}}};
            });
            summit::McpReply(message, preferences);
            return;
        }
        if (action == "updates") {
            if (!fUpdates) { summit::McpReplyError(message, "the update checker is not running"); return; }
            const std::string what = request.value("do", "status");
            if (what == "check") fUpdates->Check(true);
            else if (what == "install" || what == "later" || what == "changes" || what == "cancel") {
                if (!fUpdates->Answer(what)) {
                    summit::McpReplyError(message, what == "cancel" ? "no check is waiting" : "no update window is open");
                    return;
                }
            } else if (what != "status") { summit::McpReplyError(message, "unknown updates request \"" + what + "\""); return; }
            summit::McpReply(message, fUpdates->State());
            return;
        }
        if (action == "clear_data") {
            // As Preferences › History and Data's buttons (#473: the privacy
            // probes clear between their runs): the same requests, all time.
            json requested = json::array();
            for (const auto& what : request.value("what", json::array())) {
                const std::string kind = what.is_string() ? what.get<std::string>() : std::string();
                const uint32 code = kind == "history" ? summit::kClearHistoryRequest : kind == "site_data" ? summit::kClearSiteDataRequest
                    : kind == "cache" ? summit::kClearCacheRequest : 0;
                if (!code) { summit::McpReplyError(message, "unknown kind \"" + kind + "\" (history, site_data or cache)"); return; }
                PostMessage(code);
                requested.push_back(kind);
            }
            // Removals still running in the engine's stores (those asked
            // before this request are counted; these are queued behind it).
            size_t pending = 0;
            for (const auto& [identifier, kind] : fDataRequests)
                if (kind == summit::kClearSiteDataRequest || kind == summit::kClearCacheRequest) ++pending;
            summit::McpReply(message, json{{"requested", requested}, {"pending", pending}});
            return;
        }
        summit::McpReplyError(message, "unknown request \"" + action + "\"");
    }
    // chrome.management's ExtensionInfo of an installed extension.
    nlohmann::json ExtensionInfo(const summit::ExtensionController::Entry& entry) const
    {
        return summit::ExtensionManagementInfo(entry.installation, fExtensions->PackagePath(entry.installation), entry.loaded, entry.baseURL);
    }
    const summit::ExtensionController::Entry* FindExtension(const std::string& identifier) const
    {
        if (!fExtensions) return nullptr;
        for (const auto& entry : fExtensions->Entries())
            if (entry.installation.identifier == identifier) return &entry;
        return nullptr;
    }
    // Removes it as the Extensions window does: nothing of it stays in the profile.
    bool RemoveExtension(const std::string& identifier)
    {
        if (!fExtensions || (fInstaller && fInstaller->IsBusy()) || !fExtensions->Remove(identifier)) return false;
        if (fShared)
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                return profile.unpinnedExtensions.erase(identifier) ? uint32(summit::SharedProfile::kExtensionsPinnedChanged) : 0;
            });
        RefreshExtensions();
        return true;
    }
    void ExtensionLifecycle(const char* event, const summit::ExtensionController::Entry& entry)
    {
        if (!fWebKitContext) return;
        const auto& identifier = entry.installation.identifier;
        const bool uninstalled = !std::strcmp(event, "uninstalled");
        if (uninstalled)
            fShared->Change([&](summit::Profile& profile) { return profile.ForgetExtensionSearchEngine(identifier) ? summit::SharedProfile::kSettingsChanged : 0; });
        if (uninstalled && fNamespaces)
            fNamespaces->ExtensionUninstalled(identifier);
        const auto json = uninstalled ? nlohmann::json(identifier).dump() : ExtensionInfo(entry).dump();
        fWebKitContext->NotifyExtensionsChanged(event, identifier.c_str(), json.c_str());
        // runtime.setUninstallURL's page, once it is gone.
        if (uninstalled && !entry.installation.uninstallURL.empty() && !fQuitting)
            OpenInNormalWindow(entry.installation.uninstallURL.c_str());
    }
    // B_WEBKIT_BROWSER_MANAGEMENT (WebKitContext.h): method and arguments.
    void ManagementCommand(const BMessage& message, uint64 identifier)
    {
        auto answer = [&](const nlohmann::json& value) {
            if (fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, value.dump().c_str());
        };
        auto fail = [&](status_t status, const std::string& error) {
            if (fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommand(identifier, status, { }, error.c_str());
        };
        const std::string method = message.GetString("method", "");
        const std::string caller = message.GetString("extension_identifier", "");
        const auto arguments = nlohmann::json::parse(message.GetString("arguments", "{}"), nullptr, false);
        if (!arguments.is_object()) { fail(B_BAD_VALUE, "invalid arguments"); return; }
        if (!fExtensions) { fail(B_NOT_SUPPORTED, "Extensions are not available."); return; }
        auto text = [&](const char* name) { return arguments.contains(name) && arguments[name].is_string() ? arguments[name].get<std::string>() : std::string(); };
        if (method == "getSelf" || method == "get") {
            const auto id = method == "getSelf" ? caller : text("id");
            if (auto* entry = FindExtension(id)) answer(ExtensionInfo(*entry));
            else fail(B_ENTRY_NOT_FOUND, "Failed to find extension with id " + id + ".");
            return;
        }
        if (method == "getAll") {
            auto list = nlohmann::json::array();
            for (const auto& entry : fExtensions->Entries()) list.push_back(ExtensionInfo(entry));
            answer(list);
            return;
        }
        if (method == "setEnabled") {
            const auto id = text("id");
            const bool enabled = arguments.value("enabled", true);
            auto* entry = FindExtension(id);
            if (!entry) { fail(B_ENTRY_NOT_FOUND, "Failed to find extension with id " + id + "."); return; }
            if (id == caller) { fail(B_NOT_ALLOWED, "An extension cannot change its own enabled state."); return; }
            if (entry->loaded == enabled && entry->installation.enabled == enabled) { answer(nullptr); return; }
            if ((fInstaller && fInstaller->IsBusy()) || !fExtensions->SetEnabled(id, enabled)) {
                fail(B_BUSY, "The extensions are busy; try again.");
                return;
            }
            RefreshExtensions();
            answer(nullptr);
            return;
        }
        if (method == "uninstall" || method == "uninstallSelf") {
            const auto id = method == "uninstallSelf" ? caller : text("id");
            auto* entry = FindExtension(id);
            if (!entry) { fail(B_ENTRY_NOT_FOUND, "Failed to find extension with id " + id + "."); return; }
            const bool ask = method == "uninstall" || arguments.value("showConfirmDialog", false);
            if (!ask) {
                // Its pages go away with it: answer first.
                answer(nullptr);
                if (!RemoveExtension(id)) std::fprintf(stderr, "Summit extension %s: uninstallSelf: the extensions are busy\n", id.c_str());
                return;
            }
            const auto* asking = FindExtension(caller);
            std::string question = method == "uninstall" && asking
                ? "“" + summit::ExtensionDisplayText(asking->installation.name) + "” would like to remove “"
                    + summit::ExtensionDisplayText(entry->installation.name) + "”."
                : "Remove “" + summit::ExtensionDisplayText(entry->installation.name) + "”?";
            auto* alert = summit::LossAlert("Remove extension", question.c_str(), "Remove");
            BMessage reply(kManagementUninstallAnswer);
            reply.AddUInt64("command", identifier);
            reply.AddString("target", id.c_str());
            reply.AddBool("self", id == caller);
            alert->Go(new BInvoker(new BMessage(reply), BMessenger(this)));
            return;
        }
        if (method == "getPermissionWarningsById" || method == "getPermissionWarningsByManifest") {
            nlohmann::json manifest;
            if (method == "getPermissionWarningsById") {
                auto* entry = FindExtension(text("id"));
                if (!entry) { fail(B_ENTRY_NOT_FOUND, "Failed to find extension with id " + text("id") + "."); return; }
                if (auto data = summit::ReadExtensionPackageFile(fExtensions->PackagePath(entry->installation), "manifest.json"))
                    manifest = nlohmann::json::parse(*data, nullptr, false);
            } else manifest = nlohmann::json::parse(text("manifest"), nullptr, false);
            if (!manifest.is_object()) { fail(B_BAD_VALUE, "Manifest is not valid JSON."); return; }
            answer(summit::ExtensionPermissionWarnings(manifest));
            return;
        }
        if (method == "setUninstallURL") {
            const auto url = text("url");
            if (!FindExtension(caller)) { fail(B_ENTRY_NOT_FOUND, "The extension is not installed."); return; }
            // The engine checked the address; one loaded for this session only is not in the catalog.
            fExtensions->ModifyInstallation(caller, [&](summit::InstalledExtension& record) { record.uninstallURL = url; });
            answer(nullptr);
            return;
        }
        if (method == "requestUpdateCheck") {
            if (!fExtensionUpdates) { answer({ { "status", "no_update" } }); return; }
            fExtensionUpdates->RequestCheck(caller, [context = fWebKitContext, identifier](const std::string& status, const std::string& version) {
                nlohmann::json result { { "status", status } };
                if (!version.empty()) result["version"] = version;
                if (context && identifier) context->RespondToBrowserCommandWithData(identifier, B_OK, result.dump().c_str());
            });
            return;
        }
        fail(B_NOT_SUPPORTED, "management." + method + " is not supported.");
    }
    void ManagementUninstallAnswered(const BMessage& message)
    {
        const uint64 identifier = message.GetUInt64("command", 0);
        const std::string target = message.GetString("target", "");
        const bool remove = message.GetInt32("which", 0) == 1;
        if (!remove) {
            if (fWebKitContext && identifier)
                fWebKitContext->RespondToBrowserCommand(identifier, B_CANCELED, { }, ("Extension " + target + " uninstall canceled by user.").c_str());
            return;
        }
        // An extension removing itself is gone with its answer: answer first.
        const bool self = message.GetBool("self", false);
        if (self && fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, "null");
        const bool removed = RemoveExtension(target);
        if (self || !fWebKitContext || !identifier) return;
        if (removed) fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, "null");
        else fWebKitContext->RespondToBrowserCommand(identifier, B_BUSY, { }, "The extensions are busy; try again.");
    }
    // otherwise to the front window; windows.create() opens a real window.
    void BrowserCommand(BMessage* message)
    {
        uint64 identifier = 0;
        message->FindUInt64("identifier", &identifier);
        if (message->what == B_WEBKIT_BROWSER_COMMAND_CANCELLED) {
            for (const auto& window : fWindows) window.messenger.SendMessage(message);
            return;
        }
        auto fail = [&](const char* error) {
            if (fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommand(identifier, B_ERROR, { }, error);
        };
        if (fQuitting) { fail("The browser is quitting."); return; }
        const uint32 command = message->GetUInt32("command", 0);
        // A page to open (a service worker's, from a click on its
        // notification, #148) while Summit runs without windows: its windows
        // first.
        if (fBackground && (command == B_WEBKIT_BROWSER_OPEN_TAB || command == B_WEBKIT_BROWSER_OPEN_WINDOW)) LeaveBackground();
        if (command == B_WEBKIT_BROWSER_MANAGEMENT) {
            // chrome.management and runtime's update and uninstall functions: the browser's, no window needed.
            ManagementCommand(*message, identifier);
            return;
        }
        if (command == B_WEBKIT_BROWSER_EXTENSION_UI) {
            // The browser's own parts extensions reach (#391, #392, #389).
            const std::string method = message->GetString("method", "");
            const std::string extension = message->GetString("extension_identifier", "");
            const auto arguments = nlohmann::json::parse(message->GetString("arguments", "{}"), nullptr, false);
            auto answer = [&] { if (fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, "null"); };
            if (!arguments.is_object()) {
                if (fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommand(identifier, B_BAD_VALUE);
            } else if (method == "openOptionsPage") {
                if (fBackground) LeaveBackground();
                if (ShowEmbeddedOptions(extension)) answer();
                else fail("The extension options could not be opened.");
            } else if (method == "openShortcutSettings") {
                ShowExtensionShortcuts();
                answer();
            } else if (method == "theme.update" || method == "theme.reset") {
                BMessage colors(summit::kExtensionThemeChanged);
                auto frame = summit::ExtensionThemeFramePath(arguments);
                if (!frame.empty()) {
                    if (auto* owner = FindExtension(extension)) {
                        colors.AddString("frame_package", fExtensions->PackagePath(owner->installation).c_str());
                        colors.AddString("frame_resource", frame.c_str());
                    }
                }
                if (auto rgba = arguments.find("rgba"); rgba != arguments.end() && rgba->is_object()) {
                    for (auto& [key, value] : rgba->items())
                        if (value.is_number_unsigned()) colors.AddUInt32(key.c_str(), value.get<uint32>());
                }
                BMessenger target;
                if (message->FindMessenger("window", &target) == B_OK)
                    target.SendMessage(method == "theme.reset" ? &fExtensionTheme : &colors);
                else {
                    fExtensionTheme = colors;
                    for (const auto& record : fWindows) record.messenger.SendMessage(&colors);
                }
                answer();
            } else if (method == "omnibox.setDefaultSuggestion" || method == "omnibox.suggest") {
                if (fShared && method == "omnibox.setDefaultSuggestion")
                    fShared->SetOmniboxDefault(extension, arguments.value("description", std::string()));
                // The window whose address bar asked (its request) shows them.
                BMessage update(summit::kOmniboxUpdate);
                update.AddString("extension_identifier", extension.c_str());
                update.AddString("method", method.c_str());
                update.AddString("arguments", arguments.dump().c_str());
                for (const auto& window : fWindows) window.messenger.SendMessage(&update);
                answer();
            } else if (method == "debugger.notice") {
                // chrome.debugger attached to the tab or left it (#444): its
                // window's notice bar says so while it is attached.
                BMessenger view;
                if (message->FindMessenger("view", &view) == B_OK) {
                    BMessage notice(summit::kExtensionDebuggerNotice);
                    notice.AddMessenger("view", view);
                    notice.AddString("extension_identifier", extension.c_str());
                    notice.AddString("extension_name", message->GetString("extension_name", ""));
                    notice.AddBool("attached", arguments.value("attached", false));
                    WindowOf(view).SendMessage(&notice);
                }
                answer();
            } else if (fWebKitContext && identifier)
                fWebKitContext->RespondToBrowserCommand(identifier, B_NOT_SUPPORTED);
            return;
        }
        if (command == B_WEBKIT_BROWSER_NAMESPACE) {
            // The namespaces the browser answers for extensions (#393-#395): no window needed.
            if (fNamespaces && identifier) fNamespaces->Command(*message, identifier);
            else fail("Summit does not support this API.");
            return;
        }
        if (command == B_WEBKIT_BROWSER_DOWNLOADS_UI && message->HasString("open_path")) {
            // downloads.open (#445): the extension's page asked during a
            // click; the user still says whether the file opens. The answer
            // does not wait for the question.
            const std::filesystem::path path = message->GetString("open_path", "");
            std::string name = message->GetString("extension_name", "");
            if (name.empty()) name = "An extension";
            const auto text = summit::ExtensionDisplayText(name) + " wants to open the downloaded file \u201C" + path.filename().string()
                + "\u201D in its application.\n\nOpen it only if you trust the file and where it came from.";
            auto* alert = new BAlert("Open download", text.c_str(), "Cancel", "Open", nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
            alert->SetShortcut(0, B_ESCAPE);
            BMessage reply(summit::kExtensionOpenDownloadReply);
            reply.AddString("path", path.c_str());
            alert->Go(new BInvoker(new BMessage(reply), this));
            if (fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, "null");
            return;
        }
        if (command == B_WEBKIT_BROWSER_DOWNLOADS_UI) {
            // downloads.setUiOptions: the whole browser's, no window needed.
            if (fShared) fShared->SetDownloadUIHidden(message->GetString("extension_identifier", ""), !message->GetBool("enabled", true));
            if (fWebKitContext && identifier) fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, "null");
            return;
        }
        if (command == B_WEBKIT_BROWSER_OPEN_WINDOW) {
            summit::BrowserWindowOptions options;
            options.empty = true;
            if (!fWindows.empty()) options.frame = CascadedFrame();
            // windows.create({type: "popup", focused, incognito}): the engine
            // asks for a private window only for an extension allowed in them.
            options.extensionPopup = std::strcmp(message->GetString("type", "normal"), "popup") == 0;
            options.focused = message->GetBool("focused", true);
            options.privateBrowsing = message->GetBool("private", false);
            auto* window = OpenWindow(options);
            if (!window || BMessenger(window).SendMessage(message) != B_OK) fail("The browser window is not available.");
            return;
        }
        BMessenger target;
        BMessenger named;
        if (message->FindMessenger("view", &named) == B_OK) target = WindowOf(named);
        if (!target.IsValid() && message->FindMessenger("window", &named) == B_OK)
            for (const auto& window : fWindows) if (window.messenger == named) target = named;
        // New tabs go to a normal window: only a tab or window named by an
        // extension allowed in private windows is a private one.
        if (!target.IsValid()) target = FrontNormalWindow();
        if (!target.IsValid() && command == B_WEBKIT_BROWSER_OPEN_TAB) {
            summit::BrowserWindowOptions options;
            options.empty = true;
            options.frame = CascadedFrame();
            if (auto* window = OpenWindow(options)) target = BMessenger(window);
        }
        if (!target.IsValid() || target.SendMessage(message) != B_OK) fail("The browser window is not available.");
    }
    bool ShowEmbeddedOptions(const std::string& identifier)
    {
        if (fQuitting || !fExtensions || !fWebKitContext) return false;
        for (const auto& entry : fExtensions->Entries()) {
            if (entry.installation.identifier != identifier || !entry.loaded || entry.optionsInTab || entry.optionsURL.empty()) continue;
            if (!EnsureExtensionManager() || !fExtensionWindow.LockTarget()) return false;
            BLooper* looper = nullptr;
            auto* manager = dynamic_cast<summit::ExtensionManager*>(fExtensionWindow.Target(&looper));
            bool shown = manager && manager->ShowOptions(*fWebKitContext, identifier, entry.installation.name, entry.optionsURL);
            if (looper) looper->Unlock();
            RefreshExtensions();
            return shown;
        }
        return false;
    }
    bool EnsureExtensionManager()
    {
        if (fWindows.empty() || !fExtensions || !fInstaller || fQuitting) return false;
        if (!fExtensionWindow.IsValid()) {
            auto* manager = new summit::ExtensionManager(BMessenger(this), fExtensionWindows);
            fExtensionWindow = BMessenger(manager);
            manager->Show();
        }
        return true;
    }
    // identifier: an extension to select in the window.
    void ShowExtensions(const std::string& identifier = std::string())
    {
        if (!EnsureExtensionManager()) return;
        BMessage show(summit::kShowExtensions);
        if (!identifier.empty()) show.AddString("extension_identifier", identifier.c_str());
        fExtensionWindow.SendMessage(&show);
        RefreshExtensions();
    }
    void RefreshExtensionCommands()
    {
        // Badges change often (CHANGED each time): one request at a time.
        if (fCommandsInFlight) {
            fCommandsAgain = true;
            return;
        }
        if (fWebKitContext && fExtensions && !fQuitting)
            fCommandsInFlight = fWebKitContext->GetExtensionCommands(BMessenger(this), ++fCommandsRequest) == B_OK;
    }
    void ExtensionCommandsReceived(const BMessage& message)
    {
        const uint64 identifier = message.GetUInt64("identifier", 0);
        if (identifier && identifier == fShortcutRequest) {
            // The answer to a change made in the Keyboard Shortcuts window.
            if (const status_t error = message.GetInt32("error", B_OK); error != B_OK && fShortcutsWindow.IsValid()) {
                BMessage state(summit::kExtensionShortcutsState);
                const char* reason = message.GetString("description", nullptr);
                state.AddString("status", (std::string("The keys were not changed: ") + (reason ? reason : std::strerror(error))).c_str());
                fShortcutsWindow.SendMessage(&state);
            }
            RefreshExtensionCommands();
            return;
        }
        if (identifier != fCommandsRequest) return;
        fCommandsInFlight = false;
        if (std::exchange(fCommandsAgain, false)) RefreshExtensionCommands();
        if (message.GetInt32("error", B_ERROR) != B_OK || !fExtensions) return;
        std::vector<summit::ExtensionCommandBinding> bindings;
        BMessage command;
        for (int32 i = 0; i < 1024 && message.FindMessage("command", i, &command) == B_OK; ++i)
            bindings.push_back({ command.GetString("extension_identifier", ""), command.GetString("extension_name", ""),
                command.GetString("name", ""), command.GetString("description", ""), command.GetString("shortcut", ""),
                command.GetString("suggested_shortcut", ""), {}, {} });
        // The earlier installation keeps keys a later one asks for too.
        std::map<std::string, uint64> order;
        for (const auto& entry : fExtensions->Entries()) order[entry.installation.identifier] = entry.installation.installationOrder;
        std::stable_sort(bindings.begin(), bindings.end(), [&](const auto& a, const auto& b) {
            return order[a.extension] < order[b.extension];
        });
        summit::ExtensionShortcuts::Default().Set(std::move(bindings));
        if (fShortcutsWindow.IsValid()) fShortcutsWindow.SendMessage(summit::kExtensionShortcutsState);
    }
    // The Keyboard Shortcuts window, opened or brought to the front.
    void ShowExtensionShortcuts()
    {
        if (!fExtensions) return;
        if (!fShortcutsWindow.IsValid()) {
            auto* window = new summit::ExtensionShortcutsWindow(BMessenger(this), fExtensionWindows);
            fShortcutsWindow = BMessenger(window);
            window->Show();
        } else {
            BMessage state(summit::kExtensionShortcutsState);
            state.AddBool("activate", true);
            fShortcutsWindow.SendMessage(&state);
        }
        RefreshExtensionCommands();
    }
    // From the Extensions and Keyboard Shortcuts windows.
    void ExtensionSettingsMessage(const BMessage& message)
    {
        // Preferences › Shortcuts lists extensions' keys too (#642).
        if (fExtensions && message.what == summit::kShowExtensionShortcuts && message.GetBool("from_preferences", false)) {
            ShowExtensionShortcuts();
            return;
        }
        BMessenger sender;
        if (!fExtensions || message.FindMessenger("window", &sender) != B_OK
            || (sender != fExtensionWindow && sender != fShortcutsWindow)) return;
        const char* identifier = message.GetString("extension_identifier", "");
        switch (message.what) {
            case summit::kShowExtensionShortcuts:
                ShowExtensionShortcuts();
                break;
            case summit::kExtensionShortcutsClosed:
                if (sender == fShortcutsWindow) fShortcutsWindow = {};
                break;
            case summit::kExtensionSetShortcut: {
                const char* command = message.GetString("command", "");
                const char* shortcut = message.GetString("shortcut", nullptr);
                if (*identifier && *command && fWebKitContext)
                    fWebKitContext->SetExtensionCommandShortcut(identifier, command, shortcut, BMessenger(this), ++fShortcutRequest);
                break;
            }
            case summit::kExtensionCheckUpdates:
                if (fExtensionUpdates) fExtensionUpdates->CheckNow();
                break;
            case summit::kExtensionSetAutoUpdate: {
                const bool enabled = message.GetBool("enabled", true);
                fExtensions->ModifyInstallation(identifier, [enabled](summit::InstalledExtension& record) { record.autoUpdate = enabled; });
                break;
            }
            case summit::kExtensionApproveUpdate:
                if (fExtensionUpdates) fExtensionUpdates->Approve(identifier);
                break;
        }
        RefreshExtensions();
    }
    // uBlock Origin and Summit's own blocker (#318) both on: said once, with
    // a choice to keep both (each page's requests are then checked twice) or
    // to leave blocking to uBlock Origin.
    void CheckBlockerNotice()
    {
        if (!fExtensions || !fShared) return;
        const bool due = fShared->Read([](const summit::Profile& profile) {
            return profile.contentBlocking != "off" && !profile.contentBlockingNoticeShown;
        });
        if (!due) return;
        std::string name;
        for (const auto& entry : fExtensions->Entries()) {
            const auto& id = entry.installation.identifier;
            const bool ublock = entry.installation.name.find("uBlock Origin") != std::string::npos
                || id == "uBlock0@raymondhill.net" || id == "cjpalhdlnbpafiamejdnhcphjbkeiagm";
            if (ublock && entry.loaded && entry.installation.enabled) name = entry.installation.name;
        }
        if (name.empty()) return;
        fShared->Change([](summit::Profile& profile) -> uint32 {
            profile.contentBlockingNoticeShown = true;
            return summit::SharedProfile::kSettingsChanged;
        });
        const std::string text = name + " and Summit's own tracker and ad blocker are both on. They work together, "
            "but every request is then checked twice. uBlock Origin does more (scripts, element picking); Summit's "
            "blocker is faster. You can change this later in Settings › Privacy.";
        auto* alert = new BAlert("Blocking", text.c_str(), "Turn off Summit's blocker", "Keep both");
        alert->SetShortcut(1, B_ESCAPE);
        alert->Go(new BInvoker(new BMessage('cbnr'), this));
    }

    void RefreshExtensions()
    {
        UpdateSavedExtensionProxies();
        if (fAwaitingStartupPage && fExtensions && (fExtensions->IsReady() || !fExtensions->CatalogError().empty())) {
            fAwaitingStartupPage = false;
            const summit::ExtensionController::Entry* winner = nullptr;
            for (const auto& entry : fExtensions->Entries()) {
                if (entry.loaded && !entry.startupURL.empty()
                    && (!winner || entry.installation.installationOrder > winner->installation.installationOrder))
                    winner = &entry;
            }
            if (!fQuitting) OpenStartupWindows(winner ? winner->startupURL : std::string());
        }
        if (fExtensions && fExtensions->IsReady())
            for (auto& pending : std::exchange(fPendingExtensionTabs, {})) PostMessage(&pending);
        if (fExtensions && fShared) {
            // Like Chrome, the most recently installed enabled extension that
            // overrides the new tab page supplies it.
            std::string newTab;
            uint64 order = 0;
            for (const auto& entry : fExtensions->Entries()) {
                if (entry.loaded && !entry.newTabURL.empty() && entry.installation.installationOrder >= order) {
                    newTab = entry.newTabURL;
                    order = entry.installation.installationOrder;
                }
            }
            fShared->SetNewTabOverride(std::move(newTab));
            std::vector<summit::SharedProfile::ExtensionSidebar> sidebars;
            for (const auto& entry : fExtensions->Entries())
                if (entry.loaded && !entry.sidebarURL.empty())
                    sidebars.push_back({entry.installation.identifier, entry.sidebarTitle, entry.sidebarURL});
            fShared->SetExtensionSidebars(std::move(sidebars));
            // Options pages (#359) and address bar keywords (#391).
            std::vector<summit::SharedProfile::ExtensionUIInfo> extensionUI;
            for (const auto& entry : fExtensions->Entries())
                if (entry.loaded)
                    extensionUI.push_back({entry.installation.identifier, entry.installation.name, entry.optionsURL,
                        entry.omniboxKeyword, entry.optionsInTab, entry.installation.origins});
            fShared->SetExtensionUI(std::move(extensionUI));
            fShared->Change([&](summit::Profile& profile) -> uint32 {
                bool changed = false;
                for (const auto& entry : fExtensions->Entries())
                    if (entry.loaded && entry.installed)
                        changed |= profile.RememberExtensionActionArea(entry.installation.identifier, entry.defaultActionArea);
                return changed ? summit::SharedProfile::kExtensionsPinnedChanged : 0;
            });
            if (fWebKitContext) {
                // action.getUserSettings (#389): whether the button is pinned.
                // The engine fires onUserSettingsChanged only for a change.
                for (const auto& entry : fExtensions->Entries()) {
                    if (!entry.loaded) continue;
                    const bool pinned = fShared->Read([&](const summit::Profile& profile) {
                        return profile.ExtensionActionArea(entry.installation.identifier) != "menupanel";
                    });
                    const std::string settings = nlohmann::json{{"isOnToolbar", pinned}}.dump();
                    fWebKitContext->NotifyExtensionUIEvent(entry.installation.identifier.c_str(), "action.userSettings", settings.c_str());
                }
                // theme.getCurrent (#392): the colours the windows draw with.
                fWebKitContext->NotifyExtensionUIEvent(nullptr, "theme.changed", summit::ExtensionThemeColorsJSON().c_str());
            }
            // Bookmarks and history pages, home page and link handlers the
            // loaded extensions take over (#379); the most recently
            // installed one wins, as with the new tab page.
            std::vector<const summit::ExtensionController::Entry*> ordered;
            for (const auto& entry : fExtensions->Entries())
                if (entry.loaded && !entry.baseURL.empty()) ordered.push_back(&entry);
            std::stable_sort(ordered.begin(), ordered.end(), [](auto* a, auto* b) {
                return a->installation.installationOrder < b->installation.installationOrder;
            });
            summit::SharedProfile::ExtensionOverrides overrides;
            std::vector<summit::SearchEngine> searchEngines;
            const summit::ExtensionCatalog catalog(fProfile / "Extensions");
            for (const auto* entry : ordered) {
                const auto manifest = summit::ReadExtensionPackageFile(catalog.PackagePath(entry->installation), "manifest.json", 1024 * 1024);
                if (!manifest) continue;
                auto parsed = summit::ParseExtensionOverrides(*manifest, entry->baseURL, entry->installation.identifier);
                if (parsed.searchProvider) searchEngines.push_back(std::move(*parsed.searchProvider));
                if (!parsed.bookmarks.empty()) overrides.bookmarks = parsed.bookmarks;
                if (!parsed.history.empty()) overrides.history = parsed.history;
                if (!parsed.homepage.empty()) overrides.homepage = parsed.homepage;
                for (auto& handler : parsed.protocolHandlers)
                    overrides.protocolHandlers[handler.scheme] = {handler.name.empty() ? entry->installation.name : handler.name, handler.url};
            }
            summit::SetExtensionSearchEngines(std::move(searchEngines));
            fShared->SetExtensionOverrides(std::move(overrides));
            std::set<std::string> loaded;
            for (const auto& entry : fExtensions->Entries())
                if (entry.loaded) loaded.insert(entry.installation.identifier);
            fShared->KeepDownloadUIHiddenBy(loaded);
            // For the cards on store pages: Install, or Manage when installed.
            std::map<std::string, summit::SharedProfile::InstalledExtensionInfo> installed;
            for (const auto& entry : fExtensions->Entries())
                installed[entry.installation.identifier] = {entry.installation.name, entry.loaded || entry.installation.enabled};
            fShared->SetInstalledExtensions(std::move(installed));
            CheckBlockerNotice();
        }
        if (!fExtensionWindow.IsValid() || !fExtensions || !fInstaller) return;
        BMessage state = fInstaller->Snapshot();
        state.what = summit::kExtensionsState;
        state.AddBool("ready", fExtensions->IsReady());
        state.AddString("catalog_error", fExtensions->CatalogError().c_str());
        state.AddString("removal_error", fExtensions->RemovalError().c_str());
        if (fExtensionUpdates) {
            state.AddString("update_status", fExtensionUpdates->Status().c_str());
            state.AddBool("checking", fExtensionUpdates->IsChecking());
        }
        for (const auto& entry : fExtensions->Entries()) {
            BMessage item;
            item.AddString("identifier", entry.installation.identifier.c_str());
            item.AddString("name", entry.installation.name.c_str());
            item.AddString("version", entry.installation.version.c_str());
            item.AddString("error", entry.error.c_str());
            item.AddString("notice", entry.notice.c_str());
            item.AddString("block_reason", entry.installation.blockReason.c_str());
            item.AddBool("block_overridden", entry.installation.blockOverridden);
            item.AddString("options_url", entry.loaded ? entry.optionsURL.c_str() : "");
            item.AddBool("enabled", entry.installation.enabled);
            item.AddBool("loaded", entry.loaded);
            item.AddBool("installed", entry.installed);
            item.AddBool("private", entry.installation.allowPrivateBrowsing);
            item.AddBool("private_restricted", entry.installation.restrictPrivateBrowsing.value_or(false));
            item.AddString("base_url", entry.baseURL.c_str());
            item.AddString("source", entry.installation.source.c_str());
            item.AddBool("auto_update", entry.installation.autoUpdate);
            item.AddInt64("updated", entry.installation.updated);
            if (fExtensionUpdates) {
                item.AddString("update_note", fExtensionUpdates->Note(entry.installation.identifier).c_str());
                item.AddBool("update_waiting", fExtensionUpdates->IsWaiting(entry.installation.identifier));
            }
            // Where its icon is (the window reads the manifest's icons).
            item.AddString("package", summit::ExtensionCatalog(fProfile / "Extensions").PackagePath(entry.installation).c_str());
            item.AddBool("pinned", !fShared || fShared->Read([&](const summit::Profile& profile) {
                return profile.ExtensionActionArea(entry.installation.identifier) != "menupanel";
            }));
            state.AddMessage("entry", &item);
        }
        fExtensionWindow.SendMessage(&state, static_cast<BHandler*>(nullptr), 0);
    }
#endif
    // One Summit per profile folder (#93). Another build or package of
    // Summit (the registrar keeps one of each executable) that finds the
    // folder in use hands what it was asked to open to the one using it, and
    // quits; a copy that does not answer gets a message, never a wait.
    bool LockProfile()
    {
        auto lock = std::make_unique<summit::ProfileLock>();
        const bigtime_t deadline = system_time() + 8000000;
        while (true) {
            int64_t holder = 0;
            std::string error;
            const auto result = lock->Take(fProfile, Team(), holder, error);
            if (result == summit::ProfileLock::Result::Taken) {
                fProfileLock = std::move(lock);
                return true;
            }
            if (result == summit::ProfileLock::Result::Unsupported) {
                std::fprintf(stderr, "Summit: the profile folder cannot be locked (%s); using it anyway\n", error.c_str());
                return true;
            }
            if (holder > 0 && holder != Team()) {
                const status_t handed = HandToRunningCopy(static_cast<team_id>(holder));
                if (handed == B_OK) {
                    std::fprintf(stderr, "Summit: the profile is in use by team %lld; handed this start to it\n",
                        static_cast<long long>(holder));
                    PostMessage(B_QUIT_REQUESTED);
                    return false;
                }
                // There, and not answering: the pages wait in its queue,
                // and are not sent again.
                if (handed != B_BAD_TEAM_ID && handed != B_BAD_PORT_ID) break;
            }
            // One that is quitting lets go in a moment.
            if (system_time() > deadline) break;
            snooze(250000);
        }
        StartupError("Another copy of Summit is using this profile and does not answer:\n" + fProfile.string()
            + "\n\nQuit it first, or start this one with --profile and another folder.");
        return false;
    }
#if SUMMIT_MODERN_WEBKIT
    // --automation ADDRESS:PORT: WebDriver's remote automation socket
    // (docs/webdriver.md). Its sessions open windows of their own, marked
    // as automated (BrowserWindow::MarkAutomated).
    void StartAutomation()
    {
        const auto colon = fAutomation.rfind(':');
        const long port = colon == std::string::npos ? 0 : std::strtol(fAutomation.c_str() + colon + 1, nullptr, 10);
        if (colon == std::string::npos || colon == 0 || port <= 0 || port > 65535) {
            std::fprintf(stderr, "Summit: --automation needs ADDRESS:PORT, not \"%s\"\n", fAutomation.c_str());
            return;
        }
        std::string version;
        app_info info;
        BFile file;
        BAppFileInfo appInfo;
        version_info versionInfo;
        if (GetAppInfo(&info) == B_OK && file.SetTo(&info.ref, B_READ_ONLY) == B_OK && appInfo.SetTo(&file) == B_OK
            && appInfo.GetVersionInfo(&versionInfo, B_APP_VERSION_KIND) == B_OK)
            version = std::to_string(versionInfo.major) + "." + std::to_string(versionInfo.middle) + "." + std::to_string(versionInfo.minor);
        std::string address = fAutomation.substr(0, colon);
        // This computer only (#488): the socket has no authentication.
        // SUMMIT_REMOTE_AUTOMATION=1 (a testing switch) allows another
        // address, for a driver on another machine.
        if (address == "localhost") address = "127.0.0.1";
        const char* remote = std::getenv("SUMMIT_REMOTE_AUTOMATION");
        if (address.rfind("127.", 0) != 0 && !(remote && !std::strcmp(remote, "1"))) {
            std::fprintf(stderr, "Summit: refused remote automation on %s: only 127.0.0.1 is allowed\n", fAutomation.c_str());
            return;
        }
        // The everyday profile only when Preferences › Developer allows it,
        // as Chrome refuses its default profile and Safari asks for "Allow
        // Remote Automation"; a profile folder of its own (--profile) is
        // for tests.
        if (fDefaultProfile && !fShared->Read([](const summit::Profile& profile) { return profile.automationAllowed; })) {
            std::fprintf(stderr, "Summit: refused remote automation of your own profile: allow it in Preferences › "
                "Developer, or start Summit with --profile and another folder\n");
            return;
        }
        const status_t status = fWebKitContext->EnableRemoteAutomation(address.c_str(), static_cast<uint16>(port), "Summit", version.c_str());
        if (status != B_OK)
            std::fprintf(stderr, "Summit: could not open the automation socket at %s: %s\n", fAutomation.c_str(), std::strerror(status));
        else {
            std::fprintf(stderr, "Summit: remote automation on %s\n", fAutomation.c_str());
            summit::SetAutomationActive(address + ":" + std::to_string(port));
        }
    }
#endif
    // B_BAD_TEAM_ID or B_BAD_PORT_ID: that copy is gone.
    status_t HandToRunningCopy(team_id team)
    {
        status_t status = B_ERROR;
        BMessenger running(nullptr, team, &status);
        if (status != B_OK || !running.IsValid()) return B_BAD_TEAM_ID;
        BMessage start(B_ARGV_RECEIVED);
        std::vector<std::string> arguments { "Summit" };
        for (const auto& app : fPendingWebApps) arguments.insert(arguments.end(), {"--app", app});
#if SUMMIT_MODERN_WEBKIT
        if (!fAutomation.empty()) arguments.insert(arguments.end(), {"--automation", fAutomation});
#endif
#if SUMMIT_MODERN_WEBKIT
        if (fURLSource == summit::kRoutedArgument) arguments.push_back(summit::kRoutedArgument);
        else if (!fURLSource.empty()) start.AddString("source", fURLSource.c_str());
#endif
        arguments.insert(arguments.end(), fURLs.begin(), fURLs.end());
#if SUMMIT_MODERN_WEBKIT
        // Browser profiles (#157).
        if (fNewWindowRequested) arguments.push_back(summit::kNewWindowArgument);
        for (const auto& forwarded : fForwardedStarts) {
            BMessage click(B_ARGV_RECEIVED);
            click.AddInt32("argc", static_cast<int32>(forwarded.size()));
            for (const auto& argument : forwarded) click.AddString("argv", argument.c_str());
            if (const status_t sent = running.SendMessage(&click, static_cast<BHandler*>(nullptr), 2000000); sent != B_OK) return sent;
        }
        if (arguments.size() == 1 && !fForwardedStarts.empty()) return B_OK;
#endif
        if (arguments.size() == 1) start.what = B_SILENT_RELAUNCH;
        else {
            start.AddInt32("argc", static_cast<int32>(arguments.size()));
            for (const auto& argument : arguments) start.AddString("argv", argument.c_str());
        }
        // The reply (B_NO_REPLY once it has been handled) says that it was.
        BMessage reply;
        if (const status_t sent = running.SendMessage(&start, &reply, 2000000, 6000000); sent != B_OK) return sent;
        be_roster->ActivateApp(team);
        return B_OK;
    }
    // Once when the profile cannot be saved (a full disk), however often it is
    // tried again, and once more when it is saved after all (#837).
    void TellSavingTrouble(const std::string& error)
    {
        if (fQuitting) return;
        const std::string before = fSavingNotice;
        fSavingNotice = error.empty() ? std::string() : "Summit cannot save your changes: " + error + ". It keeps trying.";
        BMessage show(error.empty() ? summit::kDismissWindowNotice : summit::kWindowNotice);
        if (error.empty()) show.AddString("if_text", before.c_str());
        else show.AddString("text", fSavingNotice.c_str());
        if (error.empty())
            for (const auto& window : fWindows) window.messenger.SendMessage(&show);
        auto window = FrontNormalWindow();
        if (!window.IsValid()) window = FrontWindow();
        if (!error.empty()) window.SendMessage(&show);
        else {
            BMessage status(summit::kFileWorkDone);
            status.AddString("text", "Your changes are saved again.");
            window.SendMessage(&status);
        }
    }
    // Quitting while the profile could not be saved: once more, else the
    // person decides.
    void SaveForQuit()
    {
        SaveWithoutContainer();
        while (fShared && !fShutdownRequest && !fSavingNotice.empty()) {
            std::string error;
            if (fShared->Save(error)) break;
            auto* alert = new BAlert("Summit", ("Summit could not save your latest changes: " + error
                + ".\n\nIf you quit now, they are lost.").c_str(), "Quit", "Try again", nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
            alert->SetShortcut(1, B_ESCAPE);
            if (alert->Go() == 0) break;
        }
        fSavingNotice.clear();
    }
    // What the window says about a profile that could not be read.
    std::string ProfileNotice() const
    {
        if (!fShared || fShared->LoadError().empty()) return { };
        const auto damaged = fShared->DamagedCopy().filename().string();
        const std::string kept = damaged.empty() ? std::string() : " The damaged file was kept as " + damaged + ".";
        if (fShared->Writable() && fShared->RestoredFrom().empty())
            return "Your profile could not be read and there was no earlier copy, so Summit started a new one." + kept;
        const time_t when = static_cast<time_t>(fShared->RestoredTime());
        const time_t now = std::time(nullptr);
        struct tm local { };
        char text[64] = "";
        if (when > 0 && localtime_r(&when, &local))
            std::strftime(text, sizeof text, now - when < 6 * 86400 ? "%A, %H:%M" : "%e %B, %H:%M", &local);
        std::string date = text;
        date.erase(0, date.find_first_not_of(' '));
        // Another program may hold the file (#817), or it is a newer Summit's.
        if (!fShared->Writable())
            return "Summit could not read your profile and left it as it is. " + (fShared->RestoredFrom().empty() ? std::string("Changes")
                : "This is a copy" + (date.empty() ? std::string() : " from " + date) + "; changes") + " are not saved until Summit restarts.";
        return "Your profile was damaged. Summit restored it from " + (date.empty() ? std::string("an earlier copy") : date)
            + " and saves it again." + kept;
    }
    void StartupError(const std::string& message)
    {
        fExitStatus = 1;
        std::fprintf(stderr, "Summit: %s\n", message.c_str());
        (new BAlert("Summit", message.c_str(), "Quit", nullptr, nullptr,
            B_WIDTH_AS_USUAL, B_STOP_ALERT))->Go();
        PostMessage(B_QUIT_REQUESTED);
    }
#if SUMMIT_MODERN_WEBKIT
    std::shared_ptr<BWebKitContext> fWebKitContext;
    std::shared_ptr<BWebKitContext> fPrivateContext;
    // The engine identifiers of the Tor session's downloads.
    // Those still running after their windows closed, and their sessions.
    std::map<uint64, std::shared_ptr<BWebKitContext>> fLeavingDownloads;
    // The network settings' part of Tor sessions among fRetiredPrivateContexts.
    std::map<BWebKitContext*, std::pair<std::string, std::map<std::string, int>>> fEndedTorSessions;
    // Closed private sessions whose downloads are still being cancelled.
    std::vector<std::shared_ptr<BWebKitContext>> fRetiredPrivateContexts;
    std::map<BWebKitContext*, std::unique_ptr<summit::DownloadListener>> fDownloadListeners;
    summit::CaptureIndicator fCaptureIndicator;
    std::vector<BMessage> fPendingExtensionTabs;
    BMessage fExtensionTheme { summit::kExtensionThemeChanged };
    std::map<uint64, uint32> fDataRequests;
    // Sizes asked for by the Preferences window, by request.
    std::map<uint64, BMessenger> fSizeReplies;
    // The record of bounces to clear: by the request that clears the data
    // first (since), and by the one that asks what is left (since, quitting).
    std::map<uint64, int64> fClearBouncesAfter;
    struct BounceClearing { int64 since; bool quitting; uint64 note; };
    std::map<uint64, BounceClearing> fBounceClearings;
    summit::StoreRequests fStoreRequests;
    uint64 fNextDataRequest = 0;
    bool fAwaitingStartupPage = false;
    std::unique_ptr<summit::ExtensionPermissionPrompt> fPermissionPrompts;
    std::unique_ptr<summit::SitePermissionService> fSitePermissions;
    std::unique_ptr<summit::ExtensionNamespaces> fNamespaces;
    std::unique_ptr<summit::SitePermissionService> fPrivateSitePermissions;
    // Tor windows (#330): their context, Summit's tor, the session's circuit
    // isolation secret and the sites given new circuits, the component's
    // installation (what it does now, its error).
    std::shared_ptr<BWebKitContext> fTorContext;
    std::unique_ptr<summit::TorService> fTor;
    bool fUpdatesThroughTor = false;
    std::string fTorSecret;
    std::map<std::string, int> fTorGenerations;
    int fTorCircuitCounter = 0;
    std::string fTorInstalling, fTorInstallError;
    std::unique_ptr<summit::SitePermissionService> fTorSitePermissions;
    // Off-the-record visits' sessions (#345), by token.
    struct OffTheRecordSession {
        std::shared_ptr<BWebKitContext> context;
        std::unique_ptr<summit::SitePermissionService> permissions;
    };
    std::map<uint64, OffTheRecordSession> fOffTheRecord;
    uint64 fNextOffTheRecord = 0;
    std::unique_ptr<summit::ExtensionController> fExtensions;
    std::unique_ptr<summit::ExtensionInstaller> fInstaller;
    std::unique_ptr<summit::ExtensionUpdater> fExtensionUpdates;
    // Extensions › Keyboard Shortcuts…, and the engine requests for the
    // commands' keys and for a change of them.
    BMessenger fShortcutsWindow;
    uint64 fCommandsRequest = 0, fShortcutRequest = 0;
    bool fCommandsInFlight = false, fCommandsAgain = false;
    std::unique_ptr<summit::McpService> fMcp;
    std::unique_ptr<summit::UpdateChecker> fUpdates;
    // The update window installed a new build: the quit under way starts
    // Summit again (TakeRelaunch).
    bool fUpdateRestart = false;
    BMessenger fExtensionWindow;
    std::shared_ptr<std::atomic<unsigned>> fExtensionWindows = std::make_shared<std::atomic<unsigned>>(0);
    bool fWaitingForNativeUI = false;
    bool fNativeUIExitReady = false;
    bool fCancellingDownloads = false;
    // Browser profiles (#157, Profiles.h).
    // Background: the last window closed while sites may send push messages
    // (#148); Summit runs on without windows (EnterBackground).
    enum class QuitScope { User, LastWindow, OtherProfile, Background };
    // What started the quit under way: File › Quit (or Deskbar's, or an
    // update) quits every profile's Summit; closing the last window, or a
    // quit that another profile's Summit asked for, only this one.
    QuitScope fQuitScope = QuitScope::User;
    // Running without windows for push messages (EnterBackground).
    bool fBackground = false;
    // A start that only asked for a new window (kNewWindowArgument), and
    // notification clicks, for the Summit that has the profile.
    bool fNewWindowRequested = false;
    bool fSessionWaits = false; // LetSessionWait
    std::vector<std::vector<std::string>> fForwardedStarts;
    std::string fClickedWatch;
    std::unique_ptr<summit::PageWatcher> fPageWatcher;
    // A watched page's notification was clicked: the page in its container and
    // space. Right after the start once there is a window.
    void OpenWatchedPage(BMessage& message)
    {
        const std::string name = message.GetString("name", "");
        for (const auto& watch : summit::pagewatch::Watches(fShared->SinceLastVisit()).List()) {
            if (summit::PageWatcher::Name(watch) != name) continue;
            const auto window = FrontNormalWindow();
            if (!window.IsValid()) {
                if (fBackground) LeaveBackground();
                const int32 tries = message.GetInt32("tries", 0);
                message.SetInt32("tries", tries + 1);
                if (tries == 0 && !fWindows.empty()) OpenWindow(summit::BrowserWindowOptions { .frame = CascadedFrame() });
                if (tries < 20) BMessageRunner::StartSending(BMessenger(this), &message, 500000, 1);
                return;
            }
            BMessage open(summit::kPageWatch);
            open.AddString("action", "open");
            open.AddString("url", watch.Address().c_str());
            open.AddUInt32("container", watch.container);
            open.AddString("space", watch.space.c_str());
            window.SendMessage(&open);
            if (window.LockTarget()) {
                BLooper* looper = nullptr;
                window.Target(&looper);
                if (auto* shown = dynamic_cast<BWindow*>(looper)) {
                    if (shown->IsMinimized()) shown->Minimize(false);
                    shown->Activate();
                }
                looper->Unlock();
            }
            return;
        }
    }
    bool ProfilesMessage(BMessage* message)
    {
        switch (message->what) {
            case summit::kProfilesChanged:
                summit::ReloadProfiles();
                for (const auto& window : fWindows) window.messenger.SendMessage(summit::kProfilesChanged);
                return true;
            case summit::kOpenProfileWindow: {
                const std::string id = message->GetString("id", "");
                if (fQuitting || id.empty()) return true;
                if (id == summit::CurrentProfileID()) {
                    if (fBackground) {
                        LeaveBackground();
                        return true;
                    }
                    summit::BrowserWindowOptions options;
                    options.frame = CascadedFrame();
                    OpenWindow(options);
                    return true;
                }
                std::string error;
                if (summit::StartProfile(id, true, error) != B_OK) {
                    std::fprintf(stderr, "Summit: could not open profile %s: %s\n", id.c_str(), error.c_str());
                    (new BAlert("Summit", ("Could not open the profile: " + error).c_str(), "OK"))->Go(nullptr);
                }
                return true;
            }
            case summit::kQuitWithOtherProfiles: {
                if (fQuitting) return true;
                BMessage quit(B_QUIT_REQUESTED);
                quit.AddBool("summit:profiles", true);
                PostMessage(&quit);
                return true;
            }
        }
        return false;
    }
    // Push messages (#148) arrive only while Summit runs (the network
    // process keeps the connection to the push service), so closing the last
    // window leaves it running without windows when a site may notify, unless
    // Preferences › General says otherwise. It stays in the Deskbar's list of
    // applications, where it can be quit, and starting it again opens its
    // windows (LeaveBackground). File › Quit quits as before.
    bool KeepRunningForNotifications() const
    {
        if (!fWebKitContext || fShutdownRequest || !fAutomation.empty()) return false;
        return fShared->Read([](const summit::Profile& profile) {
            if (!profile.backgroundNotifications) return false;
            const auto notifications = profile.sitePermissions.find("notifications");
            if (notifications == profile.sitePermissions.end()) return false;
            for (const auto& [origin, allowed] : notifications->second)
                if (allowed) return true;
            return false;
        });
    }
    // The last window has closed, its tabs kept as for a quit.
    void EnterBackground()
    {
        SUMMIT_QUIT_TRACE("running on without windows, for notifications");
        fQuitting = false;
        fDownloadQuitApproved = false;
        fBackground = true;
        fClosedWhileQuitting.clear();
        fShared->SaveSoon();
        // What the start asked for was opened then (ReadyToRun keeps it);
        // what was started while the windows closed opens now.
        fURLs.clear();
        fPendingWebApps.clear();
        fNewWindowRequested = false;
        for (auto& url : std::exchange(fRelaunchArguments, { })) fURLs.push_back(std::move(url));
        if (std::exchange(fRelaunch, false) || !fURLs.empty()) LeaveBackground();
    }
    // Summit was started again, or a page is to open: the windows that were
    // open (as a start would: Preferences › General) and what was asked for.
    void LeaveBackground()
    {
        if (!fBackground || fQuitting) return;
        fBackground = false;
        SUMMIT_QUIT_TRACE("windows again");
        auto sessions = fShared->TakeWindowSessions();
        if (std::exchange(fSessionWaits, false)) {
            sessions = fShared->SavedWindows();
            fShared->SetKeepSavedWindows(false);
            summit::Containers::Shared().SetHeld(kSavedSessionHolder, {});
        }
        const bool restore = fShared->Read([](const summit::Profile& profile) { return profile.restoreSession; });
        if (!fPendingWebApps.empty() && fURLs.empty()) {
            if (restore) LetSessionWait(sessions);
            for (const auto& app : std::exchange(fPendingWebApps, {})) OpenWebApp(app);
        } else if (restore && !sessions.empty()) {
            for (auto& session : sessions) {
                summit::BrowserWindowOptions options;
                options.session = std::move(session);
                OpenWindow(options);
            }
            for (const auto& url : fURLs) OpenInNormalWindow(url);
        } else {
            summit::BrowserWindowOptions options;
            options.urls = fURLs;
            TakeLastPlace(options, sessions);
            OpenWindow(options);
        }
        if (fWindows.empty()) OpenWindow(summit::BrowserWindowOptions());
        fURLs.clear();
        fNewWindowRequested = false;
    }
#endif
    // Only a web app opens (#978): the last session stays saved as it is, and
    // opens with the first window that is not an app's or a private one.
    void LetSessionWait(const std::vector<summit::WindowSession>& saved)
    {
        if (saved.empty()) return;
        fSessionWaits = true;
        fShared->SetSavedWindows(saved);
        fShared->SetKeepSavedWindows(true);
#if SUMMIT_MODERN_WEBKIT
        std::set<uint32> held;
        for (const auto& session : saved) held.insert(session.containers.begin(), session.containers.end());
        held.erase(0);
        summit::Containers::Shared().SetHeld(kSavedSessionHolder, std::move(held));
#endif
    }
    // Its front window, null when none waits.
    summit::BrowserWindow* OpenWaitingSession()
    {
        if (!std::exchange(fSessionWaits, false)) return nullptr;
        summit::BrowserWindow* front = nullptr;
        if (fShared->Read([](const summit::Profile& profile) { return profile.restoreSession; })) {
            const bool loadNone = fShared->Read([](const summit::Profile& profile) { return profile.startUnloaded; });
            for (const auto& session : fShared->SavedWindows()) {
                summit::BrowserWindowOptions options;
                options.session = session;
                options.loadNone = loadNone;
                front = OpenWindow(options);
            }
        }
        // Not before: a save in between would have neither.
        fShared->SetKeepSavedWindows(false);
#if SUMMIT_MODERN_WEBKIT
        summit::Containers::Shared().SetHeld(kSavedSessionHolder, {});
#endif
        return front;
    }
    // A start that does not bring the last session back: its window has the
    // place and size of the last one all the same (#916).
    static void TakeLastPlace(summit::BrowserWindowOptions& options, const std::vector<summit::WindowSession>& saved)
    {
        if (saved.empty()) return;
        std::copy(std::begin(saved.back().frame), std::end(saved.back().frame), options.session.frame);
        options.session.maximized = saved.back().maximized;
    }
#if SUMMIT_MODERN_WEBKIT
    // As the quit starts, with windows open.
    void ProfilesQuit()
    {
        if (fQuitScope == QuitScope::User && !fShutdownRequest) summit::QuitOtherProfiles();
        // Its windows open again with the default profile's next time.
        if (fQuitScope != QuitScope::LastWindow && fQuitScope != QuitScope::Background) summit::SetReopenProfile(true);
    }
    void ReopenProfiles()
    {
        for (const auto& entry : summit::KnownProfiles().entries) {
            if (!entry.reopen || entry.id == summit::CurrentProfileID() || summit::RunningProfileTeam(entry.id) >= 0) continue;
            std::string error;
            if (summit::StartProfile(entry.id, false, error) != B_OK)
                std::fprintf(stderr, "Summit: could not reopen profile %s: %s\n", entry.id.c_str(), error.c_str());
        }
    }
#endif
    bool fWebKitInitialized = false;
    int fExitStatus = 0;
    std::filesystem::path fProfile;
    std::vector<std::string> fURLs;
#if SUMMIT_MODERN_WEBKIT
    // Where they come from: an application's signature, or kRoutedArgument.
    std::string fURLSource;
#endif
    // --automation ADDRESS:PORT (StartAutomation), empty without it.
    std::string fAutomation;
    // The profile is Summit's own settings folder (no --profile).
    bool fDefaultProfile = false;
    // Web apps asked for before the first window opened (#75).
    std::vector<std::string> fPendingWebApps;
    std::unique_ptr<summit::ProfileLock> fProfileLock;
    // Started again after an update (kRestoreSessionArgument): the last
    // session's windows and tabs open whatever Preferences say.
    bool fRestoreAfterUpdate = false;
    // Safe Mode (#628): started with --safe-mode or Shift held. One new
    // window, the last session kept for later, no extensions until asked.
    bool fSafeMode = false;
    // First-run setup (#647): --no-first-run, and whether this start shows
    // it (Summit's own connections are held until it completes).
    bool fNoFirstRun = false;
    bool fFirstRunPending = false;
    bool fSafeModeExtensionsOff = false;
#if SUMMIT_MODERN_WEBKIT
    // Set by ManageContainers, for the MCP server's answer.
    bool fContainerChangeFailed = false;
    // Temporary containers (#634): when each was made (one that no tab
    // holds yet is kept a moment), and the check after one lost a holder.
    std::map<uint32, bigtime_t> fTemporaryMade;
    std::unique_ptr<BMessageRunner> fTemporaryCheck, fContainerSave;
    static constexpr uint32 kRemoveUnusedTemporaryContainers = 'rutc', kSaveWithoutContainer = 'swct';
    // The saved session holds its temporary containers in Safe Mode.
    static constexpr uint64 kSavedSessionHolder = 1, kDownloadsHolder = 2;
#endif
};

// The executable this instance runs.
static std::string ExecutablePath()
{
    int32 cookie = 0;
    image_info image;
    while (get_next_image_info(B_CURRENT_TEAM, &cookie, &image) == B_OK) {
        if (image.type == B_APP_IMAGE) return image.name;
    }
    return { };
}

// A quitting instance keeps a port of this name from the moment it leaves the
// registrar until its profile is written.
// Browser profiles (#157): one per profile folder, as several profiles'
// Summits run the same executable at once.
static std::string ExitingPortName(const std::filesystem::path& profile)
{
    char name[B_OS_NAME_LENGTH];
    std::snprintf(name, sizeof(name), "Summit exits %016zx", std::hash<std::string>()(ExecutablePath() + "\n" + profile.string()));
    return name;
}

// The profile folder Summit uses without --profile.
static std::filesystem::path DefaultProfileFolder()
{
    BPath path;
    if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) != B_OK || path.Append(
#if SUMMIT_MODERN_WEBKIT
            "SummitModern"
#else
            "Summit"
#endif
        ) != B_OK)
        return { };
    return path.Path();
}

// The profile folder a start names (its last --profile), as ReadyToRun
// resolves it.
static std::filesystem::path StartProfileFolder(int argc, char** argv)
{
    std::filesystem::path folder;
    for (int i = 1; i + 1 < argc; ++i) if (!std::strcmp(argv[i], "--profile")) folder = argv[++i];
    if (folder.empty()) folder = DefaultProfileFolder();
    std::error_code error;
    auto resolved = std::filesystem::absolute(folder, error);
    if (!error) resolved = std::filesystem::weakly_canonical(resolved, error);
    return error ? folder : resolved;
}

// A start of the same Summit just after it quit would read the profile while
// that instance still writes it (seconds, on a Raspberry Pi's SD card): wait
// for it, up to 20 s.
static void WaitForExitingInstance(const std::filesystem::path& profile)
{
    const std::string name = ExitingPortName(profile);
    if (find_port(name.c_str()) < 0) return;
    const bigtime_t deadline = system_time() + 20000000;
    while (find_port(name.c_str()) >= 0 && system_time() < deadline) snooze(50000);
}

static void StartAgain(const std::vector<std::string>& arguments)
{
    // The new Summit inherits this one's descriptors: the debugging server's
    // listening socket would keep its port taken, unanswered, and stderr is
    // the log capture's pipe, which nobody reads once this one is gone.
#if SUMMIT_MODERN_WEBKIT
    summit::mcplog::RestoreStderr();
#endif
    for (int fd = 3, limit = std::min(getdtablesize(), 65536); fd < limit; ++fd)
        if (const int flags = fcntl(fd, F_GETFD); flags >= 0 && !(flags & FD_CLOEXEC)) fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    std::vector<std::string> strings { ExecutablePath() };
    strings.insert(strings.end(), arguments.begin(), arguments.end());
    std::vector<const char*> argv;
    for (const auto& string : strings) argv.push_back(string.c_str());
    argv.push_back(nullptr);
    thread_id thread = load_image(static_cast<int32>(strings.size()), argv.data(), const_cast<const char**>(environ));
    if (thread >= 0) resume_thread(thread);
    SUMMIT_QUIT_TRACE("started again with %zu arguments: %s", arguments.size(), thread >= 0 ? "yes" : std::strerror(thread));
}

static int RunApplication()
{
    umask(0077);
    status_t status = B_NO_INIT;
    std::shared_ptr<summit::SharedProfile> profile;
    std::unique_ptr<summit::ProfileLock> lock;
    std::vector<std::string> relaunchArguments;
    bool relaunch = false;
    port_id exiting = -1;
    int exitStatus = 0;
    {
        SummitApp app(status);
        if (status == B_ALREADY_RUNNING)
            return 0; // The registrar delivered the launch arguments to the existing instance.
        if (status != B_OK) {
            std::fprintf(stderr, "Summit: could not initialize the native application: %s\n", std::strerror(status));
            return 1;
        }
        app.Run();
        SUMMIT_QUIT_TRACE("application loop ended");
#if SUMMIT_MODERN_WEBKIT
        summit::WatchedKeyStore::EndWatching();
#else
        if (app.WebKitInitialized()) BWebPage::ShutdownOnce();
#endif
        exitStatus = app.ExitStatus();
        profile = app.Profile();
        lock = app.TakeProfileLock();
        relaunch = app.TakeRelaunch(relaunchArguments);
        if (profile) exiting = create_port(1, ExitingPortName(app.ProfileFolder()).c_str());
    }
    // The application has left the registrar: a new start makes a new
    // instance, which waits for the port. The profile's last write (the
    // saver thread's, then its own) happens with the last reference.
    SUMMIT_QUIT_TRACE("application destroyed");
    profile = nullptr;
    // An export to a slow drive.
    summit::FinishFileWork(std::chrono::seconds(10));
    SUMMIT_QUIT_TRACE("profile saved");
    lock.reset();
    if (exiting >= 0) delete_port(exiting);
    if (relaunch) StartAgain(relaunchArguments);
    return exitStatus;
}

// libnetwork's resolver re-reads nsswitch.conf whenever the path it looks at
// is newer than its last parse, builds that path in a static buffer without a
// lock, and its scanner calls exit() when it is handed the settings directory
// instead of the file (docs/kunanyios-platform-issues.md): a name lookup on
// another thread could end the network process or a web process. Until
// libnetwork is fixed, every Summit process makes its first lookup before it
// has other threads, and the file is kept newer than the directories a torn
// path can name, so that a later look at either finds nothing new to parse.
// #411: the installed package (on packagefs) takes the environment's test
// switches only with --testing; a bundle of its own keeps them.
extern char** environ;
static void GateTestingSwitches(int argc, char** argv)
{
    bool testing = false;
    for (int i = 1; i < argc; ++i)
        if (argv[i] == summit::testing::kTestingArgument) testing = true;
    std::string binary, folder;
    image_info image;
    int32 cookie = 0;
    while (get_next_image_info(B_CURRENT_TEAM, &cookie, &image) == B_OK) {
        if (image.type != B_APP_IMAGE) continue;
        binary = image.name;
        break;
    }
    bool release = false;
    if (!binary.empty()) {
        folder = std::filesystem::path(binary).parent_path().string();
        fs_info info;
        struct stat status;
        if (stat(binary.c_str(), &status) == 0 && fs_stat_dev(status.st_dev, &info) == 0)
            release = !std::strcmp(info.fsh_name, "packagefs");
    }
    summit::testing::GateEnvironment(release, testing, environ, folder);
    if (const auto& ignored = summit::testing::IgnoredSwitches(); !ignored.empty()) {
        std::string names;
        for (const auto& name : ignored) names += (names.empty() ? "" : ", ") + name;
        std::fprintf(stderr, "Summit: ignoring %s (start with --testing to keep them)\n", names.c_str());
    }
}

static void PrepareResolver()
{
    static const char* const file = "/boot/system/settings/network/nsswitch.conf";
    struct stat conf {};
    if (stat(file, &conf) != 0) {
        if (FILE* out = std::fopen(file, "wx")) {
            std::fputs("# Created by Summit: the sources libnetwork uses without this file.\n"
                "# See Summit docs/kunanyios-platform-issues.md before removing it.\nhosts: files dns\n", out);
            std::fclose(out);
        }
    } else {
        for (const char* directory : { "/boot/system/settings", "/boot/system/settings/network" }) {
            struct stat above {};
            if (!stat(directory, &above) && above.st_mtime > conf.st_mtime) {
                utimes(file, nullptr);
                break;
            }
        }
    }
    if (struct addrinfo* result = nullptr; !getaddrinfo("localhost", nullptr, nullptr, &result) && result)
        freeaddrinfo(result);
}

#if SUMMIT_MODERN_WEBKIT
namespace summit { int RunMcpDebugHelper(int argc, char** argv); }
#endif

int main(int argc, char** argv)
{
    summit::SurviveClosedPipes();
#if SUMMIT_MODERN_WEBKIT
    // The MCP server's stacks and profile tools run Summit again as a short
    // debugger of a team (McpDebugHelper.cpp), never as a second browser.
    if (argc >= 2 && !std::strcmp(argv[1], "--mcp-debug-helper")) return summit::RunMcpDebugHelper(argc, argv);
#else
    (void)argc;
    (void)argv;
#endif
    // Started by the system for a web link or a page (Summit is the default
    // browser), not by its launcher: take the launcher's environment.
    summit::ApplyLaunchEnvironment();
    GateTestingSwitches(argc, argv);
    PrepareResolver();
    WaitForExitingInstance(StartProfileFolder(argc, argv));
    // Pages get 10 frames in error.stack, as in Chrome, not JavaScriptCore's
    // 100: every error walks the stack that far when it is made. One of
    // uBlock Origin's YouTube filters traps JSON.stringify and, for a value
    // that does not serialize, throws and catches a SyntaxError: 1.6 million
    // in 80 s of YouTube (issue #22). The web processes inherit this; set it
    // to override.
    setenv("JSC_defaultErrorStackTraceLimit", "10", 0);
#if SUMMIT_MODERN_WEBKIT
    // Web processes started from now on report their crashes to Summit,
    // whose crash page offers to send the report.
    summit::StartCrashReporter();
#endif
    // The application thread runs WebKit's main loop: every frame, input
    // reply and IPC message of every tab passes through it. Under the load of
    // many tabs it competes with dozens of web processes, so it runs at the
    // priority of window threads. SUMMIT_UI_PRIORITY=normal leaves it alone.
    if (const char* priority = std::getenv("SUMMIT_UI_PRIORITY"); !priority || std::strcmp(priority, "normal"))
        set_thread_priority(find_thread(nullptr), B_DISPLAY_PRIORITY);
    const int status = RunApplication();
#if SUMMIT_MODERN_WEBKIT
    // RunApplication destroys the native application after its asynchronous
    // window/context cleanup. WebKit worker TLS destructors may still be
    // finishing, so do not race them with libbe's global handler-token table
    // destruction. This matches the Haiku WebKit helper-process exit path.
    SUMMIT_QUIT_TRACE("exiting");
    summit::ExitAfterApplication(status);
#else
    return status;
#endif
}
