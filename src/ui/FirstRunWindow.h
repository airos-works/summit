#pragma once
// First-run setup (#647, core/FirstRun.h, docs/first-run.md): a sheet over
// a browser window. Use Recommended Settings, or Customize in four steps
// (Summit's own connections, search engine, protection, then importing,
// passwords and the default browser). The choices go to the application
// as kFirstRunDone; nothing is changed before that.
#include "core/FirstRun.h"
#include <Messenger.h>
#include <Window.h>
#include <string>
#include <utility>
#include <vector>

class BButton;
class BCardLayout;
class BCheckBox;
class BRadioButton;
class BStringView;
namespace summit {
class FirstRunWindow final : public BWindow {
public:
    // first: a new profile's setup (it cannot be closed without a choice);
    // otherwise Run Setup Again.
    FirstRunWindow(BWindow* parent, BMessenger application, BMessenger browser, const Profile&, bool first);
    void MessageReceived(BMessage*) override;
    bool QuitRequested() override;

private:
    void ShowPage(int32 page);
    void Collect();
    void Finish(bool recommended);
    BMessenger fApplication, fBrowser;
    bool fFirst;
    bool fDone = false;
    firstrun::Choices fChoices;
    BCardLayout* fCards;
    int32 fPage = 0;
    BCheckBox* fMaster;
    std::vector<std::pair<std::string, BCheckBox*>> fConnections;
    std::vector<std::pair<std::string, BRadioButton*>> fEngines, fLevels, fPasswords;
    BCheckBox* fDefault;
    BButton* fBack;
    BButton* fSecondary;
    BButton* fPrimary;
    BStringView* fStep;
};
}
