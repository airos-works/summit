#pragma once
#include <CheckBox.h>
#include <functional>
#include <memory>

namespace summit {
class Profile;
class SharedProfile;

// A check box for one switch of the profile: it changes the profile itself
// and follows changes made elsewhere (another window, sync).
class ProfileCheckBox final : public BCheckBox {
public:
    using Read = std::function<bool(const Profile&)>;
    using Write = std::function<void(Profile&, bool)>;
    ProfileCheckBox(const char* name, const char* label, std::shared_ptr<SharedProfile>, Read, Write);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void Show();
    std::shared_ptr<SharedProfile> fProfile;
    Read fRead;
    Write fWrite;
};

} // namespace summit
