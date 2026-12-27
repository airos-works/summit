#include "core/SharedTabs.h"
#include <cstdio>

using namespace summit;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main()
{
    SharedTabs tabs;
    TabStrip first, second;
    first.Insert(1, 0);
    first.Insert(2, 1);
    first.SetPinned(1, true);
    second.Insert(3, 0);
    second.Insert(4, 1);
    second.SetPinned(3, true);
    CHECK(!tabs.Join(10, BrowsingKind::Private, first, 1));
    CHECK(!tabs.Join(10, BrowsingKind::Tor, first, 1));
    CHECK(tabs.Strip().tabs.empty());
    CHECK(tabs.Join(10, BrowsingKind::Ordinary, first, 2));
    CHECK(!tabs.Join(20, BrowsingKind::Ordinary, first, 2));
    CHECK(tabs.Join(20, BrowsingKind::Ordinary, second, 4));
    CHECK(tabs.Strip().PinnedCount() == 2 && tabs.Strip().Index(3) == 1 && tabs.Strip().Index(2) == 2);
    CHECK(tabs.Select(20, 2) && tabs.NeedsPicture(20, 2));
    CHECK(!tabs.Adopt({2, 10, 99}) && tabs.Owner(2) == 10);
    CHECK(tabs.Adopt({2, 10, 20}) && tabs.NeedsPicture(10, 2) && !tabs.NeedsPicture(20, 2));
    CHECK(!tabs.Adopt({2, 10, 20}));
    auto old = tabs.Revision();
    auto strip = tabs.Strip();
    strip.Insert(5, 4);
    CHECK(strip.Move(5, 2) && strip.SetPinned(4, true));
    CHECK(tabs.Publish(20, old, strip));
    CHECK(tabs.Owner(5) == 20 && tabs.Strip().PinnedCount() == 3 && tabs.Strip().Index(5) == 3);
    CHECK(!tabs.Publish(10, old, first) && !tabs.Publish(10, tabs.Revision(), first));
    CHECK(!tabs.Close(99, 5));
    CHECK(tabs.Close(10, 5) && !tabs.Owner(5));
    CHECK(tabs.Join(30, BrowsingKind::Ordinary, {}, 1));
    CHECK(!tabs.Leave(20));
    auto plan = tabs.BeforeClose(20);
    CHECK(plan.size() == 3);
    for (auto transfer : plan) {
        CHECK(transfer.to == (transfer.tab == 2 ? 10 : 30));
        CHECK(tabs.Adopt(transfer));
    }
    CHECK(tabs.Leave(20) && tabs.Strip().tabs.size() == 4);
    CHECK(tabs.Close(30, 2) && tabs.Selected(10) != 2 && tabs.Selected(30) == 1);
    for (auto transfer : tabs.BeforeClose(10)) CHECK(tabs.Adopt(transfer));
    CHECK(tabs.Leave(10) && tabs.Strip().tabs.size() == 3);
    CHECK(tabs.Leave(30) && tabs.Strip().tabs.empty());
    return 0;
}
