#pragma once

#include "Browser.h"

namespace summit::win {

// Import from another browser (#726): bookmarks, history, open tabs,
// passwords and cookies of the browsers of this Windows user, or a file one
// of them exported.
void showImport(Window&);

} // namespace summit::win
