#pragma once
#include <Messenger.h>

namespace summit {

// Shown while private and Tor windows are locked (#430): those windows are
// hidden, and this small window offers to show them again (after the
// fingerprint reader recognises the user, or the primary password is given,
// where there is either) or to close
// them. It sends the application kUnlockWindow, or kClosePrivateWindows.
constexpr uint32 kClosePrivateWindows = 'clpw';
BMessenger ShowPrivateWindowLock(BMessenger application);

} // namespace summit
