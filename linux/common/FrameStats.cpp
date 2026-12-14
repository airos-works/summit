// Summit for Linux: frame history per page view (FrameStats.h).
#include "common/FrameStats.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <glib.h>
#include <unordered_map>

namespace summit::desktop::frames {

using summit::mcp::Json;

namespace {

// A minute of frames at a 144 Hz display, and no more.
constexpr size_t kMaxFrames = 8640;
constexpr int64_t kKeepMicros = 60 * G_USEC_PER_SEC;

struct Frame {
    int64_t time = 0; // monotonic µs
    int64_t queueDelay = 0;
};

struct History {
    std::deque<Frame> frames;
    uint64_t total = 0;
    bool waiting = false; // the last frame is not on screen yet
};

std::unordered_map<WPEView*, History>& Histories()
{
    static std::unordered_map<WPEView*, History> histories;
    return histories;
}

std::function<bool(WPEView*, Picture&)>& Grabber()
{
    static std::function<bool(WPEView*, Picture&)> grabber;
    return grabber;
}

double Milliseconds(int64_t micros)
{
    return std::round(double(micros) / 100.0) / 10.0;
}

} // namespace

void Delivered(WPEView* view)
{
    if (!view)
        return;
    History& history = Histories()[view];
    const int64_t now = g_get_monotonic_time();
    history.frames.push_back({ now, 0 });
    history.waiting = true;
    ++history.total;
    while (history.frames.size() > kMaxFrames || (!history.frames.empty() && now - history.frames.front().time > kKeepMicros))
        history.frames.pop_front();
}

void Shown(WPEView* view)
{
    auto found = Histories().find(view);
    if (found == Histories().end() || !found->second.waiting || found->second.frames.empty())
        return;
    found->second.waiting = false;
    Frame& last = found->second.frames.back();
    last.queueDelay = g_get_monotonic_time() - last.time;
}

void Forget(WPEView* view)
{
    Histories().erase(view);
}

Json Report(WPEView* view, double seconds)
{
    Json report = Json::object();
    report["total"] = 0;
    report["direct"] = 0;
    auto found = Histories().find(view);
    if (found == Histories().end())
        return report;
    const History& history = found->second;
    report["total"] = history.total;
    if (history.frames.empty())
        return report;
    const int64_t now = g_get_monotonic_time();
    report["lastFrameAgoMs"] = Milliseconds(now - history.frames.back().time);
    const int64_t window = static_cast<int64_t>(seconds * G_USEC_PER_SEC);
    std::vector<int64_t> recent, gaps;
    int64_t queueMax = 0;
    for (const Frame& frame : history.frames) {
        if (now - frame.time > window)
            continue;
        recent.push_back(frame.time);
        queueMax = std::max(queueMax, frame.queueDelay);
    }
    for (size_t i = 1; i < recent.size(); ++i)
        gaps.push_back(recent[i] - recent[i - 1]);
    report["windowSeconds"] = seconds;
    report["frames"] = recent.size();
    report["fps"] = recent.size() / seconds;
    if (!gaps.empty()) {
        std::vector<int64_t> sorted = gaps;
        std::sort(sorted.begin(), sorted.end());
        report["gapMedianMs"] = Milliseconds(sorted[sorted.size() / 2]);
        report["gapP95Ms"] = Milliseconds(sorted[std::min(sorted.size() - 1, sorted.size() * 95 / 100)]);
        report["gapMaxMs"] = Milliseconds(sorted.back());
        report["gapsOver33Ms"] = std::count_if(gaps.begin(), gaps.end(), [](int64_t gap) { return gap > 33333; });
        report["gapsOver50Ms"] = std::count_if(gaps.begin(), gaps.end(), [](int64_t gap) { return gap > 50000; });
        report["gapsOver100Ms"] = std::count_if(gaps.begin(), gaps.end(), [](int64_t gap) { return gap > 100000; });
        // The longest gaps, with how long ago they ended.
        std::vector<size_t> order(gaps.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return gaps[a] > gaps[b]; });
        Json longest = Json::array();
        for (size_t i = 0; i < order.size() && i < 5; ++i)
            longest.push_back({ { "gapMs", Milliseconds(gaps[order[i]]) }, { "endedAgoMs", Milliseconds(now - recent[order[i] + 1]) } });
        report["longestGaps"] = longest;
    }
    if (queueMax > 0)
        report["windowQueueMaxMs"] = Milliseconds(queueMax);
    return report;
}

void SetGrabber(std::function<bool(WPEView*, Picture&)> grabber)
{
    Grabber() = std::move(grabber);
}

bool Grab(WPEView* view, Picture& picture)
{
    return view && Grabber() && Grabber()(view, picture) && picture.width > 0 && picture.height > 0
        && picture.pixels.size() >= static_cast<size_t>(picture.stride) * picture.height;
}

} // namespace summit::desktop::frames
