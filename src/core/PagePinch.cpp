#include "core/PagePinch.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace summit {

namespace {
bool Usable(double factor)
{
    return std::isfinite(factor) && factor > 0;
}
}

void PagePinch::Begin(double pageScale, double smallest, double x, double y)
{
    fActive = true;
    fStepped = false;
    fSmallest = Usable(smallest) ? std::min(smallest, kLargest) : 1;
    fFrom = std::clamp(Usable(pageScale) ? pageScale : 1, fSmallest, kLargest);
    fFactor = 1;
    fLast = { fFrom, x, y, x, y, false };
}

PinchSteps PagePinch::Move(double factor, double x, double y)
{
    if (!fActive || !Usable(factor) || !std::isfinite(x) || !std::isfinite(y))
        return {};
    PinchStep step = fLast;
    step.scale = std::clamp(fFrom * factor / fFactor, fSmallest, kLargest);
    step.x = x;
    step.y = y;
    if (step.scale == fLast.scale && x == fLast.x && y == fLast.y)
        return {};
    fLast = step;
    fStepped = true;
    PinchSteps steps { step };
    if (step.scale < fFrom * kLayOutBelow) {
        step.finished = true;
        steps.push_back(step);
        // And on from here, as a new pinch.
        fFrom = step.scale;
        fFactor = factor;
        fLast = { fFrom, x, y, x, y, false };
        fStepped = false;
    }
    return steps;
}

PinchSteps PagePinch::End()
{
    if (!std::exchange(fActive, false) || !std::exchange(fStepped, false))
        return {};
    fLast.finished = true;
    return { fLast };
}

PinchSteps PagePinch::Normal(double pageScale, double smallest, double x, double y)
{
    const double normal = Usable(smallest) ? std::min(smallest, 1.0) : 1;
    if (!Usable(pageScale) || std::abs(pageScale - normal) < 0.001)
        return {};
    // The engine finishes only what it began.
    PinchStep step { normal, x, y, x, y, false };
    PinchStep last = step;
    last.finished = true;
    return { step, last };
}

TouchPinch::Finger* TouchPinch::Find(uint32_t finger)
{
    for (auto& each : fFingers)
        if (each.id == finger)
            return &each;
    return nullptr;
}

// Of the first two, never 0: fingers can land on one point.
double TouchPinch::Distance() const
{
    return std::max(1.0, std::hypot(fFingers[0].x - fFingers[1].x, fFingers[0].y - fFingers[1].y));
}

TouchPinch::Event TouchPinch::At(Kind kind) const
{
    return { kind, Distance() / fDistance, (fFingers[0].x + fFingers[1].x) / 2, (fFingers[0].y + fFingers[1].y) / 2, true };
}

TouchPinch::Event TouchPinch::Down(uint32_t finger, double x, double y, uint32_t time)
{
    if (auto* known = Find(finger)) {
        known->x = x;
        known->y = y;
    } else
        fFingers.push_back({ finger, x, y });
    if (fFingers.size() == 1)
        fDown = Tap { x, y, time };
    else
        fDown = fTap = std::nullopt;
    if (fFingers.size() == 2 && !fPinching)
        fDistance = Distance();
    Event event;
    event.taken = fPinching || fSpent;
    return event;
}

TouchPinch::Event TouchPinch::Moved(uint32_t finger, double x, double y)
{
    auto* known = Find(finger);
    if (!known)
        return {};
    known->x = x;
    known->y = y;
    if (fDown && std::hypot(x - fDown->x, y - fDown->y) > kSlop)
        fDown = fTap = std::nullopt;
    Event event;
    event.taken = fPinching || fSpent;
    if (fPinching)
        return known - fFingers.data() < 2 ? At(Kind::Move) : event;
    if (fSpent || fFingers.size() != 2 || std::abs(Distance() - fDistance) <= kSlop)
        return event;
    // From here, so that the page does not jump by what it took to find out.
    fPinching = true;
    fDistance = Distance();
    return At(Kind::Begin);
}

TouchPinch::Event TouchPinch::Up(uint32_t finger, uint32_t time)
{
    auto* known = Find(finger);
    if (!known)
        return {};
    Event event;
    event.taken = fPinching || fSpent;
    if (fPinching && known - fFingers.data() < 2) {
        event = At(Kind::End);
        fPinching = false;
        fSpent = true;
    }
    fFingers.erase(fFingers.begin() + (known - fFingers.data()));
    if (fFingers.empty())
        fSpent = false;
    // A tap, and perhaps the second of two.
    if (auto down = std::exchange(fDown, std::nullopt); down && time - down->time <= kTap) {
        auto before = std::exchange(fTap, Tap { down->x, down->y, time });
        if (before && down->time - before->time <= kTap && std::hypot(down->x - before->x, down->y - before->y) <= kTapsApart) {
            fTap = std::nullopt;
            event = { Kind::DoubleTap, 1, down->x, down->y, false };
        }
    } else
        fTap = std::nullopt;
    return event;
}

TouchPinch::Event TouchPinch::Cancel()
{
    Event event;
    if (fPinching)
        event = At(Kind::End);
    fFingers.clear();
    fDown = fTap = std::nullopt;
    fPinching = fSpent = false;
    return event;
}

void PadPinch::Begin(double x, double y)
{
    fState = State::Begun;
    fWaiting = fEnded = false;
    ++fQuestion; // An answer to the pinch before is not for this one.
    fStartX = fX = x;
    fStartY = fY = y;
    fFactor = fTold = 1;
}

PadPinch::Events PadPinch::Ask()
{
    fWaiting = true;
    // As much as a wheel's turn that zooms by the same factor.
    const double delta = -100 * std::log(fFactor / fTold);
    fTold = fFactor;
    return { { Kind::Ask, delta, ++fQuestion, 1, fX, fY } };
}

PadPinch::Events PadPinch::Moved(double factor, double x, double y)
{
    if (fState == State::Idle || fEnded || !Usable(factor) || !std::isfinite(x) || !std::isfinite(y))
        return {};
    fFactor = factor;
    fX = x;
    fY = y;
    if (fState == State::Zoom)
        return { { Kind::Move, 0, 0, factor, x, y } };
    if (fWaiting || fFactor == fTold)
        return {};
    if (fState == State::Begun)
        fState = State::Asked;
    return Ask();
}

PadPinch::Events PadPinch::Answered(uint32_t question, bool pageUsedIt)
{
    if (!fWaiting || question != fQuestion)
        return {};
    fWaiting = false;
    if (fState == State::Asked) {
        if (!pageUsedIt) {
            fState = State::Zoom;
            Events events { { Kind::Begin, 0, 0, 1, fStartX, fStartY }, { Kind::Move, 0, 0, fFactor, fX, fY } };
            if (fEnded) {
                events.push_back({ Kind::End, 0, 0, fFactor, fX, fY });
                fState = State::Idle;
            }
            return events;
        }
        fState = State::Page;
    }
    // The page has it now, whatever it says to the later ones.
    if (fFactor != fTold)
        return Ask();
    if (fEnded)
        fState = State::Idle;
    return {};
}

PadPinch::Events PadPinch::End()
{
    if (fState == State::Zoom) {
        fState = State::Idle;
        return { { Kind::End, 0, 0, fFactor, fX, fY } };
    }
    if (fWaiting)
        fEnded = true;
    else
        fState = State::Idle;
    return {};
}

} // namespace summit
