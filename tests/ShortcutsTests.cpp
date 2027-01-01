// Preferences › Shortcuts (#642): keys, conflicts, protected keys, policies,
// "press again" and what a profile keeps.
#include "core/Profile.h"
#include "core/Shortcuts.h"
#include "core/Wording.h"
#include "TestPosix.h"
#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>

using namespace summit;
namespace sc = summit::shortcuts;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

void Equal(const std::string& actual, const std::string& expected, const std::string& what)
{
    Expect(actual == expected, what + ": \"" + actual + "\", expected \"" + expected + "\"");
}
}

int main()
{
    // Parsing and the one spelling.
    Equal(sc::Normalize("Mod+L"), "Mod+L", "plain");
    Equal(sc::Normalize("mod+shift+l"), "Mod+Shift+L", "case");
    Equal(sc::Normalize("Mod+Option+Shift+N"), "Mod+Shift+Option+N", "order");
    Equal(sc::Normalize("Mod+Alt+Control+k"), "Mod+Option+Ctrl+K", "other names");
    Equal(sc::Normalize("Mod++"), "Mod++", "plus key");
    Equal(sc::Normalize("Mod+-"), "Mod+-", "minus key");
    Equal(sc::Normalize("Mod+,"), "Mod+,", "comma key");
    Equal(sc::Normalize("Mod+pageup"), "Mod+PageUp", "named key");
    Equal(sc::Normalize("Shift+L"), "", "Mod is required");
    Equal(sc::Normalize("Mod+Hyper+L"), "", "unknown modifier");
    Equal(sc::Normalize("Mod+Banana"), "", "unknown key");
    Equal(sc::Normalize(""), "", "empty");

    Profile::ShortcutSettings settings;
    // Defaults come from the registry, and a front end's own.
    Equal(sc::ShortcutFor(settings, "new-tab"), "Mod+T", "New Tab default");
    Equal(sc::ShortcutFor(settings, "focus-address"), "Mod+L", "Focus Address default");
    Equal(sc::ShortcutFor(settings, "duplicate-tab"), "", "no default");
    Equal(sc::CommandWith(settings, "Mod+L"), "focus-address", "who has Mod+L");
    Expect(sc::IsEditable("new-tab") && !sc::IsEditable("settings:privacy") && !sc::IsEditable("setting:pop-ups-tabs") && !sc::IsEditable("nope"), "editable");
    Expect(sc::Editable().size() > 30, "editable list");

    // Rebinding New Tab to a free key.
    auto result = sc::Assign(settings, "new-tab", "Mod+Shift+K");
    Expect(result.ok && result.takenFrom.empty(), "assign a free key");
    Equal(sc::ShortcutFor(settings, "new-tab"), "Mod+Shift+K", "New Tab rebound");
    Expect(sc::Customized(settings, "new-tab"), "customized");
    Equal(sc::CommandWith(settings, "Mod+T"), "", "Mod+T is free now");

    // A conflict takes the keys from the other command.
    Equal(sc::ConflictText(settings, "new-tab", "Mod+L"), "Saving removes it from " + PlatformCase("Focus Address") + ".", "conflict text");
    Equal(sc::ConflictText(settings, "new-tab", "Mod+Shift+K"), "", "own keys are no conflict");
    result = sc::Assign(settings, "new-tab", "Mod+L");
    Expect(result.ok, "assign taken keys");
    Equal(result.takenFrom, "focus-address", "taken from");
    Equal(sc::ShortcutFor(settings, "focus-address"), "", "Focus Address lost its keys");
    Equal(sc::ShortcutFor(settings, "new-tab"), "Mod+L", "New Tab has Mod+L");

    // Protected keys are refused.
    for (const char* kept : { "Mod+C", "Mod+X", "Mod+V", "Mod+Q", "Mod+A", "Mod+Z", "Mod+3", "Mod+Tab" }) {
        result = sc::Assign(settings, "focus-address", kept);
        Expect(!result.ok && !result.error.empty(), std::string("protected ") + kept);
    }
    Equal(std::string(sc::Protected("mod+c")), "Copy", "Copy protected");
    Equal(std::string(sc::Protected("Mod+Shift+C")), "", "Mod+Shift+C is not");
    Expect(!sc::Assign(settings, "focus-address", "Shift+Q").ok, "invalid keys refused");
    Expect(!sc::Assign(settings, "settings:privacy", "Mod+K").ok, "sections have no keys");

    // Clearing, resetting one (its keys come back, taken from the other).
    Expect(sc::Assign(settings, "reload", "").ok, "clear");
    Equal(sc::ShortcutFor(settings, "reload"), "", "cleared");
    sc::Reset(settings, "focus-address");
    Equal(sc::ShortcutFor(settings, "focus-address"), "Mod+L", "reset brings Mod+L back");
    Equal(sc::ShortcutFor(settings, "new-tab"), "", "New Tab lost Mod+L");
    // Back to its default: nothing kept for it.
    Expect(sc::Assign(settings, "new-tab", "Mod+T").ok && !sc::Customized(settings, "new-tab"), "default not stored");

    // Policies: Zen's defaults as far as Summit had them.
    Expect(sc::PolicyFor(settings, "new-tab") == sc::Policy::Browser, "New Tab is Summit's");
    Expect(sc::PolicyFor(settings, "find") == sc::Policy::Page, "Find is the page's");
    Expect(sc::PolicyFor(settings, "focus-address") == sc::Policy::Ask, "Focus Address asks");
    sc::SetPolicy(settings, "focus-address", sc::Policy::Browser);
    Expect(sc::PolicyFor(settings, "focus-address") == sc::Policy::Browser, "policy set");
    sc::SetPolicy(settings, "focus-address", sc::Policy::Ask);
    Expect(!settings.policies.contains("focus-address"), "default policy not stored");

    // A front end's own default.
    sc::SetFrontEndDefaults({ { "copy-address", "Mod+Option+C" } });
    Equal(sc::ShortcutFor(settings, "copy-address"), "Mod+Option+C", "front-end default");
    sc::SetFrontEndDefaults({});

    // Keys that the front end's system uses: refused, but a choice from
    // before stays, and so does a choice that a new default would take.
    {
        Profile::ShortcutSettings chosen;
        chosen.keys = { { "reload", "Mod+Option+S" }, { "find", "Mod+Ctrl+S" } };
        sc::SetFrontEndDefaults({ { "compact-mode", "Mod+Ctrl+S" } });
        sc::SetFrontEndKept({ { "Mod+Option+S", "the screen reader" } });
        Equal(sc::KeptFor("mod+option+s"), "the screen reader", "kept by the front end's system");
        Equal(sc::KeptFor("Mod+C"), "Copy", "and what always is");
        const auto refused = sc::Assign(chosen, "new-tab", "Mod+Option+S");
        Expect(!refused.ok && refused.error == "These keys are kept for the screen reader.", "refused with the reason");
        sc::Sanitize(chosen);
        Equal(sc::ShortcutFor(chosen, "reload"), sc::Normalize("Mod+Option+S"), "chosen before: stays");
        Equal(sc::ShortcutFor(chosen, "find"), sc::Normalize("Mod+Ctrl+S"), "the new default does not take it");
        Equal(sc::ShortcutFor(chosen, "compact-mode"), "", "and has no keys then");
        sc::Reset(chosen, "find");
        Equal(sc::ShortcutFor(chosen, "compact-mode"), sc::Normalize("Mod+Ctrl+S"), "free again: the default's");
        sc::SetFrontEndDefaults({});
        sc::SetFrontEndKept({});
    }

    sc::ResetAll(settings);
    Expect(settings.keys.empty() && settings.policies.empty(), "reset all");

    // Press again: the same keys within 3 s run Summit's command, once.
    sc::PressAgain again;
    Equal(again.Take("Mod+L", 0), "", "nothing armed");
    again.PageUsed("focus-address", "Mod+L", 1000);
    Equal(again.Take("Mod+K", 1500), "", "other keys");
    Equal(again.Take("Mod+L", 3900), "focus-address", "second press within 3 s");
    Equal(again.Take("Mod+L", 4000), "", "used up");
    again.PageUsed("focus-address", "Mod+L", 1000);
    Equal(again.Take("Mod+L", 4001), "", "too late");
    Equal(sc::PressAgainText("Command+L", "Focus Address"), "Press Command+L again to Focus Address", "notice text");

    // Keys an extension's command cannot have: Summit's, but not the default
    // of a command that only Tor windows have (Bitwarden's Ctrl+Shift+U, #1045).
    {
        Profile::ShortcutSettings chosen;
        Equal(sc::CommandWith(chosen, "Mod+Shift+U"), "new-tor-circuit", "who has Mod+Shift+U");
        Equal(sc::CommandKeptFromExtensions(chosen, "Mod+Shift+U"), "", "free for extensions");
        Equal(sc::CommandKeptFromExtensions(chosen, "Mod+T"), "new-tab", "New Tab's are not");
        Equal(sc::CommandKeptFromExtensions(chosen, ""), "", "no keys");
        Expect(sc::Assign(chosen, "reload", "Mod+Shift+U").ok, "chosen for another command");
        Equal(sc::CommandKeptFromExtensions(chosen, "Mod+Shift+U"), "reload", "then they are Summit's");
        chosen.keys = { { "new-tor-circuit", "Mod+Shift+K" } };
        Equal(sc::CommandKeptFromExtensions(chosen, "Mod+Shift+K"), "new-tor-circuit", "chosen for the Tor command");
        Equal(sc::CommandKeptFromExtensions(chosen, "Mod+Shift+U"), "", "and its default is free");
    }

    // Copy Clean Link's keys changed (#1045): the old ones are free for a
    // password manager, and what a person chose for it stays.
    {
        Profile::ShortcutSettings chosen;
        Equal(sc::ShortcutFor(chosen, "copy-clean-link"), "Mod+Shift+Option+L", "Copy Clean Link default");
        Equal(sc::CommandWith(chosen, "Mod+Shift+L"), "", "Mod+Shift+L is free");
        for (const char* keys : { "Mod+Shift+K", "Mod+Shift+L", "" }) {
            chosen.keys = { { "copy-clean-link", keys } };
            sc::Sanitize(chosen);
            Equal(sc::ShortcutFor(chosen, "copy-clean-link"), keys, "its chosen keys stay");
        }
        // Windows gives it none: then nobody has the shared default's keys,
        // and they can be chosen, for it or another command.
        chosen.keys.clear();
        sc::SetFrontEndDefaults({ { "copy-clean-link", "" } });
        Equal(sc::ShortcutFor(chosen, "copy-clean-link"), "", "no keys on Windows");
        Equal(sc::CommandWith(chosen, "Mod+Shift+Option+L"), "", "the shared default is not taken there");
        auto given = sc::Assign(chosen, "reload", "Mod+Shift+Option+L");
        Expect(given.ok && given.takenFrom.empty(), "free for another command");
        given = sc::Assign(chosen, "copy-clean-link", "Mod+Shift+Option+L");
        Expect(given.ok && given.takenFrom == "reload", "and for itself");
        sc::Sanitize(chosen);
        Equal(sc::ShortcutFor(chosen, "copy-clean-link"), "Mod+Shift+Option+L", "chosen keys stay on Windows");
        sc::SetFrontEndDefaults({});
    }

    // Keys a person chose win over a default with the same keys, wherever the
    // commands stand in the list (a newer Summit may give the keys to another).
    {
        Profile::ShortcutSettings chosen;
        chosen.keys = { { "vertical-tabs", "Mod+Shift+Option+C" } };
        sc::Sanitize(chosen);
        Equal(sc::ShortcutFor(chosen, "vertical-tabs"), "Mod+Shift+Option+C", "chosen keys stay");
        Equal(sc::ShortcutFor(chosen, "copy-markdown"), "", "the default gives way");
        // Free today; a command that comes later in the list may get them.
        chosen.keys = { { "preferences", "Mod+Option+PageDown" } };
        sc::Sanitize(chosen);
        Equal(sc::ShortcutFor(chosen, "preferences"), "Mod+Option+PageDown", "Preferences keeps its chosen keys");
        // Two commands whose keys were swapped keep them.
        chosen.keys = { { "new-tab", "Mod+L" }, { "focus-address", "Mod+T" } };
        const auto swapped = chosen;
        sc::Sanitize(chosen);
        Expect(chosen == swapped, "swapped keys stay");
        // Two chosen ones with the same keys: the first keeps them.
        chosen.keys = { { "new-tab", "Mod+Shift+K" }, { "focus-address", "Mod+Shift+K" } };
        sc::Sanitize(chosen);
        Equal(sc::ShortcutFor(chosen, "new-tab"), "Mod+Shift+K", "the first of two chosen ones");
        Equal(sc::ShortcutFor(chosen, "focus-address"), "", "the second of two chosen ones");
    }

    // The profile keeps them, and drops what makes no sense.
    const auto dir = std::filesystem::temp_directory_path() / ("summit-shortcuts-" + std::to_string(getpid()));
    std::filesystem::create_directories(dir);
    const auto path = dir / "profile.json";
    {
        Profile profile;
        sc::Assign(profile.shortcuts, "new-tab", "Mod+Shift+K");
        sc::Assign(profile.shortcuts, "focus-address", "Mod+K");
        sc::SetPolicy(profile.shortcuts, "copy-address", sc::Policy::Page);
        std::string error;
        Expect(profile.Save(path, error), "save: " + error);
    }
    {
        std::string error;
        const Profile loaded = Profile::Load(path, error);
        Equal(sc::ShortcutFor(loaded.shortcuts, "new-tab"), "Mod+Shift+K", "kept keys");
        Equal(sc::ShortcutFor(loaded.shortcuts, "focus-address"), "Mod+K", "kept keys 2");
        Expect(sc::PolicyFor(loaded.shortcuts, "copy-address") == sc::Policy::Page, "kept policy");
    }
    {
        // The saved profile with hand-made shortcuts.
        nlohmann::json j;
        std::ifstream(path) >> j;
        j["shortcuts"] = nlohmann::json::parse(R"({"keys":{"new-tab":"Mod+C","bogus":"Mod+K","reload":"nonsense",)"
                                               R"("find":"Mod+L"},"policies":{"find":"sometimes","reload":"browser"}})");
        std::ofstream(path) << j.dump();
    }
    {
        std::string error;
        const Profile loaded = Profile::Load(path, error);
        Equal(error, "", "hand-edited profile loads");
        Equal(sc::ShortcutFor(loaded.shortcuts, "new-tab"), "Mod+T", "protected keys dropped");
        Expect(!loaded.shortcuts.keys.contains("bogus") && !loaded.shortcuts.keys.contains("reload"), "unknown and invalid dropped");
        Expect(!loaded.shortcuts.policies.contains("find") && sc::PolicyFor(loaded.shortcuts, "reload") == sc::Policy::Browser,
            "policies");
        // Find took Mod+L: Find comes first in the registry? Either way one command has it.
        int holders = 0;
        for (const auto* command : sc::Editable()) holders += sc::ShortcutFor(loaded.shortcuts, command->id) == "Mod+L";
        Expect(holders == 1, "one command has Mod+L");
    }
    {
        // Keys given to a command before a newer Summit had them as a default.
        Profile::ShortcutSettings before;
        before.keys = { { "preferences", "Mod+Option+PageDown" } };
        sc::Sanitize(before);
        Equal(sc::ShortcutFor(before, "preferences"), "Mod+Option+PageDown", "the user's keys stay");
        Equal(sc::ShortcutFor(before, "next-space"), "", "the new default gives way");
        Equal(sc::ShortcutFor(before, "previous-space"), "Mod+Option+PageUp", "the other default is there");
    }
    {
        // Arc's keys (#1373).
        Profile::ShortcutSettings mine;
        sc::Assign(mine, "find", "Mod+D");
        const auto before = mine;
        const auto plan = sc::PlanArcPreset(mine, [](std::string_view id) { return id != "capture-area"; });
        Expect(mine == before, "a plan changes nothing");
        const auto change = [&](std::string_view id) {
            for (const auto& each : plan.changes) if (each.id == id) return each.from + " > " + each.to;
            return std::string();
        };
        Equal(change("pin-tab"), " > Mod+D", "a new one");
        Equal(change("find"), "Mod+D > Mod+F", "the person's own choice is listed");
        Equal(change("save-page"), "Mod+S > Mod+Shift+S", "moved");
        Equal(change("save-pdf"), "Mod+Shift+S > ", "one that loses its keys");
        Equal(change("bookmark"), "", "had none before");
        Equal(change("new-tab") + change("capture-area"), "", "the same, and what isn't here");
        for (const auto& each : plan.changes) Equal(sc::ShortcutFor(plan.settings, each.id), each.to, "as listed: " + each.id);
        for (const auto* command : sc::Editable())
            if (change(command->id).empty()) Equal(sc::ShortcutFor(plan.settings, command->id), sc::ShortcutFor(before, command->id), "not listed, not changed: " + std::string(command->id));
#if defined(__HAIKU__)
        // Control is not the command key there, so none of these can be given.
        Expect(plan.left.size() == 12 && plan.left[0].id == "split-view" && plan.left[11].id == "space-9", "those with Control are left");
        for (const auto& each : plan.left) Equal(each.why, "Summit’s shortcuts need the Command key.", "and say why: " + each.id);
#else
        Expect(plan.left.size() == 9 && plan.left[0].id == "space-1" && plan.left[0].why == "These keys are kept for Switching Tabs.", "kept keys are named");
#endif
        auto clean = plan.settings;
        sc::Sanitize(clean);
        Expect(clean == plan.settings && sc::PlanArcPreset(clean, {}).changes.size() == 1, "survives a load; only the one that was left out is new");
        sc::ResetAll(clean);
        Expect(clean == Profile::ShortcutSettings(), "Reset All goes back");
        sc::SetFrontEndKept({ { "Mod+Option+Up", "the system" } });
        const auto kept = sc::PlanArcPreset({}, {});
        Expect(std::any_of(kept.left.begin(), kept.left.end(), [](const auto& each) { return each.id == "previous-tab"; }), "the front end's own");
        sc::SetFrontEndKept({});
    }
    std::filesystem::remove_all(dir);

    if (failures) {
        std::cerr << failures << " failures\n";
        return 1;
    }
    std::cout << "shortcuts: all passed\n";
    return 0;
}
