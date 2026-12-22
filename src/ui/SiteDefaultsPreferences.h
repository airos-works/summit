#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <memory>

class BCheckBox;
class BMenuField;

namespace summit {
class SharedProfile;

// Preferences › Site Permissions: what every site without an answer of its
// own gets (#730): media that start by themselves, and requests to send
// notifications. Shows the profile; autoplay goes to the application, which
// gives it to the open pages.
class SiteDefaultsPreferences : public BGroupView {
public:
    SiteDefaultsPreferences(BMessenger owner, std::shared_ptr<SharedProfile>);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void Show();
    BMessenger fOwner;
    std::shared_ptr<SharedProfile> fProfile;
    BMenuField* fAutoplay;
    BCheckBox* fBlockNotifications;
};

} // namespace summit
