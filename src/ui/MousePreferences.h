#pragma once
#include <GroupView.h>
#include <memory>
#include <string>

class BButton;
class BCheckBox;
class BColumnListView;
class BMenuField;

namespace summit {
class SharedProfile;

// Preferences › Shortcuts › Mouse (#717): gestures drawn with the right
// button, and what they and the extra buttons do (Profile::mouse).
class MousePreferences final : public BGroupView {
public:
    explicit MousePreferences(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void ShowSettings();
    void ShowSelected();
    std::string Selected() const;
    std::shared_ptr<SharedProfile> fProfile;
    BCheckBox* fGestures;
    BColumnListView* fList;
    BMenuField* fCommand;
    BButton* fReset;
};

} // namespace summit
