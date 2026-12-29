#pragma once
// Preferences › General › Search engines of one's own (#721,
// core/SiteSearch.h) and whether Return goes to an open tab first (#722).
#include "core/SiteSearch.h"
#include <GroupView.h>
#include <Messenger.h>
#include <memory>
#include <string>
#include <vector>

class BButton;
class BCheckBox;
class BTextView;
class BColumnListView;
class BWebKitView;

namespace summit {
class SharedProfile;

// To the window: the engines changed, its menus of engines are out of date.
constexpr uint32 kSearchEnginesChanged = 'sech';

class SearchEnginePreferences final : public BGroupView {
public:
    explicit SearchEnginePreferences(std::shared_ptr<SharedProfile> profile);
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void Refresh();
    void ShowSelection();
    const CustomEngine* Selected() const;
    std::shared_ptr<SharedProfile> fProfile;
    BCheckBox* fOpenTabFirst;
    // Suggestions from the search engine (#825), and what goes to which.
    BCheckBox* fSuggest;
    BTextView* fSuggestNote;
    BColumnListView* fList;
    BButton* fEdit;
    BButton* fRemove;
    BButton* fDefault;
    // By row.
    std::vector<CustomEngine> fEngines;
    std::string fUsual;
};

// The form for an engine: a new one when it has no id. note is shown below
// the fields. Saving goes to the profile; near is the window it opens over.
void EditSearchEngine(std::shared_ptr<SharedProfile> profile, BMessenger near, CustomEngine engine, const std::string& note = {});
// Reads a page's search description with that page's session, then opens the
// form with it, or with what went wrong.
void FetchSearchEngine(std::shared_ptr<SharedProfile> profile, BMessenger near, const OpenSearchLink& link, BWebKitView* view);
}
