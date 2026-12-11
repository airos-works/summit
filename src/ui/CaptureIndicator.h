#pragma once
// The Deskbar indicator while a tab uses the camera, the microphone or a
// screen (#439). Deskbar shows it as a replicant: BDeskbar::AddItem archives
// a SummitCaptureReplicant whose "add_on" is Summit's signature, and Deskbar
// loads Summit's own executable as the add-on that has the class (as
// NetworkStatus and ProcessController do it; no separate add-on to package).
// The replicant draws a red glyph for each kind in use, says how many tabs use
// it in its tool tip, and its menu lists the tabs: picking one brings its
// window and tab forward, Stop ends that tab's capture.
//
// Lifetime: the application adds it when the first capture starts and
// removes it when the last ends and when Summit quits. If Summit is gone
// without removing it (a crash), the replicant notices that the application
// it belongs to has no port any more and removes itself, so it never stays.
#include <Messenger.h>
#include <Message.h>
#include <SupportDefs.h>
#include <string>
#include <vector>

namespace summit {

// A window's capturing tabs, to the application: "window" (messenger),
// "tab" (repeated messages: "id" int64, "title", "site", "camera",
// "microphone", "screen", "paused" bools).
inline constexpr uint32 kCaptureTabsChanged = 'cpTC';
// The replicant, once in the Deskbar, to the application: "view" (messenger).
inline constexpr uint32 kCaptureIndicatorRegister = 'cpIR';
// The application to the replicant: the state ("tab" messages as above, each
// with its "window" messenger added).
inline constexpr uint32 kCaptureIndicatorState = 'cpIS';

// In the application (BApplication thread).
class CaptureIndicator {
public:
    // kCaptureTabsChanged.
    void WindowChanged(const BMessage&);
    void WindowClosed(const BMessenger& window);
    // kCaptureIndicatorRegister.
    void Registered(const BMessage&);
    // Summit quits: the item goes.
    void Remove();

private:
    void Update();
    BMessage State() const;
    uint32 Kinds() const;

    std::vector<std::pair<BMessenger, BMessage>> fWindows;
    int32 fItem = -1;
    uint32 fItemKinds = 0;
    uint32 fFailedKinds = 0;
    uint32 fGeneration = 0;
    BMessenger fView;
};

} // namespace summit
