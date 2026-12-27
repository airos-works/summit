// Back and forward by a sideways swipe over the page (#1038): which strokes
// turn pages, and which belong to the page.
#include "core/HistorySwipe.h"
#include <cstdlib>
#include <iostream>
#include <string>

using summit::HistorySwipe;

static unsigned checks = 0;
static void Check(bool value, const std::string& label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

// Movements of dx, dy each 10 ms, of which the page uses `used` of dx.
static void Move(HistorySwipe& swipe, int64_t& now, int times, double dx, double dy, double used = 0)
{
    for (int i = 0; i < times; ++i) {
        now += 10;
        swipe.Result(dx, dy, true, used != 0, false, true, true, false, now);
    }
}

int main()
{
    int64_t now = 1000;
    {
        HistorySwipe swipe;
        Check(swipe.NeedsBegin(now), "a new one needs a beginning");
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 1, -10, 0);
        Check(!swipe.NeedsBegin(now), "the stroke goes on");
        Check(!swipe.Now().direction, "no arrow for the first pixels");
        Move(swipe, now, 7, -10, 1);
        const auto half = swipe.Now();
        Check(half.direction == -1 && half.progress > 0.3 && half.progress < 0.6, "to the left shows back, part of the way");
        Move(swipe, now, 10, -10, 0);
        Check(swipe.Now().progress == 1, "far enough");
        Check(swipe.End() == -1, "back");
        Check(!swipe.Now().direction && swipe.End() == 0, "once");
        Check(swipe.NeedsBegin(now), "the next stroke begins anew");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 20, 10, 0);
        Check(swipe.Now().direction == 1 && swipe.End() == 1, "to the right goes forward");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, true, true, now);
        Move(swipe, now, 20, 10, 0);
        Check(swipe.End() == -1, "from right to left, back is to the right");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 20, -10, 0);
        Move(swipe, now, 8, 10, 0);
        Check(swipe.Now().direction == -1 && swipe.Now().progress < 1, "moved back");
        Check(swipe.End() == 0, "one may change one's mind");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, false, false, now);
        Move(swipe, now, 20, 10, 0);
        Check(!swipe.Now().direction && swipe.End() == 0, "no arrow where there is no page");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 4, 0, 10);
        Move(swipe, now, 30, -10, 0);
        Check(!swipe.Now().direction && swipe.End() == 0, "a stroke that starts down stays a scroll");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 30, -10, 8);
        Check(swipe.End() == 0, "an oblique one too");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 30, -10, 0, -10);
        Check(!swipe.Now().direction && swipe.End() == 0, "the page uses all of it");
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 5, -10, 0, -10);
        Move(swipe, now, 30, -10, 0);
        Check(swipe.End() == 0, "a list that gets to its edge keeps the stroke");
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 30, -10, 0);
        Check(swipe.End() == -1, "the next stroke, at the edge, goes back");
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 20, -10, 0);
        Move(swipe, now, 1, -10, 0, -6);
        Check(!swipe.Now().direction && swipe.End() == 0, "a page that starts to use it takes it");
    }
    {
        // The engine joins movements and answers later.
        HistorySwipe swipe;
        swipe.Begin(true, true, false, now);
        swipe.Result(-120, 0, true, false, true, true, true, false, ++now);
        Check(swipe.Now().direction == -1 && swipe.Now().progress < 1, "joined movements count together");
        swipe.Result(-80, 0, true, false, false, true, true, false, ++now);
        Check(swipe.Now().progress == 1 && swipe.End() == -1, "back after joined movements");
        swipe.Result(-20, 0, true, true, true, true, true, false, ++now);
        now += HistorySwipe::kPause + 1;
        swipe.Result(-200, 0, true, false, false, true, true, false, now);
        Check(!swipe.End(), "a slow response does not split a pending stroke");
    }
    {
        HistorySwipe swipe;
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 20, -10, 0);
        swipe.Cancel();
        Check(!swipe.Now().direction && swipe.End() == 0, "cancelled");
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 5, -10, 0);
        Check(!swipe.NeedsBegin(now + HistorySwipe::kPause) && swipe.NeedsBegin(now + HistorySwipe::kPause + 1), "a pause ends it");
    }
    {
        HistorySwipe swipe;
        swipe.Result(-170, 0, true, false, true, true, false, false, now);
        Check(swipe.Label() == "← 100%" && !swipe.End(), "cannot navigate while the page is deciding");
        swipe.Result(-170, 0, true, false, true, true, false, false, now);
        swipe.Result(1, 0, true, true, false, true, false, false, ++now);
        Check(swipe.Label().empty() && !swipe.End(), "a handled final event cancels");
        swipe.Result(210, 0, false, false, false, true, true, false, ++now);
        Check(!swipe.End(), "mouse wheel");
        swipe.Result(210, 0, true, false, false, true, false, true, ++now);
        Check(swipe.Label() == "→ 100%" && swipe.End() == -1, "mirrored back");
        swipe.Begin(true, true, false, now);
        Move(swipe, now, 20, -10, 0);
        swipe.Result(20, 0, true, false, true, true, true, false, ++now);
        Check(!swipe.End(), "no answer for last reversal");
    }
    std::cout << checks << " history swipe checks passed\n";
}
