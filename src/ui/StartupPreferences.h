#pragma once
#include <GroupView.h>
#include <memory>

class BCheckBox;
class BMenuField;
class BMessageRunner;
class BTextView;

namespace summit {
class SharedProfile;

// Preferences › General: what Summit starts with (#728) and the questions
// before closing (#729). Reads and changes the profile itself. "Open Summit
// when I log in" is no setting of the profile but a link in the user's
// boot/launch folder, which the system opens after login.
class StartupPreferences : public BGroupView {
public:
    explicit StartupPreferences(std::shared_ptr<SharedProfile>);
    ~StartupPreferences() override;
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void Show();
    void SavePages();
    void UseOpenPages();
    void SetOpenAtLogin(bool open);
    std::shared_ptr<SharedProfile> fProfile;
    BMenuField* fStart;
    BTextView* fPages;
    class EntryProblem* fPagesProblem;
    BCheckBox* fLogin;
    BCheckBox* fAskWindow;
    BCheckBox* fAskGroup;
    BCheckBox* fAskDownloads;
    std::unique_ptr<BMessageRunner> fSavePages;
    bool fShowing = false;
};

} // namespace summit
