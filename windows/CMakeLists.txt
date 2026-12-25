cmake_minimum_required(VERSION 3.25)
project(SummitWindows LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0a00
    _CRT_SECURE_NO_WARNINGS SUMMIT_AIROS=0 SUMMIT_TARGET_NAME="Windows")
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W3;/Gy;/Gw;/guard:cf;/Z7;/EHsc;/bigobj>")
add_link_options(/guard:cf /debug:full /dynamicbase /highentropyva /nxcompat /opt:ref /opt:icf /incremental:no)
set(root "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(core "${root}/src/core")
set(sources CloudSync SyncPanel SyncRecords SyncTabs SyncTransport SyncVault SavedDetails LocalSignIns LocalCards PaymentCards PasswordHealth PasswordReport PasswordSuggestion AutoFill FormHistory ExtensionPrivacy
    ExtensionArchiveInstall ExtensionBlocklist ExtensionCatalog ExtensionIdentity ExtensionManagement ExtensionPackage
    ExtensionStore ExtensionUpdate ExtensionUpdateCheck StoreOffer WebAppManifest
    FindReplace AutoPictureInPicture DarkPages PageCapture PageSelection ScrollChrome SelectionSearch
    Address AddressField Bangs BeforeContact BookmarkIO BookmarkKeywords BookmarkQueries Bookmarks BrowserImport BrowserImportChromium BrowserImportFirefox BrowserImportArc BrowserImportZen BrowserImportArdia SidebarImport BrowserImportStore EngineCookies ContentBlocker ContentBlockerService FilterListText BlockElement Connection DownloadHistory DownloadPlace DownloadText CrashReport EnergySaver
    Favicon HistoryVisits ImportDatabase InternalPages LinkPrivacy ListsManifest LoadError LogText NetworkSettings RequestRoute PrivacyStats Profile ProfileWriter ProxyScript Protocol
    PageTweaks ReadingList ReleaseSignature SinceLastVisit SinceLastVisitScript Suggest Tor UpdateCheck UserAgent Zoom
    Calculator UnitConversion Commands PageLinks ContainerRules SettingsIndex Shortcuts SiteSearch SearchSuggest Spaces Pins
    TabHygiene TabOrganizer TabStrip TabTiling LinkRouting MouseGestures PagePinch MemorySaver CloseQuestions SiteDefaults TabGroups LiveFolders
    PageLanguage TranslationModels
    Mcp McpAgent McpClients McpHttp HttpsOnly)
list(TRANSFORM sources PREPEND "${core}/")
list(TRANSFORM sources APPEND ".cpp")
add_library(summit_core STATIC ${sources})
target_include_directories(summit_core PUBLIC "${root}/src" "${root}/vendor" "${DEPS}/include")
target_link_libraries(summit_core PUBLIC "${DEPS}/lib/libcrypto.lib" "${DEPS}/lib/icuuc.lib" ws2_32)
# The language detector of translation, as in the root CMakeLists.txt.
file(STRINGS "${root}/vendor/cld2/sources.list" SUMMIT_CLD2_SOURCES)
list(TRANSFORM SUMMIT_CLD2_SOURCES PREPEND "${root}/vendor/cld2/")
add_library(summit_cld2 STATIC ${SUMMIT_CLD2_SOURCES})
target_compile_options(summit_cld2 PRIVATE -w -Wno-c++11-narrowing)
target_link_libraries(summit_core PRIVATE summit_cld2)

set(SUMMIT_VERSION "0.1.0.0" CACHE STRING "Windows release version")
set(SUMMIT_COMMIT "local" CACHE STRING "Source revision")
set(SUMMIT_INSTANCE "" CACHE STRING "Suffix of a development build's profile folder, to run beside an installed Summit")
if (SUMMIT_INSTANCE)
    add_compile_definitions(SUMMIT_INSTANCE=L"${SUMMIT_INSTANCE}")
endif ()
string(REPLACE "." "," PE_VERSION "${SUMMIT_VERSION}")
configure_file(Summit.rc.in Summit.rc @ONLY)
configure_file(Data.rc.in Data.rc @ONLY)
# The resource compiler names no files it reads: without these a changed page
# script or list would not get into a build by hand over an older one (CI's has
# the commit in its flags and compiles this anew each time).
file(STRINGS "${CMAKE_CURRENT_BINARY_DIR}/Data.rc" embedded REGEX "RCDATA +\"")
list(TRANSFORM embedded REPLACE "^[^\"]*\"([^\"]*)\".*$" "\\1")
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/Data.rc" PROPERTIES OBJECT_DEPENDS "${embedded}")
set(resources "${CMAKE_CURRENT_BINARY_DIR}/Summit.rc" Summit.manifest)
add_executable(Launcher WIN32 Launcher.cpp ${resources})
set_target_properties(Launcher PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
target_link_options(Launcher PRIVATE /entry:SummitLaunch)
# summit-cli (#738): drives the running Summit from scripts, over its debugging
# server. One file beside the launcher, so with the static C++ runtime. The C
# library is Windows' own (ucrtbase.dll, in every Windows 10 and later): the
# static one calls its initialisers through Control Flow Guard, but lld-link
# leaves them out of the guard table, so the program ended before it began.
add_executable(summit-cli "${root}/tools/cli/summit-cli.cpp" "${core}/CommandLine.cpp" ${resources})
set_target_properties(summit-cli PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
target_include_directories(summit-cli PRIVATE "${root}/src" "${root}/vendor")
target_compile_definitions(summit-cli PRIVATE SUMMIT_VERSION="${SUMMIT_VERSION}")
target_link_libraries(summit-cli PRIVATE ws2_32 shell32 ole32)
target_link_options(summit-cli PRIVATE /nodefaultlib:libucrt.lib /defaultlib:ucrt.lib)
add_executable(SignatureTests "${root}/tests/ReleaseSignatureTests.cpp")
target_link_libraries(SignatureTests PRIVATE summit_core)
add_executable(UpdateTests "${root}/tests/UpdateCheckTests.cpp")
target_link_libraries(UpdateTests PRIVATE summit_core)
add_executable(HistoryTests "${root}/tests/HistoryPageTests.cpp")
target_link_libraries(HistoryTests PRIVATE summit_core)
# Starts the built summit-cli against a server of its own.
add_executable(CommandLineTests "${root}/tests/CommandLineTests.cpp" "${core}/CommandLine.cpp")
target_link_libraries(CommandLineTests PRIVATE summit_core ws2_32)
foreach (test SyncVault SyncRecords SyncService SyncPanel SavedDetails ExtensionArchiveInstall)
    add_executable(${test}Tests "${root}/tests/${test}Tests.cpp")
    target_link_libraries(${test}Tests PRIVATE summit_core)
endforeach ()
target_sources(SavedDetailsTests PRIVATE "${root}/src/ui/PageScripts.cpp")
add_executable(ProfileTests "${root}/tests/windows/ProfileTests.cpp")
target_link_libraries(ProfileTests PRIVATE summit_core)
set(allocator "${ENGINE}/../webkit/Source/bmalloc")
set(pas "${allocator}/libpas/src/libpas")
add_executable(CompactHeapTests "${root}/tests/windows/CompactHeapTests.c"
    "${pas}/pas_compact_heap_reservation.c" "${pas}/pas_heap_lock.c"
    "${pas}/pas_futex.c" "${pas}/pas_lock.c" "${pas}/pas_monotonic_time.c" "${pas}/pas_page_malloc.c")
target_include_directories(CompactHeapTests PRIVATE "${allocator}/bmalloc" "${pas}")
target_compile_definitions(CompactHeapTests PRIVATE PAS_BMALLOC=1 USE_SUMMIT=1 BUILDING_bmalloc)
target_link_libraries(CompactHeapTests PRIVATE synchronization)
add_executable(SummitUpdate WIN32 Update.cpp ${resources})
target_compile_definitions(SummitUpdate PRIVATE SUMMIT_WVERSION=L"${SUMMIT_VERSION}")
target_link_libraries(SummitUpdate PRIVATE summit_core winhttp comctl32)
set(HEADERS "${ENGINE}/WebKit/Headers" CACHE PATH "Directory containing WebKit C API headers")
add_executable(Summit WIN32 Blocker.cpp Browser.cpp Capture.cpp Window.cpp Chrome.cpp Tab.cpp Tabs.cpp Strip.cpp Access.cpp Icons.cpp Menu.cpp Commands.cpp Palette.cpp Preferences.cpp PreferencePages.cpp Script.cpp Split.cpp Preview.cpp PageMenu.cpp Reader.cpp PictureInPicture.cpp MediaPanel.cpp Downloads.cpp DownloadPanel.cpp Startup.cpp Links.cpp MoveTabs.cpp MemorySaver.cpp TabCards.cpp Mouse.cpp Translation.cpp LoopbackServer.cpp MainThread.cpp SearchEngines.cpp Dialogs.cpp FileDialogs.cpp History.cpp Extensions.cpp Sync.cpp SyncDialogs.cpp SinceLastVisit.cpp TorService.cpp WindowsHello.cpp "${root}/src/ui/PageScripts.cpp" Prompt.rc "${CMAKE_CURRENT_BINARY_DIR}/Data.rc" ${resources})
target_compile_definitions(Summit PRIVATE USE_SUMMIT=1 SUMMIT_WVERSION=L"${SUMMIT_VERSION}" SUMMIT_COMMIT="${SUMMIT_COMMIT}")
target_include_directories(Summit PRIVATE "${HEADERS}")
target_link_libraries(Summit PRIVATE summit_core "${ENGINE}/lib/WebKit2.lib" comctl32 comdlg32 shlwapi dwmapi d2d1 dwrite dxgi crypt32 runtimeobject shcore uxtheme ws2_32)
target_sources(Summit PRIVATE TranslateText.cpp)
target_sources(Summit PRIVATE PanelDialog.cpp DeviceTabs.cpp Import.cpp LiveFolders.cpp LinkRules.cpp)
# The debugging server (#738); screenshots become PNG with windowscodecs.
target_sources(Summit PRIVATE Mcp.cpp McpTools.cpp)
target_link_libraries(Summit PRIVATE ws2_32 windowscodecs)
# The panel of a closed tab group or a folder of pinned tabs (#736).
target_sources(Summit PRIVATE GroupPanel.cpp)
target_sources(Summit PRIVATE EngineFolders.cpp)
target_sources(Summit PRIVATE PageTools.cpp SystemMedia.cpp)
# Hidden tabs and covered windows (#692); wtsapi32 tells of a locked session.
target_sources(Summit PRIVATE Freezing.cpp StorageAccess.cpp SiteQuestions.cpp WebNotifications.cpp)
target_link_libraries(Summit PRIVATE wtsapi32)
# Console diagnostics for the test VM, never packaged in the installer.
add_executable(ContextBench "${root}/tools/windows/ContextBench.cpp")
target_include_directories(ContextBench PRIVATE "${HEADERS}" "${ENGINE}/JavaScriptCore/Headers")
target_link_libraries(ContextBench PRIVATE "${ENGINE}/lib/WebKit2.lib" "${ENGINE}/lib/JavaScriptCore.lib")
add_executable(RunLoopTests "${root}/tests/windows/RunLoopTests.cpp")
target_compile_options(RunLoopTests PRIVATE /std:c++latest)
target_compile_definitions(RunLoopTests PRIVATE USE_SUMMIT=1)
target_include_directories(RunLoopTests PRIVATE "${ENGINE}/WTF/Headers" "${ENGINE}/bmalloc/Headers"
    "${ENGINE}/JavaScriptCore/Headers" "${ENGINE}" "${DEPS}/include")
target_link_libraries(RunLoopTests PRIVATE "${ENGINE}/lib/JavaScriptCore.lib")
set(media "${ENGINE}/../media/prefix")
set(platform "${root}/engine/windows/platform")
add_executable(MP4AudioTests "${root}/tests/windows/MP4AudioTests.cpp")
target_include_directories(MP4AudioTests PRIVATE "${platform}" "${ENGINE}/../webkit/Source/WebCore/platform/graphics/haiku")
add_executable(AudioTempoTests "${root}/tests/windows/AudioTempoTests.cpp" "${platform}/SummitTempo.cpp")
target_include_directories(AudioTempoTests PRIVATE "${platform}" "${media}/include")
target_link_libraries(AudioTempoTests PRIVATE "${media}/lib/avfilter.lib" "${media}/lib/avutil.lib")
add_executable(PlaybackTimerTests "${root}/tests/windows/PlaybackTimerTests.cpp")
target_include_directories(PlaybackTimerTests PRIVATE "${platform}")
add_library(summit_decoder STATIC "${platform}/SummitDecoder.cpp")
target_include_directories(summit_decoder PUBLIC "${platform}" "${media}/include" "${DEPS}/include")
target_link_libraries(summit_decoder PUBLIC "${DEPS}/lib/libyuv.lib")
foreach(library avcodec avformat avutil swscale swresample)
    target_link_libraries(summit_decoder PUBLIC "${media}/lib/${library}.lib")
endforeach()
add_executable(DecoderBench "${root}/tools/windows/DecoderBench.cpp" "${root}/tools/windows/VideoAdapters.cpp")
target_link_libraries(DecoderBench PRIVATE summit_decoder "${ENGINE}/lib/JavaScriptCore.lib" dxgi dxguid d3d11 user32)
# Guard the video worker's SIMD output against rounding changes when Skia moves.
add_executable(ScaleTests "${root}/tests/windows/ScaleTests.cpp")
target_include_directories(ScaleTests PRIVATE "${ENGINE}/Skia/Headers/top"
    "${ENGINE}/Skia/Headers/mod" "${ENGINE}/../webkit/Source/ThirdParty/skia")
target_compile_definitions(ScaleTests PRIVATE SK_R32_SHIFT=16 SK_RELEASE "SK_TRIVIAL_ABI=[[clang::trivial_abi]]")
target_link_directories(ScaleTests PRIVATE "${DEPS}/lib")
target_link_libraries(ScaleTests PRIVATE "${ENGINE}/lib/Skia.lib" summit_decoder dwrite d3d11 dxgi opengl32 usp10
    icuuc harfbuzz libpng16 jpeg libwebp libwebpdemux zlib)
add_library(summit_trust STATIC "${platform}/WindowsTrust.cpp")
target_include_directories(summit_trust PUBLIC "${platform}" "${DEPS}/include")
target_link_libraries(summit_trust PUBLIC crypt32 "${DEPS}/lib/libcrypto.lib" "${DEPS}/lib/libssl.lib" "${DEPS}/lib/libcurl.lib")
# The requests Summit makes itself.
add_library(summit_requests STATIC "${core}/OwnRequest.cpp" "${core}/ExtensionStoreDownload.cpp")
target_link_libraries(summit_requests PUBLIC summit_core summit_trust)
target_link_libraries(Summit PRIVATE summit_requests)
target_link_libraries(SummitUpdate PRIVATE summit_requests)
# The proxy that both programs use (#875).
target_sources(summit_requests PRIVATE SystemProxy.cpp)
add_executable(TrustTests "${root}/tests/windows/TrustTests.cpp")
target_link_libraries(TrustTests PRIVATE summit_trust)
target_sources(Summit PRIVATE Autoplay.cpp)
target_sources(Summit PRIVATE FormResend.cpp)
target_sources(Summit PRIVATE Unloading.cpp)
target_sources(Summit PRIVATE ResumeDownloads.cpp)
target_sources(Summit PRIVATE ReplaceBar.cpp)
target_sources(Summit PRIVATE PageCaptures.cpp)
target_sources(Summit PRIVATE SignIn.cpp)
target_sources(Summit PRIVATE ExternalLinks.cpp)
target_sources(Summit PRIVATE Share.cpp)
target_sources(Summit PRIVATE BusyTabs.cpp)
target_sources(Summit PRIVATE Clearing.cpp)
target_sources(Summit PRIVATE FocusMode.cpp EnergySaver.cpp WebsiteColors.cpp PrivateLock.cpp)
target_sources(Summit PRIVATE SmallCommands.cpp TaskManager.cpp Processes.cpp)
target_sources(Summit PRIVATE PageTweaks.cpp)
# What extensions ask of the browser (#946).
target_sources(Summit PRIVATE ExtensionCommands.cpp ExtensionAccess.cpp ExtensionDesk.cpp "${core}/ExtensionBrowserData.cpp" "${core}/ExtensionShortcut.cpp")
target_sources(Summit PRIVATE WebApps.cpp "${core}/WebAppIcon.cpp")
target_link_libraries(Summit PRIVATE bcrypt)
target_sources(Summit PRIVATE ReadingList.cpp OfflineCopies.cpp PrivacyReport.cpp Feeds.cpp FirstRun.cpp)
target_sources(summit_core PRIVATE "${core}/Feeds.cpp" "${core}/FeedPages.cpp" "${core}/FirstRun.cpp")
target_sources(Summit PRIVATE ResponsiveDesign.cpp ../linux/common/Responsive.cpp)
target_sources(Summit PRIVATE PageSource.cpp)
target_sources(Summit PRIVATE SavePage.cpp)
target_sources(Summit PRIVATE JumpList.cpp ExportBookmarks.cpp SearchSuggestions.cpp LoadErrors.cpp FilterLists.cpp BlockElement.cpp Connection.cpp FieldList.cpp HttpsOnly.cpp SecureFiles.cpp CrashNotes.cpp Bookmarks.cpp BookmarkBar.cpp)
target_sources(Summit PRIVATE SiteWarnings.cpp "${core}/BeforeContact.cpp" "${core}/SafeBrowsing.cpp" "${core}/SafeBrowsingUpdater.cpp")
target_sources(Summit PRIVATE OffTheRecord.cpp "${core}/RequestOtr.cpp")
target_sources(Summit PRIVATE SitePanel.cpp "${core}/PageProtections.cpp")
target_link_libraries(Summit PRIVATE iphlpapi normaliz)
target_sources(Summit PRIVATE Certificates.cpp "${core}/CertificateWarning.cpp")
# Saved passwords (#935); credui and secur32 ask for the Windows password.
target_sources(Summit PRIVATE Passwords.cpp IdentityCheck.cpp AutoFillLists.cpp)
target_link_libraries(Summit PRIVATE credui secur32)
# Print and Save as PDF (#934).
target_sources(Summit PRIVATE Print.cpp)
target_link_libraries(Summit PRIVATE d3d11 prntvpt winspool)
