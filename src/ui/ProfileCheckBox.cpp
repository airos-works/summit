#if SUMMIT_MODERN_WEBKIT
#include "ProfileCheckBox.h"

#include "Messages.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <utility>

namespace summit {
namespace { constexpr uint32 kToggled = 'pcbt', kChosen = 'pmfc'; }

ProfileCheckBox::ProfileCheckBox(const char* name, const char* label, std::shared_ptr<SharedProfile> profile, Read read, Write write)
    : BCheckBox(name, label, new BMessage(kToggled))
    , fProfile(std::move(profile))
    , fRead(std::move(read))
    , fWrite(std::move(write))
{
}

void ProfileCheckBox::AttachedToWindow()
{
    BCheckBox::AttachedToWindow();
    SetTarget(this);
    fProfile->AddListener(BMessenger(this));
    Show();
}

void ProfileCheckBox::DetachedFromWindow()
{
    fProfile->RemoveListener(BMessenger(this));
    BCheckBox::DetachedFromWindow();
}

void ProfileCheckBox::Show()
{
    SetValue(fProfile->Read([&](const Profile& profile) { return fRead(profile); }) ? B_CONTROL_ON : B_CONTROL_OFF);
}

void ProfileCheckBox::MessageReceived(BMessage* message)
{
    if (message->what == kToggled) {
        const bool on = Value() == B_CONTROL_ON;
        fProfile->Change([&](Profile& profile) -> uint32 {
            fWrite(profile, on);
            return SharedProfile::kSettingsChanged;
        });
    } else if (message->what == kProfileChanged) {
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) Show();
    } else BCheckBox::MessageReceived(message);
}

ProfileMenuField::ProfileMenuField(const char* name, const char* label, const std::vector<Choice>& choices,
    std::shared_ptr<SharedProfile> profile, Read read, Write write)
    : BMenuField(name, label, new BPopUpMenu(name))
    , fProfile(std::move(profile))
    , fRead(std::move(read))
    , fWrite(std::move(write))
{
    for (const auto& choice : choices) {
        auto* chosen = new BMessage(kChosen);
        chosen->AddString("value", choice.value);
        Menu()->AddItem(new BMenuItem(choice.label, chosen));
    }
}

void ProfileMenuField::AttachedToWindow()
{
    BMenuField::AttachedToWindow();
    Menu()->SetTargetForItems(this);
    fProfile->AddListener(BMessenger(this));
    Mark();
}

void ProfileMenuField::DetachedFromWindow()
{
    fProfile->RemoveListener(BMessenger(this));
    BMenuField::DetachedFromWindow();
}

void ProfileMenuField::Mark()
{
    const auto value = fProfile->Read([&](const Profile& profile) { return fRead(profile); });
    for (int32 i = 0; i < Menu()->CountItems(); ++i)
        if (auto* item = Menu()->ItemAt(i); value == item->Message()->GetString("value", "")) item->SetMarked(true);
}

void ProfileMenuField::MessageReceived(BMessage* message)
{
    if (message->what == kChosen) {
        fProfile->Change([&](Profile& profile) -> uint32 {
            fWrite(profile, message->GetString("value", ""));
            return SharedProfile::kSettingsChanged;
        });
    } else if (message->what == kProfileChanged) {
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) Mark();
    } else BMenuField::MessageReceived(message);
}

} // namespace summit
#endif
