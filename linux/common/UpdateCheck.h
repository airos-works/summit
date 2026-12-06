// Summit for Linux: the in-browser notice of a newer build (#481), for those
// who installed a .deb or .rpm file from the latest-linux release (the
// packages carry the whole engine; nothing else updates them). Asks GitHub's
// releases API once a day (Preferences › General › Check for updates) and
// offers the release page; the package manager installs it.
#pragma once

#include <functional>
#include <string>

namespace summit::desktop {

// The installed summit-browser package's version ("0.1.0.git20261205.0543",
// without the package release), from dpkg or rpm; "" when Summit was not
// installed from a package (a build of one's own: nothing to compare).
std::string InstalledPackageVersion();

// Asks GitHub on a thread of its own; answered on the main loop with the
// release's version and page when it is newer than installed, or with empty
// strings (error set when the question failed).
void CheckForLinuxUpdate(const std::string& installed,
    std::function<void(const std::string& version, const std::string& page, const std::string& error)> answer);

} // namespace summit::desktop
