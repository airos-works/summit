# Summit's Win32 integration with the shared WebExtensions runtime.
list(APPEND WebKit_PRIVATE_INCLUDE_DIRECTORIES
    "${SUMMIT_WINDOWS_PORT}"
    "${SUMMIT_DEPS}/include")
set_property(SOURCE UIProcess/Extensions/haiku/WebExtensionArchiveHaiku.cpp
    APPEND PROPERTY INCLUDE_DIRECTORIES "${SUMMIT_ZIP_ROOT}/include")
list(APPEND WebKit_PRIVATE_LIBRARIES
    "${SUMMIT_DEPS}/lib/libcrypto.lib"
    "${SUMMIT_ZIP_ROOT}/lib/zip.lib"
    "${SUMMIT_DEPS}/lib/zlib.lib")
