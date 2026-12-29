#pragma once
// Pinch to zoom a page (#921): finds the pinch in the touches of a screen,
// asks the page first with a touchpad, and works out the steps for the
// engine. No toolkit or engine types. Points are logical pixels of the view.
// docs/linux.md.
#include <cstdint>
#include <optional>
#include <vector>

namespace summit {

// One step for the engine: the page's point that was at start is shown at
// x, y, at this scale of the page (1: normal). The page is laid out at the
// scale only with finished, and every pinch must end with such a step.
struct PinchStep {
    double scale = 1, startX = 0, startY = 0, x = 0, y = 0;
    bool finished = false;
};
using PinchSteps = std::vector<PinchStep>;

class PagePinch {
public:
    static constexpr double kLargest = 5;
    // Zooming far out shows parts of the page that are not drawn yet, so it
    // is laid out on the way each time it gets this much smaller.
    static constexpr double kLayOutBelow = 0.6;

    // At the page's scale of now; smallest: the one that shows all of it.
    void Begin(double pageScale, double smallest, double x, double y);
    // The distance of the fingers against the one at Begin, and their middle.
    PinchSteps Move(double factor, double x, double y);
    // The fingers left, or the pinch cannot go on (the tab closes, the window
    // loses the focus). Nothing when it had no step.
    PinchSteps End();
    bool Active() const { return fActive; }

    // Back to normal size about a point; nothing when it is.
    static PinchSteps Normal(double pageScale, double smallest, double x, double y);

private:
    bool fActive = false, fStepped = false;
    double fFrom = 1, fSmallest = 1, fFactor = 1;
    PinchStep fLast;
};

// The touches of a screen that the page did not take for itself. A pinch
// begins when two fingers move apart or together; up to then, and with one
// finger, they scroll and click as always.
class TouchPinch {
public:
    static constexpr double kSlop = 8, kTapsApart = 24;
    static constexpr uint32_t kTap = 300;
    enum class Kind { None, Begin, Move, End, DoubleTap };
    struct Event {
        Kind kind = Kind::None;
        double factor = 1, x = 0, y = 0;
        // Part of a pinch: it neither scrolls nor clicks. So is a finger that
        // stays behind, until it leaves too.
        bool taken = false;
    };
    // time: milliseconds, may wrap around.
    Event Down(uint32_t finger, double x, double y, uint32_t time);
    Event Moved(uint32_t finger, double x, double y);
    Event Up(uint32_t finger, uint32_t time);
    // The page took a touch after all, or the system took them away.
    Event Cancel();
    // No finger is on it.
    bool Idle() const { return fFingers.empty(); }

private:
    struct Finger {
        uint32_t id;
        double x, y;
    };
    Finger* Find(uint32_t finger);
    double Distance() const;
    Event At(Kind) const;

    std::vector<Finger> fFingers;
    bool fPinching = false, fSpent = false;
    double fDistance = 0;
    // The tap that may be one, and the one before it.
    struct Tap {
        double x, y;
        uint32_t time;
    };
    std::optional<Tap> fDown, fTap;
};

// A touchpad's pinch, which the page does not get by itself: it is asked with
// a wheel event with Ctrl, as pages know it from maps. One that uses the event
// gets the whole pinch in this way; else it zooms the page. One question at a
// time; what the fingers do meanwhile counts with the answer.
class PadPinch {
public:
    enum class Kind { Ask, Begin, Move, End };
    struct Event {
        Kind kind;
        // Ask: the wheel's turn in pixels, below 0 to zoom in, and what
        // Answered() wants back.
        double delta = 0;
        uint32_t question = 0;
        double factor = 1, x = 0, y = 0;
    };
    using Events = std::vector<Event>;

    void Begin(double x, double y);
    Events Moved(double factor, double x, double y);
    Events Answered(uint32_t question, bool pageUsedIt);
    Events End();

private:
    enum class State { Idle, Begun, Asked, Page, Zoom };
    Events Ask();

    State fState = State::Idle;
    bool fWaiting = false, fEnded = false;
    uint32_t fQuestion = 0;
    double fStartX = 0, fStartY = 0, fX = 0, fY = 0, fFactor = 1, fTold = 1;
};

} // namespace summit
