#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Point.h>
#include <memory>
#include <string>

namespace summit {
class SharedProfile;
// The Translate window (#334): typed or pasted text translated on this
// computer with the same models as pages, the source language detected or
// chosen, swap and copy, and a history of the translations in the profile
// (Profile::translation.history), never for private windows. One for
// normal windows and one for private ones; text, when given, replaces what
// it shows and is translated at once.
//
// compact: the small window Translate Selection opens at where (screen
// coordinates), without the history; Escape closes it.
void ShowTranslateWindow(std::shared_ptr<SharedProfile> profile, bool privateBrowsing, const std::string& text,
    bool compact = false, BPoint where = BPoint(-1, -1));
}
#endif
