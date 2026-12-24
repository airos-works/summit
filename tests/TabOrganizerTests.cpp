// Tab names and icons, Tidy Tabs, the tab that already shows a link, and
// undoing tab changes (#712, #723, #724, #731).
#include "core/ChangeStack.h"
#include "core/Profile.h"
#include "core/TabOrganizer.h"
#include <iostream>

using namespace summit;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
void Same(const std::string& got, const std::string& expected, const std::string& what)
{
    Expect(got == expected, what + ": \"" + got + "\", expected \"" + expected + "\"");
}
TidyTab Tab(int64_t id, std::string url, std::string title = {}, int64_t group = 0, bool fixed = false)
{
    return { id, std::move(url), std::move(title), group, fixed };
}
}

int main()
{
    // Names.
    Same(CleanTabName("  Trip \n to\tRome "), "Trip to Rome", "one line");
    Same(CleanTabName(" \t"), "", "blank");
    Same(CleanTabName("a\xE2\x80\xAE" "b\xE2\x80\x8B" "c"), "abc", "direction overrides and zero-width characters go");
    Same(CleanTabName("bad\xFF" "byte"), "badbyte", "bytes that are no UTF-8 go");
    const auto longName = CleanTabName(std::string(127, 'x') + "\xC3\xA9");
    Expect(longName.size() == 127, "cut before a character that does not fit");
    Same(TabLabel("Mine", "Page", "https://a.example/"), "Mine", "own name");
    Same(TabLabel("", "Page", "https://a.example/"), "Page", "title");
    Same(TabLabel("", "", "https://a.example/"), "https://a.example/", "address");
    // Icons.
    Same(CleanTabIcon(" \xF0\x9F\x94\xA5 hot"), "\xF0\x9F\x94\xA5", "first emoji");
    Same(CleanTabIcon("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD\xF0\x9F\x91\x8D"), "\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", "skin tone");
    Same(CleanTabIcon("\xF0\x9F\x87\xB3\xF0\x9F\x87\xB1\xF0\x9F\x87\xB3\xF0\x9F\x87\xB1"), "\xF0\x9F\x87\xB3\xF0\x9F\x87\xB1", "flag");
    const std::string family = "\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
    Same(CleanTabIcon(family + "x"), family, "joined emoji");
    Same(CleanTabIcon("\xE2\x9D\xA4\xEF\xB8\x8F"), "\xE2\x9D\xA4\xEF\xB8\x8F", "emoji presentation");
    Same(CleanTabIcon("1\xEF\xB8\x8F\xE2\x83\xA3"), "1\xEF\xB8\x8F\xE2\x83\xA3", "keycap");
    Same(CleanTabIcon("Work"), "Wo", "letters");
    Same(CleanTabIcon("--- "), "", "nothing usable");

    // Group names.
    Same(SiteName("https://docs.example.co.uk/x"), "Example", "site name");
    Same(SiteName("http://192.168.1.2:8080/"), "192.168.1.2", "address literal");
    Same(SuggestGroupName({ Tab(1, "https://a.example.com/", "Issues - Rocket"), Tab(2, "https://b.other.com/", "Rocket | Plan") }), "Rocket", "shared title part");
    Same(SuggestGroupName({ Tab(1, "https://a.example.com/", "One"), Tab(2, "https://b.example.com/", "Two") }), "Example", "one site");
    Same(SuggestGroupName({ Tab(1, "https://a.example.com/", "One"), Tab(2, "https://b.other.com/", "Two") }), "", "nothing shared");
    Same(SuggestGroupName({ Tab(1, "https://a.example.com/", "2025 - A"), Tab(2, "https://b.other.com/", "2025 - B") }), "", "a year is no name");
    Same(SuggestGroupName({}), "", "no tabs");

    // Tidy: new groups for two or more, existing homes, nothing fixed.
    auto plan = PlanTidy({ Tab(1, "https://a.example.com/1", "A"), Tab(2, "https://news.test/1", "N"), Tab(3, "https://b.example.com/2", "B"),
        Tab(4, "https://example.com/3", "C", 0, true), Tab(5, "about:blank") }, { "blue" });
    Expect(plan.size() == 1 && plan[0].id == 0 && plan[0].name == "Example" && plan[0].color == "green" && plan[0].tabs == std::vector<int64_t> { 1, 3 }, "new group");
    plan = PlanTidy({ Tab(1, "https://a.example.com/1", "A", 7), Tab(2, "https://a.example.com/2", "A"), Tab(3, "https://news.test/", "N", 7), Tab(4, "https://news.test/2", "N") }, {});
    Expect(plan.size() == 1 && plan[0].id == 7 && plan[0].tabs == std::vector<int64_t> { 2, 4 }, "one plan entry per existing group");
    plan = PlanTidy({ Tab(1, "https://a.test/1", "", 7), Tab(2, "https://a.test/2", "", 8), Tab(3, "https://a.test/3"), Tab(4, "https://a.test/4") }, {});
    Expect(plan.empty(), "a site split evenly between groups stays");
    Expect(PlanTidy({ Tab(1, "https://a.test/"), Tab(2, "https://b.test/") }, {}).empty(), "single tabs stay");

    // The tab that already shows a link.
    const std::vector<LoadedTab> open = { { 1, "https://a.test/x#one", 0, false, 50 }, { 2, "https://a.test/x", 0, true, 10 }, { 3, "https://a.test/x", 4, true, 90 },
        { 4, "https://app.test/#/inbox", 0, true, 5 } };
    Expect(FindOpenTab(open, "https://a.test/x#two", 0, SwitchToOpen::Everywhere) == 2, "this window first");
    Expect(FindOpenTab(open, "https://A.test/x/", 0, SwitchToOpen::Window) == 2, "same page");
    Expect(FindOpenTab(open, "https://a.test/x", 4, SwitchToOpen::Everywhere) == 3, "same container");
    Expect(FindOpenTab(open, "https://app.test/#/sent", 0, SwitchToOpen::Everywhere) == 0, "routes are pages");
    Expect(FindOpenTab(open, "https://a.test/x", 0, SwitchToOpen::Off) == 0, "off");
    Expect(FindOpenTab({ open[0] }, "https://a.test/x", 0, SwitchToOpen::Window) == 0, "another window");
    Expect(FindOpenTab(open, "javascript:1", 0, SwitchToOpen::Everywhere) == 0, "only pages");
    for (auto choice : { SwitchToOpen::Off, SwitchToOpen::Window, SwitchToOpen::Everywhere }) Expect(ParseSwitchToOpen(SwitchToOpenName(choice)) == choice, "names");

    // Undo and redo.
    ChangeStack<int> stack;
    Expect(!stack.Undo(9) && !stack.CanRedo(), "nothing to undo");
    Expect(!stack.NextUndo(), "no next undo");
    stack.Changed(0, "Close Tab", 1000);
    stack.Changed(1, "Close Tab", 1050); // joins
    stack.Changed(2, "Pin Tab", 1300);
    Expect(stack.Size() == 2 && stack.UndoName() == "Pin Tab", "joined");
    Expect(stack.NextUndo() && *stack.NextUndo() == 2, "the state the next undo gives");
    Expect(stack.Undo(3) == 2 && stack.UndoName() == "Close Tab" && stack.RedoName() == "Pin Tab", "undo");
    Expect(stack.Undo(2) == 0 && !stack.CanUndo(), "undo the joined change");
    Expect(stack.Redo(0) == 2 && stack.Redo(2) == 3 && !stack.CanRedo(), "redo");
    stack.Undo(3);
    stack.Changed(2, "Move Tab", 1310);
    Expect(!stack.CanRedo() && stack.Size() == 2, "a new change after an undo starts afresh");
    for (int i = 0; i < 80; ++i) stack.Changed(i, "Move Tab", 5000 + i * 200);
    Expect(stack.Size() == 50, "limit");
    stack.Clear();
    Expect(!stack.CanUndo() && !stack.CanRedo(), "clear");

    // The strip an undo goes back to.
    using Ids = std::vector<int>;
    Expect(OrderAfterUndo(Ids { 3, 1, 2 }, Ids { 1, 2, 3 }) == Ids { 1, 2, 3 }, "moved back");
    Expect(OrderAfterUndo(Ids { 1, 9, 3, 8 }, Ids { 3, 2, 1 }) == Ids { 3, 8, 1, 9 }, "closed since, opened since");
    Expect(OrderAfterUndo(Ids { 9, 8, 1 }, Ids { 1 }) == Ids { 9, 8, 1 }, "opened first");
    Expect(OrderAfterUndo(Ids { 1, 2 }, Ids { }) == Ids { 1, 2 }, "nothing saved");
    // Tabs below 10 are in group 1, those from 20 in group 2.
    auto whole = [](Ids order, const Ids& saved) {
        KeepGroupsWhole(order, saved, [](int id) { return id < 10 ? 1 : id >= 20 ? 2 : 0; });
        return order;
    };
    Expect(whole({ 1, 11, 2, 12, 3, 13 }, { 1, 2, 3 }) == Ids { 1, 2, 3, 11, 12, 13 }, "opened since: behind the group");
    Expect(whole({ 11, 1, 2, 12, 21, 22 }, { 1, 2, 21, 22 }) == Ids { 11, 1, 2, 12, 21, 22 }, "beside the groups: where they are");
    Expect(whole({ 1, 11, 2, 21, 12, 22 }, { 1, 2, 21, 22 }) == Ids { 1, 2, 11, 21, 22, 12 }, "each behind its group");
    Expect(whole({ 1, 4, 2 }, { 1, 2 }) == Ids { 1, 4, 2 }, "opened since in the group");

    // The session keeps names and icons, for closed tabs too.
    Profile profile;
    WindowSession window;
    window.tabs = { { "https://a.test/", "A" } };
    window.tabs[0].tabName = "Mine";
    window.tabs[0].tabIcon = "\xF0\x9F\x94\xA5";
    profile.windows.push_back(window);
    profile.tabPreferences.switchToOpen = "all";
    profile.tabPreferences.hoverCards = profile.tabPreferences.switcherCards = false;
    std::string error;
    const auto read = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    Expect(error.empty() && read.windows.size() == 1 && read.windows[0].tabs[0] == window.tabs[0], "session round trip " + error);
    Expect(read.tabPreferences.switchToOpen == "all", "switchToOpen round trip");
    Expect(!read.tabPreferences.hoverCards && !read.tabPreferences.switcherCards, "tab cards round trip");
    if (!failures) std::cout << "Tab organizer tests passed\n";
    return failures != 0;
}
