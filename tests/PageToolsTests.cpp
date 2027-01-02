// The page tools' rules (#718, #720, #732, #740): what the page scripts say
// is read with care, where the Search button goes, when the toolbar hides.
// Exercise the compiled speech script with Node and in the Apple browser.
#include "core/PageSelection.h"
#include "core/ScrollChrome.h"
#include "core/SelectionSearch.h"
#include "core/Commands.h"
#include "core/Profile.h"
#include "core/PullToReload.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static void TestSelection()
{
    using namespace summit::selectionsearch;
    const std::string good = R"({"text":"two words","line":[100,50,80,20],"box":[20,30,160,40],"backward":false,"view":[800,600]})";
    auto selection = ParseMessage(good);
    CHECK(selection && selection->text == "two words" && selection->line == (Rect { 100, 50, 80, 20 }) && !selection->backward);
    for (const char* bad : { "", "{}", "[]", "null", R"({"text":"x","line":[1,1,1,1],"box":[1,1,1,1],"view":[9,9]})",
            R"({"text":"abc","line":[1,1,1],"box":[1,1,1,1],"view":[9,9]})", R"({"text":"abc","line":[1,1,-1,1],"box":[1,1,1,1],"view":[9,9]})",
            R"({"text":"abc","line":[1,1,1e300,1],"box":[1,1,1,1],"view":[9,9]})", R"({"text":"abc","line":[1,1,1,1],"box":[1,1,1,1],"view":[0,9]})",
            R"({"text":["abc"],"line":[1,1,1,1],"box":[1,1,1,1],"view":[9,9]})" })
        CHECK(!ParseMessage(bad));
    CHECK(!ParseMessage(R"({"text":")" + std::string(301, 'a') + R"(","line":[1,1,1,1],"box":[1,1,1,1],"view":[9,9]})"));
    CHECK(ParseMessage(R"({"text":"日本","line":[1,1,1,1],"box":[1,1,1,1],"view":[9,9]})"));
    CHECK(ParseMessage(R"({"text":"a\nb","line":[1,1,1,1],"box":[1,1,1,1],"view":[9,9]})")->text == "a b");

    // Under the end, at the page's zoom; above for one made upwards.
    auto at = Place(*selection, 1600, 1200, 40, 30);
    CHECK(at && at->x == 340 && at->y == 146);
    at = Place(*selection, 800, 600, 40, 30);
    CHECK(at && at->x == 160 && at->y == 76);
    selection->backward = true;
    at = Place(*selection, 800, 600, 40, 30);
    CHECK(at && at->x == 80 && at->y == 14);
    selection->line.y = 10;     // no room above: under it
    at = Place(*selection, 800, 600, 40, 30);
    CHECK(at && at->y == 36);
    selection->backward = false;
    selection->line = { 790, 570, 10, 20 };     // the lower right corner
    at = Place(*selection, 800, 600, 40, 30);
    CHECK(at && at->x == 756 && at->y == 534);
    selection->line = { 0, 0, 800, 600 };
    at = Place(*selection, 800, 600, 40, 30);
    CHECK(at && at->y == 566);
    for (Rect away : { Rect { 100, -30, 80, 20 }, Rect { 100, 600, 80, 20 }, Rect { -90, 50, 80, 20 }, Rect { 801, 50, 80, 20 } }) {
        selection->line = away;
        CHECK(!Place(*selection, 800, 600, 40, 30));
    }
    selection->line = { 100, 50, 80, 20 };
    CHECK(!Place(*selection, 40, 30, 40, 30));
    CHECK(Shortened("short") == "short" && Shortened("four words are here", 10) == "four words…" && Shortened("äöüß", 2) == "äö…");

    using summit::pageselection::FindText;
    CHECK(FindText("  \n\t two  words \r\nmore") == "two  words" && FindText("").empty() && FindText(" \n ").empty());
    CHECK(FindText(std::string(5000, 'x')).size() == 1000);
}

static void TestToolbar()
{
    using namespace summit::scrollchrome;
    const auto parsed = ParseMessage(R"({"top":12.5,"maximum":900,"view":600,"snap":true,"from":2})");
    CHECK(parsed && parsed->top == 12.5 && parsed->maximum == 900 && parsed->view == 600 && parsed->snaps && parsed->scroller == 2);
    CHECK(!ParseMessage("{}") && !ParseMessage("x") && !ParseMessage(R"({"top":-4,"maximum":1,"view":1})"));

    int64_t now = 1000;
    auto at = [](double top, double view = 600, double height = 5000) { return Position { top, height - view, view }; };
    Toolbar bar(80);
    // Not within its own height of the top, then after some way down.
    CHECK(!bar.Scrolled(at(0), now) && !bar.Scrolled(at(60), now += 60) && !bar.Scrolled(at(100), now += 60) && !bar.Hidden());
    CHECK(bar.Scrolled(at(180), now += 60) && bar.Hidden());
    // The page is laid out taller; that and the rest of the slide do not count.
    CHECK(!bar.Scrolled(at(140, 680), now += 60) && !bar.Scrolled(at(100, 680), now += 60) && bar.Hidden());
    CHECK(!bar.Scrolled(at(400, 680), now += 1000));
    // A little up is not enough, a turn starts again.
    CHECK(!bar.Scrolled(at(380, 680), now += 60) && !bar.Scrolled(at(410, 680), now += 60) && !bar.Scrolled(at(385, 680), now += 60));
    CHECK(bar.Scrolled(at(370, 680), now += 60) && !bar.Hidden());
    // Down and up again: hysteresis both ways.
    CHECK(!bar.Scrolled(at(380, 600), now += 1000) && !bar.Scrolled(at(420), now += 60) && bar.Scrolled(at(440), now += 60));
    // The top brings it back at once, also while settling.
    CHECK(bar.Scrolled(at(0), now += 10) && !bar.Hidden());
    // Focus keeps it.
    CHECK(!bar.SetNeeded(true) && !bar.Scrolled(at(900), now += 1000) && !bar.Hidden());
    CHECK(!bar.SetNeeded(false) && !bar.Scrolled(at(920), now += 60) && bar.Scrolled(at(980), now += 60));
    CHECK(bar.SetNeeded(true) && !bar.Hidden());
    bar.SetNeeded(false);
    // Another tab: its place is where it starts, not a way scrolled.
    CHECK(!bar.Show() && !bar.Scrolled(at(3000), now += 1000) && !bar.Scrolled(at(3040), now += 60) && bar.Scrolled(at(3060), now += 60));
    CHECK(bar.Show() && !bar.Show());
    // Asking about the focus with every message does not lose the way of a slow one.
    CHECK(!bar.Scrolled(at(100), now += 1000));
    bool gone = false;
    for (double top = 110; top <= 170; top += 10) {
        bar.SetNeeded(false);
        gone |= bar.Scrolled(at(top), now += 60);
    }
    CHECK(gone && bar.Hidden() && bar.Show());
    // The first message after the page got the toolbar's room is one turn of the wheel.
    CHECK(!bar.Scrolled(at(100), now += 1000) && bar.Scrolled(at(200), now += 60) && bar.Scrolled(at(104, 680), now += 1000) && !bar.Hidden());
    // At its end that room pushes the page up.
    CHECK(!bar.Show() && !bar.Scrolled(at(4300), now += 1000) && bar.Scrolled(at(4400), now += 60) && !bar.Scrolled(at(4320, 680), now += 1000) && bar.Hidden() && bar.Show());

    // Short pages and pages that snap never hide it.
    Toolbar other(80);
    now += 1000;
    for (double top = 0; top <= 230; top += 10) CHECK(!other.Scrolled(at(top, 600, 830), now += 60));
    Position snapping { 0, 5000, 600, true, 0 };
    for (; snapping.top < 3000; snapping.top += 600) CHECK(!other.Scrolled(snapping, now += 1000));
    // At the end of a page just long enough: hidden, the view grows, the page
    // is pushed up by it, and the toolbar does not flicker back.
    Toolbar end(80);
    CHECK(!end.Scrolled(at(0, 600, 920), now += 60) && end.Scrolled(at(320, 600, 920), now += 60));
    CHECK(!end.Scrolled(at(240, 680, 920), now += 500) && end.Hidden() && !end.Scrolled(at(240, 680, 920), now += 500) && end.Hidden());
    // Another scroller starts anew.
    Position inner { 700, 4000, 600, false, 1 };
    CHECK(!end.Scrolled(inner, now += 1000) && end.Hidden());
    // The page became short: the toolbar must not be lost.
    CHECK(end.Scrolled(Position { 30, 40, 680 }, now += 1000) && !end.Hidden());
}

static void TestSettings()
{
    std::string error;
    auto profile = summit::Profile::FromJSON(nlohmann::json::parse(R"({"version":1,"tabs":[],"selected":0,"bookmarks":[],"history":[]})"), error);
    CHECK(!profile.selectionSearchButton && !profile.hideToolbarWhileScrolling);
    profile.selectionSearchButton = profile.hideToolbarWhileScrolling = true;
    profile = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    CHECK(profile.selectionSearchButton && profile.hideToolbarWhileScrolling);

    CHECK(!profile.pageMinimap);
    profile.pageMinimap = true;
    auto saved = nlohmann::json::parse(profile.Serialize());
    CHECK(summit::Profile::FromJSON(saved, error).pageMinimap);
    saved["pageMinimap"] = "true";
    CHECK(!summit::Profile::FromJSON(saved, error).pageMinimap);

    // Pull to reload (#969).
    using namespace summit;
    CHECK(profile.pullToReload);
    CHECK(MayPullToReload({ }) && !MayPullToReload({ .enabled = false }) && !MayPullToReload({ .fullScreen = true })
        && !MayPullToReload({ .selectingText = true }) && !MayPullToReload({ .reloading = true }));
    CHECK(PullSign(0) == 0 && PullSign(-5) == 0 && PullSign(kPullStarts) == 0 && PullSign(kPullReloads) == kPullRest);
    CHECK(!PullReloads(kPullReloads - 1) && PullReloads(kPullReloads));
    for (double way = 0, out = 0; way < 3000; way += 7) {
        CHECK(PullSign(way) >= out && PullSign(way) <= kPullRest + kPullFollows);
        out = PullSign(way);
    }
    CHECK(profile.popUps == "default" && profile.PopUpsAsTabs(true) && !profile.PopUpsAsTabs(false));
    profile.popUps = "tabs";
    profile = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    CHECK(profile.PopUpsAsTabs(false));
    for (const char* id : { "find-replace", "find-selection", "jump-to-selection", "capture-visible", "capture-page", "capture-area", "email-page" })
        CHECK(summit::commands::Find(id));
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--read-aloud") {
        std::puts(summit::pageselection::kReadAloudScript);
        return 0;
    }
    TestSelection();
    TestToolbar();
    TestSettings();
    if (!failures) std::puts("page tools: ok");
    return failures != 0;
}
