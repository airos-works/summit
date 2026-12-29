#pragma once
// Pulling a page down at its top to load it again (#969). The engine reports
// a drag of the finger only when the page neither takes it nor can scroll;
// these are the marks and what the sign shows. No toolkit types
// (docs/android.md, "Pull to reload").
#include <algorithm>
#include <cmath>

namespace summit {

// Density-independent pixels that the finger goes: from here on the page
// loads again when the finger leaves, and up to here nothing shows, so that a
// tap or a drag that turns into something else has no sign.
inline constexpr double kPullReloads = 120, kPullStarts = 12;
// Where the sign rests at the mark and how far it follows beyond it.
inline constexpr double kPullRest = 64, kPullFollows = 24;

struct PullPage {
    bool enabled = true; // Profile::pullToReload
    bool fullScreen = false;
    bool selectingText = false;
    bool reloading = false; // by an earlier pull
};

// Asked when a drag starts; one that may not pull stays so until it ends.
inline bool MayPullToReload(const PullPage& page)
{
    return page.enabled && !page.fullScreen && !page.selectingText && !page.reloading;
}

// How far the sign is out: 0 for none, kPullRest at the mark.
inline double PullSign(double distance)
{
    if (!(distance > kPullStarts))
        return 0;
    if (distance <= kPullReloads)
        return kPullRest * (distance - kPullStarts) / (kPullReloads - kPullStarts);
    return kPullRest + kPullFollows * (1 - std::exp((kPullReloads - distance) / kPullReloads));
}

inline bool PullReloads(double distance)
{
    return distance >= kPullReloads;
}

} // namespace summit
