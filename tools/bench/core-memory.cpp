// Peak and retained C++ allocation requests in the shared browser core.
// Run this single-threaded benchmark by itself. See docs/performance.md.
#include "core/ContentBlocker.h"
#include "core/InternalPages.h"
#include "core/Profile.h"
#include "TestPosix.h"
#include <algorithm>
#include <fstream>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <new>

namespace {
struct alignas(std::max_align_t) Header {
    size_t bytes;
};
size_t live, peak, baseline;

void Start()
{
    baseline = peak = live;
}

void Report(const char* operation)
{
    std::printf("%s: %zu peak bytes, %zu retained bytes\n", operation, peak - baseline, live - baseline);
}
}

// Count ordinary allocations only. The header, allocator overhead, aligned
// allocations and direct calls to malloc are outside the measurement.
void* operator new(size_t bytes)
{
    if (bytes > std::numeric_limits<size_t>::max() - sizeof(Header)) throw std::bad_alloc();
    auto* header = static_cast<Header*>(std::malloc(sizeof(Header) + bytes));
    if (!header) throw std::bad_alloc();
    header->bytes = bytes;
    live += bytes;
    peak = std::max(peak, live);
    return header + 1;
}

void operator delete(void* pointer) noexcept
{
    if (!pointer) return;
    auto* header = static_cast<Header*>(pointer) - 1;
    live -= header->bytes;
    std::free(header);
}

void operator delete(void* pointer, size_t) noexcept
{
    ::operator delete(pointer);
}

namespace {
using namespace summit;

void Sessions(size_t bytes, const std::filesystem::path& path)
{
    Profile profile;
    auto& window = profile.windows.emplace_back();
    for (int i = 0; i < 100; ++i) {
        PageRecord tab {"https://example.test/page/" + std::to_string(i), "Page " + std::to_string(i)};
        tab.sessionState.assign(bytes, char(i));
        window.tabs.push_back(std::move(tab));
    }
    std::printf("100 tabs with %zu bytes each\n", bytes);
    Start();
    const auto data = profile.Serialize();
    Report("Serialize including output");
    std::printf("Profile file: %zu bytes\n", data.size());
    {
        std::ofstream(path, std::ios::binary) << data;
        std::string error;
        Start();
        const auto loaded = Profile::Load(path, error);
        Report("Load including restored windows");
        if (!error.empty() || loaded.windows.size() != 1 || loaded.windows.front().tabs.size() != 100)
            throw std::runtime_error("Session load failed: " + error);
        size_t capacity = 0;
        for (const auto& tab : loaded.windows.front().tabs) capacity += tab.sessionState.capacity();
        std::printf("Restored lists: %zu bytes of string capacity including inline storage\n", capacity);
    }
    profile.RecordClosedSession(std::move(window.tabs), true, 0);
    profile.windows.clear();
    size_t retained = 0;
    for (const auto& tab : profile.closedSessions.front().tabs) retained += tab.sessionState.size();
    std::printf("Closed window: %zu bytes of back/forward lists\n", retained);
    profile.ForgetSiteHistory("unrelated.test");
    size_t capacity = 0;
    for (const auto& tab : profile.closedSessions.front().tabs) capacity += tab.sessionState.capacity();
    std::printf("After forgetting: %zu bytes of string capacity including inline storage\n", capacity);
}

void History()
{
    std::vector<PageRecord> history;
    for (int i = 0; i < 2000; ++i) {
        PageRecord page {"https://site" + std::to_string(i) + ".example/post", "Article " + std::to_string(i), 1797000000 - i};
        for (size_t day = 1; day <= kMaxEarlierVisits; ++day) page.earlier.push_back(page.visited - day * 86400);
        history.push_back(std::move(page));
    }
    for (size_t start : {0, 100, 2000}) for (const char* filter : {"", "article", "04:00"}) {
        std::printf("Offset %zu, filter '%s'\n", start, filter);
        Start();
        const auto page = SelectHistoryPage(history, {start, filter});
        Report(*filter ? "History search" : "History");
        std::printf("%zu rows of %zu visits\n", page.rows.size(), page.total);
    }
}

void HostRules()
{
    std::string ads, privacy;
    for (int i = 0; i < 240000; ++i) {
        const std::string rule = "||ad" + std::to_string(i) + ".example^$doc\n";
        ads += rule;
        if (!(i % 4)) privacy += rule;
    }
    const std::vector<std::pair<std::string, std::string_view>> lists { { "ads", ads }, { "privacy", privacy } };
    contentblocker::HostIndex index;
    Start();
    index.Build(lists);
    Report("HostIndex");
    if (index.size() != 300000) throw std::runtime_error("Unexpected host count");
}

void PageRules()
{
    // Match the large DocumentBlocks fixture in ContentBlockerTests.
    std::string big, hosts;
    for (int i = 0; i < 230000; ++i) big += "||h" + std::to_string(i % 40000) + ".example/p" + std::to_string(i) + "^$all\n";
    for (int i = 0; i < 3300; ++i) hosts += "||bad" + std::to_string(i) + ".example^$doc\n";
    for (int i = 0; i < 150; ++i) hosts += "/c" + std::to_string(i) + "/*?id=*&z=$doc\n";
    contentblocker::DocumentBlocks blocks;
    Start();
    blocks.Build({{"badware", hosts}, {"urlhaus", big}});
    Report("DocumentBlocks");
    std::printf("%zu hosts and %zu patterns\n", blocks.Hosts(), blocks.Patterns());
}
}

int main()
{
    const std::filesystem::path directory = summit::MakeTestFolder("summit-memory");
    if (directory.empty()) return 1;
    Sessions(4096, directory / "profile.json");
    Sessions(summit::kMaxTabSessionState, directory / "profile.json");
    std::filesystem::remove_all(directory);
    History();
    HostRules();
    PageRules();
}
