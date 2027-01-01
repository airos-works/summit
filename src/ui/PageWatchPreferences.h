#pragma once
#include <GroupView.h>
#include <memory>
#include <string>
#include <vector>

class BButton;
class BColumnListView;

namespace summit {
class SharedProfile;

// The pages somebody hears about when they change (#1376).
class PageWatchPreferences final : public BGroupView {
public:
    explicit PageWatchPreferences(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void WindowActivated(bool active) override;
    void MessageReceived(BMessage* message) override;

private:
    void List();
    std::shared_ptr<SharedProfile> fProfile;
    BColumnListView* fList;
    BButton* fStop;
    std::vector<std::string> fKeys;
};
}
