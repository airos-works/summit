#include "core/FilterListText.h"

#include "TestPosix.h"
#include <iostream>

using namespace summit;
using namespace summit::filterlists;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "FAIL " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

static ListState Made(const char* name, contentblocker::Category category, bool on = true)
{
    ListState state;
    state.list.name = name;
    state.list.category = category;
    state.enabled = on;
    return state;
}

int main()
{
    using contentblocker::Category;
    setenv("TZ", "UTC", 1);
    CHECK(Count(0) == "0" && Count(999) == "999" && Count(1000) == "1,000" && Count(1234567) == "1,234,567");
    CHECK(When(0).empty() && When(-5).empty() && When(1764669840) == "2 Dec 2025, 10:04");

    // Groups in the window's order, the lists of one in the order they had.
    const auto lists = ByGroup({ Made("mine", Category::Custom), Made("b", Category::Regional), Made("hidden", Category::CloakedTrackers),
        Made("a", Category::Regional), Made("easylist", Category::Ads) });
    CHECK(lists.size() == 4 && lists[0].list.name == "easylist" && lists[1].list.name == "b" && lists[2].list.name == "a" && lists[3].list.name == "mine");
    CHECK(GroupTitle(Category::Custom) == std::string("Added by you") && GroupTitle(Category::Ads) == std::string("Ads"));

    CHECK(Summary(lists) == "4 lists on, as built into Summit." && Summary({}) == "0 lists on.");
    auto fresh = lists;
    fresh[0].enabled = false;
    fresh[1].source = "downloaded";
    fresh[1].updated = 1764669840;
    fresh[2].error = "404";
    CHECK(Summary(fresh) == "3 lists on, updated 2 Dec 2025, 10:04; 1 failed to update (see Filter Lists…).");
    for (const auto& entry : HidingSwitches()) CHECK(!contentblocker::ListsForSwitch(entry.name).empty());

    auto state = Made("custom-1", Category::Custom);
    CHECK(Title(state) == "custom-1" && RulesText(state) == "–" && UpdatedText(state) == "Not downloaded yet" && CanUpdate(state) && CanRemove(state));
    state.list.urls = { "https://example.com/list.txt" };
    CHECK(Origin(state) == "Address: https://example.com/list.txt");
    state.source = "none";
    state.error = "404";
    CHECK(UpdatedText(state) == "Failed: 404" && Origin(state) == "The last update failed (404); nothing of this list is in use yet.");
    state.source = "downloaded";
    CHECK(Origin(state).ends_with("the copy from before is in use."));
    state.leftOut = "Not in use: too large.";
    CHECK(UpdatedText(state) == "Not in use" && Origin(state) == state.leftOut);
    state.leftOut.clear();
    state.error.clear();
    state.enabled = false;
    CHECK(RulesText(state).empty() && !CanUpdate(state));
    state.source = "file";
    state.enabled = true;
    CHECK(!CanUpdate(state) && Origin(state) == "Added from a file." && UpdatedText(state) == "From a file");

    state = Made("easylist", Category::Ads);
    state.list.title = "EasyList";
    state.list.homepage = "https://easylist.to/";
    state.list.languages = { "de", "en" };
    state.version = "7";
    state.rules = 12345;
    CHECK(Details(state) == "EasyList · version 7 · easylist.to · for de, en" && RulesText(state) == "12,345" && !CanRemove(state));

    ContentBlockerService::Status status;
    CHECK(StatusText(status) == "The lists are not in use yet.");
    status.active = true;
    status.networkRules = 1000;
    status.hidingRules = 1;
    CHECK(StatusText(status) == "1,001 rules in use.");
    status.activity = "Preparing…";
    status.error = "EasyList could not be downloaded.";
    CHECK(StatusText(status) == "Preparing…"); // What it does now, then what went wrong.
    status.activity.clear();
    CHECK(StatusText(status) == status.error);
    status.error.clear();
    status.level = contentblocker::Level::Off;
    CHECK(StatusText(status).starts_with("Blocking is off"));

    CHECK(ProblemsTitle(" \r\n", 0) == "No rules of your own yet." && ProblemsTitle("||a.example^", 0) == "Summit applies every rule.");
    CHECK(ProblemsTitle("x", 1) == "1 line is not applied:" && ProblemsTitle("x", 2) == "2 lines are not applied:" && ProblemText(3, "no") == "Line 3: no");
    contentblocker::FilterList one, two;
    one.title = "EasyList Germany";
    two.name = "other";
    CHECK(RegionalOfferText({}, "German").empty() && RegionalOfferText({ one }, "German") == "Summit can also block ads on German sites with EasyList Germany.");
    CHECK(RegionalOfferText({ one, two }, "") == "Summit can also block ads on local sites with EasyList Germany and other.");
    if (!failures) std::cout << "ok\n";
    return failures != 0;
}
