// Bookmark icon cache and WebKit's premultiplied BGRA rows (#590).
#include "core/BookmarkIcons.h"
#include <cstdlib>
#include <iostream>

using namespace summit;

static void Check(bool value, const char* label)
{
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

static std::string URL(size_t i) { return "https://example.test/" + std::to_string(i); }
static BGRAIcon Pixel(uint8_t blue) { return { 1, 1, 4, { blue, 0, 0, 255 } }; }

int main()
{
    // The last row need not have trailing padding. Keep premultiplied
    // channels premultiplied when averaging partially transparent pixels.
    const uint8_t data[] = { 80, 0, 0, 128, 0, 0, 0, 0, 255, 255, 255, 255,
        0, 0, 0, 0, 0, 0, 40, 64 };
    auto icon = FitIcon(data, sizeof(data), 2, 2, 12, 1);
    Check(icon.pixels == std::vector<uint8_t>({ 20, 0, 10, 48 }), "premultiplied average");
    icon = FitIcon(data, sizeof(data), 2, 2, 12, 32);
    Check(icon.stride == 8 && icon.pixels.size() == 16 && icon.pixels.back() == 64, "strip padding without upscaling");
    Check(FitIcon(data, sizeof(data) - 1, 2, 2, 12, 1).empty(), "short buffer");
    Check(FitIcon(data, sizeof(data), 2, 2, 7, 1).empty(), "short row");
    Check(FitIcon(data, sizeof(data), 2, 2, SIZE_MAX, 1).empty(), "overflowing stride");
    const std::vector<uint8_t> large(512 * 256 * 4, 255);
    icon = FitIcon(large.data(), large.size(), 512, 256, 512 * 4, BookmarkIcons::kSize);
    Check(icon.width == 32 && icon.height == 32 && icon.pixels.size() == 4096
        && !icon.pixels.front() && icon.pixels[32 * 4 * 8] == 255, "fit and centre large icon");

    BookmarkIcons cache;
    BookmarkNode bar;
    for (auto url : { "", "javascript:void(0)", "place:sort=1", "about:blank" })
        bar.children.emplace_back().url = url;
    for (size_t i = 0; i < 2200; ++i)
        bar.children.emplace_back().url = URL(i);
    std::vector<BookmarkIcons::Request> requests;
    while (auto request = cache.Next(bar))
        requests.push_back(*request);
    Check(requests.size() == BookmarkIcons::kInFlight && requests.front().url == URL(0), "eligible and bounded");
    auto held = cache.Finish(requests[1], Pixel(42));
    for (size_t i = 2; i < requests.size(); ++i)
        cache.Finish(requests[i], {});
    size_t count = requests.size();
    while (auto request = cache.Next(bar)) {
        ++count;
        cache.Finish(*request, Pixel(50));
    }
    Check(count == 2200 && cache.Find(URL(2199)), "still serving a large bar");
    Check(held && held->pixels[0] == 42 && !cache.Find(URL(1)), "owned icon outlives eviction");
    Check(!cache.Find(URL(2199 - BookmarkIcons::kEntries)) && cache.Find(URL(2200 - BookmarkIcons::kEntries)), "entry bound");

    bar.children.resize(3);
    bar.children[0].url = URL(0);
    bar.children[1].url = URL(0);
    bar.children[2].url = URL(1);
    cache.Restart();
    auto retry = cache.Next(bar);
    Check(retry && retry->url == URL(0), "evicted pending URL tried again");
    Check(!cache.Finish(requests[0], Pixel(10)) && !cache.Find(URL(0)), "late result ignored");
    auto miss = cache.Next(bar);
    Check(miss && miss->url == URL(1) && !cache.Next(bar), "duplicate pending request skipped");
    cache.Finish(*miss, {});
    cache.Restart();
    Check(!cache.Next(bar), "miss and pending both cached");
    Check(cache.Fill(URL(0), Pixel(99)) && !cache.Finish(*retry, Pixel(23))
        && cache.Find(URL(0))->pixels.front() == 99, "page beats stale database result");
    Check(cache.Fill(URL(1), icon) && !cache.Fill(URL(2), icon), "fill a miss but skip unrelated pages");

    BookmarkIcons recent;
    bar.children.clear();
    for (size_t i = 0; i < BookmarkIcons::kEntries; ++i)
        bar.children.emplace_back().url = URL(i);
    while (auto request = recent.Next(bar))
        recent.Finish(*request, Pixel(0));
    Check(!!recent.Find(URL(0)), "touch the oldest resident");
    bar.children.emplace_back().url = URL(2200);
    auto added = recent.Next(bar);
    Check(added.has_value(), "admit another page");
    recent.Finish(*added, {});
    Check(recent.Find(URL(0)) && !recent.Find(URL(1)), "recently used entry retained");
    auto filled = recent.Fill(URL(2200), { 512, 256, 512 * 4, large });
    Check(filled && filled->pixels.size() == 4096, "live page fills a miss at bar size");

    bar.children.clear();
    for (size_t i = 0; i < 10; ++i)
        bar.children.emplace_back().url = URL(i) + std::string(60000, 'a');
    cache.Restart();
    while (auto request = cache.Next(bar))
        cache.Finish(*request, Pixel(0));
    Check(!cache.Find(bar.children[5].url) && cache.Find(bar.children[6].url), "key byte bound");
}
