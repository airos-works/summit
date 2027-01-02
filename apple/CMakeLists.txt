if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    execute_process(COMMAND "${CMAKE_SOURCE_DIR}/tools/apple/engine.sh" macosx --identity
        OUTPUT_VARIABLE engine_identity OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(engine_metadata "<key>SummitEngineIdentity</key><string>${engine_identity}</string>")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/engine/sources.lock.json" "${CMAKE_SOURCE_DIR}/engine/apple/cocoa.patch"
        "${CMAKE_SOURCE_DIR}/tools/apple/engine.sh" "${CMAKE_SOURCE_DIR}/tools/apple/xcode-sources.py")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(sync_sdk macosx)
elseif(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    set(sync_sdk iphonesimulator)
else()
    set(sync_sdk iphoneos)
endif()
file(GLOB sync_sources CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/rclone/*.go")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${sync_sources}
    "${CMAKE_SOURCE_DIR}/tools/apple/sync.sh" "${CMAKE_SOURCE_DIR}/tools/sync/build-rclone.sh"
    "${CMAKE_SOURCE_DIR}/tools/sync/notices.py")
execute_process(COMMAND "${CMAKE_SOURCE_DIR}/tools/apple/sync.sh" "${sync_sdk}" "${CMAKE_OSX_ARCHITECTURES}"
    OUTPUT_VARIABLE sync_transport OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set(icons "${CMAKE_CURRENT_BINARY_DIR}/Summit.xcassets")
set(icon_tool "${CMAKE_SOURCE_DIR}/tools/apple/icons.swift")
set(artwork "${CMAKE_SOURCE_DIR}/resources/artwork/launcher.png")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${icon_tool}" "${artwork}")
execute_process(COMMAND xcrun --sdk macosx swift "${icon_tool}" "${artwork}" "${icons}" "${CMAKE_SYSTEM_NAME}"
    COMMAND_ERROR_IS_FATAL ANY)
set(resources
    "${sync_transport}.notices.txt"
    "${icons}"
    ../resources/artwork/launcher.png
    ../resources/text-fragment/selection-link.js
    ../resources/bangs/bangs.tsv
    ../resources/bangs/LICENSE
    ../resources/link-privacy/clean-urls.json
    ../resources/link-privacy/debounce.json
    ../resources/link-privacy/query-filter.json
    ../resources/link-privacy/summit-query-filter.json)
set(family "1,2")
set(interface Browser.swift Tab.swift TabActions.swift MemorySaver.swift BrowserView.swift Bookmarks.swift TabLayout.swift TabCards.swift MediaControls.swift Extensions.swift FilterSubscriptions.swift Sync.swift SavedDetails.swift OfflineReading.swift PinList.swift Smoke.swift)
file(GLOB rule_inputs CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/content-blocker/*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${rule_inputs}
    "${CMAKE_SOURCE_DIR}/tools/apple/build-rules.cpp" "${CMAKE_SOURCE_DIR}/tools/apple/rules.sh"
    "${CMAKE_SOURCE_DIR}/src/core/ContentBlocker.cpp" "${CMAKE_SOURCE_DIR}/src/core/ContentBlocker.h")
execute_process(COMMAND "${CMAKE_SOURCE_DIR}/tools/apple/rules.sh" "${CMAKE_SYSTEM_NAME}"
    OUTPUT_VARIABLE rule_dir OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
get_filename_component(rules_version "${rule_dir}" NAME)
file(GLOB rule_files "${rule_dir}/*.json")
file(GLOB filter_texts CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/content-blocker/*.txt"
    "${CMAKE_SOURCE_DIR}/resources/content-blocker/*.js" "${CMAKE_SOURCE_DIR}/resources/content-blocker/*.json")
list(APPEND resources ${filter_texts} ${rule_files} "${rule_dir}/TrackerRules.txt" ../resources/content-blocker/README.md)
list(APPEND resources
    ../resources/reader/Readability.js ../resources/reader/purify.js ../resources/reader/extract.js
    ../resources/reader/LICENSE-DOMPurify ../resources/reader/LICENSE-Readability
    ../resources/reader/NOTICE-Readability)

list(APPEND interface LiveFolders.swift Feeds.swift PageTweaks.swift SearchEngines.swift ReadAloud.swift PageCapture.swift Spaces.swift SpaceTheme.swift Containers.swift)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    list(APPEND interface SummitStyles.mm SummitTasks.mm TaskManager.swift BusyTabs.swift GroupPanel.swift ResponsiveDesign.swift
        DeveloperTools.swift LinkMenu.swift PageEditing.swift PageExport.swift SmallWindow.swift TabSound.swift WindowChrome.swift)
else()
    list(APPEND resources PrivacyInfo.xcprivacy)
    list(APPEND interface PullToReload.swift MobilePrinting.swift MobileCapture.swift)
endif()
set_source_files_properties(${resources} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_executable(SummitBrowser MACOSX_BUNDLE ${summit_apple_bridge} SummitFilters.mm SummitCore.h SummitTabLayout.h SummitApp.swift ${interface} ${resources})
target_link_libraries(SummitBrowser PRIVATE summit_store_verifier "-framework Foundation" "-lc++")
if(sync_sdk STREQUAL "macosx")
    set_property(TARGET SummitBrowser APPEND PROPERTY LINK_DEPENDS "${sync_transport}")
    add_custom_command(TARGET SummitBrowser POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_DIR:SummitBrowser>/Contents/Helpers"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${sync_transport}"
            "$<TARGET_BUNDLE_DIR:SummitBrowser>/Contents/Helpers/summit-rclone" VERBATIM)
else()
    set_property(SOURCE "${CMAKE_SOURCE_DIR}/src/core/SyncTransport.cpp" TARGET_DIRECTORY summit_core
        APPEND PROPERTY COMPILE_DEFINITIONS SUMMIT_SYNC_IN_PROCESS)
    if(sync_sdk STREQUAL "iphoneos")
        # With CMake's empty INSTALL_PATH Xcode skips the app during Archive.
        # CMake also redirects BUILT_PRODUCTS_DIR outside the archive tree,
        # so send the dSYM to Xcode's own products folder for collection.
        set_target_properties(SummitBrowser PROPERTIES
            XCODE_ATTRIBUTE_INSTALL_PATH "$(LOCAL_APPS_DIR)"
            XCODE_ATTRIBUTE_SKIP_INSTALL NO
            XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS YES
            XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT "$<IF:$<CONFIG:Debug>,dwarf,dwarf-with-dsym>"
            XCODE_ATTRIBUTE_DWARF_DSYM_FOLDER_PATH "$(BUILD_DIR)/$(CONFIGURATION)$(EFFECTIVE_PLATFORM_NAME)")
    endif()
    target_link_libraries(SummitBrowser PRIVATE "${sync_transport}" "-framework Security" "-framework CoreFoundation" "-lresolv")
endif()
set_target_properties(SummitBrowser PROPERTIES
    OUTPUT_NAME Summit
    OBJCXX_STANDARD 20
    XCODE_GENERATE_SCHEME ON
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "works.airos.summit"
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "${family}"
    XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/SummitBridge.h"
    XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS "$<$<CONFIG:Debug>:DEBUG>"
    XCODE_ATTRIBUTE_SWIFT_VERSION 5.0
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
    XCODE_ATTRIBUTE_MARKETING_VERSION "${PROJECT_VERSION}"
    XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION 1)
