// History's window of visits and the requests from the built-in page (#594).
#include "core/InternalPages.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iostream>

using namespace summit;

static void Check(bool test, const char* what)
{
    if (test) return;
    std::cerr << "FAIL " << what << '\n';
    std::exit(1);
}

// Compare every page with a full stable sort. Interleave visits across
// containers, including ties and old profiles with unsorted earlier days.
static void CheckPagination()
{
    std::vector<PageRecord> left, right;
    struct Row {
        uint32_t container;
        std::string url;
        int64_t time;
    };
    std::vector<Row> rows;
    for (uint32_t id : { 7, 3 }) {
        auto& history = id == 7 ? left : right;
        for (int i = 0; i < 300; ++i) {
            auto& page = history.emplace_back();
            page.url = "https://example.test/" + std::to_string(i);
            page.title = "Test";
            page.visited = i * 60;
            page.earlier = { i, 200 + i, 120 + i };
            rows.push_back({ id, page.url, page.visited });
            for (auto time : page.earlier) rows.push_back({ id, page.url, time });
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.time > b.time; });
    const std::vector<HistorySource> sources { { 7, {}, {}, &left }, { 3, {}, {}, &right } };
    for (size_t start = 0; start < rows.size(); start += kHistoryPageSize) {
        auto page = SelectHistoryOf(sources, {start, "test"});
        Check(page.total == rows.size() && page.start == start && page.rows.size() == kHistoryPageSize
            && page.containers.size() == page.rows.size(), "full page across containers");
        for (size_t i = 0; i < page.rows.size(); ++i) {
            const auto& row = rows[start + i];
            Check(page.rows[i].visited == row.time && page.rows[i].url == row.url && page.containers[i] == row.container,
                "pagination agrees with stable chronological order");
        }
    }
    auto last = SelectHistoryOf(sources, {SIZE_MAX, {}});
    Check(last.start == rows.size() - kHistoryPageSize && last.rows.back().visited == 0, "a very large offset clamps to the end");
}

int main()
{
#ifdef _WIN32
    _putenv_s("TZ", "UTC0");
    _tzset();
#else
    setenv("TZ", "UTC", 1);
    tzset();
#endif
    CheckPagination();
    // Minute zero must be distinguished from an empty cache entry. A
    // later collision must compare the minute before using the old answer.
    std::vector<PageRecord> times { { "https://a.test/", "", 1 }, { "https://b.test/", "", 257 * 60 },
        { "https://c.test/", "", 59 }, { "https://d.test/", "", 0 } };
    const auto midnight = SelectHistoryPage(times, {0, "00:00"});
    Check(midnight.total == 2 && midnight.rows[0].visited == 59 && midnight.rows[1].visited == 1, "recheck clock matches after eviction");

    constexpr int64_t now = 1797000000;
    std::vector<PageRecord> history;
    for (int i = 0; i < 2000; ++i) {
        PageRecord page{"https://site" + std::to_string(i) + ".example/post", "Article " + std::to_string(i), now - i};
        for (size_t day = 1; day <= kMaxEarlierVisits; ++day) page.earlier.push_back(page.visited - day * 86400);
        history.push_back(std::move(page));
    }
    size_t calls = 0;
    const auto html = RenderHistoryPage(history, now, [&](const std::string&) {
        ++calls;
        return std::string();
    });
    Check(calls == kHistoryPageSize && html.size() < 50000 && html.find("site100.example") == std::string::npos,
        "first document and icon work are bounded");

    const std::string text = "<p title=\"a\">\r\nx & y\n";
    const auto source = RenderSourcePage("https://a.example/?a&b", &text);
    Check(source.find("<li>&lt;p title=&quot;a&quot;&gt;</li>\n<li>x &amp; y</li>\n</ol>") != std::string::npos
        && source.find("2 lines") != std::string::npos && source.find("https://a.example/?a&amp;b") != std::string::npos,
        "a page's source is shown as text, by line");
    Check(RenderSourcePage({}, nullptr).find("no longer kept") != std::string::npos, "a source that is gone says so");
    Check(html.find("data-total=\"122000\"") != std::string::npos && html.find("data-start=\"100\"") != std::string::npos
        && html.find("Today") != std::string::npos, "full count and next page");
    Check(html.find("default-src 'none'") != std::string::npos && html.find("script-src 'nonce-") != std::string::npos
        && html.find("<script>") == std::string::npos, "page policy and no untrusted scripts");
    auto other = SelectHistoryPage(history, {2000, {}});
    Check(other.rows.size() == kHistoryPageSize && other.rows.front().url == history.front().url
        && other.rows.front().visited == now - 86400 && other.rows.back().visited == now - 86400 - 99
        && RenderHistoryResults(other, now, {}).find("Yesterday") != std::string::npos, "next day in order");
    auto end = SelectHistoryPage(history, {122000, {}});
    Check(end.start == 121900 && end.rows.back().url == history.back().url
        && end.rows.back().visited == history.back().earlier.back(), "clamp to last page after deletion");
    Check(SelectHistoryPage(history, {99, {}}).start == 0, "align the offset before rendering page links");
    auto query = ParseHistoryPageQuery("0\nSiTe1999.ExAmPlE");
    Check(query && query->start == 0 && query->filter == "SiTe1999.ExAmPlE", "parse a search");
    auto hits = SelectHistoryPage(history, *query);
    Check(hits.total == 61 && hits.rows.size() == 61 && hits.rows.front().visited == history.back().visited
        && hits.rows.back().visited == history.back().earlier.back(), "all visits to an initially unseen URL");
    Check(SelectHistoryPage(history, {100, "aRTiCle 19"}).start == 100, "second page of title results");
    Check(RenderHistoryResults(SelectHistoryPage(history, {0, "no matches"}), now, {}).find("Nothing matches") != std::string::npos,
        "empty search results");
    for (auto request : {"", "1", "-100\n", "10\n", "100x\n", "10000000000000000000000000\n", "\ntext"})
        Check(!ParseHistoryPageQuery(request), "reject malformed offset");
    Check(!ParseHistoryPageQuery("0\n" + std::string(65537, 'x')), "oversized search");

    // A newer match at the end must displace a full page of older hits.
    std::reverse(history.begin(), history.end());
    auto newest = SelectHistoryPage(history, {0, "Article"});
    Check(newest.total == 122000 && newest.rows.size() == kHistoryPageSize, "count all search results");
    for (size_t i = 0; i < newest.rows.size(); ++i)
        Check(newest.rows[i].visited == now - int64_t(i), "select newest across the whole profile");

    // An earlier visit can also outrank the oldest row in a full heap.
    history.back().earlier = {now - 2};
    newest = SelectHistoryPage(history);
    Check(newest.rows[2].visited == now - 2 && newest.rows[3].visited == now - 2
        && newest.rows[3].url == history.back().url, "select and order an earlier visit tied with another URL");

    std::vector<PageRecord> ties;
    for (size_t i = 0; i < 220; ++i) ties.push_back({"https://t.test/" + std::to_string(i), "Equal", 1710043200});
    ties.push_back({"javascript:ignored", "<script>alert('x')</script>"});
    ties.push_back({"https://quote.test/\"&", "Quote"});
    auto first = SelectHistoryPage(ties, {0, "04:00"});
    Check(first.total == 220 && first.rows.size() == kHistoryPageSize && first.rows.front().url == ties[0].url
        && first.rows.back().url == ties[99].url, "first page keeps profile order across tied clock matches");
    auto final = SelectHistoryPage(ties, {200, {}});
    Check(final.total == 222 && final.rows.size() == 22 && final.rows.front().url == "https://t.test/200"
        && final.rows[19].url == "https://t.test/219", "stable ties, untimed entries last");
    const auto fragment = RenderHistoryResults(final, now, {});
    Check(fragment.find("Earlier") != std::string::npos && fragment.find("href=\"javascript:") == std::string::npos
        && fragment.find("&lt;script&gt;") != std::string::npos && fragment.find("&quot;&amp;") != std::string::npos,
        "later pages escape labels and addresses and omit links for unsupported schemes");
    Check(SelectHistoryPage(ties, {0, "04:00"}).total == 220, "search local time");
    const auto middle = RenderHistoryResults(SelectHistoryPage(ties, {100, {}}), now, {});
    Check(middle.find("data-start=\"0\">Newer") != std::string::npos
        && middle.find("data-start=\"200\">Older") != std::string::npos, "both directions on a middle page");
    Check(SelectHistoryPage({}, {100, "Equal"}).rows.empty(), "cleared while filtering");

    // With containers that have a history of their own (#1318).
    const std::vector<PageRecord> shared { { "https://both.test/", "Both", now - 5 }, { "https://shared.test/", "Shared", now - 20 } },
        work { { "https://both.test/", "Both", now - 10 }, { "https://work.test/", "Work page", now } }, play;
    const std::vector<HistorySource> sources { { 0, {}, {}, &shared }, { 2, "Work \"<&", "#ff9f00", &work }, { 7, "Play", "url(x)", &play } };
    auto all = SelectHistoryOf(sources);
    Check(all.total == 4 && all.rows[0].url == "https://work.test/" && all.rows[1].url == "https://both.test/"
        && all.containers == std::vector<uint32_t> { 2, 0, 2, 0 } && all.sources.size() == 3 && !all.container, "one list, each with where it is from");
    const auto listed = RenderHistoryDocument(all, now, {});
    Check(listed.find("<select id=\"source\"") != std::string::npos && listed.find("<option value=\"0\">Shared history") != std::string::npos
        && listed.find("<span class=\"name\">Work &quot;&lt;&amp;</span>") != std::string::npos && listed.find("style=\"background:#ff9f00\"") != std::string::npos
        && listed.find("url(x)") == std::string::npos, "the choice, and each row's container by name and color");
    query = ParseHistoryPageQuery("0 2\nboth");
    Check(query && query->container == 2u && query->filter == "both", "ask for one");
    auto one = SelectHistoryOf(sources, *query);
    Check(one.total == 1 && one.rows[0].visited == now - 10 && one.container == 2u && one.sources.size() == 3, "only its pages");
    Check(SelectHistoryOf(sources, *ParseHistoryPageQuery("0 0\n")).total == 2, "the profile's alone");
    Check(SelectHistoryOf(sources, *ParseHistoryPageQuery("0 7\n")).total == 0, "an empty one is empty");
    Check(SelectHistoryOf(sources, *ParseHistoryPageQuery("0 9\n")).total == 4, "one that is gone: all");
    for (auto request : {"0 \n", "0 x\n", "0 -1\n", "0  2\n", "0 2 3\n", "0 99999999999\n"})
        Check(!ParseHistoryPageQuery(request), "reject a malformed container");
    const auto plain = RenderHistoryDocument(SelectHistoryPage(shared), now, {});
    Check(plain.find("id=\"source\"") == std::string::npos && plain.find("class=\"dot\"") == std::string::npos, "none of it without them");
}
