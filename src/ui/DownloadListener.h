#pragma once
#if SUMMIT_MODERN_WEBKIT
#include "PageWatcher.h"
#include <WebKit/WebKitContext.h>
#include <Application.h>
#include <Entry.h>
#include <FilePanel.h>
#include <Handler.h>
#include <Message.h>
#include <Messenger.h>
#include <Path.h>
#include <Screen.h>
#include <Roster.h>
#include <Window.h>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace summit {
// Each engine context has its own application-loop listener. Privacy and
// session lifetime survive the originating window, including queued starts.
// It also asks where to save a download that wants it
// (B_WEBKIT_DOWNLOAD_DESTINATION: an extension's saveAs), one save panel at
// a time.
class DownloadListener final : public BHandler {
public:
    using Receive = std::function<void(const BMessage&, bool privateBrowsing, bool active)>;
    DownloadListener(bool privateBrowsing, std::weak_ptr<BWebKitContext> context, Receive receive)
        : BHandler("download context"), fPrivate(privateBrowsing), fContext(std::move(context)), fReceive(std::move(receive)) { }
    void Deactivate() { fActive = false; }
    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case B_WEBKIT_DOWNLOAD_STARTED:
        case B_WEBKIT_DOWNLOAD_PROGRESS:
        case B_WEBKIT_DOWNLOAD_FINISHED:
            fReceive(*message, fPrivate, fActive);
            return;
        case B_WEBKIT_DOWNLOAD_DESTINATION:
            if (const uint64 identifier = message->GetUInt64("identifier", 0)) {
                // A page looked at out of sight (#1376) asks nothing.
                if (BMessenger view; message->FindMessenger("view", &view) == B_OK && PageWatcher::Owns(view)) {
                    if (const auto context = fContext.lock()) context->CancelDownload(identifier);
                    return;
                }
                fRequests.push_back({identifier, message->GetString("directory", ""), message->GetString("suggested_filename", "")});
                if (!fAsking) AskNext();
            }
            return;
        case kDestinationChosen: {
            entry_ref directory;
            const char* name = nullptr;
            if (!fAsking || fAnswered || message->FindRef("directory", &directory) != B_OK
                || message->FindString("name", &name) != B_OK || !*name) return;
            BPath path(&directory);
            if (path.InitCheck() != B_OK || path.Append(name) != B_OK) return;
            fAnswered = true;
            Answer(fAsking, path.Path());
            return;
        }
        case B_CANCEL:
            // The panel closed, after a choice or without one.
            if (!fAsking) return;
            if (!fAnswered) Answer(fAsking, nullptr);
            fAsking = 0;
            AskNext();
            return;
        default:
            BHandler::MessageReceived(message);
        }
    }
private:
    static constexpr uint32 kDestinationChosen = 'dldc';
    struct Request {
        uint64 identifier;
        std::string directory, filename;
    };
    void Answer(uint64 identifier, const char* path)
    {
        if (auto context = fContext.lock()) context->SetDownloadDestination(identifier, path);
    }
    void AskNext()
    {
        if (fRequests.empty()) return;
        const auto request = std::move(fRequests.front());
        fRequests.pop_front();
        if (!fPanel) {
            BMessenger target(this);
            fPanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, new BMessage(kDestinationChosen));
        }
        fAsking = request.identifier;
        fAnswered = false;
        // The name before the folder: the panel looks at it then to enable Save.
        fPanel->SetSaveText(request.filename.c_str());
        if (!request.directory.empty()) fPanel->SetPanelDirectory(request.directory.c_str());
        fPanel->Window()->SetTitle("Summit: Save download as");
        // The panel belongs to no window, so the system puts it where the last
        // one was. One that hung below a window's title may be remembered
        // above the screen's edge, where it had slid to.
        if (BWindow* window = fPanel->Window(); window->Lock()) {
            if (!BScreen(window).Frame().Contains(window->Frame())) window->CenterOnScreen();
            window->Unlock();
        }
        fPanel->Show();
        // In front of Summit's windows, and the one that is typed into: behind
        // them nobody sees that a download waits for an answer. Not over
        // another program.
        app_info active;
        if (BWindow* window = fPanel->Window(); window->Lock()) {
            window->SetFeel(B_FLOATING_APP_WINDOW_FEEL);
            if (be_roster->GetActiveAppInfo(&active) == B_OK && active.team == be_app->Team()) window->Activate();
            window->Unlock();
        }
    }
    bool fPrivate, fActive = true;
    std::weak_ptr<BWebKitContext> fContext;
    Receive fReceive;
    std::unique_ptr<BFilePanel> fPanel;
    std::deque<Request> fRequests;
    uint64 fAsking = 0;
    bool fAnswered = false;
};
}
#endif
