// Since Last Visit (docs/since-last-visit.md): the page menu's Track Changes
// and the page script's messages. The script (core/SinceLastVisitScript.cpp)
// runs in the browser's own world in the top frame of recorded tabs, and
// reads a page only when it is tracked; the hashes are kept by
// SharedProfile::SinceLastVisit(). Files are read and written on another
// thread, never the window's (SharedProfile reads the folder's list of
// tracked pages at start, so the menu's check is from memory).
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include "core/SinceLastVisit.h"
#include "core/TestingSwitches.h"
#include <StringView.h>
#include <WebKit/WebKitEmbedding.h>
#include <thread>

namespace summit {

namespace {
constexpr uint64 kTrackChangesQuery = 0x736c7674'00000001ULL;

void Status(const BMessenger& window, const char* text)
{
    BMessage status(kSinceLastVisitStatus);
    status.AddString("text", text);
    window.SendMessage(&status);
}
} // namespace

void BrowserWindow::AddSinceLastVisitScript(BWebKitView* view, bool unrecorded)
{
    // Not in private, Tor or off-the-record tabs: nothing of them is kept.
    // Installed even while the feature is off: the script asks first
    // ("hello") and does nothing more then, so turning it on needs no new
    // tab.
    if (unrecorded || !summit::testing::PageScriptEnabled("sincelastvisit")) return;
    view->AddScriptMessageHandler(sincelastvisit::kHandlerName, BMessenger(this), true);
    view->AddUserScript(sincelastvisit::PageScript(), false, false, true);
}

void BrowserWindow::SinceLastVisitMessage(Tab* tab, BMessage& message, uint64 token)
{
    const bool mainFrame = message.GetBool("main_frame", false);
    if (!tab || !mainFrame) {
        if (token) BWebKitView::ReplyToScriptMessage(token, "{}");
        return;
    }
    const std::string pageURL = message.GetString("frame_url", "");
    const std::string body = message.GetString("body", "");
    const bool unrecorded = Unrecorded(*tab);
    // A container's tabs track pages apart from the profile's (their
    // cookies are apart too).
    const std::string partition = sincelastvisit::ContainerPartition(tab->container);
    const auto preferences = fShared->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    std::thread([shared = fShared, preferences, pageURL, body, unrecorded, partition, token] {
        const auto outcome = sincelastvisit::Handle(shared->SinceLastVisit(), preferences, pageURL, body,
            sincelastvisit::Now(), unrecorded, partition);
        if (token) BWebKitView::ReplyToScriptMessage(token, outcome.reply.c_str());
    }).detach();
}

bool BrowserWindow::CanTrackChanges(const Tab& tab) const
{
    const auto preferences = fShared->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    return tab.view && !tab.readerActive && !tab.errorView && !tab.safetyView
        && sincelastvisit::CanTrack(preferences, tab.PageOnShow(), Unrecorded(tab));
}

bool BrowserWindow::ChangesTracked(const Tab& tab) const
{
    return sincelastvisit::IsTracked(fShared->SinceLastVisit(), tab.PageOnShow(), sincelastvisit::ContainerPartition(tab.container));
}

void BrowserWindow::TrackChanges(Tab* tab, bool track)
{
    if (!tab || !tab->view) return;
    const std::string partition = sincelastvisit::ContainerPartition(tab->container);
    if (!track) {
        std::thread([shared = fShared, url = tab->PageOnShow(), partition, window = BMessenger(this)] {
            sincelastvisit::UntrackPage(shared->SinceLastVisit(), url, partition);
            Status(window, "Stopped tracking changes on this page.");
        }).detach();
        return;
    }
    if (!CanTrackChanges(*tab)) {
        fStatus->SetText("Changes can be tracked on web pages, outside private windows and off-the-record visits.");
        return;
    }
    // The page's blocks as they are now, read in a world of the browser's
    // own (the page's scripts see nothing of it).
    tab->view->EvaluateJavaScriptIsolated(sincelastvisit::TrackScript(), BMessenger(this), kTrackChangesQuery, tab->loadGeneration);
}

bool BrowserWindow::TrackChangesResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kTrackChangesQuery) return false;
    BMessenger view;
    Tab* tab = nullptr;
    if (message.FindMessenger("view", &view) == B_OK)
        for (auto& candidate : fTabs)
            if (candidate.view && BMessenger(candidate.view) == view) tab = &candidate;
    // Another page since: not the one the person chose to track.
    if (!tab || message.GetUInt64("generation", 0) != tab->loadGeneration) return true;
    const std::string result = message.GetString("result", "");
    if (message.HasString("error") || result.empty()) {
        fStatus->SetText("Summit could not read this page to track its changes.");
        return true;
    }
    const auto preferences = fShared->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    std::thread([shared = fShared, preferences, url = tab->PageOnShow(), result, unrecorded = Unrecorded(*tab),
                    partition = sincelastvisit::ContainerPartition(tab->container), window = BMessenger(this)] {
        const bool tracked = sincelastvisit::TrackPage(shared->SinceLastVisit(), preferences, url, result, sincelastvisit::Now(),
            unrecorded, partition);
        Status(window, tracked ? "Tracking changes on this page: the next visit shows what changed."
                               : "Summit could not track this page’s changes.");
    }).detach();
    return true;
}

} // namespace summit
#endif
