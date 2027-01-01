// Summit for Linux: locked spaces (#1377, docs/spaces.md). core/SpaceLock.h has
// the rules; here the asking, the times and what a window does when its space
// shuts. A locked space is never the one a window shows: its tabs are in no
// strip and in no list (mayShow), are not selected, and a start doesn't load
// them.
#include "Browser.h"
#include "Fingerprint.h"
#include "Look.h"
#include "Pages.h"
#include "PictureInPicture.h"
#include "SystemPassword.h"
#include "WorldScripts.h"
#include "core/LogText.h"
#include "core/SpaceLock.h"

#include <algorithm>

namespace summit::desktop {

namespace spacelock = summit::spacelock;

namespace {

// The desktop's player shows what a paused page played, on the lock screen
// too: it gets another title until the space is open.
constexpr const char* kHushScript = R"JS((() => {
  const media = document.querySelectorAll('video, audio'), session = navigator.mediaSession;
  for (const e of media) e.pause();
  if (!session || window.summitKept || (!media.length && !session.metadata)) return;
  window.summitKept = { metadata: session.metadata };
  session.metadata = new MediaMetadata({ title: 'Summit' });
})())JS";
constexpr const char* kUnhushScript = R"JS((() => {
  if (!window.summitKept) return;
  navigator.mediaSession.metadata = window.summitKept.metadata;
  delete window.summitKept;
})())JS";

void Run(Tab& tab, const char* script)
{
    webkit_web_view_evaluate_javascript(tab.view(), script, -1, HeldWorld("summit-lock"), nullptr, nullptr, nullptr, nullptr);
}

} // namespace

bool Browser::mayShow(const Tab& tab) const
{
    return !tab.fWindow->spacesOn() || spacelock::MayShow(fProfile, tab.fSpace);
}

bool Browser::mayShowSpace(const std::string& space) const
{
    return spacelock::MayShow(fProfile, space);
}

bool Browser::hasLock(const std::string& space) const
{
    return spacelock::HasLock(fProfile, space);
}

// The system's password, else a finger that the reader knows; where there is
// neither, done(why).
void Browser::confirmForSpaces(Window& window, std::function<void(const std::string& problem)> done)
{
    password::CanAsk([this, id = window.id(), done = std::move(done)](bool can) {
        if (can)
            return password::Ask(done);
        const auto found = std::find_if(fWindows.begin(), fWindows.end(), [&](const auto& each) { return each->id() == id; });
        if (!Fingerprint::shared().confirms() || found == fWindows.end() || !(*found)->delegate())
            return done("There is no password or fingerprint to ask for on this computer. Summit’s .deb and .rpm packages add the question for the password.");
        // A finger shown a moment ago for something else doesn't count.
        Fingerprint::shared().forgetConfirmation();
        (*found)->delegate()->confirmUser("show a locked space", [done](bool allowed) { done(allowed ? "" : "cancelled"); });
    });
}

void Browser::withSpaceOpen(Window& window, const std::string& space, std::function<void(Window&)> then)
{
    if (mayShowSpace(space))
        return then(window);
    if (std::exchange(fAskingForSpace, true))
        return; // one question at a time
    confirmForSpaces(window, [this, id = window.id(), space, then = std::move(then)](const std::string& problem) {
        fAskingForSpace = false;
        const auto found = std::find_if(fWindows.begin(), fWindows.end(), [&](const auto& each) { return each->id() == id; });
        if (!problem.empty()) {
            if (problem != "cancelled" && found != fWindows.end() && (*found)->delegate())
                (*found)->delegate()->notice(problem);
            return;
        }
        spacelock::Unlock(fProfile, space, std::time(nullptr));
        if (log::Names())
            g_message("Summit: a space was unlocked");
        locksChanged();
        if (found != fWindows.end() && !(*found)->fClosing)
            then(**found);
    });
}

void Browser::lockSpace(Window& window, const std::string& space)
{
    if (hasLock(space)) {
        if (spacelock::Lock(fProfile, space))
            spacesShut();
        return;
    }
    auto* delegate = window.delegate();
    if (!delegate || !window.spacesOn())
        return;
    const auto free = std::count_if(spaces().begin(), spaces().end(), [&](const auto& entry) { return entry.id != space && !hasLock(entry.id); });
    if (!free)
        return delegate->notice("One space has to stay without a lock. Make another one first.");
    const auto entry = summit::ResolveSpace(spaces(), space);
    const int minutes = fProfile.spaceLocks.minutes;
    const std::string text = "Its tabs, pins and their pages show only after your password or fingerprint. Its name and mark stay.\n\n"
        "This hides the space and encrypts nothing. Its pages stay in the history" + std::string(entry.container && hasOwnHistory(entry.container) ? " of its container" : ", unless its container has a history of its own")
        + ". Your other devices show its synced pins without a lock. Extensions with access to tabs still see them.\n\nIt locks at each start, "
        + (fProfile.spaceLocks.withScreen ? "with the screen, " : "") + (minutes ? "after " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes") + " without input, " : "")
        + "and when you choose Lock. Change that in Preferences › Privacy.";
    delegate->confirmChoice("Lock the Space “" + entry.space.name + "”?", nameSettings(text), "Lock", [this, id = window.id(), space] {
        const auto found = std::find_if(fWindows.begin(), fWindows.end(), [&](const auto& each) { return each->id() == id; });
        // Asked now too: it has to work before it is needed.
        if (found == fWindows.end() || std::exchange(fAskingForSpace, true))
            return;
        confirmForSpaces(**found, [this, id, space](const std::string& problem) {
            fAskingForSpace = false;
            const auto found = std::find_if(fWindows.begin(), fWindows.end(), [&](const auto& each) { return each->id() == id; });
            if (problem.empty() && editSpace(space, [](const std::string&) { return true; }) && spacelock::AddLock(fProfile, space))
                return spacesShut();
            if (problem != "cancelled" && found != fWindows.end() && (*found)->delegate())
                (*found)->delegate()->notice(problem.empty() ? "The space could not be locked." : problem);
        });
    });
}

void Browser::removeSpaceLock(Window& window, const std::string& space)
{
    withSpaceOpen(window, space, [this, space](Window& window) {
        if (!spacelock::RemoveLock(fProfile, space))
            return;
        locksChanged();
        if (window.delegate())
            window.delegate()->notice("The space has no lock now");
    });
}

void Browser::lockAllSpaces()
{
    if (spacelock::LockAll(fProfile))
        spacesShut();
}

// A space shut: nothing of it stays on show, and nothing of it plays or listens.
void Browser::spacesShut()
{
    if (log::Names())
        g_message("Summit: spaces locked");
    for (const auto& window : fWindows) {
        if (!window->spacesOn() || window->fClosing)
            continue;
        for (const auto& tab : window->fTabs) {
            if (mayShow(*tab) || !tab->view())
                continue;
            Run(*tab, kHushScript);
            // (Players in frames of other sites don't hear the script.)
            webkit_web_view_set_is_muted(tab->view(), TRUE);
            if (std::find(fHushed.begin(), fHushed.end(), tab->id()) == fHushed.end())
                fHushed.push_back(tab->id());
            for (const auto kind : { Capture::Camera, Capture::Microphone, Capture::Display })
                if (tab->capture(kind) == WEBKIT_MEDIA_CAPTURE_STATE_ACTIVE)
                    setCapture(*tab, kind, WEBKIT_MEDIA_CAPTURE_STATE_MUTED);
            if (pictureInPicture().showing(*tab))
                pictureInPicture().putBack();
        }
        // An Undo could bring its tabs back into view, and its name says them.
        window->fUndo.clear();
        window->fChanges = {};
        window->leaveLocked();
        window->stripChanged();
    }
    locksChanged();
}

// What shows or doesn't is another now.
void Browser::locksChanged()
{
    std::erase_if(fHushed, [this](uint64_t id) {
        Tab* tab = findTab(id);
        if (tab && !mayShow(*tab))
            return false;
        if (tab && tab->view()) {
            Run(*tab, kUnhushScript);
            webkit_web_view_set_is_muted(tab->view(), tab->muted());
        }
        return true;
    });
    scheduleSpaceLock();
    saveSoon();
    pinsChanged();
    fPages->refresh(summit::kArchivePage);
    for (const auto& window : fWindows) {
        window->stripChanged();
        if (window->delegate())
            window->delegate()->mediaCardsChanged();
    }
    tabsChanged();
}

// Another space, and another tab, when the window's is locked.
void Window::leaveLocked()
{
    if (!spacesOn() || fClosing)
        return;
    if (!fBrowser->mayShowSpace(activeSpace().id)) {
        const auto& all = fBrowser->spaces();
        auto next = std::find_if(all.begin(), all.end(), [&](const auto& entry) { return fBrowser->mayShowSpace(entry.id); });
        if (next == all.end()) {
            // The ones without a lock are gone, deleted on another device.
            const auto made = summit::AddSpace(fBrowser->fProfile.spaces, "New Space", "", "");
            fBrowser->refreshSpaces();
            next = std::find_if(all.begin(), all.end(), [&](const auto& entry) { return entry.id == made; });
            if (next == all.end())
                return;
        }
        selectSpace(std::string(next->id));
    }
    if (!fSelected || fBrowser->mayShow(*fSelected))
        return;
    Tab* best = nullptr;
    for (const auto& tab : fTabs)
        if (inSpace(*tab, activeSpace().id) && fBrowser->mayShow(*tab) && (!best || tab->fSelectionOrder > best->fSelectionOrder))
            best = tab.get();
    if (best)
        select(*best);
    else
        newTab({}, true, nullptr, 0, spaceContainer());
}

// ---------------------------------------------------------------- the times

void Browser::spacesUsed()
{
    if (!fProfile.spaceLocks.open.empty())
        spacelock::Used(fProfile, std::time(nullptr));
}

void Browser::scheduleSpaceLock()
{
    if (fSpaceLockTimer)
        g_source_remove(std::exchange(fSpaceLockTimer, 0));
    const int64_t next = spacelock::NextLock(fProfile);
    if (!next)
        return;
    const int64_t wait = std::clamp<int64_t>(next - std::time(nullptr), 1, 3600);
    fSpaceLockTimer = g_timeout_add_seconds(static_cast<guint>(wait), [](gpointer data) -> gboolean {
        auto& browser = *static_cast<Browser*>(data);
        browser.fSpaceLockTimer = 0;
        if (spacelock::LockUnused(browser.fProfile, std::time(nullptr)))
            browser.spacesShut();
        else
            browser.scheduleSpaceLock();
        return G_SOURCE_REMOVE;
    }, this);
}

std::optional<ClosedSession> Browser::lastClosed()
{
    for (auto session = fProfile.closedSessions.rbegin(); session != fProfile.closedSessions.rend(); ++session)
        if (spacelock::MayShow(fProfile, *session))
            return takeClosed(session->id);
    return std::nullopt;
}

bool Browser::canReopenClosed() const
{
    return std::any_of(fProfile.closedSessions.begin(), fProfile.closedSessions.end(), [&](const auto& session) { return spacelock::MayShow(fProfile, session); });
}

} // namespace summit::desktop
