#include "core/PagePinch.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

bool Near(double a, double b)
{
    return std::abs(a - b) < 1e-6;
}

bool Is(const PinchStep& step, double scale, double startX, double startY, double x, double y, bool finished)
{
    return Near(step.scale, scale) && Near(step.startX, startX) && Near(step.startY, startY) && Near(step.x, x) && Near(step.y, y)
        && step.finished == finished;
}

void Steps()
{
    PagePinch pinch;
    Expect(pinch.Move(2, 0, 0).empty() && pinch.End().empty(), "no pinch, no steps");
    pinch.Begin(1, 1, 100, 200);
    Expect(pinch.Active(), "a pinch goes on");
    Expect(pinch.Move(1, 100, 200).empty(), "fingers that stay make no step");
    auto steps = pinch.Move(2, 110, 190);
    Expect(steps.size() == 1 && Is(steps[0], 2, 100, 200, 110, 190, false), "twice as large, and moved");
    Expect(pinch.Move(2, 110, 190).empty(), "the same again is no step");
    steps = pinch.Move(9, 110, 190);
    Expect(steps.size() == 1 && Near(steps[0].scale, PagePinch::kLargest), "not more than the largest");
    steps = pinch.End();
    Expect(steps.size() == 1 && Is(steps[0], PagePinch::kLargest, 100, 200, 110, 190, true), "the last step is the finished one");
    Expect(!pinch.Active() && pinch.End().empty(), "it ends once");

    pinch.Begin(1, 1, 5, 5);
    Expect(pinch.End().empty(), "without a step there is nothing to finish");

    pinch.Begin(1, 1, 5, 5);
    Expect(pinch.Move(0.5, 5, 5).empty(), "not smaller than normal");
    steps = pinch.Move(0.5, 5, 25);
    Expect(steps.size() == 1 && Is(steps[0], 1, 5, 5, 5, 25, false), "two fingers move the page also at normal size");
    pinch.End();

    pinch.Begin(1, 0.4, 5, 5);
    steps = pinch.Move(0.5, 5, 5);
    Expect(steps.size() == 2 && Near(steps[0].scale, 0.5) && !steps[0].finished && steps[1].finished, "smaller where the page is wider than the view");
    pinch.End();

    for (double bad : { 0.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() }) {
        pinch.Begin(bad, bad, 0, 0);
        Expect(pinch.Move(bad, 0, 0).empty(), "a factor that is none");
        steps = pinch.Move(2, 0, 0);
        Expect(steps.size() == 1 && Near(steps[0].scale, 2), "a page's scale that is none counts as normal");
        pinch.End();
    }
}

void FarOut()
{
    PagePinch pinch;
    pinch.Begin(4, 1, 100, 100);
    auto steps = pinch.Move(0.7, 100, 100);
    Expect(steps.size() == 1 && Near(steps[0].scale, 2.8) && !steps[0].finished, "a little out: only drawn");
    steps = pinch.Move(0.5, 120, 100);
    Expect(steps.size() == 2 && Is(steps[0], 2, 100, 100, 120, 100, false) && Is(steps[1], 2, 100, 100, 120, 100, true), "far out: laid out on the way");
    Expect(pinch.Active(), "and it goes on");
    Expect(pinch.Move(0.5, 120, 100).empty(), "no step where it was laid out");
    steps = pinch.Move(0.25, 130, 100);
    Expect(steps.size() == 2 && Is(steps[0], 1, 120, 100, 130, 100, false), "the fingers' whole way counts, from the new start");
    Expect(pinch.End().empty(), "finished already: nothing open");

    // Whatever the way, every begun zoom is finished.
    pinch.Begin(5, 1, 0, 0);
    bool open = false;
    auto take = [&](const PinchSteps& all) {
        for (const auto& step : all) {
            Expect(!step.finished || open, "finished only after a step");
            open = !step.finished;
        }
    };
    for (int i = 1; i < 200; ++i)
        take(pinch.Move(1 + 0.9 * std::sin(i * 0.3), i, -i));
    take(pinch.End());
    Expect(!open, "nothing stays open");
}

void Normal()
{
    Expect(PagePinch::Normal(1, 1, 5, 5).empty(), "normal size already");
    auto steps = PagePinch::Normal(3, 1, 5, 6);
    Expect(steps.size() == 2 && Is(steps[0], 1, 5, 6, 5, 6, false) && Is(steps[1], 1, 5, 6, 5, 6, true), "back to normal size: begun and finished");
    steps = PagePinch::Normal(1, 0.4, 5, 6);
    Expect(steps.size() == 2 && Near(steps[1].scale, 0.4), "normal shows a wide page whole");
}

using Touch = TouchPinch::Kind;

void Touches()
{
    TouchPinch touch;
    Expect(touch.Idle(), "no finger yet");
    Expect(!touch.Down(1, 100, 100, 0).taken && !touch.Moved(1, 100, 140).taken, "one finger scrolls");
    Expect(!touch.Down(2, 200, 140, 50).taken, "the second finger alone is no pinch");
    auto event = touch.Moved(2, 206, 140);
    Expect(event.kind == Touch::None && !event.taken, "nor is a small move");
    event = touch.Moved(2, 220, 140);
    Expect(event.kind == Touch::Begin && event.taken && Near(event.factor, 1) && Near(event.x, 160) && Near(event.y, 140), "apart: a pinch, from here");
    event = touch.Moved(1, 40, 140);
    Expect(event.kind == Touch::Move && event.taken && Near(event.factor, 1.5) && Near(event.x, 130), "either finger moves it");
    Expect(touch.Down(3, 500, 500, 90).taken, "a third finger does nothing");
    event = touch.Moved(3, 520, 500);
    Expect(event.kind == Touch::None && event.taken, "nor do its moves");
    Expect(touch.Up(3, 95).kind == Touch::None, "nor does it end the pinch");
    event = touch.Up(1, 100);
    Expect(event.kind == Touch::End && event.taken, "a finger leaves: the end");
    event = touch.Moved(2, 220, 300);
    Expect(event.kind == Touch::None && event.taken, "the other one does not scroll then");
    Expect(touch.Down(4, 0, 0, 110).taken && touch.Moved(4, 90, 0).kind == Touch::None, "nor does a new one begin");
    Expect(touch.Up(4, 115).taken && !touch.Idle() && touch.Up(2, 120).taken && touch.Idle(), "until all left");
    Expect(!touch.Down(5, 0, 0, 200).taken && !touch.Moved(5, 0, 50).taken, "after that one finger scrolls again");
    touch.Up(5, 900);

    touch.Down(1, 100, 100, 0);
    touch.Down(2, 100, 100, 0);
    event = touch.Moved(2, 100, 120);
    Expect(event.kind == Touch::Begin && std::isfinite(event.factor), "two fingers on one point");
    event = touch.Cancel();
    Expect(event.kind == Touch::End, "the page takes the touches: the end");
    Expect(!touch.Moved(1, 0, 0).taken && touch.Up(1, 5).kind == Touch::None && touch.Cancel().kind == Touch::None, "what follows is not ours");

    touch.Down(1, 100, 100, 0);
    touch.Down(2, 200, 100, 0);
    touch.Moved(1, 100, 180);
    event = touch.Moved(2, 200, 180);
    Expect(event.kind != Touch::Begin || Near(event.factor, 1), "two fingers side by side do not jump");
    touch.Cancel();
}

bool Tap(TouchPinch& touch, double x, double y, uint32_t time, uint32_t length = 60)
{
    touch.Down(7, x, y, time);
    return touch.Up(7, time + length).kind == Touch::DoubleTap;
}

void DoubleTaps()
{
    TouchPinch touch;
    Expect(!Tap(touch, 50, 50, 1000), "one tap");
    Expect(Tap(touch, 55, 52, 1200), "two taps");
    Expect(!Tap(touch, 55, 52, 1400), "a third is a first again");
    Expect(!Tap(touch, 55, 52, 2000), "too late");
    Expect(!Tap(touch, 155, 52, 2150), "too far away");
    Expect(!Tap(touch, 155, 52, 2300, 900), "a long press is none");
    Expect(!Tap(touch, 155, 52, 3300), "and does not count as the first");
    touch.Down(7, 155, 52, 3450);
    touch.Moved(7, 155, 90);
    Expect(touch.Up(7, 3500).kind == Touch::None, "nor is a finger that moved");
    Expect(!Tap(touch, 5, 5, 0xffffffb0u) && Tap(touch, 5, 5, 0x40), "the time wraps around");
    Expect(!Tap(touch, 5, 5, 5000), "one tap before two fingers");
    touch.Down(1, 5, 5, 5100);
    touch.Down(2, 50, 5, 5110);
    touch.Up(1, 5120);
    Expect(touch.Up(2, 5130).kind == Touch::None, "two fingers at once are no tap");
}

using Pad = PadPinch::Kind;

void PadZooms()
{
    PadPinch pad;
    Expect(pad.Moved(2, 0, 0).empty() && pad.End().empty() && pad.Answered(0, false).empty(), "no pinch, nothing");
    pad.Begin(10, 20);
    Expect(pad.Moved(1, 10, 20).empty(), "fingers that rest ask nothing");
    auto events = pad.Moved(1.1, 10, 20);
    Expect(events.size() == 1 && events[0].kind == Pad::Ask && events[0].delta < 0 && Near(events[0].x, 10), "apart: the page is asked, a wheel turned up");
    const auto question = events[0].question;
    Expect(pad.Moved(1.2, 11, 20).empty() && pad.Moved(1.3, 12, 20).empty(), "once, until it answers");
    Expect(pad.Answered(question + 1, false).empty(), "another question's answer");
    events = pad.Answered(question, false);
    Expect(events.size() == 2 && events[0].kind == Pad::Begin && Near(events[0].x, 10) && events[1].kind == Pad::Move && Near(events[1].factor, 1.3)
        && Near(events[1].x, 12), "not used: it zooms, with what came meanwhile");
    events = pad.Moved(1.4, 12, 21);
    Expect(events.size() == 1 && events[0].kind == Pad::Move && Near(events[0].factor, 1.4), "and goes on without questions");
    events = pad.End();
    Expect(events.size() == 1 && events[0].kind == Pad::End, "to its end");
    Expect(pad.Moved(2, 0, 0).empty() && pad.End().empty(), "which is one");

    pad.Begin(0, 0);
    events = pad.Moved(1.5, 0, 0);
    Expect(pad.End().empty(), "over before the answer");
    events = pad.Answered(events[0].question, false);
    Expect(events.size() == 3 && events[1].kind == Pad::Move && events[2].kind == Pad::End, "then it zooms at once, and ends");
}

void PadPage()
{
    PadPinch pad;
    pad.Begin(0, 0);
    auto events = pad.Moved(2, 0, 0);
    double turned = events[0].delta;
    pad.Moved(4, 0, 0);
    events = pad.Answered(events[0].question, true);
    Expect(events.size() == 1 && events[0].kind == Pad::Ask, "used: the page gets the rest too");
    turned += events[0].delta;
    Expect(Near(turned, -100 * std::log(4.0)), "all of it, and once");
    Expect(pad.Answered(events[0].question, false).empty(), "nothing new to tell");
    events = pad.Moved(1, 0, 0);
    Expect(events.size() == 1 && events[0].kind == Pad::Ask && events[0].delta > 0, "it stays the page's, also when that leaves an event alone");
    pad.Moved(0.5, 0, 0);
    Expect(pad.End().empty(), "the end while a question is open");
    events = pad.Answered(events[0].question, true);
    Expect(events.size() == 1 && events[0].kind == Pad::Ask, "the last turn is told too");
    Expect(pad.Answered(events[0].question, true).empty() && pad.Moved(3, 0, 0).empty(), "and then it is over");

    pad.Begin(0, 0);
    const auto old = pad.Moved(2, 0, 0)[0].question;
    pad.Begin(5, 5);
    Expect(pad.Answered(old, false).empty(), "an answer for the pinch before");
    events = pad.Moved(2, 5, 5);
    Expect(events.size() == 1 && events[0].kind == Pad::Ask && events[0].question != old, "the new one asks itself");
}
}

int main()
{
    Steps();
    FarOut();
    Normal();
    Touches();
    DoubleTaps();
    PadZooms();
    PadPage();
    if (!failures) std::cout << "page pinch: ok\n";
    return failures ? 1 : 0;
}
