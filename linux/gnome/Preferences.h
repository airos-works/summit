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
// Preferences › Developer: extension developer mode (#443).
void AddDeveloperPreferences(AdwPreferencesPage*);
// Preferences › Browsing › Web Apps: the installed apps, each removable (#75).
void AddWebAppsGroup(AdwPreferencesPage*);
// Preferences › General › Profiles: open or delete one (#157).
void AddProfilesGroup(AdwPreferencesPage*);
// Preferences › Browsing › Translation: the language pages go to, and
// whether they are offered (#334).
void AddTranslationGroup(AdwPreferencesPage*);
// Since Last Visit (docs/since-last-visit.md).
void AddSinceLastVisitGroup(AdwPreferencesPage*);
void AddWatchedPagesGroup(AdwPreferencesPage*);
// Preferences › Browsing › Energy (#626, #640): Energy Saver's mode, unloading
// unused tabs, sites kept awake and busy-tab warnings.
void AddEnergyGroup(AdwPreferencesPage*);
// Preferences › Passwords and AutoFill: the saved accounts, Import, Export,
// Check Passwords (#487, as air/OS's).
void AddPasswordsGroup(AdwPreferencesPage*);
// Preferences › Passwords and AutoFill: addresses and form history (#149).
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
void AddLookRows(AdwPreferencesGroup*);
// Which dictionary "Check spelling while typing" uses (#952); the row works while its switch is on.
void AddSpellingLanguageRow(AdwPreferencesGroup*, GtkWidget* spelling);
void AddSiteDefaultsGroups(AdwPreferencesPage*);
void AddMemorySaverRow(AdwPreferencesGroup*);
void AddSitePermissionsPage(AdwDialog*);
// Preferences › Containers (#634, #635, ContainerPreferences.cpp).
void AddContainersPage(AdwDialog*);
void AddSyncPage(AdwDialog*);
void AddNetworkPage(AdwDialog*);
// The dialog (PreferencesDialog.cpp): pages in a sidebar. A page's title, name
// and icon are its row there; ShowPreferencesPage takes the name.
AdwDialog* NewPreferencesDialog();
// Closes the one WINDOW shows: asked for again, a new one takes its place.
void ClosePreferencesDialog(GtkWindow* window);
void AddPreferencesPage(AdwDialog*, AdwPreferencesPage*);
bool ShowPreferencesPage(AdwDialog*, const std::string& name);
void ShowPreferencesSidebar(AdwDialog*);
GtkWidget* ShownPreferencesPage(AdwDialog*);
GtkWidget* PreferencesSidebar(AdwDialog*); // an AdwToolbarView
// Opens a page over the one that a row is on.
void PushPreferences(GtkWidget* from, AdwNavigationPage*);
// Search in Preferences (#727, PreferencesSearch.cpp): the field above the
// pages, reached with Ctrl+F or by typing.
void AddPreferencesSearch(AdwDialog*);
// One of core/SettingsIndex's settings, in view and marked (#740).
void ShowSetting(AdwDialog*, const std::string& id);
// Ctrl+F, which is the window's: true when Preferences is open over it and
// took it.
bool SearchInPreferences(GtkWindow*);
// Preferences › Browsing (#721, #722, SearchEngines.cpp): the engine menus and
// "Return goes to an open tab first"; returns the group of the user's own
// engines, for the page.
GtkWidget* AddSearchEngineRows(AdwPreferencesGroup* browsing);
void AddUpdateCheckRow(AdwPreferencesGroup*);
void ShowClearDataDialog(GtkWidget* parent);
// air/OS's vault::RunWhenAllowed (#421): a finger first where fprintd knows
// one ("Touch the fingerprint reader to WHAT."), then done(allowed).
void RunWhenAllowed(GtkWidget* anchor, const std::string& what, std::function<void(bool allowed)> done);

} // namespace summit::gnome
