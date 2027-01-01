#pragma once
#include <GroupView.h>
#include <memory>
#include <string>
#include <vector>

class BButton;
class BColumnListView;
class BTextControl;

namespace summit {
class EntryProblem;
class SharedProfile;

// The sites that the address field never offers (#1365).
class NeverSuggestPreferences final : public BGroupView {
public:
    explicit NeverSuggestPreferences(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage* message) override;

private:
    void Refresh();
    std::shared_ptr<SharedProfile> fProfile;
    std::vector<std::string> fSites;
    BColumnListView* fList;
    BTextControl* fInput;
    BButton* fAdd;
    BButton* fRemove;
    EntryProblem* fProblem;
};

} // namespace summit
