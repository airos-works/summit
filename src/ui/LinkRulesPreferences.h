#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <memory>

class BButton;
class BColumnListView;
class BMenuField;
class BStringView;
class BTextControl;

namespace summit {
class SharedProfile;

// Preferences › Link Handlers › Where Links Open (#715): the rules that send
// links to a window, container, space or profile, the place for other links
// from applications, the site names replaced before a page loads, and a
// field to test an address. Kept in the profile (Profile::linkRouting).
class LinkRulesPreferences final : public BGroupView {
public:
    explicit LinkRulesPreferences(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void ShowRules();
    void ShowButtons();
    void Test();
    void Edit(int32 index);
    std::shared_ptr<SharedProfile> fProfile;
    BMessenger fEditor;
    BColumnListView* fRules;
    BButton* fAdd;
    BButton* fEdit;
    BButton* fRemove;
    BButton* fUp;
    BButton* fDown;
    BMenuField* fFallback;
    BColumnListView* fRewrites;
    BTextControl* fFrom;
    BTextControl* fTo;
    BButton* fAddRewrite;
    BButton* fRemoveRewrite;
    BStringView* fProblem;
    BTextControl* fTest;
    BStringView* fResult;
};

} // namespace summit
