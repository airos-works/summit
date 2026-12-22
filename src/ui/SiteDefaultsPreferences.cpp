#include "SiteDefaultsPreferences.h"

#include "Messages.h"
#include "SharedProfile.h"
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <StringView.h>

namespace summit {
namespace {
constexpr uint32 kAutoplayChosen = 'sdap', kNotificationsToggled = 'sdnt';
}

SiteDefaultsPreferences::SiteDefaultsPreferences(BMessenger owner, std::shared_ptr<SharedProfile> profile)
    : BGroupView("site-defaults", B_VERTICAL, 6)
    , fOwner(owner)
    , fProfile(std::move(profile))
{
    auto* choices = new BPopUpMenu("autoplay");
    for (const auto& [value, label] : std::initializer_list<std::pair<const char*, const char*>> {
            {"allow", "Allow audio and video"}, {"block-audio", "Block audio (video without sound plays)"},
            {"block", "Block audio and video"}}) {
        auto* message = new BMessage(kAutoplayChosen);
        message->AddString("autoplay", value);
        choices->AddItem(new BMenuItem(label, message));
    }
    fAutoplay = new BMenuField("site-autoplay", "Media that start by themselves:", choices);
    fBlockNotifications = new BCheckBox("block-notifications", "Don't let sites ask to send notifications",
        new BMessage(kNotificationsToggled));
    auto* hint = new BStringView("site-defaults-hint", "Sites that have an answer below keep it.");
    hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    BLayoutBuilder::Group<>(this)
        .AddGroup(B_HORIZONTAL, 0).Add(fAutoplay).AddGlue().End()
        .Add(fBlockNotifications)
        .Add(hint);
}

void SiteDefaultsPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fAutoplay->Menu()->SetTargetForItems(this);
    fBlockNotifications->SetTarget(this);
    fProfile->AddListener(BMessenger(this));
    Show();
}

void SiteDefaultsPreferences::DetachedFromWindow()
{
    fProfile->RemoveListener(BMessenger(this));
    BGroupView::DetachedFromWindow();
}

void SiteDefaultsPreferences::Show()
{
    const auto [autoplay, block] = fProfile->Read([](const Profile& profile) {
        return std::pair { profile.autoplay, profile.blockNotificationRequests };
    });
    for (int32 i = 0; i < fAutoplay->Menu()->CountItems(); ++i) {
        auto* item = fAutoplay->Menu()->ItemAt(i);
        if (autoplay == item->Message()->GetString("autoplay", "")) item->SetMarked(true);
    }
    fBlockNotifications->SetValue(block ? B_CONTROL_ON : B_CONTROL_OFF);
}

void SiteDefaultsPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kProfileChanged:
        if (message->GetUInt32("changes", 0) & SharedProfile::kSettingsChanged) Show();
        break;
    case kAutoplayChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddString("autoplay", message->GetString("autoplay", "block-audio"));
        fOwner.SendMessage(&changed);
        break;
    }
    case kNotificationsToggled:
        fProfile->Change([&](Profile& profile) -> uint32 {
            profile.blockNotificationRequests = fBlockNotifications->Value() == B_CONTROL_ON;
            return SharedProfile::kSettingsChanged;
        });
        break;
    default: BGroupView::MessageReceived(message);
    }
}

} // namespace summit
