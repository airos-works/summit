#include "../engine/windows/platform/PlaybackQualityWin.h"
#include <cstdio>

using SummitMedia::PlaybackQuality;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #test); return 1; } } while (false)

int main()
{
    auto smooth = [](double rate, double now = 3) { return PlaybackQuality::smooth(1, 1920, 1080, rate, now); };
    {
        PlaybackQuality quality;
        quality.observe(1, 1920, 1080, 0, 1, 0, 0);
        quality.observe(1, 1920, 1080, 1000000, 61, 44, 1);
        CHECK(smooth(60));
        quality.observe(1, 1920, 1080, 2000000, 121, 88, 2);
        CHECK(!smooth(60));
        CHECK(!smooth(59.94));
        CHECK(smooth(30));
        CHECK(PlaybackQuality::smooth(1, 1280, 720, 60, 3));
        CHECK(PlaybackQuality::smooth(2, 1920, 1080, 60, 3));
        CHECK(smooth(60, 9));
        quality.observe(1, 1920, 1080, 4000000, 241, 90, 4);
        CHECK(smooth(60, 4));
        quality.observe(1, 1920, 1080, 6000000, 361, 180, 6);
        CHECK(!smooth(60, 6));
        quality.reset();
        CHECK(smooth(60, 6));
        quality.observe(1, 1920, 1080, 0, 362, 180, 7);
        quality.observe(1, 1920, 1080, 2000000, 482, 270, 9);
        CHECK(!smooth(60, 9));
    }
    CHECK(smooth(60, 10));
}
