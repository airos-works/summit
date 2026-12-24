// Summit for GNOME: Preferences' privacy, site permission, network and update
// parts (Preferences.cpp), and Clear History and Website Data.
#pragma once

#include <adwaita.h>

#include <functional>
#include <string>

namespace summit::gnome {

// Protections and History and Data groups, on the Privacy page.
void AddProtectionPreferences(AdwPreferencesPage* privacy);
// Its switches for notices and widgets, and Filter lists (#939, FilterLists.cpp).
void AddFilterListRows(AdwPreferencesGroup*);
// Forgetting sites, those that are kept and those with data (#952, SiteDataPreferences.cpp).
void AddSiteDataRows(AdwPreferencesGroup*);
// Translation's rules and language packs (LanguagePreferences.cpp).
void AddTranslationRows(AdwPreferencesGroup*);
// Preferences › General › Developer: extension developer mode (#443).
void AddDeveloperPreferences(AdwPreferencesPage*);
// Preferences › General › Web Apps: the installed apps, each removable (#75).
void AddWebAppsGroup(AdwPreferencesPage*);
// Preferences › General › Profiles: open or delete one (#157).
void AddProfilesGroup(AdwPreferencesPage*);
// Preferences › General › Translation: the language pages go to, and
// whether they are offered (#334).
void AddTranslationGroup(AdwPreferencesPage*);
// Since Last Visit (docs/since-last-visit.md).
void AddSinceLastVisitGroup(AdwPreferencesPage*);
// Preferences › General › Energy (#626, #640): Energy Saver's mode, unloading
// unused tabs, sites kept awake and busy-tab warnings.
void AddEnergyGroup(AdwPreferencesPage*);
// Preferences › Privacy › Passwords: the saved accounts, Import, Export,
// Check Passwords (#487, as air/OS's).
void AddPasswordsGroup(AdwPreferencesPage*);
// Preferences › Privacy › AutoFill: addresses and form history (#149).
void AddAutoFillGroup(AdwPreferencesPage*);
// Preferences › Privacy › Tor: bridges for Tor windows (#556, #332).
void AddTorGroup(AdwPreferencesPage*);
// The requests Summit makes by itself (#417), as air/OS's Privacy lists them.
void AddOwnConnectionsGroup(AdwPreferencesPage*);
// Starting (#728), the questions before closing (#729), the defaults for
// every site (#730) and Memory Saver (#735): StartPreferences.cpp.
void AddStartRows(AdwPreferencesGroup*);
void AddClosingGroup(AdwPreferencesPage*);
void AddDownloadsGroup(AdwPreferencesPage*); // (#954)
// Links and Mouse (#715, #717; LinkPreferences.cpp, MousePreferences.cpp).
void AddLinksGroup(AdwPreferencesPage*);
void AddMouseGroup(AdwPreferencesPage*);
// The page's tools (#719, #720, #739; PagePreferences.cpp).
void AddPageToolRows(AdwPreferencesGroup*);
// Which dictionary "Check spelling while typing" uses (#952); the row works while its switch is on.
void AddSpellingLanguageRow(AdwPreferencesGroup*, GtkWidget* spelling);
void AddSiteDefaultsGroups(AdwPreferencesPage*);
void AddMemorySaverRow(AdwPreferencesGroup*);
void AddSitePermissionsPage(AdwPreferencesDialog*);
// Preferences › Containers (#634, #635, ContainerPreferences.cpp).
void AddContainersPage(AdwPreferencesDialog*);
void AddSyncPage(AdwPreferencesDialog*);
void AddNetworkPage(AdwPreferencesDialog*);
// Search in Preferences (#727, PreferencesSearch.cpp): the header's button,
// Ctrl+F or typing. After the pages are in.
void AddPreferencesSearch(AdwPreferencesDialog*);
// One of core/SettingsIndex's settings, in view and marked (#740).
void ShowSetting(AdwPreferencesDialog*, const std::string& id);
// Ctrl+F, which is the window's: true when Preferences is open over it and
// took it.
bool SearchInPreferences(GtkWindow*);
// Preferences › General (#721, #722, SearchEngines.cpp): the engine menus and
// "Return goes to an open tab first"; returns the group of the user's own
// engines, for the page.
GtkWidget* AddSearchEngineRows(AdwPreferencesGroup* browsing);
void AddUpdateCheckRow(AdwPreferencesGroup*);
void ShowClearDataDialog(GtkWidget* parent);
// air/OS's vault::RunWhenAllowed (#421): a finger first where fprintd knows
// one ("Touch the fingerprint reader to WHAT."), then done(allowed).
void RunWhenAllowed(GtkWidget* anchor, const std::string& what, std::function<void(bool allowed)> done);

} // namespace summit::gnome
