#include "Scenario.h"
#include "core/BrowserProfiles.h"
#include "core/ContainerRules.h"
#include "core/ProfileLock.h"
#include "core/ProfileWriter.h"
#include <fstream>

namespace {
using namespace summit;
using nlohmann::json;
namespace fs = std::filesystem;

struct Registry : scenario::Folder {
    BrowserProfiles profiles = BrowserProfiles::Load(path);
    std::string error;

    BrowserProfiles Restart()
    {
        REQUIRE(profiles.Save(path, error));
        return BrowserProfiles::Load(path);
    }
};

SCENARIO(profile_duplicate_names)
{
    Registry registry;
    auto& profiles = registry.profiles;
    profiles.Add("Work", "blue");
    profiles.Add("W-ork", "green");
    profiles.Add("Work", "purple");
    const auto copy = registry.Restart();
    REQUIRE(copy.entries == profiles.entries);
    REQUIRE(copy.Find("work2") && copy.Find("work2")->name == "W-ork");
    REQUIRE(copy.Find("work3") && copy.Find("work3")->color == "purple");
}

SCENARIO(profile_reserved_names)
{
    Registry registry;
    auto& profiles = registry.profiles;
    REQUIRE(profiles.Add("Default", "blue").id == "profile");
    REQUIRE(profiles.Add("    ", "blue").name == "Profile");
    REQUIRE(!profiles.BeginDeleting("default") && profiles.deleting.empty());
    REQUIRE(registry.Restart().entries.front().id == "default");
}

SCENARIO(profile_name_unicode_boundary)
{
    const auto prefix = std::string(37, 'a');
    REQUIRE(BrowserProfiles::CleanName(prefix + "€!") == prefix + "€");
    REQUIRE(BrowserProfiles::CleanName(prefix + " €") == prefix);
    REQUIRE(BrowserProfiles::CleanName(" \nMy\tWork\r") == "My Work");
}

SCENARIO(profile_palette_full)
{
    Registry registry;
    auto& profiles = registry.profiles;
    const auto& colors = ProfileColors();
    for (size_t i = 1; i < colors.size(); ++i)
        REQUIRE(profiles.Add("Team", profiles.UnusedColor()).color == colors[i].name);
    REQUIRE(profiles.UnusedColor() == colors.front().name);
    REQUIRE(registry.Restart().entries == profiles.entries);
}

SCENARIO(profile_pending_deletion)
{
    Registry registry;
    registry.profiles.Add("Work", "red");
    REQUIRE(registry.profiles.BeginDeleting("work"));
    auto copy = registry.Restart();
    REQUIRE(copy.deleting == std::vector<std::string>{"work"} && !copy.Find("work"));
    REQUIRE(copy.Add("Work", "red").id == "work2");
    REQUIRE(copy.FinishDeleting("work") && !copy.FinishDeleting("work"));
    REQUIRE(copy.Add("Work", "red").id == "work");
}

SCENARIO(profile_conflicting_deletions)
{
    Registry registry;
    std::ofstream(registry.path / "profiles.json") << R"({
        "profiles":[{"id":"work","name":"Office"},{"id":"work","name":"Other"}],
        "deleting":["work","default","old","old",7]})";
    auto copy = BrowserProfiles::Load(registry.path);
    REQUIRE(copy.entries.size() == 2 && copy.entries[1].name == "Office");
    REQUIRE(copy.deleting == std::vector<std::string>{"old"});
}

SCENARIO(profile_reopen_order)
{
    Registry registry;
    registry.profiles.Add("Tablet", "yellow");
    auto& entries = registry.profiles.entries;
    for (auto& entry : entries) entry.reopen = true;
    std::swap(entries[0], entries[1]);
    const auto copy = registry.Restart();
    REQUIRE(copy.entries.size() == 2 && copy.entries[0].id == "default");
    REQUIRE(!copy.entries[0].reopen && copy.entries[1].reopen);
}

SCENARIO(profile_directory_mapping)
{
    Registry registry;
    const auto work = BrowserProfiles::Directory(registry.path, "work");
    const auto [base, id] = BrowserProfiles::Locate(work / "");
    REQUIRE(base == registry.path && id == "work");
    REQUIRE(BrowserProfiles::Directory(base, "default") == base);
    REQUIRE(BrowserProfiles::Locate(base / "Profiles" / "Work Folder").second == "default");
}

SCENARIO(profile_registry_rename_failure)
{
    Registry registry;
    fs::create_directory(registry.path / "profiles.json");
    REQUIRE(!registry.profiles.Save(registry.path, registry.error));
    REQUIRE(!registry.error.empty() && !fs::exists(registry.path / "profiles.json.new"));
    REQUIRE(fs::is_directory(registry.path / "profiles.json"));
}

SCENARIO(profile_registry_no_change)
{
    Registry registry;
    REQUIRE(BrowserProfiles::Update(registry.path, [](auto& profiles) {
        profiles.Add("Discard", "red");
        return false;
    }, registry.error));
    REQUIRE(!fs::exists(registry.path / "profiles.json"));
}

SCENARIO(profile_registry_sequential_editors)
{
    Registry registry;
    auto edit = [&](const std::string& name) {
        REQUIRE(BrowserProfiles::Update(registry.path, [&](auto& profiles) {
            profiles.Add(name, profiles.UnusedColor());
            return true;
        }, registry.error));
    };
    edit("Work");
    edit("Home");
    auto latest = BrowserProfiles::Load(registry.path);
    REQUIRE(latest.Find("work") && latest.Find("home"));
    REQUIRE(latest.Find("work")->color != latest.Find("home")->color);
}

SCENARIO(profile_lock_reassignment)
{
    scenario::Folder dir;
    fs::create_directory(dir.path / "work");
    ProfileLock lock;
    int64_t holder = 0;
    std::string error;
    REQUIRE(lock.Take(dir.path, 123, holder, error) == ProfileLock::Result::Taken);
    REQUIRE(lock.Take(dir.path / "work", 456, holder, error) == ProfileLock::Result::Taken);
    REQUIRE(fs::file_size(dir.path / "lock") == 0 && lock.Holds());
    lock.Release();
    REQUIRE(!lock.Holds() && fs::file_size(dir.path / "work" / "lock") == 0);
}

SCENARIO(profile_lock_unavailable)
{
    scenario::Folder dir;
    ProfileLock lock;
    int64_t holder = 543;
    std::string error;
    REQUIRE(lock.Take(dir.path / "missing", 99, holder, error) == ProfileLock::Result::Unsupported);
    REQUIRE(!error.empty() && holder == 0 && !lock.Holds());
}

struct Disk : scenario::Folder {
    fs::path file = path / "profile.json";
    Profile profile;
    std::string error;
    Profile Read(const fs::path& name)
    {
        auto copy = Profile::Load(name, error);
        REQUIRE(error.empty());
        return copy;
    }
};

SCENARIO(profile_shutdown_flushes_pending)
{
    Disk disk;
    disk.profile.homeURL = "https://home.example.org/";
    {
        ProfileWriter writer;
        writer.Schedule(disk.profile, disk.file);
        disk.profile.homeURL = "https://later.example.org/";
    }
    REQUIRE(disk.Read(disk.file).homeURL == "https://home.example.org/");
}

SCENARIO(profile_revision_acknowledgement)
{
    Disk disk;
    ProfileWriter writer;
    bool success = false;
    REQUIRE(!writer.Completed(1, success));
    const auto earlier = writer.Schedule(disk.profile, disk.file);
    disk.profile.Visit({"https://news.example.org/", "Today"}, 100);
    const auto latest = writer.Schedule(disk.profile, disk.file);
    REQUIRE(latest > earlier && writer.Flush().empty());
    REQUIRE(writer.Completed(earlier, success) && success);
    REQUIRE(writer.Completed(latest, success) && success && !writer.Completed(latest + 1, success));
    REQUIRE(disk.Read(disk.file).history.size() == 1);
}

SCENARIO(profile_write_failure_recovery)
{
    Disk disk;
    std::vector<bool> reported;
    {
        ProfileWriter writer;
        writer.OnTrouble([&](const std::string& error) { reported.push_back(!error.empty()); });
        std::ofstream(disk.path / "blocked") << "file";
        const auto revision = writer.Schedule(disk.profile, disk.path / "blocked" / "profile.json");
        bool ok = true;
        REQUIRE(!writer.Flush().empty() && writer.Completed(revision, ok) && !ok);
        REQUIRE(!writer.Flush().empty());
        writer.Schedule(disk.profile, disk.file);
        REQUIRE(writer.Flush().empty());
    }
    REQUIRE(reported == std::vector<bool>{true, false});
}

SCENARIO(profile_newer_preferences_survive)
{
    Disk disk;
    auto document = json::parse(disk.profile.Serialize());
    document["futureSetting"] = {{"nested", {1, 2, 3}}};
    std::ofstream(disk.file) << document;
    auto loaded = disk.Read(disk.file);
    loaded.homeURL = "https://example.org/";
    REQUIRE(loaded.Save(disk.file, disk.error));
    REQUIRE(json::parse(std::ifstream(disk.file)).at("futureSetting") == document.at("futureSetting"));
}

SCENARIO(profile_removal_replaces_previous)
{
    Disk disk;
    disk.profile.Visit({"https://example.org/", "News"}, 100);
    REQUIRE(disk.profile.Save(disk.file, disk.error));
    disk.profile.ClearHistory();
    REQUIRE(disk.profile.SaveRemoval(disk.file, disk.error));
    REQUIRE(disk.Read(disk.file).history.empty());
    REQUIRE(disk.Read(disk.path / "profile.json.1").history.empty());
}

SCENARIO(profile_recovery_keeps_other_domains)
{
    Disk disk;
    disk.profile.Visit({"https://shop.example.org/", "Shop"}, 100);
    disk.profile.Visit({"https://news.example.net/", "News"}, 101);
    REQUIRE(disk.profile.Save(disk.file, disk.error));
    REQUIRE(disk.profile.Save(disk.file, disk.error));
    Profile::ScrubBackups(disk.file, [](Profile& copy) { copy.ForgetSiteHistory("example.org"); });
    for (const auto& backup : Profile::Backups(disk.file)) {
        const auto copy = disk.Read(backup);
        REQUIRE(copy.history.size() == 1 && copy.history.front().url == "https://news.example.net/");
    }
    REQUIRE(!Profile::Backups(disk.file).empty());
}

const std::string shop = "https://shop.example.org/orders";
const std::vector<ContainerRule> rules{{"example.org", 1, "Personal"}, {"shop.example.org", 2, "Work"}};
using Action = ContainerRoute::Action;

SCENARIO(container_specific_rule)
{
    auto local = rules;
    REQUIRE(ContainerForHost(local, "checkout.shop.example.org") == 2);
    REQUIRE(SetContainerRule(local, "shop.example.org", 0));
    REQUIRE(ContainerForHost(local, shop) == 1);
    REQUIRE(!SetContainerRule(local, "shop.example.org", 0));
}

SCENARIO(container_form_submission)
{
    ContainerNavigation navigation{shop};
    navigation.formSubmission = true;
    auto decision = RouteContainerNavigation(rules, navigation);
    REQUIRE(decision.action == Action::NotMoved && decision.container == 2);
    navigation.formSubmission = false;
    REQUIRE(RouteContainerNavigation(rules, navigation).action == Action::Move);
}

SCENARIO(container_redirect_after_move)
{
    ContainerNavigation navigation{shop};
    navigation.tabContainer = 1;
    navigation.redirect = true;
    navigation.routed = true;
    REQUIRE(RouteContainerNavigation(rules, navigation).action == Action::Stay);
    navigation.routed = false;
    navigation.userStarted = true;
    REQUIRE(RouteContainerNavigation(rules, navigation).container == 2);
}

SCENARIO(container_private_tab)
{
    ContainerNavigation navigation{shop};
    navigation.privateTab = true;
    REQUIRE(RouteContainerNavigation(rules, navigation).action == Action::Stay);
    navigation.privateTab = false;
    navigation.tabContainer = 2;
    REQUIRE(RouteContainerNavigation(rules, navigation).action == Action::Stay);
}

SCENARIO(container_sync_resolves_by_name)
{
    auto merged = MergeContainerRules(rules, {{"store.example.net", 81, "Work"}});
    REQUIRE(merged.size() == 1 && merged[0].container == 2);
    REQUIRE(ContainerForHost(merged, "store.example.net") == 2);
    REQUIRE(!ContainerForHost(merged, shop));
}

SCENARIO(container_sync_pending_sites)
{
    auto merged = MergeContainerRules(rules, {{"z.org", 80, "Bank"}, {"a.org", 81, "Bank"}});
    REQUIRE(!ContainerForHost(merged, "z.org"));
    REQUIRE(WaitingContainerRules(merged).at("Bank") == std::vector<std::string>{"a.org", "z.org"});
    REQUIRE(ResolveContainerRules(merged, {{3, "Bank"}}));
    REQUIRE(WaitingContainerRules(merged).empty());
    REQUIRE(ContainerRuleHosts(merged, 3) == std::vector<std::string>{"a.org", "z.org"});
}

SCENARIO(container_prune_keeps_unresolved)
{
    auto local = rules;
    local.push_back({"study.org", 0, "School"});
    REQUIRE(PruneContainerRules(local, {1}) == 1);
    REQUIRE(WaitingContainerRules(local).contains("School"));
    REQUIRE(ContainerForHost(local, shop) == 1);
}

SCENARIO(container_rename_then_reassign)
{
    auto local = rules;
    REQUIRE(ResolveContainerRules(local, {{2, "Office"}}));
    REQUIRE(local[1].name == "Office");
    REQUIRE(SetContainerRule(local, shop, 3));
    REQUIRE(local[1].name.empty());
    REQUIRE(ResolveContainerRules(local, {{3, "Orders"}}) && local[1].name == "Orders");
}

SCENARIO(container_temporary_grace_period)
{
    const std::vector<std::set<uint32_t>> windows{{1, 2}, {3}};
    const auto unused = UnusedTemporaryContainers({1, 2, 3, 4, 5, 6}, windows, {{4, 90}, {5, 91}}, 100, 10);
    REQUIRE(unused == std::vector<uint32_t>{4, 6});
}

SCENARIO(container_deleted_archive_restart)
{
    Disk disk;
    disk.profile.RecordCleanedTabs({{shop, "Order", "work", 2, TabRecord::Allowed},
        {"https://example.net/", "Personal", "home", 1, TabRecord::Allowed}}, 1800000000);
    REQUIRE(disk.profile.Save(disk.file, disk.error));
    auto saved = disk.Read(disk.file);
    REQUIRE(saved.ForgetContainers([](uint32_t id) { return id == 2; }));
    REQUIRE(saved.SaveRemoval(disk.file, disk.error));
    for (const auto& path : {disk.file, disk.path / "profile.json.1"}) {
        const auto restored = disk.Read(path);
        REQUIRE(restored.recentlyCleaned.size() == 1 && restored.recentlyCleaned.front().title == "Personal");
    }
}
}
