# A finger on the page (#906): what the page's window recognizes, and what
# the page does with it.
list(APPEND WebKit_SOURCES
    "${SUMMIT_WINDOWS_PORT}/TouchInputWin.cpp"
    "${SUMMIT_WINDOWS_PORT}/TouchPageWin.cpp")
list(APPEND WebKit_PRIVATE_INCLUDE_DIRECTORIES "${SUMMIT_WINDOWS_PORT}")
