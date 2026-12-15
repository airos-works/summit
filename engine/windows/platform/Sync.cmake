# Summit's software authenticator works with the shell's DPAPI store.
# Windows has no hidraw backend. No external key is offered for backup.
if (USE_SUMMIT_PASSKEYS)
    list(APPEND WebKit_PRIVATE_LIBRARIES "${SUMMIT_DEPS}/lib/libcrypto.lib")
    list(APPEND WebKit_MESSAGES_IN_FILES UIProcess/WebAuthentication/WebAuthenticatorCoordinatorProxy)
    list(APPEND WebKit_UNIFIED_SOURCE_EXCLUDES
        "UIProcess/WebAuthentication/Mock/MockHidConnection\\.cpp"
        "UIProcess/WebAuthentication/Mock/MockHidService\\.cpp"
        "UIProcess/WebAuthentication/WebAuthenticatorCoordinatorProxy\\.cpp")
    list(APPEND WebKit_SOURCES
        UIProcess/WebAuthentication/AuthenticatorManager.cpp
        UIProcess/WebAuthentication/fido/CtapAuthenticator.cpp
        UIProcess/WebAuthentication/haiku/WebAuthenticatorCoordinatorProxyHaiku.cpp
        UIProcess/WebAuthentication/wpe/PasskeysWPE.cpp
        "${SUMMIT_WINDOWS_PORT}/PasskeysWin.cpp")
    list(APPEND WebKit_PRIVATE_INCLUDE_DIRECTORIES
        "${SUMMIT_WINDOWS_PORT}"
        "${WEBKIT_DIR}/UIProcess/WebAuthentication"
        "${WEBKIT_DIR}/UIProcess/WebAuthentication/wpe")
endif ()
