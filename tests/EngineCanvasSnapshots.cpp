// Recovery copies for the texture-backed WebGL and worker paths (#475).
#include "config.h"
#include "CanvasSnapshotDelaySummit.h"

#include <cmath>
#include <cstdio>

using WebCore::CanvasSnapshotDelaySummit;

static bool closeTo(double a, double b)
{
    return std::abs(a - b) < 0.000001;
}

static bool checkCadence(double seconds, double expected)
{
    CanvasSnapshotDelaySummit delay;
    double now = 1000;
    for (unsigned i = 0; i < 90; ++i) {
        delay.didPresent(now);
        if (delay.remaining(now + seconds - 0.001) <= 0)
            return false;
        now += seconds;
    }
    now -= seconds;
    return closeTo(delay.remaining(now), expected)
        && closeTo(delay.remaining(now + expected - 0.005), 0.005)
        && !delay.remaining(now + expected + 0.001);
}

static bool checkInterleavedFrames()
{
    CanvasSnapshotDelaySummit delay;
    double now = 100;
    for (unsigned i = 0; i < 90; ++i) {
        // One longer interval every other frame. The interval following
        // the long one is short, but the next gap will be long again.
        double interval = (i % 2 ? 2. : 1.) / 60;
        delay.didPresent(now);
        if (delay.remaining(now + interval) < 0.001)
            return false;
        now += interval;
    }
    // A timer for an earlier frame wakes late. Only the time left
    // since the newest presentation should contribute to its wait.
    delay.didPresent(now);
    const double next = now + 0.018;
    delay.didPresent(next);
    if (!closeTo(delay.remaining(next + 0.009), delay.remaining(next) - 0.009))
        return false;
    delay.finish();
    return !delay.observing() && !delay.remaining(next);
}

int main()
{
    CanvasSnapshotDelaySummit delay;
    if (delay.observing() || delay.remaining(0))
        return 1;
    delay.didPresent(0);
    if (!delay.observing() || !closeTo(delay.remaining(0), 0.100))
        return 1;
    if (!checkCadence(1. / 120, 0.025) || !checkCadence(1. / 60, 0.025)
        || !checkCadence(1. / 30, 0.050) || !checkCadence(1. / 24, 0.0625)
        || !checkCadence(1. / 10, 0.100) || !checkInterleavedFrames())
        return 1;
    std::puts("Canvas snapshot deadlines passed");
    return 0;
}
