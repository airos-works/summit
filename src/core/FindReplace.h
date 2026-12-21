#pragma once
// Find and Replace in the page's text fields (#710, docs/browser-ui.md): the
// focused input, text area or editable region of the page, also inside open
// shadow roots and same-origin frames. Replacements are made with the page's
// own editing (document.execCommand), so its undo takes them back and its
// input events fire. Password fields are never read or changed.
//
// How a front end uses it (the same on every platform):
//  1. Edit › Find and Replace… shows a bar like Find in Page's, with two
//     fields (find, replacement), Match Case, Whole Words, a count, and the
//     buttons Previous, Next, Replace and Replace All.
//  2. Every step is one evaluation of Script(action, options) in the page's
//     TOP frame, in an isolated world that stays the same between calls
//     (air/OS: EvaluateJavaScriptIsolated(..., keepWorld true); WPE:
//     webkit_web_view_evaluate_javascript with world kWorldName, and an empty
//     user script of that world in the view's manager, which keeps the world
//     alive; Windows: WKSummitEvaluateJavaScriptInWorld). Its value is JSON
//     text for ParseResult().
//  3. On opening the bar: Action::Start. Result::selection is the field's
//     selected text, to start the find field with. When state is not Ok, show
//     Message(result) in place of the count and disable the buttons.
//  4. As the find field or an option changes: Action::Count. It moves
//     nothing in the page. Show CountText(result).
//  5. Next, Previous, Replace: once per press. Enter in the find field is
//     Next, Shift+Enter Previous, Enter in the replacement field Replace.
//     Replace changes the match that is selected and selects the next one;
//     when none is selected it only selects the next one, so the person sees
//     what the next press changes.
//  6. Replace All: evaluate Action::ReplaceAll, and then again while
//     Result::next is Continue, 20 ms or so after each answer (a call works
//     for about a fifth of a second at most, so the page and the bar stay
//     alive; Escape or closing the bar just stops asking). Replace can answer
//     Continue too: some editors change their text a moment later. When next is AskWithoutUndo, the field is so
//     large that the page's editing would take Result::secondsLeft: ask
//     whether to go on without Undo; Yes sets options.withoutUndo and
//     evaluates again (evaluating again as it was goes on with Undo). Add up Result::replaced for "Replaced 12".
//  7. An Undo beside that text evaluates Action::UndoAll while next is
//     Continue. (Ctrl+Z in the field works too; a long Replace All is
//     several steps there.)
//  8. On closing the bar: Action::End, which gives the field the focus back
//     with its last match selected.
// The page's focus leaves the field while the native bar has it: the script
// remembers the field from Start on. Start again when the tab or page
// changes.
#include <optional>
#include <string>
#include <string_view>

namespace summit::findreplace {

inline constexpr const char* kWorldName = "summit-find-replace";
inline constexpr size_t kMaximumText = 10000;   // of the find and replacement fields

struct Options {
    std::string find, replace;
    bool matchCase = false;
    bool wholeWord = false;
    // Only after AskWithoutUndo: set the field's value at once.
    bool withoutUndo = false;
};

enum class Action { Start, Count, Next, Previous, Replace, ReplaceAll, UndoAll, End };

// The expression to evaluate; its value is JSON text.
std::string Script(Action, const Options& = {});

struct Result {
    enum class State {
        Ok,
        NoField,      // nothing editable has the focus
        Password,     // a password field: left alone
        ReadOnly,     // a field that cannot be edited (or not by scripts: numbers, dates)
        OtherSite,    // the focus is in a frame of another site
        Refused,      // the page did not take the replacement
        TooLong,      // the result would not fit the field's maxlength; nothing was changed
    };
    enum class Then { Done, Continue, AskWithoutUndo };
    State state = State::NoField;
    Then next = Then::Done;
    int count = 0;        // matches there are now
    bool more = false;    // more than count: the search stopped at its limit
    int current = 0;      // the selected match, from 1; 0: none
    int replaced = 0;     // by this call
    int secondsLeft = 0;  // with AskWithoutUndo, about
    std::string selection;
};
// nullopt: not this script's answer (the page went away, the script failed).
std::optional<Result> ParseResult(std::string_view json);
// "3 of 12", "12 matches", "No matches", "More than 20000 matches".
std::string CountText(const Result&);
// Why there is nothing to search ("" for Ok).
std::string Message(const Result&);

} // namespace summit::findreplace
