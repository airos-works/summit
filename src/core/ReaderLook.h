#pragma once
// How Reader shows an article (#1366): colours, font, text size and width.
// One choice for all sites, in the profile (Profile::readerLook), synced.
//
// A front end gives the document that resources/reader/extract.js made through
// WithReaderLook(), and runs ReaderLookScript() in the articles that are open
// when the choice changes, in the world where it runs its other scripts.
#include <nlohmann/json.hpp>
#include <string>

namespace summit {
struct ReaderLook {
    std::string theme = "auto"; // as the system; or "light", "sepia", "gray", "dark"
    std::string font = "serif"; // or "sans", "system"
    int size = 100;             // percent, one of kReaderSizes
    std::string width = "normal"; // or "narrow", "wide"
    bool operator==(const ReaderLook&) const = default;
};
struct ReaderChoice {
    const char* id;
    const char* label;
};
inline constexpr ReaderChoice kReaderThemes[] = { { "auto", "Same as System" }, { "light", "Light" }, { "sepia", "Sepia" }, { "gray", "Gray" }, { "dark", "Dark" } };
inline constexpr ReaderChoice kReaderFonts[] = { { "serif", "Serif" }, { "sans", "Sans Serif" }, { "system", "System Font" } };
inline constexpr ReaderChoice kReaderWidths[] = { { "narrow", "Narrow" }, { "normal", "Normal" }, { "wide", "Wide" } };
inline constexpr int kReaderSizes[] = { 70, 80, 90, 100, 110, 125, 150, 175, 200, 250 };
// One size larger or smaller; the same at the end.
int ReaderSizeStep(int size, bool larger);
// Each choice that is none of the above becomes the default.
ReaderLook CleanReaderLook(ReaderLook);

// Rules to come after the document's own; empty for the default look.
std::string ReaderLookCSS(const ReaderLook&);
std::string WithReaderLook(std::string html, const ReaderLook&);
// Does nothing in a page that is not such a document.
std::string ReaderLookScript(const ReaderLook&);

nlohmann::json ReaderLookJson(const ReaderLook&);
ReaderLook ReaderLookFromJson(const nlohmann::json&);
}
