// The archive of closed tabs (#1355): kept with the space, in a file that an
// older version opens, cleared with the history also by that version, and the page.
#include "core/Address.h"
#include "core/InternalPages.h"
#include "core/SpaceLock.h"
#include <cstdlib>
#include <iostream>
#include <type_traits>
#include <nlohmann/json.hpp>

using namespace summit;
using Json = nlohmann::json;

static unsigned checks = 0;
static void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

static CleanedTab Tab(const std::string& url, const std::string& space = {}, TabRecord record = TabRecord::Allowed, uint32_t container = 0)
{
    return { url, "Title of " + url, space, container, record };
}

static Profile Read(const Json& file)
{
    std::string error;
    auto profile = Profile::FromJSON(file, error);
    Check(error.empty(), "the file reads");
    return profile;
}

static bool Same(const Profile& a, const Profile& b)
{
    const auto text = [](const Profile& profile) {
        std::string all;
        for (const auto& page : profile.recentlyCleaned) all += page.url + "|" + page.title + "|" + std::to_string(page.visited) + "|" + (page.closedPlace ? page.closedPlace->space : "") + "\n";
        return all;
    };
    return text(a) == text(b);
}

static bool Has(const Profile& profile, const std::string& url)
{
    return std::any_of(profile.recentlyCleaned.begin(), profile.recentlyCleaned.end(), [&](const auto& page) { return page.url == url; });
}

// count tabs, "https://SITE/0" the oldest, a minute apart.
static Profile Filled(size_t count, const std::string& site = "https://a.test/")
{
    Profile profile;
    for (size_t i = 0; i < count; ++i) profile.RecordCleanedTabs({ Tab(site + std::to_string(i), i % 2 ? "work" : "") }, 1000000 + int64_t(i) * 60);
    return profile;
}

static void AddHistory(Profile& profile, const std::string& url, int64_t visited)
{
    PageRecord page { url, "Visited" };
    page.visited = visited;
    profile.history.insert(profile.history.begin(), page);
}

// What an older version does with the file: it reads and writes its list.
static void Close(Json& file, const std::string& url, int64_t when)
{
    auto& list = file["recentlyCleaned"];
    list.push_back({ { "url", url }, { "title", "" }, { "visited", when } });
    while (list.size() > 100) list.erase(list.begin());
}

static void Kept()
{
    auto profile = Filled(2100);
    Check(profile.recentlyCleaned.size() == 2000 && profile.recentlyCleaned.front().url == "https://a.test/100", "2000, the latest");
    const auto& page = profile.recentlyCleaned[1];
    Check(page.closedPlace && page.closedPlace->space == "work" && page.closedPlace->pinTitle.empty() && page.sessionState.empty(), "with the space and nothing else");
    auto file = Json::parse(profile.Serialize());
    Check(file["recentlyCleaned"].size() == 100 && file["archivedTabs"].size() == 2000, "two lists");
    for (const auto& [name, value] : file["recentlyCleaned"][0].items()) Check(name == "url" || name == "title" || name == "visited", "the first as before");
    Check(Same(Read(file), profile), "read again");
    // Nothing comes back from a version that did nothing, or only closed tabs.
    Close(file, "https://new.test/1", 2000000);
    Close(file, "https://new.test/2", 2000001);
    auto back = Read(file);
    Check(back.recentlyCleaned.size() == 2000 && back.recentlyCleaned.back().url == "https://new.test/2" && Has(back, "https://a.test/102") && !Has(back, "https://a.test/101"),
        "what an older version closed is added");

    Profile large;
    for (int i = 0; i < 40; ++i) large.RecordCleanedTabs({ Tab("https://a.test/" + std::to_string(i) + std::string(60000, 'x')) }, 1000 + i);
    Check(large.recentlyCleaned.size() == 8 && large.recentlyCleaned.back().visited == 1039, "a MiB");
    large.RecordCleanedTabs({ Tab("about:blank"), Tab("") }, 5000);
    Check(large.recentlyCleaned.size() == 8, "no empty pages");
    // Whether it may be written down has no default.
    static_assert(!std::is_constructible_v<CleanedTab, std::string, std::string, std::string> && !std::is_default_constructible_v<CleanedTab>);
    Profile mixed;
    mixed.RecordCleanedTabs({ Tab("https://a.test/"), Tab("https://hidden.test/", "work", TabRecord::Never), Tab("https://hidden.test/2", "work", TabRecord::Undecided), Tab("https://b.test/", "work") }, 1000);
    Check(mixed.recentlyCleaned.size() == 2 && mixed.Serialize().find("hidden.test") == std::string::npos && RenderArchivePage(SelectArchivePage(mixed), 2000, {}, "token").find("hidden.test") == std::string::npos,
        "private, off the record and undecided ones are dropped");
    Profile secret;
    secret.RecordCleanedTabs({ { "https://me:word@a.test/", "https://me:word@a.test/", "", 0, TabRecord::Allowed } }, 1000);
    Check(secret.Serialize().find("word@") == std::string::npos, "no passwords in the file");
}

static void Cleared()
{
    // An older version cleared everything.
    auto profile = Filled(300);
    auto file = Json::parse(profile.Serialize());
    file["recentlyCleaned"] = Json::array();
    file["history"] = Json::array();
    Check(Read(file).recentlyCleaned.empty(), "cleared there");
    Close(file, "https://new.test/", 2000000);
    Check(Read(file).recentlyCleaned.size() == 1, "and one closed after it");
    // Or cleared, and closed more than its list has room for.
    AddHistory(profile, "https://a.test/5", 999999);
    file = Json::parse(profile.Serialize());
    file["recentlyCleaned"] = Json::array();
    file["history"] = Json::array();
    for (int i = 0; i < 100; ++i) Close(file, "https://new.test/" + std::to_string(i), 2000000 + i);
    Check(Read(file).recentlyCleaned.size() == 100, "cleared, then a hundred closed");
    // Not cleared, and as many: the history shows it.
    file = Json::parse(profile.Serialize());
    for (int i = 0; i < 100; ++i) Close(file, "https://new.test/" + std::to_string(i), 2000000 + i);
    Check(Read(file).recentlyCleaned.size() == 400, "a hundred closed");

    // The last hours, or one tab opened again or one site forgotten.
    file = Json::parse(profile.Serialize());
    auto& list = file["recentlyCleaned"];
    while (list.size() > 60) list.erase(list.size() - 1);
    auto back = Read(file);
    Check(back.recentlyCleaned.size() == 260 && !Has(back, "https://a.test/260") && Has(back, "https://a.test/259"), "the latest cleared there");
    list.erase(7);
    back = Read(file);
    Check(back.recentlyCleaned.size() == 259 && !Has(back, "https://a.test/207"), "one of the middle");

    // Forgotten there beyond the list it knows: the history shows it.
    profile = Filled(300);
    AddHistory(profile, "https://a.test/3", 1000);
    AddHistory(profile, "https://a.test/4", 2000);
    file = Json::parse(profile.Serialize());
    Check(Read(file).recentlyCleaned.size() == 300, "both are there");
    file["history"].erase(1);
    back = Read(file);
    Check(back.recentlyCleaned.size() == 299 && !Has(back, "https://a.test/3") && Has(back, "https://a.test/4"), "a page gone from the history");
    // But not when a full history pushed it out.
    file["history"] = Json::array();
    for (int i = 0; i < 2000; ++i) file["history"].push_back({ { "url", "https://b.test/" + std::to_string(i) }, { "title", "" }, { "visited", 9000 - i } });
    Check(Read(file).recentlyCleaned.size() == 300, "a page that a full history has no room for");

    // Here.
    profile = Filled(300);
    profile.RecordCleanedTabs({ Tab("https://b.test/") }, 3000000);
    profile.ForgetClosedPages([](const PageRecord& page, int64_t) { return page.url.starts_with("https://a.test/"); });
    Check(profile.recentlyCleaned.size() == 1, "a site forgotten");
    profile.RecordCleanedTabs({ Tab("https://c.test/") }, 4000000);
    profile.ForgetVisitsSince(3500000);
    Check(profile.recentlyCleaned.size() == 1 && Has(profile, "https://b.test/"), "a time cleared");
    profile.ClearHistory();
    const auto saved = profile.Serialize();
    Check(profile.recentlyCleaned.empty() && saved.find("a.test") == std::string::npos && saved.find("b.test") == std::string::npos, "nothing left in the file");

    // What is odd in the file is left out.
    file = { { "version", 1 }, { "windows", Json::array() }, { "bookmarks", Json::array() }, { "history", Json::array() },
        { "archivedTabs", { 5, { { "url", 7 } }, { { "url", "https://a.test/" }, { "title", "A" }, { "visited", 5 }, { "space", 9 }, { "seen", "x" } } } },
        { "recentlyCleaned", { { { "url", "https://a.test/" }, { "title", "A" }, { "visited", 5 } } } } };
    Check(Read(file).recentlyCleaned.size() == 1, "an odd file");
}

static void Page()
{
    Profile profile;
    std::string home;
    const auto work = AddSpace(profile.spaces, "Work & <b>", "blue", "", &home);
    profile.RecordCleanedTabs({ Tab("https://home.test/\"><script>", home), Tab("https://work.test/", work), Tab("https://old.test/") }, 1700000000);
    profile.recentlyCleaned[0].title = "<img src=x>";
    const auto render = [&] { return RenderArchivePage(SelectArchivePage(profile), 1700003600, {}, "ab12"); };
    auto page = render();
    Check(page.find("work.test") != page.npos && page.find("home.test") != page.npos && page.find("old.test") != page.npos && page.find(">Today<") != page.npos, "the tabs by day");
    Check(page.find("Work &amp; &lt;b&gt;") != page.npos && page.find("<b>") == page.npos && page.find("<img") == page.npos && page.find("\"><script>\"") == page.npos, "escaped");
    Check(page.find("id=\"filter\"") != page.npos && page.find("Content-Security-Policy") != page.npos, "with a search field");
    const auto id = ArchiveID(profile.recentlyCleaned[1]);
    Check(page.find("summit-archive:open?token=ab12&amp;id=" + id) != page.npos && page.find("summit-archive:clear?token=ab12\"") != page.npos, "links");

    const auto link = ParseArchivePageLink("summit-archive:open?token=ab12&id=" + id);
    Check(link && link->action == "open" && link->token == "ab12" && link->id == id && ParseArchivePageLink("summit-archive:clear?token=ab12"), "read");
    for (const auto* bad : { "summit-archive:open?token=ab12", "summit-archive:clear?token=ab12&id=0123456789abcdef", "summit-archive:open?id=0123456789abcdef",
             "summit-archive:open?token=ab12&id=0123456789abcdeg", "summit-archive:read?token=ab12&id=0123456789abcdef", "summit-reading-list:open?token=ab12&id=0123456789abcdef", "" })
        Check(!ParseArchivePageLink(bad), "not read");

    // Locked: the space's tabs, and those of an unknown space.
    Check(spacelock::AddLock(profile, work), "locked");
    page = render();
    Check(page.find("work.test") == page.npos && page.find("old.test") == page.npos && page.find("home.test") != page.npos && page.find("locked spaces") != page.npos, "left out, and said so");
    Check(!profile.TakeCleanedTab(id) && profile.ClearCleanedTabs() == 1 && profile.recentlyCleaned.size() == 2, "nor opened or cleared");
    page = render();
    Check(page.find("work.test") == page.npos && page.find("locked spaces") != page.npos && page.find("id=\"filter\"") == page.npos, "only locked ones");
    spacelock::Unlock(profile, work, 1);
    Check(render().find("work.test") != std::string::npos, "unlocked");
    const auto taken = profile.TakeCleanedTab(id);
    Check(taken && taken->url == "https://work.test/" && taken->closedPlace->space == work && !profile.TakeCleanedTab(id), "opened in its space, once");
    Check(ResolveAddress("summit:archive").url == "summit:archive", "its address");
    Check(profile.ClearCleanedTabs() == 1 && render().find("not used for a while") != std::string::npos, "empty");
}

static void InContainers()
{
    Profile profile;
    const auto add = [&](const std::string& url, uint32_t container, int64_t now) { profile.RecordCleanedTabs({ Tab(url, "", TabRecord::Allowed, container) }, now); };
    profile.RecordCleanedTabs({ Tab("https://mail.test/", "", TabRecord::Allowed, 2), Tab("https://mail.test/", "", TabRecord::Allowed, 3), Tab("https://mail.test/") }, 1000);
    std::set<std::string> ids;
    for (const auto& page : profile.recentlyCleaned) ids.insert(ArchiveID(page));
    Check(ids.size() == 3, "the same address in several containers");
    add("https://a.test/", 2, 2000);
    const auto containers = [](const Profile& profile) {
        std::string all;
        for (const auto& page : profile.recentlyCleaned) all += std::to_string(ContainerOf(page)) + " ";
        return all;
    };
    auto file = Json::parse(profile.Serialize());
    Check(containers(Read(file)) == "2 3 0 2 ", "kept with their containers");
    // A version that doesn't know them writes archivedTabs without, and adds its own.
    for (auto& entry : file["archivedTabs"]) entry.erase("container");
    file["archivedTabs"].push_back({ { "url", "https://new.test/" }, { "title", "" }, { "visited", 3000 } });
    file["recentlyCleaned"].push_back({ { "url", "https://new.test/" }, { "title", "" }, { "visited", 3000 } });
    Check(containers(Read(file)) == "2 3 0 2 0 ", "and through an older version");
    file["archivedContainers"] = { { "x", 5 }, { ArchiveID(profile.recentlyCleaned[0]), "2" } };
    Check(containers(Read(file)) == "0 0 0 0 0 ", "odd ones left out");

    // Closed tabs and a closed window, one tab of it in the container.
    const auto closed = [](const std::string& url, uint32_t container) {
        PageRecord page { url, "" };
        ClosedPlace place;
        place.container = container;
        page.closedPlace = std::make_shared<const ClosedPlace>(place);
        return page;
    };
    profile.RecordClosedSession({ closed("https://a.test/", 2) }, false, 0);
    profile.RecordClosedSession({ closed("https://b.test/", 3) }, false, 0);
    profile.RecordClosedSession({ closed("https://c.test/", 2), closed("https://d.test/", 3), closed("https://e.test/", 0) }, true, 0);
    profile.RecordClosedSession({ closed("https://f.test/", 2), closed("https://g.test/", 2) }, true, 0);
    profile.containerProxies[2].mode = profile.containerProxies[3].mode = "direct";
    profile.spaceContainers = { { "one", 2 }, { "two", 3 } };
    Check(profile.ForgetContainers([](uint32_t container) { return container == 2; }), "a container gone");
    Check(profile.containerProxies.size() == 1 && profile.containerProxies.contains(3), "its proxy too");
    Check(profile.spaceContainers == SpaceContainers { { "two", 3 } }, "a space opens new tabs in none then");
    Check(containers(profile) == "3 0 ", "its cleaned tabs go, others stay");
    Check(profile.closedSessions.size() == 2 && profile.closedSessions[0].tabs[0].url == "https://b.test/" && profile.closedSessions[1].tabs.size() == 2
        && profile.closedSessions[1].tabs[0].url == "https://d.test/", "its closed tabs too");
    Check(!profile.ForgetContainers([](uint32_t container) { return container == 2 || !container; }), "no more of it, and none is no container");
}

int main()
{
    Kept();
    InContainers();
    Cleared();
    Page();
    std::cout << checks << " archive checks passed\n";
    return 0;
}
