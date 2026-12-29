#pragma once
// The texts in Summit's messages (standard error, GLib's log).
//
// A message says what happened, not where. Every text in one is marked as a
// name or as plain words; numbers need nothing. Names are written while
// SUMMIT_LOG_NAMES=1 is set (a testing switch: an installed Summit needs
// --testing with it). tools/test_log_names.py fails for a text that is not
// marked.
//
//     g_message("Summit: download of %s failed: %s", log::Address(url), log::Plain(reason));
//
// These return pointers into what they were given: use them in the call itself.
#include <string>

namespace summit::log {

// Whether names are written. Read once, after main() has removed the testing
// switches (TestingSwitches.h).
bool Names();

inline const char* Shown(const char* text, const char* instead)
{
    if (!text || !*text)
        return "";
    return Names() ? text : instead;
}

// A site's name; an address; any other name or text that may hold one: a file,
// a container, an error from elsewhere, a whole request.
inline const char* Site(const char* text) { return Shown(text, "[site]"); }
inline const char* Site(const std::string& text) { return Site(text.c_str()); }
inline const char* Address(const char* text) { return Shown(text, "[address]"); }
inline const char* Address(const std::string& text) { return Address(text.c_str()); }
inline const char* Private(const char* text) { return Shown(text, "[not shown]"); }
inline const char* Private(const std::string& text) { return Private(text.c_str()); }

// A text that names nothing of that kind: the state of something, a version,
// an error of our own. Whoever writes this has looked.
inline const char* Plain(const char* text) { return text ? text : ""; }
inline const char* Plain(const std::string& text) { return text.c_str(); }

} // namespace summit::log
