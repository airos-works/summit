// Since Last Visit (docs/since-last-visit.md): the page script's messages.
// The script (core/SinceLastVisitScript.cpp) runs in the browser's own
// world in the top frame of recorded tabs; its hashes are kept by
// SharedProfile::SinceLastVisit(). Files are read and written on another
// thread, never the window's.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include "core/SinceLastVisit.h"
#include "core/TestingSwitches.h"
#include <WebKit/WebKitEmbedding.h>
#include <thread>

namespace summit {

void BrowserWindow::AddSinceLastVisitScript(BWebKitView* view, bool unrecorded)
{
    // Not in private, Tor or off-the-record tabs: nothing of them is kept.
    // Installed even while the feature is off: the script asks first
    // ("hello") and does nothing more then, so turning it on needs no new
    // tab.
    if (unrecorded || !summit::testing::PageScriptEnabled("sincelastvisit")) return;
    view->AddScriptMessageHandler(sincelastvisit::kHandlerName, BMessenger(this), true);
    view->AddUserScript(sincelastvisit::kSinceLastVisitScript, false, false, true);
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
    // A container's tabs remember pages apart from the profile's (their
    // cookies are apart too).
    const std::string partition = sincelastvisit::ContainerPartition(tab->container);
    const auto preferences = fShared->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    std::thread([shared = fShared, preferences, pageURL, body, unrecorded, partition, token] {
        const auto outcome = sincelastvisit::Handle(shared->SinceLastVisit(), preferences, pageURL, body,
            sincelastvisit::Now(), unrecorded, partition);
        if (token) BWebKitView::ReplyToScriptMessage(token, outcome.reply.c_str());
        // Turn Off for <site>, from the counter's menu.
        if (!outcome.turnOff.empty()) {
            shared->Change([site = outcome.turnOff](Profile& profile) -> uint32 {
                return profile.sinceLastVisit.offSites.insert(site).second ? SharedProfile::kSettingsChanged : 0;
            });
        }
    }).detach();
}

} // namespace summit
#endif
