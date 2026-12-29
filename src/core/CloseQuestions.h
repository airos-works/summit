#pragma once
// The questions before closing a window with several tabs, a tab group, or
// quitting while files download (#729), in one wording for every front end.
// The window question is not asked when the session is kept anyway for a
// quit (restoreSession), and none is asked when the system shuts down or
// logs out, in automation, or for private windows' own locking.
// The safe answer (Cancel) is the default button; "Don't Ask Again" turns
// off the matching Profile::closeWarnings switch only when the person goes
// on, not when they cancel.
#include "Profile.h"

#include <optional>
#include <string>

namespace summit {

struct CloseQuestion {
    std::string title, text, confirm; // confirm: the button that goes on
};
enum class Closing { Window, Group, Quit };
struct ClosingState {
    size_t tabs = 0;            // in the window or the group
    size_t windows = 1;         // open ones (Quit)
    size_t downloads = 0;       // running, not paused
    std::string group;          // the group's name
    bool lastWindow = false;    // closing it quits, and the session returns
    bool privateWindow = false; // its tabs do not come back
    bool reopensWindows = false; // there is a Reopen Closed Window; else Reopen Closed Tab brings a window back
    bool undoesTabs = false; // Undo Tab Change brings a closed group back whole; Reopen Closed Tab, tab by tab
};
// Nothing to ask: nullopt.
std::optional<CloseQuestion> AskBeforeClosing(Closing, const ClosingState&, const Profile&);
// Pages say that what was typed or changed on them may be lost (their
// beforeunload): one question for all that close together. No page is named,
// as the window asked in can be another kind than the page's.
struct PagesQuestion {
    std::string title, text, leave, stay; // stay is the safe answer
};
PagesQuestion AskBeforeLosingChanges(size_t pages, size_t closing); // closing: tabs that go, at least pages
// What Don't Ask Again does.
void StopAsking(Closing, Profile&);

} // namespace summit
