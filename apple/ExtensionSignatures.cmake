# WKWebExtension loads folders. Compile the same standalone store signature
# verifier as tests/engine, including when iOS uses the system WebKit.
set(verifier "${CMAKE_CURRENT_BINARY_DIR}/store-verifier")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/engine/sources.lock.json"
    "${CMAKE_SOURCE_DIR}/engine/patches/0001-haiku-port.patch"
    "${CMAKE_SOURCE_DIR}/tools/apple/extension-sources.py")
execute_process(COMMAND python3 "${CMAKE_SOURCE_DIR}/tools/apple/extension-sources.py" "${verifier}"
    RESULT_VARIABLE extracted)
if(NOT extracted EQUAL 0)
    message(FATAL_ERROR "Could not extract the Summit extension verifier")
endif()
file(WRITE "${verifier}/config.h" "#pragma once\n#define ENABLE(feature) ENABLE_##feature\n#define USE(feature) USE_##feature\n#define ENABLE_WK_WEB_EXTENSIONS 1\n#define USE_SUMMIT_EXTENSIONS 1\n")
add_library(summit_store_verifier STATIC "${verifier}/WebExtensionCRXHaiku.cpp" src/core/SignedExtensionFolder.cpp)
target_compile_definitions(summit_store_verifier PRIVATE SUMMIT_STORE_VERIFIER)
target_include_directories(summit_store_verifier PRIVATE "${verifier}")
target_link_libraries(summit_store_verifier PUBLIC summit_core)
set_target_properties(summit_store_verifier PROPERTIES CXX_STANDARD 23)
