# Media capture runs in the web process, as on air/OS, GTK and WPE: the UI
# process asks it for the devices and to check a request's constraints
# (UserMediaCaptureManager, the GLib files, which are portable C++).
list(APPEND WebKit_SOURCES
    UIProcess/glib/UserMediaPermissionRequestManagerProxyGLib.cpp
    WebProcess/glib/UserMediaCaptureManager.cpp
    "${SUMMIT_WINDOWS_PORT}/CaptureAPIWin.cpp"
    "${SUMMIT_WINDOWS_PORT}/StderrFileWin.cpp"
)
list(APPEND WebKit_MESSAGES_IN_FILES
    WebProcess/glib/UserMediaCaptureManager
)
list(APPEND WebKit_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBKIT_DIR}/WebProcess/glib"
)

# WebRTC: libwebrtc in the web process; its sockets live in the network
# process (NetworkRTCProvider), as on air/OS, GTK and WPE.
if (USE_LIBWEBRTC)
    list(APPEND WebKit_SOURCES
        NetworkProcess/webrtc/LibWebRTCSocketClient.cpp
        NetworkProcess/webrtc/NetworkRTCMonitor.cpp
        NetworkProcess/webrtc/NetworkRTCProvider.cpp
        NetworkProcess/webrtc/RTCRouteSummit.cpp
        NetworkProcess/webrtc/NetworkRTCSharedMonitor.cpp
    )
    list(APPEND WebKit_SYSTEM_INCLUDE_DIRECTORIES
        "${THIRDPARTY_DIR}/libwebrtc/Source/"
        "${THIRDPARTY_DIR}/libwebrtc/Source/webrtc"
        "${THIRDPARTY_DIR}/libwebrtc/Source/third_party/abseil-cpp"
    )
endif ()
