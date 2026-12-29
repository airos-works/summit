#pragma once
#include <KeyStore.h>

namespace summit {
// The key store may ask the user to allow Summit, or to unlock a keyring, in a
// window that opens behind the browser's; the call waits until it is answered
// (#870). While one of these exists, such a window comes to the front, once for
// each call.
class WatchedKeyStore : public BKeyStore {
public:
    WatchedKeyStore();
    ~WatchedKeyStore();
    WatchedKeyStore(const WatchedKeyStore&) = delete;
    WatchedKeyStore& operator=(const WatchedKeyStore&) = delete;
    // Before the BApplication goes: a call can still be waiting then (the
    // profile's last save), and looking for its window needs be_app.
    static void EndWatching();
};
}
