// Commands for tabs, pins, spaces and panes that have no menu item of their
// own, or another one for each tab (#1354, #1356, #1357, #1367, #1369): the
// address field and keys run them (BrowserWindowCommands.cpp). Each is a
// kTabCommand with its id as "action".
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include <Application.h>
#include <StringView.h>
#include <WebKit/WebKitView.h>
#include <mutex>

namespace summit {
namespace {
void TellAllWindows(const char* action)
{
    BMessage message(kTabCommand);
    message.AddString("action", action);
    for (int32 i = 0; auto* window = be_app->WindowAt(i); ++i)
        if (dynamic_cast<BrowserWindow*>(window)) window->PostMessage(&message);
}

// Each tab that Mute All Tabs muted holds this until it is unmuted or closed.
// While there is one, the command unmutes those tabs.
std::mutex sMutedLock;
std::weak_ptr<int> sMuted;
std::shared_ptr<int> MutedByAll(bool make)
{
    std::lock_guard lock(sMutedLock);
    auto muted = sMuted.lock();
    if (!muted && make) sMuted = muted = std::make_shared<int>(0);
    return muted;
}
}

// Whether the command can do something in this window now.
bool BrowserWindow::TabCommandFits(const std::string& id) const
{
    return id == "mute-all-tabs" || id == "pause-all-media";
}

void BrowserWindow::TabCommand(const std::string& id)
{
    if (IsClosing()) return;
    // From the window that has the command to all of them.
    if (id == "mute" || id == "unmute") {
        for (auto& tab : fTabs) {
            if (!tab.view || tab.audioMuted != (id == "unmute") || (id == "unmute" && !tab.mutedByAll)) continue;
            tab.audioMuted = id == "mute";
            tab.mutedByAll = tab.audioMuted ? MutedByAll(true) : nullptr;
            tab.view->SetAudioMuted(tab.audioMuted);
        }
        RefreshChrome();
        UpdateMediaCards();
        return;
    }
    if (id == "pause") {
        for (auto& tab : fTabs)
            if (tab.view && tab.deferredURL.empty() && !tab.processExited) {
                tab.view->SendMediaCommand("pause");
                if (tab.mediaVolume >= 0) ReadMedia(tab);
            }
        return;
    }
    if (!TabCommandFits(id)) {
        fStatus->SetText("That command is not available here");
        return;
    }
    if (id == "mute-all-tabs") {
        const bool undo = bool(MutedByAll(false));
        TellAllWindows(undo ? "unmute" : "mute");
        fStatus->SetText(undo ? "Unmuted the tabs again." : "Muted all tabs.");
    } else if (id == "pause-all-media") {
        TellAllWindows("pause");
        fStatus->SetText("Paused all media.");
    }
}
}
#endif
