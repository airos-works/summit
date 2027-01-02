#pragma once
#include <GroupView.h>
#include <memory>

class BCheckBox;
class BMenuField;

namespace summit {
class SharedProfile;

// When spaces with a lock fall shut (#1377).
class SpaceLockPreferences final : public BGroupView {
public:
    explicit SpaceLockPreferences(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage* message) override;

private:
    void Refresh();
    std::shared_ptr<SharedProfile> fProfile;
    BMenuField* fMinutes;
    BCheckBox* fOnSaver;
};

} // namespace summit
