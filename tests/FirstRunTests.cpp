// First-run setup (#647): recommended settings change nothing, choices land
// in the profile, own connections are held until it completes, and when it
// is skipped.
#include "core/FirstRun.h"
#include "core/OwnConnections.h"
#include "core/Profile.h"
#include "TestPosix.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

nlohmann::json Saved(const Profile& profile, const std::filesystem::path& path)
{
    std::string error;
    Expect(profile.Save(path, error, 1000, false), "save: " + error);
    nlohmann::json j;
    std::ifstream(path) >> j;
    return j;
}
}

int main()
{
    const auto dir = std::filesystem::temp_directory_path() / ("summit-first-run-" + std::to_string(getpid()));
    std::filesystem::create_directories(dir);
    const auto path = dir / "profile.json";

    // A new profile has not done it; a profile saved before #647 has.
    Profile fresh;
    Expect(!fresh.setupDone, "new profile: setup to do");
    {
        auto j = Saved(fresh, path);
        Expect(j.contains("setupDone") && j["setupDone"] == false, "saved as not done");
        j.erase("setupDone");
        std::ofstream(path) << j.dump();
        std::string error;
        Expect(Profile::Load(path, error).setupDone, "older profile: done");
    }

    // Linux's offer to install OpenH264: on until Don't Show Again.
    {
        Profile profile;
        Expect(!profile.h264NoticeOff && Saved(profile, path)["h264NoticeOff"] == false, "OpenH264 offered");
        profile.h264NoticeOff = true;
        Saved(profile, path);
        std::string error;
        Expect(Profile::Load(path, error).h264NoticeOff, "OpenH264 not offered again");
        // Help on videos without a codec: on until switched off.
        Expect(profile.videoHelp && Profile::Load(path, error).videoHelp, "help on videos");
        profile.videoHelp = false;
        Expect(Saved(profile, path)["videoHelp"] == false && !Profile::Load(path, error).videoHelp, "no help on videos");
    }

    // Use Recommended Settings: only setupDone changes.
    {
        Profile profile;
        const auto before = Saved(profile, path);
        Expect(firstrun::Apply(profile, firstrun::Recommended(profile)), "recommended marks done");
        Expect(profile.setupDone, "done");
        auto after = Saved(profile, path);
        Expect(after["setupDone"] == true, "saved done");
        after["setupDone"] = false;
        Expect(after == before, "recommended changes nothing else: " + nlohmann::json::diff(before, after).dump());
        Expect(!firstrun::Apply(profile, firstrun::Recommended(profile)), "applying again changes nothing");
    }

    // Customize: every choice lands in the profile.
    {
        Profile profile;
        auto choices = firstrun::Recommended(profile);
        choices.ownConnections = true;
        choices.ownConnectionsOff = {"updates", "feeds", "sync", "nonsense"};
        choices.searchEngine = "bing";
        choices.contentBlocking = "aggressive";
        choices.fingerprintingProtection = false;
        choices.passwords = "1password";
        Expect(firstrun::Apply(profile, choices), "customized applied");
        Expect(profile.services.off == std::set<std::string>({"updates", "feeds"}), "connections off (switchable, known ones)");
        Expect(profile.searchEngine == "bing", "search engine");
        Expect(profile.contentBlocking == "aggressive", "blocker level");
        Expect(!profile.fingerprintingProtection, "fingerprinting");
        Expect(!profile.savePasswords, "a password manager: Summit does not save them");
        Expect(profile.services.acceptedSchema == kOwnConnectionsSchema, "every connection answered");
        std::string error;
        Saved(profile, path);
        const auto loaded = Profile::Load(path, error);
        Expect(loaded.setupDone && loaded.searchEngine == "bing" && loaded.contentBlocking == "aggressive"
            && loaded.services.off.contains("updates") && !loaded.savePasswords, "kept after a restart");
        choices.ownConnections = false;
        choices.contentBlocking = "bogus";
        firstrun::Apply(profile, choices);
        Expect(!profile.services.enabled, "master switch off");
        Expect(profile.contentBlocking == "aggressive", "unknown level ignored");
    }

    // Held until the setup completes, for switchable connections only.
    SetOwnConnectionChoices(OwnConnectionChoices{});
    Expect(OwnConnectionAllowed("updates"), "allowed before");
    HoldOwnConnections(true);
    for (const auto& connection : kOwnConnections)
        if (connection.switchable) Expect(!OwnConnectionAllowed(connection.id), std::string("held: ") + connection.id);
    Expect(OwnConnectionAllowed("sync"), "user-set-up connections are not held");
    Expect(OwnConnectionOffText("filter-lists").find("first-run setup") != std::string::npos, "says why");
    HoldOwnConnections(false);
    Expect(OwnConnectionAllowed("updates") && OwnConnectionAllowed("filter-lists"), "allowed after");

    // When it is skipped.
    Profile profile;
    Expect(firstrun::SkipReason(profile, {}).empty(), "shown for a new profile");
    Expect(firstrun::SkipReason(profile, {.noFirstRun = true}) == "--no-first-run", "--no-first-run");
    Expect(firstrun::SkipReason(profile, {.automation = true}) == "automation", "automation");
    Expect(firstrun::SkipReason(profile, {.mcp = true}) == "mcp", "MCP environment");
    profile.mcpEnabled = true;
    Expect(firstrun::SkipReason(profile, {}) == "mcp", "MCP test profile");
    profile.mcpEnabled = false;
    profile.setupDone = true;
    Expect(firstrun::SkipReason(profile, {}) == "done", "done");

    // The search engines: no-history first, with blurbs.
    const auto order = firstrun::EngineOrder({"google", "bing", "duckduckgo"});
    Expect(order.size() == 3 && order[0] == "duckduckgo" && order[1] == "google", "engine order");
    for (const auto& id : order) Expect(!firstrun::EngineBlurb(id).empty(), "blurb for " + id);
    Expect(firstrun::Levels().size() == 3 && firstrun::Levels()[0].id == "standard", "levels");
    Expect(firstrun::PasswordManagers().size() == 2, "password managers");

    std::filesystem::remove_all(dir);
    if (failures) {
        std::cerr << failures << " failures\n";
        return 1;
    }
    std::cout << "first run: all passed\n";
    return 0;
}
