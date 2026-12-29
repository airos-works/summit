#pragma once

#include "Paint.h"
#include <optional>
#include <string>

// The toolbar and the selected tab in the page's colour (#948): its
// theme-color, else its background, as on the other platforms.
namespace summit::win::websitecolors {
inline constexpr const char* kWorldName = "summit-website-colors";
inline constexpr const char* kHandlerName = "summitWebsiteColors";
extern const char* const kScript;
extern const char* const kStopScript;
// "12,34,56"; nullopt: the page has none.
std::optional<COLORREF> parse(const std::string&);
// The colours of what stands on it, black or white by the contrast.
Colors on(COLORREF site, const Colors& usual);
}
