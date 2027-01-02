#pragma once
// Small commands about the page's selection (#740): Edit › Jump to Selection
// ("jump-to-selection") and Edit › Use Selection for Find ("find-selection").
//
// How a front end uses them: evaluate the script in the top frame, in any
// isolated world (nothing is kept between calls). Both look into same-origin
// frames and text fields (also those in open shadow roots), never into
// password fields.
//  - kJumpToSelectionScript scrolls the selection (or the focused field's) to
//    the middle of the view; its value is true when there was one. Otherwise
//    beep or do nothing.
//  - kSelectionForFindScript's value is the selected text; FindText() makes
//    it what the find field gets ("" for no selection: leave the field as it
//    is). It does not open the find bar: the next Find Next uses it, and an
//    open bar shows it. Do not put it on the system clipboard. In a private
//    or Tor window keep it for that window only.
#include <string>
#include <string_view>

namespace summit::pageselection {

extern const char* const kJumpToSelectionScript;
extern const char* const kSelectionForFindScript;
// A selection in the focused frame, otherwise visible article or page
// text. Returns { text, language, selected } for a local speech engine.
extern const char* const kReadAloudScript;
// The first line with something in it, trimmed, at most 1000 bytes.
std::string FindText(std::string_view selected);

} // namespace summit::pageselection
