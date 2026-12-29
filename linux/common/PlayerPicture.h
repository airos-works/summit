#pragma once
// The picture of what a page plays, in the desktop's player (GNOME's message
// tray, KDE's media player): a file of Summit's own in the user's runtime
// folder. docs/linux.md.
#include <wpe/webkit.h>

namespace summit::desktop {

// Takes away the folders that a Summit which did not end by itself left there.
void SweepPlayerPictures();

// Keeps the picture of the view's page from here on, one at a time, until the
// page plays something else, goes away or its process ends. Not in windows
// and visits that leave nothing behind.
void WatchPlayerPicture(WebKitWebView*);

// Every picture goes: browsing data is cleared, or Summit quits.
void DropPlayerPictures();

} // namespace summit::desktop
