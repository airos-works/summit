#include "SpaceLockPreferences.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include "core/SpaceLock.h"
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <StringView.h>

namespace summit {

namespace {
constexpr uint32 kMinutesChosen = 'slmn', kSaverChosen = 'slsv';
}

SpaceLockPreferences::SpaceLockPreferences(std::shared_ptr<SharedProfile> profile)
    : BGroupView("space-lock-settings", B_VERTICAL, 6), fProfile(std::move(profile))
{
    auto* menu = new BPopUpMenu("space-lock-menu");
    for (const int minutes : spacelock::kMinutes) {
        auto* message = new BMessage(kMinutesChosen);
        message->AddInt32("minutes", minutes);
        menu->AddItem(new BMenuItem((!minutes ? std::string("Never by themselves") : minutes == 1 ? "After 1 minute without input"
            : "After " + std::to_string(minutes) + " minutes without input").c_str(), message));
    }
    fMinutes = new BMenuField("space-locks", "Lock spaces:", menu);
    fOnSaver = new BCheckBox("space-locks-saver", "Lock when the screen saver starts", new BMessage(kSaverChosen));
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    BLayoutBuilder::Group<>(this)
        .Add(fMinutes)
        .Add(fOnSaver)
        .Add(hint("space-locks-hint", "For the spaces that have a lock: “Lock this space…” in a space’s menu. They are locked at every start."))
        .Add(hint("space-locks-hint2", "Unlocking needs the fingerprint reader or the primary password (Passwords)."));
}

void SpaceLockPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fMinutes->Menu()->SetTargetForItems(this);
    fOnSaver->SetTarget(this);
    if (fProfile) fProfile->AddListener(BMessenger(this));
    Refresh();
}

void SpaceLockPreferences::DetachedFromWindow()
{
    if (fProfile) fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

void SpaceLockPreferences::Refresh()
{
    if (!fProfile) return;
    const auto [minutes, saver] = fProfile->Read([](const Profile& profile) { return std::pair { profile.spaceLocks.minutes, profile.spaceLocks.withScreen }; });
    for (int32 i = 0; auto* item = fMinutes->Menu()->ItemAt(i); ++i)
        item->SetMarked(item->Message()->GetInt32("minutes", -1) == minutes);
    fOnSaver->SetValue(saver ? B_CONTROL_ON : B_CONTROL_OFF);
}

void SpaceLockPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kMinutesChosen: case kSaverChosen:
        if (fProfile)
            fProfile->Change([&](Profile& profile) -> uint32 {
                if (message->what == kMinutesChosen) profile.spaceLocks.minutes = message->GetInt32("minutes", profile.spaceLocks.minutes);
                else profile.spaceLocks.withScreen = fOnSaver->Value() == B_CONTROL_ON;
                return SharedProfile::kSettingsChanged;
            });
        break;
    case kProfileChanged:
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) Refresh();
        break;
    default:
        BGroupView::MessageReceived(message);
    }
}

} // namespace summit
