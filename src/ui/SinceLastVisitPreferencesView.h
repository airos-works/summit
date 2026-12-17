#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <GroupView.h>
#include <memory>
#include <string>
#include <vector>

class BButton;
class BCheckBox;
class BListView;
class BMenuField;
class BStringView;

namespace summit {
class SharedProfile;
// Preferences › Since Last Visit (docs/since-last-visit.md): whether pages
// show what changed since the last visit, how (tint, marks or only the
// counter), how long away counts as a new visit, how long pages are
// remembered, the sites where it is off (also set from the page's own
// counter), and a button that forgets every remembered page now.
class SinceLastVisitPreferencesView : public BGroupView {
public:
    explicit SinceLastVisitPreferencesView(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage* message) override;

private:
    void ShowSettings();
    // The pages remembered, counted on another thread (kCounted).
    void CountPages();
    std::shared_ptr<SharedProfile> fProfile;
    BCheckBox* fEnabled;
    BMenuField* fStyle;
    BMenuField* fGap;
    BMenuField* fKeep;
    BListView* fSites;
    BButton* fRemoveSite;
    BButton* fForget;
    BStringView* fStatus;
    std::vector<std::string> fSiteRows;
};
}
#endif
