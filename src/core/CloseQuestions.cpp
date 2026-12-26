#include "CloseQuestions.h"
#include "Wording.h"

namespace summit {

std::optional<CloseQuestion> AskBeforeClosing(Closing closing, const ClosingState& state, const Profile& profile)
{
    const auto tabs = std::to_string(state.tabs) + " tabs";
    switch (closing) {
    case Closing::Group:
        if (!profile.closeWarnings.group || state.tabs < 2) return std::nullopt;
        return CloseQuestion { state.group.empty() ? "Close this group and its " + tabs + "?" : "Close \xE2\x80\x9C" + state.group + "\xE2\x80\x9D and its " + tabs + "?",
            state.undoesTabs ? PlatformCase("Undo Tab Change") + " brings it back."
                : state.privateWindow ? "Private tabs can't be reopened." : PlatformCase("Reopen Closed Tab") + " brings them back.", PlatformCase("Close Group") };
    case Closing::Window:
        if (!profile.closeWarnings.window || state.tabs < 2) return std::nullopt;
        // The last window's tabs come back at the next start.
        if (state.lastWindow && profile.restoreSession && !state.privateWindow) return std::nullopt;
        return CloseQuestion { "Close this window and its " + tabs + "?",
            state.privateWindow ? "Private tabs can't be reopened."
                : state.reopensWindows ? PlatformCase("Reopen Closed Window") + " in the history brings it back." : PlatformCase("Reopen Closed Tab") + " brings it back.",
            PlatformCase("Close Window") };
    case Closing::Quit:
        break;
    }
    if (!profile.closeWarnings.downloads || !state.downloads) return std::nullopt;
    return CloseQuestion { state.downloads == 1 ? "Quit and stop the download?" : "Quit and stop " + std::to_string(state.downloads) + " downloads?",
        state.downloads == 1 ? "A file is still downloading." : "Files are still downloading.", "Quit" };
}

PagesQuestion AskBeforeLosingChanges(size_t pages, size_t closing)
{
    if (closing < 2)
        return { "Leave this page?", "Changes you made may not be saved.", "Leave", "Stay" };
    if (pages < 2)
        return { "Leave this page too?", "Changes you made on it may not be saved.", "Leave", "Stay" };
    return { "Leave all pages?", "Changes you made on " + std::to_string(pages) + " of them may not be saved.", "Leave", "Stay" };
}

void StopAsking(Closing closing, Profile& profile)
{
    switch (closing) {
    case Closing::Window: profile.closeWarnings.window = false; break;
    case Closing::Group: profile.closeWarnings.group = false; break;
    case Closing::Quit: profile.closeWarnings.downloads = false; break;
    }
}

} // namespace summit
