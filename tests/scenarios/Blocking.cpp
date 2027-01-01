#include "Scenario.h"
#include "core/ContentBlockerService.h"
#include "core/PageProtections.h"
#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

namespace {
using namespace summit;
using namespace summit::contentblocker;
using nlohmann::json;

// Each case has its own process and store. Configure the store with the
// worker stopped so changes to it are independent of compilation timing.
struct OfflinePlatform final : ContentBlockerPlatform {
    bool Supported() const override { return true; }
    void Compile(const std::string&, const std::string&, const std::string&, uint64_t request) override
    {
        ContentBlockerService::Shared().EngineAnswered(request, "offline", 0, 0);
    }
    void LookUp(const std::string&, const std::string&, uint64_t request) override
    {
        ContentBlockerService::Shared().EngineAnswered(request, "missing", 0, 0);
    }
    void SetActive(const std::vector<std::string>&) override {}
    void Remove(const std::string&, const std::string&) override {}
    std::string BuiltInText(const std::string&) override { return {}; }
    std::vector<std::string> Languages() override { return {"de-AT", "en-US"}; }
    Download Fetch(const std::string&, const std::string&, const std::string&, bool,
        const std::atomic<bool>&, std::string& error) override
    {
        error = "offline";
        return {};
    }
};

struct Store {
    scenario::Folder dir;
    ContentBlockerService& service = ContentBlockerService::Shared();
    const std::filesystem::path file = dir.path / "source.txt";

    explicit Store(const json& settings = nullptr)
    {
        if (!settings.is_null()) std::ofstream(dir.path / "settings.json") << settings;
        service.SetPlatform(std::make_unique<OfflinePlatform>());
        service.Start(dir.path, Level::Off);
        service.Stop();
        REQUIRE(std::filesystem::is_directory(dir.path / "Lists"));
    }
    json Saved() const { return json::parse(std::ifstream(dir.path / "settings.json")); }
    ContentBlockerService::ListState List(const std::string& name) const
    {
        for (const auto& entry : service.Lists()) if (entry.list.name == name) return entry;
        throw std::runtime_error("Missing list " + name);
    }
    std::string Import()
    {
        std::ofstream(file) << "! Title: Holiday\n! Version: 12\n||ads.example.org^\n";
        std::string error;
        auto name = service.AddListFile(file, error);
        REQUIRE(!name.empty() && error.empty());
        return name;
    }
};

const std::string subscription = "https://filters.example.org/list.txt";

SCENARIO(blocker_subscription_trim)
{
    Store store;
    std::string error;
    auto name = store.service.AddList(" \t" + subscription + "\n", error);
    REQUIRE(name == CustomListName(subscription));
    const auto state = store.List(name);
    REQUIRE(state.enabled && state.source == "none");
    REQUIRE(state.list.title == "filters.example.org" && state.list.urls.front() == subscription);
}

SCENARIO(blocker_duplicate_subscription)
{
    Store store;
    std::string error;
    REQUIRE(!store.service.AddList(subscription, error).empty());
    REQUIRE(store.service.AddList(subscription, error).empty() && !error.empty());
    REQUIRE(store.Saved().at("custom").size() == 1);
}

SCENARIO(blocker_catalogue_subscription)
{
    Store store;
    std::string error;
    const auto* builtin = FindList("easylist");
    REQUIRE(builtin && !builtin->urls.empty());
    REQUIRE(store.service.AddList(builtin->urls.front(), error).empty());
    REQUIRE(error.find(builtin->title) != std::string::npos);
}

SCENARIO(blocker_invalid_subscription)
{
    Store store;
    std::string error;
    const auto count = store.service.Lists().size();
    for (auto address : {"file:///tmp/filter", "https:///empty"}) {
        error.clear();
        REQUIRE(store.service.AddList(address, error).empty() && !error.empty());
    }
    REQUIRE(store.service.Lists().size() == count);
}

SCENARIO(blocker_import_metadata)
{
    Store store;
    const auto name = store.Import();
    const auto state = store.List(name);
    REQUIRE(state.source == "file" && state.list.title == "Holiday" && state.version == "12");
    REQUIRE(state.updated > 0 && state.list.urls.empty());
    REQUIRE(store.service.PageBlockOf(name).title == "Holiday");
}

SCENARIO(blocker_cached_rule_lookup)
{
    Store store;
    const auto name = store.Import();
    std::filesystem::remove(store.file);
    REQUIRE(store.service.RuleFor(name, "https://ads.example.org/page") == "||ads.example.org^");
    REQUIRE(store.service.RuleFor(name, "https://news.example.org/").empty());
}

SCENARIO(blocker_failed_reimport)
{
    Store store;
    const auto name = store.Import();
    std::ofstream(store.file) << "<!doctype html><title>Site unavailable</title>";
    std::string error;
    REQUIRE(store.service.AddListFile(store.file, error).empty() && !error.empty());
    REQUIRE(store.List(name).version == "12");
    REQUIRE(std::filesystem::exists(store.dir.path / "Lists" / (name + ".txt")));
}

SCENARIO(blocker_reimport_enables)
{
    Store store;
    auto name = store.Import();
    store.service.SetListEnabled(name, false);
    REQUIRE(!store.List(name).enabled);
    REQUIRE(store.Import() == name);
    REQUIRE(store.List(name).enabled && store.Saved().at("custom").size() == 1);
}

SCENARIO(blocker_remove_keeps_source)
{
    Store store;
    auto name = store.Import();
    store.service.RemoveList(name);
    REQUIRE(!std::filesystem::exists(store.dir.path / "Lists" / (name + ".txt")));
    REQUIRE(std::filesystem::exists(store.file) && store.Saved().at("custom").empty());
    store.service.RemoveList("easylist");
    REQUIRE(store.List("easylist").list.bundled);
}

SCENARIO(blocker_append_filter)
{
    Store store;
    store.service.SetMyFilters("! Local rules");
    REQUIRE(store.service.AddMyFilter("example.org##.banner"));
    REQUIRE(store.service.MyFilters() == "! Local rules\nexample.org##.banner\n");
    store.service.SetMyFilters("");
    REQUIRE(store.service.MyFilters().empty());
}

SCENARIO(blocker_rule_diagnostics)
{
    auto problems = ContentBlockerService::Problems("! notes\n||ads.example.org^\n\n||site.example.org^$unsupported-option\n");
    REQUIRE(problems.size() == 1 && problems.front().first == 4);
    REQUIRE(!problems.front().second.empty());
}

SCENARIO(blocker_group_switch)
{
    Store store;
    auto& service = store.service;
    service.SetSwitch("notices", true);
    REQUIRE(service.SwitchOn("notices"));
    service.SetListEnabled("easylist-newsletters", false);
    REQUIRE(!service.SwitchOn("notices"));
    service.SetSwitch("notices", false);
    for (const auto* list : ListsForSwitch("notices")) REQUIRE(!store.List(list->name).enabled);
}

SCENARIO(blocker_choice_returns_to_default)
{
    Store store;
    const bool original = store.List("easylist").enabled;
    store.service.SetListEnabled("easylist", !original);
    REQUIRE(store.Saved().at("choices").at("easylist") == !original);
    store.service.SetListEnabled("easylist", original);
    REQUIRE(!store.Saved().at("choices").contains("easylist"));
}

SCENARIO(blocker_accept_language)
{
    Store store;
    const auto offer = store.service.RegionalOffer();
    REQUIRE(offer.size() == 1 && offer.front().name == "easylist-germany");
    store.service.AnswerRegionalOffer(true);
    REQUIRE(store.List("easylist-germany").enabled && store.service.RegionalOffer().empty());
}

SCENARIO(blocker_decline_language)
{
    Store store;
    store.service.AnswerRegionalOffer(false);
    REQUIRE(!store.List("easylist-germany").enabled && store.service.RegionalOffer().empty());
    REQUIRE(store.Saved().at("regionalAnswered") == true);
}

SCENARIO(blocker_restore_settings)
{
    Store store(json{{"version", 2}, {"choices", {{"easylist", false}}}, {"regionalAnswered", true},
                     {"embedSites", {"movies.example.org"}}});
    REQUIRE(!store.List("easylist").enabled && store.service.RegionalOffer().empty());
    REQUIRE(store.service.EmbedsAllowed("movies.example.org"));
}

SCENARIO(blocker_embed_permission)
{
    Store store;
    auto& service = store.service;
    service.SetEmbedsAllowed("watch.example.org", true);
    service.SetEmbedsAllowed("watch.example.org", true);
    service.SetEmbedsAllowed("not a site", true);
    REQUIRE(service.EmbedSites() == std::vector<std::string>{"watch.example.org"});
    service.SetEmbedsAllowed("watch.example.org", false);
    REQUIRE(service.EmbedSites().empty() && store.Saved().at("embedSites").empty());
}

SCENARIO(blocker_one_embed)
{
    Store store;
    auto& service = store.service;
    REQUIRE(service.AllowEmbedFrame("watch.example.org", "https://video.example.net/item?id=23"));
    REQUIRE(!service.EmbedsAllowed("watch.example.org"));
    REQUIRE(!service.AllowEmbedFrame("watch.example.org", "https://video.example.net/item#anchor"));
    service.SetEmbedsAllowed("watch.example.org", false);
    REQUIRE(service.EmbedSites().empty());
}

SCENARIO(blocker_forget_subdomains)
{
    Store store;
    for (auto name : {"a.example.org", "b.example.org", "c.example.net"}) store.service.SetEmbedsAllowed(name, true);
    store.service.ForgetSite("example.org");
    REQUIRE(store.service.EmbedSites() == std::vector<std::string>{"c.example.net"});
    REQUIRE(store.Saved().at("embedSites") == json::array({"c.example.net"}));
}

SCENARIO(blocker_private_exception_lifetime)
{
    Store store;
    auto& service = store.service;
    service.SetPageAllowed("https://shop.example.net/", BrowsingKind::Ordinary);
    service.SetPageAllowed("https://shop.example.org/", BrowsingKind::Private);
    service.SetPageAllowed("https://shop.example.com/", BrowsingKind::Tor);
    service.SetPrivateSessions(false);
    auto saved = store.Saved().at("pagesAllowed");
    REQUIRE(saved.size() == 1 && saved[0].get<std::string>().ends_with("example.net"));
    service.ForgetSite("example.net");
    REQUIRE(store.Saved().at("pagesAllowed").empty());
}

SCENARIO(blocker_status_excludes_disabled)
{
    Store store;
    auto name = store.Import();
    store.service.SetSitesOff({"example.org"});
    store.service.SetListEnabled(name, false);
    const auto status = json::parse(store.service.StatusJSON());
    REQUIRE(status.at("sitesOff") == json::array({"example.org"}));
    REQUIRE(!status.at("lists").empty());
    for (const auto& list : status.at("lists")) REQUIRE(list.at("name") != name);
}

SCENARIO(blocker_explains_source)
{
    Store store;
    const auto mine = store.service.PageBlockOf("my-filters");
    REQUIRE(ContentBlockerService::PageBlockExplanation(mine, "example.org").find("My filters") != std::string::npos);
    const auto ads = store.service.PageBlockOf("easylist");
    REQUIRE(!ads.dangerous && ContentBlockerService::PageBlockExplanation(ads, "example.org").find(ads.title) != std::string::npos);
}

SCENARIO(blocker_dangerous_page)
{
    Store store;
    const auto& lists = Catalogue();
    auto security = std::find_if(lists.begin(), lists.end(), [](const auto& list) { return list.category == Category::Security; });
    REQUIRE(security != lists.end());
    const auto block = store.service.PageBlockOf(security->name);
    REQUIRE(block.dangerous && ContentBlockerService::PageBlockExplanation(block, "example.org").find("dangerous") != std::string::npos);
}

const std::string first = "https://a.example.org/pixel";
const std::string second = "https://b.example.org/read";

SCENARIO(shield_counts_separate_from_badge)
{
    PageProtections page;
    for (auto kind : {"blocked", "redirected", "cloaked", "page", "https", "cookies", "hidden"})
        REQUIRE(page.Add(kind, first, "filters", ""));
    REQUIRE(page.Stopped() == 4 && page.sites.size() == 1 && page.sites[0].count == 6);
    REQUIRE(page.https == 1 && page.cookies == 1 && page.hidden == 1);
}

SCENARIO(shield_group_by_site)
{
    PageProtections page;
    page.Add("blocked", first, "ads", "");
    page.Add("blocked", second, "ads", "");
    REQUIRE(page.sites.size() == 1 && page.sites[0].reasons.size() == 1);
    const auto& reason = page.sites[0].reasons[0];
    REQUIRE(reason.sampleURL == first && reason.count == 2);
}

SCENARIO(shield_rank_updates)
{
    PageProtections page;
    page.Add("https", first, "", "");
    page.Add("cookies", "https://example.net/a", "", "");
    REQUIRE(page.sites.at(0).site == "example.org");
    page.Add("blocked", "https://example.net/b", "ads", "");
    REQUIRE(page.sites.at(0).site == "example.net" && page.sites[0].count == 2);
}

SCENARIO(shield_cloaked_aliases)
{
    PageProtections page;
    page.Add("cloaked", first, "tracking", "one.example.com");
    page.Add("cloaked", first, "tracking", "two.example.com");
    const auto& reasons = page.sites.at(0).reasons;
    REQUIRE(reasons.size() == 2 && reasons[1].cname == "two.example.com");
}

SCENARIO(shield_reason_limit)
{
    PageProtections page;
    for (size_t i = 0; i < PageProtections::kMaxReasons + 2; ++i) page.Add("blocked", first, std::to_string(i), "");
    REQUIRE(page.sites.at(0).reasons.size() == PageProtections::kMaxReasons);
    REQUIRE(page.sites[0].count == PageProtections::kMaxReasons + 2);
}

SCENARIO(shield_surface_transition)
{
    PageProtections page;
    bool newAttempt = false;
    for (auto surface : {"canvas", "webgl", "canvas"}) {
        REQUIRE(page.AddRead(first, surface, &newAttempt));
        REQUIRE(!newAttempt);
    }
    REQUIRE(page.AddRead(second, "voices", &newAttempt) && newAttempt);
    REQUIRE(page.AddRead(second, "hardware", &newAttempt) && !newAttempt);
    REQUIRE(page.Fingerprinters() == 1);
}

SCENARIO(shield_reader_description)
{
    PageProtections page;
    page.AddRead(first, "webgl");
    page.AddRead("https://example.net/", "voices");
    REQUIRE(page.ReadersText() == "example.org — WebGL\nexample.net — speech voices");
    REQUIRE(!page.AddRead(first, "unknown"));
}

SCENARIO(shield_page_reset)
{
    PageProtections page;
    page.Add("hidden", first, "summit-cookies-1", "");
    page.Add("parameters", first, "3", "");
    page.Add("redirect", "example.net", "", "");
    page.AddRead(first, "canvas");
    REQUIRE(page.cookieNoticeHidden && page.hidingLists.empty() && page.parameters == 3);
    page.Clear();
    REQUIRE(page.Empty() && !page.cookieNoticeHidden && page.ReadersText().empty());
}
}
