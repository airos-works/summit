#pragma once

#include <functional>
#include <string>

namespace summit::desktop {

// Shows the file selected in the file manager (#840): asks the file manager itself (org.freedesktop.FileManager1),
// then the desktop portal, then opens the file's folder with the program for folders. Each has three seconds. A file
// that is gone, or a folder: that folder opens. done says on the main loop whether anything opened.
void ShowInFolder(const std::string& path, std::function<void(bool shown)> done);

} // namespace summit::desktop
