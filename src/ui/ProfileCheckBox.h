#pragma once
#include <CheckBox.h>
#include <MenuField.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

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

// The same for a choice: the menu's items, each with the value it stands for.
class ProfileMenuField final : public BMenuField {
public:
    using Read = std::function<std::string(const Profile&)>;
    using Write = std::function<void(Profile&, const std::string&)>;
    struct Choice { const char* label; const char* value; };
    ProfileMenuField(const char* name, const char* label, const std::vector<Choice>& choices, std::shared_ptr<SharedProfile>, Read, Write);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void Mark();
    std::shared_ptr<SharedProfile> fProfile;
    Read fRead;
    Write fWrite;
};

} // namespace summit
