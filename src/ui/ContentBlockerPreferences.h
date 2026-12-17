#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <SupportDefs.h>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class BButton;
class BCheckBox;
class BColumnListView;
class BMenuField;
class BMessage;
class BMessageRunner;
class BStringView;

namespace summit {
// Preferences › Privacy's part for the blocker (#318, #320, #337): the level,
// Hide cookie notices and the other annoyance switches, a status line with
// Filter Lists… (the lists, the catalogue, lists added by address or file,
// and My filters, in a window of their own) and Update Now, and the sites
// whose protections were changed in the shield panel (#319).
// Changes go to owner as kPreferencesChanged ("content_blocking") and
// kSitePermissionChange ("forget": the site's choices are all forgotten); the
// lists and the switches go to ContentBlockerService directly.
class ContentBlockerPreferences : public BGroupView {
public:
    explicit ContentBlockerPreferences(BMessenger owner);
    ~ContentBlockerPreferences() override;
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;
    // The application's kPreferencesState: "site_shields", the sites with
    // their own protection choices.
    void ShowState(const BMessage&);

private:
    // A site whose protections differ from the defaults, and how.
    struct SiteEntry {
        std::string site, changes;
        bool operator==(const SiteEntry&) const = default;
    };
    void ShowStatus();
    void ShowSites();
    BMessenger fOwner;
    BMenuField* fLevel = nullptr;
    // Web fonts on every site without its own choice (#639).
    BMenuField* fWebFonts = nullptr;
    BStringView* fHint = nullptr;
    std::map<std::string, BCheckBox*> fSwitches;
    BStringView* fStatus = nullptr;
    BStringView* fDetails = nullptr;
    BButton* fUpdate = nullptr;
    BButton* fShowLists = nullptr;
    BColumnListView* fSites = nullptr;
    BButton* fSiteRemove = nullptr;
    // From the last kPreferencesState that had them; until then (and for the
    // sites only the blocker knows) ContentBlockerService::SitesOff().
    std::optional<std::vector<SiteEntry>> fStateSites;
    std::vector<SiteEntry> fSiteEntries;
    std::unique_ptr<BMessageRunner> fRefresh;
};

// Opens the window of Preferences › Privacy › Filter Lists… (or brings it to
// the front): the lists with their rules, last update and licence, grouped as
// the catalogue groups them, each turned on or off; Update Now for all or
// one; lists added by address or from a file, and removed; and My filters,
// the user's own rules, with the lines Summit does not apply marked. My
// Filters is shown first when myFilters is set.
void ShowFilterListsWindow(BRect near, bool myFilters = false);

// About Summit's part for the blocker (#320): the lists built into Summit
// and the resources it carries, with their licences.
std::string ContentBlockerLicences();

// The first start's offer of the regional list for the system's language
// (#320), as a kWindowNotice for the first browser window with Turn On and
// No Thanks; false when there is nothing to offer (none for the language,
// already answered, or the blocker is off). The buttons send
// kRegionalListsAnswer ("accept": bool) to the application, which calls
// ContentBlockerService::AnswerRegionalOffer().
bool RegionalOfferNotice(BMessage& notice);
constexpr uint32 kRegionalListsAnswer = 'cbra';
} // namespace summit
