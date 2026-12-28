#pragma once
// A page that asks for a whole folder (<input webkitdirectory>, #887). The
// page's process does not see the folder: Summit goes through it, asks the
// person and gives the page the files with their paths inside it.
#include <wpe/webkit.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace summit::desktop {

// The engine holds files outside the home folder open for the page, and a
// process may have 65536 of them at most.
inline constexpr size_t kMostUploadFiles = 50000;

// Whether the page asks for a folder. False with an engine that cannot be
// given one: the dialog offers files then, as before.
bool WantsFolder(WebKitFileChooserRequest*);

// The person chose this folder for that request of the tab. Answers the
// request, also when the tab is gone by then.
void GiveFolder(uint64_t tab, WebKitFileChooserRequest*, const std::string& folder);

} // namespace summit::desktop
