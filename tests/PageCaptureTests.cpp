// Pictures of a page (#711): what the page says, the tiles, the limits, the
// file name. The page scripts run in the engine only.
#include "core/PageCapture.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace summit::pagecapture;

int main()
{
    const auto metrics = ParseMetrics(R"({"width":1265,"height":9000.5,"viewWidth":1265,"viewHeight":600,"left":0,"top":1200.5,"inside":false})");
    CHECK(metrics && metrics->height == 9000.5 && metrics->top == 1200.5 && !metrics->scrollsInside);
    for (const char* bad : { "", "[]", "{}", R"({"width":0,"height":10,"viewWidth":10,"viewHeight":10})", R"({"width":1e300,"height":10,"viewWidth":10,"viewHeight":10})",
            R"({"width":"10","height":10,"viewWidth":10,"viewHeight":10})" })
        CHECK(!ParseMetrics(bad));

    CHECK(VisibleTile(*metrics, { }) == (Tile { 0, 1200, 1265, 601, 0 }));
    CHECK(VisibleTile({ 640, 4500, 640, 300, 0, 600, false }, { 2, 1 }) == (Tile { 0, 1200, 1280, 600, 0 }));
    // Scrolled to the end: nothing past the document.
    CHECK(VisibleTile({ 640, 900, 640, 300, 0, 600.4, false }, { }) == (Tile { 0, 600, 640, 300, 0 }));

    // Every row once, at 1x, 2x and between, with and without zoom.
    for (double scale : { 1., 1.25, 1.5, 2., 3. })
        for (double zoom : { 1., .8, 1.5 })
            for (double height : { 1., 599., 4096., 4097., 6001. }) {
                const Metrics page { 800, height, 800, 600, 0, 0, false };
                const auto plan = PlanFullPage(page, { zoom, scale });
                int row = 0, y = 0;
                bool meet = !plan.tiles.empty() && !plan.tooTall && plan.percent == 100;
                for (const auto& tile : plan.tiles) {
                    meet &= tile.pixelY == row && tile.y == y && tile.width == plan.tiles[0].width && tile.height * scale <= 4096;
                    y += tile.height;
                    row = static_cast<int>(y * scale + .5);
                }
                CHECK(meet && row == plan.pixelHeight && y >= height * zoom - .02 && y < height * zoom + 1 && Message(plan).empty());
            }
    // Too tall: by the picture's side, or by its size.
    auto plan = PlanFullPage({ 1000, 64000, 1000, 600, 0, 0, false }, { });
    CHECK(plan.tooTall && plan.pixelHeight <= 32000 && plan.pixelHeight > 27000 && plan.tiles.back().y + plan.tiles.back().height == plan.pixelHeight);
    CHECK(Message(plan) == "This page is too tall to capture whole. Capture its first " + std::to_string(plan.percent) + " %?" && plan.percent > 40 && plan.percent <= 50);
    plan = PlanFullPage({ 1280, 15000, 1280, 600, 0, 0, false }, { 1, 2 }, { 40'000'000 });
    CHECK(plan.tooTall && int64_t(plan.pixelWidth) * plan.pixelHeight <= 40'000'000 && plan.pixelWidth == 2560);
    CHECK(!PlanFullPage({ 1280, 15000, 1280, 600, 0, 0, false }, { 1, 2 }).tooTall);
    plan = PlanFullPage({ 100000, 500, 1280, 600, 0, 0, false }, { });
    CHECK(plan.pixelWidth == 32000 && !plan.tiles.empty());
    CHECK(PlanFullPage({ }, { }).tiles.empty() && Message(PlanFullPage({ }, { })) == "This page cannot be captured.");

    auto area = ParseArea(R"({"state":"taken","x":10.4,"y":700,"width":99.8,"height":50})");
    CHECK(area.state == Area::State::Taken && AreaTile(area, *metrics, { }) == (Tile { 10, 700, 101, 50, 0 }));
    CHECK(AreaTile(area, *metrics, { 2, 1 }) == (Tile { 20, 1400, 201, 100, 0 }));
    CHECK(ParseArea(R"({"state":"picking"})").state == Area::State::Picking);
    for (const char* none : { "", "{}", R"({"state":"cancelled"})", R"({"state":"taken"})", R"({"state":"taken","x":0,"y":0,"width":1e9,"height":5})" })
        CHECK(ParseArea(none).state == Area::State::Cancelled);

    std::tm when { };
    when.tm_year = 126; when.tm_mon = 11; when.tm_mday = 22; when.tm_hour = 14; when.tm_min = 3; when.tm_sec = 9;
    const std::string tail = " 2026-12-22 at 14.03.09.png";
    CHECK(FileName("A page: <news>/\"today\"?", "https://a.example/", when) == "A page news today" + tail);
    CHECK(FileName(" ..hidden. ", "https://a.example/", when) == "hidden" + tail && FileName("tab\tand\nline", "", when) == "tab and line" + tail);
    CHECK(FileName("", "https://www.a.example:80/x", when) == "www.a.example" + tail && FileName("", "file:///etc/x", when) == "Page" + tail);
    CHECK(FileName("a\xe2\x80\xaegnp.exe", "", when) == "agnp.exe" + tail && FileName("日本 \xff", "", when) == "日本 \xef\xbf\xbd" + tail);
    std::string longTitle;
    for (int i = 0; i < 100; ++i) longTitle += "é";
    CHECK(FileName(longTitle, "", when).size() == 110 + tail.size());
    if (!failures) std::puts("page capture: ok");
    return failures != 0;
}
