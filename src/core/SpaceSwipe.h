#pragma once
// A sideways swipe over the tab sidebar that goes to the next or previous
// space (#685): two fingers on a touchpad, in pixels, or a tilted wheel, in
// notches. One space per swipe; a swipe that starts up or down scrolls the
// tabs until the fingers leave. No toolkit types (docs/spaces.md).
#include <cmath>
#include <cstdint>

namespace summit {
class SpaceSwipe {
public:
    static constexpr double kPixels = 40;
    static constexpr int64_t kPause = 300, kWheelPause = 450;

    // A scroll by dx, dy at now (ms); positive dx shows what is right. The
    // direction to switch in (-1 or 1), or 0.
    int Moved(double dx, double dy, bool fingers, int64_t now)
    {
        if (now - fLast > kPause)
            Ended();
        fLast = now;
        if (!fingers) {
            if (std::fabs(dx) <= std::fabs(dy))
                return 0;
            fX += dx;
            if (std::fabs(fX) < 1 || now - fSwitched < kWheelPause)
                return 0;
            fSwitched = now;
            return Take();
        }
        // A first event without its source counts as a wheel's: no second
        // switch for its swipe.
        if (fDone || now - fSwitched < kPause)
            return 0;
        fX += dx;
        fY += dy;
        if (std::fabs(fY) > 12 && std::fabs(fY) > std::fabs(fX))
            fDone = true;
        if (fDone || std::fabs(fX) < kPixels)
            return 0;
        fDone = true;
        return Take();
    }
    // Whether the current swipe is sideways: the tabs do not scroll with it.
    bool Sideways() const { return std::fabs(fX) > std::fabs(fY) || fTaken; }
    void Ended()
    {
        fX = fY = 0;
        fDone = fTaken = false;
    }

private:
    int Take()
    {
        const int direction = fX > 0 ? 1 : -1;
        fX = 0;
        fTaken = true;
        return direction;
    }
    double fX = 0, fY = 0;
    int64_t fLast = -100000, fSwitched = -100000;
    bool fDone = false, fTaken = false;
};
}
