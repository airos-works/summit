#pragma once
// A sideways swipe over a page with two fingers on a touchpad that goes back
// or forward (#1038). The page has the swipe first: the engine tells which
// scrolling neither the page nor its scrollers used, and only a stroke of
// which nothing was used turns pages. No toolkit types; pixels, in the
// direction the front end gives them to the engine, positive x showing what
// is right.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace summit {
class HistorySwipe {
public:
    // Sideways this far it goes; before it is this far, it may still become a
    // scroll up or down.
    static constexpr double kPixels = 160, kSlop = 16;
    // Without the fingers' end, a pause is the end.
    static constexpr int64_t kPause = 300;

    struct Shown {
        int direction = 0; // -1 back, 1 forward, 0 none: no arrow
        double progress = 0; // 1: lifting the fingers now goes there
    };

    // The history of the page as the stroke starts; mirrored: the interface
    // runs from right to left, and back is to the right.
    void Begin(bool canGoBack, bool canGoForward, bool mirrored, int64_t now)
    {
        *this = {};
        fActive = true;
        fLast = now;
        fCanGoBack = canGoBack;
        fCanGoForward = canGoForward;
        fMirrored = mirrored;
    }
    // Whether the next movement needs a Begin.
    bool NeedsBegin(int64_t now) const { return !fActive || now - fLast > kPause; }

    // What to draw. Moving back lowers the progress again.
    Shown Now() const
    {
        if (!fActive || fTurned != Turned::Sideways || std::fabs(fX) < kSlop)
            return {};
        const int direction = (fX > 0) == fMirrored ? -1 : 1;
        if (!(direction < 0 ? fCanGoBack : fCanGoForward))
            return {};
        return { direction, std::min(1.0, (std::fabs(fX) - kSlop) / (kPixels - kSlop)) };
    }

    // One verdict for all the movements coalesced into one engine event.
    // A handled event vetoes the whole stroke, including the final movement.
    // Only use a timer to finish when all earlier input has a verdict.
    void Result(double dx, double dy, bool fingers, bool handled, bool pending,
        bool back, bool forward, bool mirrored, int64_t now)
    {
        if (!fingers || !std::isfinite(dx) || !std::isfinite(dy)) {
            Cancel();
            return;
        }
        if (!fPending && NeedsBegin(now)) Begin(back, forward, mirrored, now);
        fPending = pending;
        fLast = now;
        // Once the page scrolls or handles a movement it owns the stroke,
        // even if it then reaches a boundary. Ignore empty phase markers.
        if (handled && (dx || dy))
            fTurned = Turned::Never;
        if (fTurned == Turned::Never) return;
        fX += dx;
        fY += dy;
        if (fTurned == Turned::Unknown && std::hypot(fX, fY) >= kSlop)
            fTurned = std::fabs(fX) > 1.5 * std::fabs(fY) ? Turned::Sideways : Turned::Never;
    }

    // No transition or moving overlay, including with reduced motion.
    std::string Label() const
    {
        auto shown = Now();
        if (!shown.direction) return {};
        const bool left = (shown.direction < 0) != fMirrored;
        return std::string(left ? "← " : "→ ") + std::to_string(int(shown.progress * 100)) + "%";
    }

    // The fingers left, or a pause: where to go (-1, 1), or 0. Movements that
    // the system adds as the swing after it are not to be given to Result.
    int End()
    {
        const Shown shown = !fPending ? Now() : Shown { };
        Cancel();
        return shown.progress >= 1 ? shown.direction : 0;
    }
    // The page went elsewhere, another tab shows, or the window lost the
    // focus.
    void Cancel()
    {
        *this = {};
    }

private:
    enum class Turned { Unknown, Sideways, Never };
    double fX = 0, fY = 0;
    int64_t fLast = 0;
    Turned fTurned = Turned::Unknown;
    bool fPending = false;
    bool fActive = false, fCanGoBack = false, fCanGoForward = false, fMirrored = false;
};
}
