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
// Preferences › Since Last Visit (docs/since-last-visit.md): whether the
// page menu offers Track Changes, how changes are shown (tint, marks or only
// the counter), the tracked pages (each can stop being tracked, or all at
// once) and when pages not visited stop being tracked.
class SinceLastVisitPreferencesView : public BGroupView {
public:
    explicit SinceLastVisitPreferencesView(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage* message) override;
    void WindowActivated(bool active) override;

private:
    void ShowSettings();
    // The tracked pages, read on another thread (kListed: "key" strings).
    void ListPages();
    void ShowPages(const BMessage& listed);
    std::shared_ptr<SharedProfile> fProfile;
    BCheckBox* fEnabled;
    BMenuField* fStyle;
    BMenuField* fKeep;
    BListView* fPages;
    BButton* fStopPage;
    BButton* fStopAll;
    BStringView* fStatus;
    std::vector<std::string> fPageKeys;
};
}
#endif
