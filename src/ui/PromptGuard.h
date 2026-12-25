#pragma once
#include <Alert.h>
#include <Button.h>
#include <MessageRunner.h>
#include <Messenger.h>
#include <View.h>
#include <Window.h>
#include <memory>
#include <utility>
#include <vector>

namespace summit {
// Prompts a page can cause (permissions, opening another application) take
// no input in their first moments (#433): a click or key press the page
// timed to land there is not an answer. Firefox and Chrome wait about as
// long. The pause starts again when the prompt is activated, and when the
// browser window it floats over is (a prompt that was hidden with it shows
// again then).
constexpr bigtime_t kPromptInputDelay = 700000;
constexpr uint32 kPromptArm = 'pgar';
constexpr uint32 kPromptOwner = 'pgow';
constexpr uint32 kPromptWatch = 'pgwt';
constexpr uint32 kPromptPlace = 'pgpl';
// Another page waits for the same answer (view, its BWebKitView messenger).
constexpr uint32 kPromptAlso = 'pgal';
// A page (view) is in another window, with another messenger (to).
constexpr uint32 kPromptMoved = 'pgmv';

// Whether the page that asked is the one on show in its window: that of a tab
// which is not chosen is hidden. The view's window is locked.
inline bool PromptViewShown(const BView* view, const BWindow* owner)
{
    return !view || view->Window() != owner || owner->IsHidden() || !view->IsHidden();
}

// Puts a prompt at the top left of the asking page's view (under the
// address field, as Chrome's and Firefox's are), floating over that window
// only. waiting: another tab is in front, and the prompt belongs to its page's
// (#1236). B_WOULD_BLOCK: the browser window was too busy to be asked.
inline status_t PlacePrompt(BWindow* prompt, const BMessenger& view, bool& waiting)
{
    BLooper* looper = nullptr;
    auto* target = dynamic_cast<BView*>(view.Target(&looper));
    auto* owner = dynamic_cast<BWindow*>(looper);
    if (!owner) return B_BAD_VALUE;
    const status_t locked = owner->LockWithTimeout(100000);
    if (locked != B_OK) return locked == B_TIMED_OUT || locked == B_WOULD_BLOCK ? B_WOULD_BLOCK : B_BAD_VALUE;
    BRect frame = owner->Frame();
    if (target && target->Window() == owner) frame = target->ConvertToScreen(target->Bounds());
    waiting = !PromptViewShown(target, owner);
    prompt->Lock();
    prompt->SetFeel(B_FLOATING_SUBSET_WINDOW_FEEL);
    prompt->AddToSubset(owner);
    prompt->ResizeToPreferred();
    prompt->MoveTo(frame.left + 24, frame.top + 8);
    BMessage watch(kPromptOwner);
    watch.AddMessenger("owner", BMessenger(owner));
    watch.AddMessenger("view", view);
    watch.AddBool("waiting", waiting);
    prompt->PostMessage(&watch);
    prompt->Unlock();
    owner->Unlock();
    return B_OK;
}

// The buttons of a guarded window: disabled until kPromptArm with the
// current serial arrives.
class PromptGuard {
public:
    void Add(BButton* button) { fButtons.push_back(button); }
    bool Armed() const { return fArmed; }
    // Call (window locked) after Show and from WindowActivated. Losing the
    // activation changes nothing: an inactive window's first click only
    // activates it, which starts the pause again.
    void Disarm(BWindow* window, bool active)
    {
        if (!active) return;
        fArmed = false;
        for (auto* button : fButtons) button->SetEnabled(false);
        BMessage arm(kPromptArm);
        arm.AddInt32("serial", ++fSerial);
        BMessageRunner::StartSending(BMessenger(window), &arm, kPromptInputDelay, 1);
    }
    // True when message was the guard's (handled).
    bool Handle(BWindow* window, BMessage* message)
    {
        switch (message->what) {
        case kPromptArm:
            if (message->GetInt32("serial", 0) == fSerial) {
                fArmed = true;
                for (auto* button : fButtons) button->SetEnabled(true);
            }
            return true;
        case kPromptOwner: {
            // AnchorPrompt: watch the browser window's activation.
            message->FindMessenger("owner", &fOwner);
            message->FindMessenger("view", &fView);
            fWaiting = message->GetBool("waiting", false);
            BMessage watch(kPromptWatch);
            fWatch = std::make_unique<BMessageRunner>(BMessenger(window), &watch, 100000);
            return true;
        }
        case kPromptPlace: {
            // AnchorPrompt found the browser window busy.
            BMessenger view;
            if (message->FindMessenger("view", &view) != B_OK) return true;
            bool waiting = false;
            const status_t placed = PlacePrompt(window, view, waiting);
            if (placed == B_OK) {
                Wait(window, waiting);
                // It moved, perhaps to under the pointer.
                Disarm(window, true);
            }
            const int32 tries = message->GetInt32("tries", 0);
            if (placed != B_WOULD_BLOCK || tries >= 100) return true;
            BMessage again(kPromptPlace);
            again.AddMessenger("view", view);
            again.AddInt32("tries", tries + 1);
            BMessageRunner::StartSending(BMessenger(window), &again, 100000, 1);
            return true;
        }
        case kPromptAlso:
            if (BMessenger view; message->FindMessenger("view", &view) == B_OK && view != fView) fOthers.push_back(view);
            return true;
        case kPromptMoved: {
            BMessenger from, to;
            if (message->FindMessenger("view", &from) != B_OK || message->FindMessenger("to", &to) != B_OK) return true;
            for (auto& other : fOthers) if (other == from) other = to;
            if (fView == from) Move(window, fView = to);
            return true;
        }
        case kPromptWatch: {
            if (fOwner.LockTargetWithTimeout(0) != B_OK) return true;
            BLooper* looper = nullptr;
            fOwner.Target(&looper);
            auto* owner = dynamic_cast<BWindow*>(looper);
            const bool active = owner && owner->IsActive();
            BLooper* viewLooper = nullptr;
            auto* view = dynamic_cast<BView*>(fView.Target(&viewLooper));
            // As it was while the view is on its way to another window.
            const bool waiting = view && view->Window() == owner ? !PromptViewShown(view, owner) : fWaiting;
            if (looper) looper->Unlock();
            if (waiting)
                for (auto& other : fOthers) {
                    if (!Shown(other)) continue;
                    Move(window, std::exchange(other, fView));
                    return true;
                }
            Wait(window, waiting);
            if (active && !fOwnerActive) Disarm(window, true);
            fOwnerActive = active;
            return true;
        }
        }
        return false;
    }

private:
    static bool Shown(const BMessenger& page)
    {
        if (page.LockTargetWithTimeout(0) != B_OK) return false;
        BLooper* looper = nullptr;
        auto* view = dynamic_cast<BView*>(page.Target(&looper));
        const bool shown = view && !view->IsHidden();
        if (looper) looper->Unlock();
        return shown;
    }
    // Hidden while its page's tab is behind. Show() starts the pause again.
    void Wait(BWindow* window, bool waiting)
    {
        if (std::exchange(fWaiting, waiting) == waiting) return;
        if (waiting) window->Hide();
        else window->Show();
    }
    void Move(BWindow* window, BMessenger view)
    {
        fWatch.reset();
        if (fOwner.LockTargetWithTimeout(0) == B_OK) {
            BLooper* looper = nullptr;
            fOwner.Target(&looper);
            if (auto* owner = dynamic_cast<BWindow*>(looper)) window->RemoveFromSubset(owner);
            if (looper) looper->Unlock();
        }
        BMessage place(kPromptPlace);
        place.AddMessenger("view", view);
        window->PostMessage(&place);
    }

    std::vector<BButton*> fButtons;
    BMessenger fOwner, fView;
    std::vector<BMessenger> fOthers;
    std::unique_ptr<BMessageRunner> fWatch;
    int32 fSerial = 0;
    bool fArmed = false, fOwnerActive = true, fWaiting = false;
};

// A BAlert with the guard and no default button: Return does not answer it.
class GuardedAlert final : public BAlert {
public:
    GuardedAlert(const char* title, const char* text, const char* button0, const char* button1, const char* button2,
        button_width width, alert_type type)
        : BAlert(title, text, button0, button1, button2, width, type)
    {
        for (int32 i = 0; BButton* button = ButtonAt(i); ++i) fGuard.Add(button);
        SetDefaultButton(nullptr);
    }
    void Show() override
    {
        BAlert::Show();
        if (Lock()) {
            fGuard.Disarm(this, true);
            Unlock();
        }
    }
    void WindowActivated(bool active) override
    {
        BAlert::WindowActivated(active);
        fGuard.Disarm(this, active);
    }
    void MessageReceived(BMessage* message) override
    {
        if (fGuard.Handle(this, message)) return;
        // BAlert's button message ('ALTB'): ignored until armed.
        if (message->what == 'ALTB' && !fGuard.Armed()) return;
        BAlert::MessageReceived(message);
    }

private:
    PromptGuard fGuard;
};

// Places the prompt over the asking page. view: the page's BWebKitView
// messenger. While the browser window is too busy to answer, the prompt is in
// the middle of the screen, and moves as soon as it can (PromptGuard).
inline void AnchorPrompt(BWindow* prompt, BMessenger view)
{
    bool waiting = false;
    if (PlacePrompt(prompt, view, waiting) != B_WOULD_BLOCK) {
        // Before the first Show(), which then leaves it hidden.
        if (waiting) prompt->Hide();
        return;
    }
    prompt->Lock();
    prompt->CenterOnScreen();
    BMessage place(kPromptPlace);
    place.AddMessenger("view", view);
    prompt->PostMessage(&place);
    prompt->Unlock();
}
}
