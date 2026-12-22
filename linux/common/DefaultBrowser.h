// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <string>

namespace summit::desktop {

// Whether Summit is the desktop's web browser (as air/OS's DefaultBrowser.h):
// the default application of https links, as GIO (xdg-mime) answers for the
// desktop file the packages install (works.airos.Summit.desktop). The name
// of the browser links open in now, or empty when there is none.
struct DefaultBrowserState {
    bool isDefault = false;
    std::string current;
};
DefaultBrowserState QueryDefaultBrowser();

// Makes Summit the default for web links (http, https) and web pages
// (text/html, XHTML): `xdg-settings set default-web-browser`, which also
// tells KDE and GNOME their own way, and GIO's defaults for each type.
// Empty, or why it could not (Summit not installed, for one). From an
// AppImage, it first writes the user's works.airos.Summit.desktop to start it.
std::string MakeDefaultBrowser();

// Open Summit at login (#728): a desktop file in the user's autostart folder,
// which GNOME, KDE and others read at login. SetOpenAtLogin: empty, or why
// it could not.
bool OpensAtLogin();
std::string SetOpenAtLogin(bool open);

// At startup, from an AppImage: the desktop file MakeDefaultBrowser wrote,
// and the one for login, made to start this AppImage if it was moved or updated into another file.
void UpdateAppImageDesktopFile();

} // namespace summit::desktop
