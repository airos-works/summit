# Summit for Linux: the shared core (src/core), the browser both desktops
# share (common/) and the two interfaces, GNOME's (gnome/, GTK 4 and
# libadwaita) and KDE's (kde/, Qt 6), on the engine built by
# tools/linux/build-engine.sh (WPE WebKit with Summit's engine work).
#
#   tools/linux/run.sh tools/linux/build-app.sh <x86_64|arm64>
cmake_minimum_required(VERSION 3.25)
project(SummitLinux VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
# A line that only looks as if it belonged to the "if" above it.
add_compile_options(-Werror=misleading-indentation)
get_filename_component(SUMMIT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

option(SUMMIT_GNOME "Build the GNOME interface (GTK 4, libadwaita)" ON)
option(SUMMIT_KDE "Build the KDE interface (Qt 6)" ON)
set(SUMMIT_VERSION "${PROJECT_VERSION}" CACHE STRING "The version About shows")
set(SUMMIT_PREFIX "/opt/summit" CACHE PATH "Where Summit is installed")

find_package(PkgConfig REQUIRED)
# WPE's GLib dependencies can put the system library directory ahead of
# Summit's patched libsoup. Resolve libsoup first, including on a sysroot
# build. A separate group name also invalidates the old cached selection.
pkg_check_modules(SUMMIT_WPE REQUIRED IMPORTED_TARGET libsoup-3.0>=3.8.2 wpe-webkit-2.0 wpe-platform-2.0)
if(NOT "${CMAKE_SYSROOT}/opt/summit-deps/lib/libsoup-3.0.so" IN_LIST SUMMIT_WPE_LINK_LIBRARIES)
    message(FATAL_ERROR "Summit needs the patched libsoup from tools/linux/build-deps.sh")
endif()
pkg_check_modules(SUMMIT_GLIB REQUIRED IMPORTED_TARGET glib-2.0 gio-2.0 gio-unix-2.0 epoxy xkbcommon)
pkg_check_modules(SUMMIT_GIO REQUIRED IMPORTED_TARGET gio-2.0)
# The libraries built from source (tools/linux/build-deps.sh): OpenSSL's
# libssl, libcrypto and libcurl, all static (libcurl needs both).
set(OPENSSL_USE_STATIC_LIBS TRUE)
find_package(OpenSSL REQUIRED COMPONENTS Crypto SSL)
find_package(ZLIB REQUIRED)
find_library(SUMMIT_CURL_LIBRARY NAMES libcurl.a PATHS /opt/summit-deps/lib REQUIRED)
find_path(SUMMIT_CURL_INCLUDE curl/curl.h PATHS /opt/summit-deps/include REQUIRED NO_DEFAULT_PATH)

# ---------------------------------------------------------------- the shared core

file(STRINGS "${SUMMIT_ROOT}/vendor/cld2/sources.list" SUMMIT_CLD2_SOURCES)
list(TRANSFORM SUMMIT_CLD2_SOURCES PREPEND "${SUMMIT_ROOT}/vendor/cld2/")
add_library(summit_cld2 STATIC ${SUMMIT_CLD2_SOURCES})
target_compile_options(summit_cld2 PRIVATE -w)
set_target_properties(summit_cld2 PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Every file, as air/OS's Makefile and Android's CMakeLists build it.
file(GLOB SUMMIT_CORE_SOURCES CONFIGURE_DEPENDS "${SUMMIT_ROOT}/src/core/*.cpp")
# air/OS's page scripts (plain text) that Linux injects too (#469).
list(APPEND SUMMIT_CORE_SOURCES "${SUMMIT_ROOT}/src/ui/PageScripts.cpp")
add_library(summit_core STATIC ${SUMMIT_CORE_SOURCES})
target_include_directories(summit_core PUBLIC "${SUMMIT_ROOT}/src" "${SUMMIT_ROOT}/vendor" PRIVATE "${SUMMIT_CURL_INCLUDE}")
target_compile_definitions(summit_core PRIVATE SUMMIT_LINUX_DESKTOP=1 CURL_STATICLIB)
target_compile_options(summit_core PRIVATE -Wall -Wno-unused-parameter)
target_link_libraries(summit_core PUBLIC "${SUMMIT_CURL_LIBRARY}" OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB ${CMAKE_DL_LIBS} PRIVATE summit_cld2)

# ---------------------------------------------------------------- the shared browser

# Which video decoders GStreamer has (common/VideoDrivers.cpp); the engine links it too.
pkg_check_modules(SUMMIT_GST REQUIRED IMPORTED_TARGET gstreamer-1.0)
add_library(summit_desktop STATIC common/Browser.cpp common/SharedWindows.cpp common/BuiltInResources.cpp common/Containers.cpp common/ContainerHistory.cpp common/Downloads.cpp common/PrivateDownload.cpp common/RecentFiles.cpp common/RecentFilesWatch.cpp common/ElementPicker.cpp common/Extensions.cpp common/ExtensionKeys.cpp
    common/AutoFill.cpp common/Feeds.cpp common/Keymap.cpp common/Mcp.cpp common/McpBrowserTools.cpp common/McpPageTools.cpp common/Pages.cpp common/Passkeys.cpp common/Fingerprint.cpp common/Passwords.cpp common/PictureInPicture.cpp common/Protections.cpp common/SafeBrowsing.cpp common/SinceLastVisit.cpp common/ScriptCache.cpp common/SiteIconStore.cpp common/Secrets.cpp common/SyncStores.cpp common/DefaultBrowser.cpp common/OffTheRecord.cpp common/PrivateLock.cpp common/Automation.cpp common/Share.cpp common/Responsive.cpp common/TorService.cpp common/Translation.cpp common/UpdateCheck.cpp common/VideoCodecs.cpp common/VideoDrivers.cpp common/Vpn.cpp
    common/FrameFence.cpp common/FrameStats.cpp common/Profiler.cpp common/Setup.cpp common/WebApps.cpp common/WindowChrome.cpp common/WindowSize.cpp common/Energy.cpp common/TaskManager.cpp common/Look.cpp
    common/TabChanges.cpp common/Spaces.cpp common/Pins.cpp common/PinMenus.cpp common/WindowCommands.cpp common/ReaderAppearance.cpp common/SpaceLinks.cpp common/SpaceLocks.cpp common/PageWatches.cpp common/SystemPassword.cpp common/TabCards.cpp common/MoveTabs.cpp common/Drops.cpp common/Startup.cpp common/StartGuard.cpp common/SessionEnd.cpp common/ShowInFolder.cpp common/FileWork.cpp common/Closing.cpp common/SiteSound.cpp common/MemorySaver.cpp common/SpellingLanguages.cpp common/SiteForgetting.cpp common/SiteStopping.cpp
    common/AddressField.cpp common/AppNetwork.cpp common/DesktopProxy.cpp common/DesktopScript.cpp common/SandboxCheck.cpp common/SiteRequest.cpp
    common/DeviceTabs.cpp
    common/ImportJob.cpp
    common/SidebarFile.cpp
    common/LinkRouting.cpp common/PageMouse.cpp
    common/NetworkStart.cpp common/PageNotices.cpp common/WorldScripts.cpp common/CaretPlace.cpp common/PageCommands.cpp common/PagePinch.cpp common/PageKeys.cpp common/PageDrops.cpp common/UploadFolders.cpp common/PageTools.cpp common/ReplaceSession.cpp
    common/LiveFolders.cpp
    common/LocalAuthorities.cpp
    common/PagePictures.cpp common/PlayerPicture.cpp
    common/TabNesting.cpp)
target_include_directories(summit_desktop PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# The resources built into Summit (common/BuiltInResources.cpp: .incbin).
file(GLOB SUMMIT_BUILT_IN_RESOURCES CONFIGURE_DEPENDS "${SUMMIT_ROOT}/resources/content-blocker/*"
    "${SUMMIT_ROOT}/resources/reader/*.js" "${SUMMIT_ROOT}/resources/link-privacy/*.json" "${SUMMIT_ROOT}/resources/fingerprinting/*"
    "${SUMMIT_ROOT}/resources/autofill/*.js" "${SUMMIT_ROOT}/resources/translation/*" "${SUMMIT_ROOT}/resources/translation/bergamot/*"
    "${SUMMIT_ROOT}/android/app/src/main/assets/tor/bridges.json"
    "${SUMMIT_ROOT}/resources/ct/*.cnf" "${SUMMIT_ROOT}/resources/ct/*.pem" "${SUMMIT_ROOT}/resources/request-otr/*.json"
    "${SUMMIT_ROOT}/resources/bangs/*.tsv"
    "${SUMMIT_ROOT}/resources/text-fragment/*.js")
set_source_files_properties(common/BuiltInResources.cpp PROPERTIES OBJECT_DEPENDS "${SUMMIT_BUILT_IN_RESOURCES}"
    COMPILE_DEFINITIONS "SUMMIT_RESOURCES=\"${SUMMIT_ROOT}/resources\"")
target_compile_definitions(summit_desktop PRIVATE SUMMIT_VERSION="${SUMMIT_VERSION}")
target_compile_options(summit_desktop PRIVATE -Wall -Wno-unused-parameter)
target_link_libraries(summit_desktop PUBLIC summit_core PkgConfig::SUMMIT_WPE PkgConfig::SUMMIT_GLIB PRIVATE PkgConfig::SUMMIT_GST)

# The engine's libraries are in /opt/summit/lib, and so are those Summit
# ships with it (tools/linux/package.sh).
set(CMAKE_INSTALL_RPATH "${SUMMIT_PREFIX}/lib")
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)

# The sandboxed renderer loads only the PCM plugin. The UI starts the
# matching helper outside the renderer when the first stream is requested.
pkg_check_modules(SUMMIT_AUDIO REQUIRED IMPORTED_TARGET gstreamer-app-1.0 gio-unix-2.0)
add_executable(summit-audio audio/Helper.cpp)
add_library(gstsummitaudio MODULE audio/Plugin.cpp)
foreach(target summit-audio gstsummitaudio)
    target_link_libraries(${target} PRIVATE PkgConfig::SUMMIT_AUDIO)
    target_compile_options(${target} PRIVATE -Wall -Wextra)
endforeach()
add_dependencies(summit_desktop summit-audio gstsummitaudio)
install(TARGETS summit-audio RUNTIME DESTINATION libexec/wpe-webkit-2.0)
install(TARGETS gstsummitaudio LIBRARY DESTINATION libexec/wpe-webkit-2.0/audio)

# ---------------------------------------------------------------- GNOME

if (SUMMIT_GNOME)
    # gtk4-unix-print: GtkPrintUnixDialog and GtkPrintJob (printing the PDF the engine makes).
    pkg_check_modules(SUMMIT_ADWAITA REQUIRED IMPORTED_TARGET gtk4>=4.14 gtk4-unix-print libadwaita-1>=1.5)
    # The Picture in Picture window, and small windows that shall, stay above
    # others in an X11 session.
    pkg_check_modules(SUMMIT_X11 IMPORTED_TARGET x11)
    add_executable(summit-gnome gnome/main.cpp gnome/BrowserWindow.cpp gnome/BrowserWindowDownloads.cpp gnome/PrivateDialogs.cpp gnome/ContainerPreferences.cpp gnome/BrowserWindowExtensions.cpp gnome/BrowserWindowShield.cpp gnome/BrowserWindowTranslate.cpp
    gnome/BrowserWindowAgent.cpp gnome/FirstRun.cpp gnome/Shortcuts.cpp gnome/ExtensionKeys.cpp
    gnome/PictureInPictureWindow.cpp gnome/KeepAbove.cpp gnome/GraphicsLoss.cpp gnome/Preferences.cpp gnome/SyncPreferences.cpp gnome/BrowserWindowLook.cpp gnome/BrowserWindowChrome.cpp gnome/TaskManagerWindow.cpp gnome/TileArea.cpp gnome/WebViewWidget.cpp
    gnome/BrowserWindowMenus.cpp gnome/BrowserWindowTabs.cpp gnome/BrowserWindowSpaces.cpp gnome/BrowserWindowPins.cpp gnome/SpaceThemes.cpp gnome/BrowserWindowTabCards.cpp gnome/BrowserWindowDrops.cpp gnome/StartPreferences.cpp
    gnome/PreferencesDialog.cpp gnome/PreferencesSearch.cpp
    gnome/SearchEngines.cpp gnome/FilterLists.cpp gnome/SiteDataPreferences.cpp gnome/LanguagePreferences.cpp
    gnome/DeviceTabs.cpp gnome/ImportWindow.cpp
    gnome/BrowserWindowLinks.cpp gnome/LinkPreferences.cpp gnome/MousePreferences.cpp
    gnome/BrowserWindowReplace.cpp
    gnome/LiveFolders.cpp
    gnome/PageWatches.cpp
    gnome/BrowserWindowPageTools.cpp gnome/PagePreferences.cpp gnome/SlidePane.cpp gnome/AddressEntry.cpp
    gnome/BrowserWindowGroups.cpp)
    target_compile_definitions(summit-gnome PRIVATE SUMMIT_VERSION="${SUMMIT_VERSION}")
    target_compile_options(summit-gnome PRIVATE -Wall -Wno-unused-parameter -Wno-missing-field-initializers)
    target_link_libraries(summit-gnome PRIVATE summit_desktop PkgConfig::SUMMIT_ADWAITA)
    if (SUMMIT_X11_FOUND)
        target_link_libraries(summit-gnome PRIVATE PkgConfig::SUMMIT_X11)
        target_compile_definitions(summit-gnome PRIVATE SUMMIT_HAS_X11)
    endif ()
    install(TARGETS summit-gnome RUNTIME DESTINATION bin)
endif ()

# summit-cli (#738): drives the running Summit from scripts, over its MCP server.
add_executable(summit-cli "${SUMMIT_ROOT}/tools/cli/summit-cli.cpp" "${SUMMIT_ROOT}/src/core/CommandLine.cpp")
target_include_directories(summit-cli PRIVATE "${SUMMIT_ROOT}/src" "${SUMMIT_ROOT}/vendor")
target_compile_definitions(summit-cli PRIVATE SUMMIT_VERSION="${SUMMIT_VERSION}")
install(TARGETS summit-cli RUNTIME DESTINATION bin)

# Compiles the content blocker's default lists for the packages of every
# platform (#747, tools/linux/prepare-lists.sh). Not installed.
add_executable(summit-prepare-lists tools/PrepareLists.cpp)
target_link_libraries(summit-prepare-lists PRIVATE summit_core PkgConfig::SUMMIT_WPE PkgConfig::SUMMIT_GLIB)

# summit-open (#748): hands links to the Summit that runs, without loading
# the engine and a toolkit for it. The launcher (data/summit) runs it first.
add_executable(summit-open launcher/OpenInRunning.cpp)
target_compile_options(summit-open PRIVATE -Wall -Wextra)
target_link_libraries(summit-open PRIVATE PkgConfig::SUMMIT_GIO)
install(TARGETS summit-open RUNTIME DESTINATION libexec)

# ---------------------------------------------------------------- KDE

if (SUMMIT_KDE)
    # Qt 6.4 (Ubuntu 24.04) and later; public API only, so the build runs on
    # every later Qt 6 (Plasma 6 has 6.6 and later).
    find_package(Qt6 6.4 REQUIRED COMPONENTS DBus Widgets OpenGL OpenGLWidgets PrintSupport)
    set(CMAKE_AUTOMOC ON)
    add_executable(summit-kde kde/main.cpp kde/BrowserWindow.cpp kde/BrowserWindowDownloads.cpp kde/PrivateDialogs.cpp kde/ContainerPreferences.cpp kde/EntryProblem.cpp kde/BrowserWindowExtensions.cpp kde/BrowserWindowShield.cpp kde/BrowserWindowTranslate.cpp
    kde/Announce.cpp kde/PageAccessible.cpp
    kde/BrowserWindowAgent.cpp kde/FirstRun.cpp kde/Shortcuts.cpp kde/ExtensionKeys.cpp
    kde/PictureInPictureWindow.cpp kde/Preferences.cpp kde/SyncPreferences.cpp kde/BrowserWindowLook.cpp kde/BrowserWindowChrome.cpp kde/TaskManagerWindow.cpp kde/TileArea.cpp kde/PageCanvas.cpp kde/WebViewWidget.cpp kde/WPEDisplayQt.cpp
    kde/BrowserWindowTabs.cpp kde/BrowserWindowSpaces.cpp kde/SpaceThemes.cpp kde/BrowserWindowTabCards.cpp kde/BrowserWindowDrops.cpp kde/StartPreferences.cpp
    kde/PreferencesSearch.cpp
    kde/SearchEngines.cpp kde/FilterLists.cpp kde/SiteDataPreferences.cpp kde/LanguagePreferences.cpp
    kde/DeviceTabs.cpp kde/ImportWindow.cpp
    kde/BrowserWindowLinks.cpp kde/LinkPreferences.cpp kde/MousePreferences.cpp
    kde/BrowserWindowReplace.cpp
    kde/LiveFolders.cpp
    kde/PageWatches.cpp
    kde/BrowserWindowPageTools.cpp kde/PagePreferences.cpp
    kde/BrowserWindowGroups.cpp kde/BrowserWindowPins.cpp)
    target_compile_definitions(summit-kde PRIVATE SUMMIT_VERSION="${SUMMIT_VERSION}" QT_NO_KEYWORDS)
    target_compile_options(summit-kde PRIVATE -Wall -Wno-unused-parameter -Wno-missing-field-initializers)
    target_link_libraries(summit-kde PRIVATE summit_desktop Qt6::DBus Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::PrintSupport)
    install(TARGETS summit-kde RUNTIME DESTINATION bin)
endif ()

# A headless check for both shells. Build explicitly with
# tools/linux/build-app.sh x86_64 summit-frame-fence-tests.
add_executable(summit-frame-fence-tests EXCLUDE_FROM_ALL tests/FrameFenceTests.cpp)
target_link_libraries(summit-frame-fence-tests PRIVATE summit_desktop)

# Local engine regression pages, scripts and rendering references.
add_executable(summit-folder-drop-tests EXCLUDE_FROM_ALL tests/FolderDropTests.cpp)
target_link_libraries(summit-folder-drop-tests PRIVATE summit_desktop)

add_executable(summit-web-tests EXCLUDE_FROM_ALL tests/WebTests.cpp)
target_link_libraries(summit-web-tests PRIVATE PkgConfig::SUMMIT_WPE)

# Three loopback messages sharing one HTTP sign-in challenge (#1269).
add_executable(summit-authentication-tests EXCLUDE_FROM_ALL ../tests/linux/Authentication.cpp)
target_link_libraries(summit-authentication-tests PRIVATE PkgConfig::SUMMIT_WPE)
