// Summit for Linux: first-run setup (#647, core/FirstRun.h,
// docs/first-run.md) and the shortcuts' notification (#642). The setup's
// pages are the interfaces' (GNOME: gnome/FirstRun.cpp, KDE:
// kde/FirstRun.cpp); what it decides is here, as air/OS's main.cpp
// FirstRunDone.
#include "Browser.h"
#include "DefaultBrowser.h"
#include "core/Address.h"
#include "core/ContentBlockerService.h"
#include "core/FirstRun.h"
#include "core/OwnConnections.h"

#include <cstring>

namespace summit::desktop {

namespace {
bool sNoFirstRun = false;
}

void TakeFirstRunArgument(int& argc, char** argv)
{
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--no-first-run"))
            sNoFirstRun = true;
        else
            argv[kept++] = argv[i];
    }
    argv[kept] = nullptr;
    argc = kept;
}

bool NoFirstRunRequested()
{
    return sNoFirstRun;
}

std::vector<std::pair<std::string, std::string>> Browser::firstRunEngines() const
{
    std::vector<std::string> ids;
    std::map<std::string, std::string> names;
    for (const auto& engine : summit::SearchEngines())
        if (!engine.id.starts_with("extension:")) {
            ids.push_back(engine.id);
            names[engine.id] = engine.name;
        }
    std::vector<std::pair<std::string, std::string>> engines;
    for (const auto& id : summit::firstrun::EngineOrder(ids))
        engines.emplace_back(id, names[id]);
    return engines;
}

void Browser::finishFirstRun(const summit::firstrun::Choices& chosen, bool recommended, Window* from)
{
    // Use Recommended Settings changes nothing but "done" (and the answer
    // to the connections, which the profile's settings are).
    const auto choices = recommended ? summit::firstrun::Recommended(fProfile) : chosen;
    summit::firstrun::Apply(fProfile, choices);
    summit::SetOwnConnectionChoices(fProfile.services);
    const bool wasHeld = std::exchange(fFirstRunPending, false);
    summit::HoldOwnConnections(false);
    fProfile.ApplySearchSettings();
    applySettings();
    saveProfile();
    if (wasHeld) {
        // What waited for the setup starts now (those still allowed).
        summit::ContentBlockerService::Shared().UpdateNow();
        if (fSafeBrowsing)
            fSafeBrowsing->updateNow();
        if (fProtections)
            fProtections->ownConnectionsReleased();
        if (fUpdateSource)
            g_source_remove(fUpdateSource);
        scheduleUpdateCheck(true);
        videoCodecs().start();
    }
    if (recommended)
        return;
    if (choices.makeDefaultBrowser) {
        const auto error = MakeDefaultBrowser();
        if (!error.empty() && from && from->delegate())
            from->delegate()->notice("Summit could not become the default browser: " + error);
    }
    for (const auto& manager : summit::firstrun::PasswordManagers())
        if (manager.id == choices.passwords && from)
            openTab(*from, std::string(manager.storeURL), true);
}

void Browser::shortcutsChanged()
{
    for (const auto& window : fWindows)
        if (window->delegate())
            window->delegate()->shortcutsChanged();
    // Keys a command of Summit has now are no extension's, and the other way round.
    fExtensions->refreshCommands();
}

} // namespace summit::desktop
