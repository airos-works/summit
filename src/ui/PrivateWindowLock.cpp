#include "PrivateWindowLock.h"
#include "FingerprintReader.h"
#include "Messages.h"
#include "SecretVault.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <TextControl.h>
#include <Window.h>
#include <openssl/crypto.h>
#include <string>
#include <thread>

namespace summit {
namespace {
constexpr uint32 kUnlockPressed = 'lkup', kClosePressed = 'lkcl', kPasswordChecked = 'lkpc';

class PrivateWindowLock final : public BWindow {
public:
    explicit PrivateWindowLock(BMessenger application)
        : BWindow(BRect(0, 0, 360, 120), "Private windows locked — Summit", B_TITLED_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL,
            B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_NOT_CLOSABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS),
          fApplication(application)
    {
        // Unlocking needs the fingerprint reader where a finger is enrolled,
        // otherwise the primary password where one is set (#420); with
        // neither, Unlock shows them again (air/OS has no login password).
        fFingerprint = fingerprint::KnownAvailable();
        const bool primary = vault::HasPrimaryPassword();
        auto* heading = new BStringView("lock-heading", "Private and Tor windows are locked.");
        heading->SetFont(be_bold_font);
        fStatus = new BStringView("lock-status", fFingerprint
            ? (primary ? "Touch the fingerprint reader, or enter the primary password, to show them again."
                : "Touch the fingerprint reader to show them again.")
            : primary ? "Enter your primary password to show them again."
            : "Unlock shows them again; closing them ends their sessions.");
        fUnlock = new BButton("lock-unlock", "Unlock", new BMessage(kUnlockPressed));
        auto layout = BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(heading)
            .Add(fStatus);
        if (primary) {
            fPassword = new BTextControl("lock-password", "Primary password:", "", new BMessage(kUnlockPressed));
            fPassword->TextView()->HideTyping(true);
            layout.Add(fPassword);
        } else if (!fFingerprint)
            layout.Add(new BStringView("lock-hint", "Set a primary password in Preferences › Passwords to require it here."));
        layout.AddStrut(B_USE_SMALL_SPACING)
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(new BButton("lock-close", "Close Them", new BMessage(kClosePressed)))
                .Add(fUnlock)
            .End();
        SetDefaultButton(fUnlock);
        CenterOnScreen();
        if (fPassword) fPassword->MakeFocus(true);
    }

    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kUnlockPressed:
            if (fPassword && *fPassword->Text()) {
                // Argon2id takes a moment: off the window's thread.
                if (fChecking) return;
                fChecking = true;
                fUnlock->SetEnabled(false);
                fStatus->SetText("Checking…");
                std::string password = fPassword->Text();
                fPassword->SetText("");
                std::thread([password = std::move(password), self = BMessenger(this)]() mutable {
                    BMessage result(kPasswordChecked);
                    result.AddBool("ok", vault::Unlock(password));
                    OPENSSL_cleanse(password.data(), password.size());
                    self.SendMessage(&result);
                }).detach();
                return;
            }
            if (!fFingerprint) {
                if (!fPassword) Answer(kUnlockWindow);
                return;
            }
            if (fRequest >= 0) return;
            fRequest = fingerprint::Verify(BMessenger(this), "show your private windows", true, 60000000);
            if (fRequest < 0) fStatus->SetText("The fingerprint reader cannot be used now.");
            return;
        case kClosePressed:
            Answer(kClosePrivateWindows);
            return;
        case kPasswordChecked:
            fChecking = false;
            fUnlock->SetEnabled(true);
            if (message->GetBool("ok", false)) Answer(kUnlockWindow);
            else fStatus->SetText("That is not the primary password.");
            return;
        case fingerprint::kEvent: {
            if (!fingerprint::FromServer(*message) || message->GetInt32("request", -1) != fRequest) return;
            if (message->GetInt32("event", 0) != fingerprint::kDone) return;
            fRequest = -1;
            if (message->GetInt32("status", B_ERROR) == B_OK) Answer(kUnlockWindow);
            else fStatus->SetText("Not recognised. Try again.");
            return;
        }
        default:
            BWindow::MessageReceived(message);
        }
    }

    bool QuitRequested() override
    {
        fingerprint::Cancel(fRequest);
        return true;
    }

private:
    void Answer(uint32 what)
    {
        fApplication.SendMessage(what);
    }

    BMessenger fApplication;
    BStringView* fStatus = nullptr;
    BButton* fUnlock = nullptr;
    BTextControl* fPassword = nullptr;
    bool fFingerprint = false, fChecking = false;
    int32 fRequest = -1;
};
}

BMessenger ShowPrivateWindowLock(BMessenger application)
{
    auto* window = new PrivateWindowLock(application);
    window->Show();
    return BMessenger(window);
}

} // namespace summit
