#pragma once

#include <string>
#include <string_view>

// How a platform writes the names that all of them share (#1049): menus and
// buttons of air/OS and Haiku are in sentence case ("Close other tabs"), and
// their programs call the window with a program's choices Settings, as those
// of Windows do.
#ifdef SUMMIT_SETTINGS // a test of its own
#elif defined(__HAIKU__) || defined(_WIN32)
#define SUMMIT_SETTINGS "Settings"
#else
#define SUMMIT_SETTINGS "Preferences"
#endif

namespace summit {

// "Copy Link with Highlight" -> "Copy link with highlight". Names keep their
// capitals ("Install the Proton VPN app"), and so does the first word after
// "›". For names of commands and buttons, not for running text or titles of
// pages and folders.
std::string SentenceCase(std::string_view name);

// SentenceCase on air/OS and Haiku, the name as it is elsewhere.
inline std::string PlatformCase(std::string_view name)
{
#if defined(__HAIKU__)
    return SentenceCase(name);
#else
    return std::string(name);
#endif
}

}
