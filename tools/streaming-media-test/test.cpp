#include "StreamingMediaIOHaiku.h"
#include <curl/curl.h>
#include <string>
#include <chrono>
#include <cstdio>
#include <future>
#include <vector>
using namespace WebCore;
static uint8_t expected(off_t i) { return uint8_t((i * 2654435761u) >> 13); }
// Exercise the chunk store on the host. On air/OS the page's media loader
// supplies these callbacks from its network process.
struct Transfer {
    StreamingMediaIO::Headers headers;
    StreamingMediaIO::Data data;
    StreamingMediaIO::Cancelled cancelled;
    off_t offset { 0 };
    off_t total { -1 };
    long status { 0 };
};

static size_t header(char* line, size_t unit, size_t count, void* user)
{
    auto& transfer = *static_cast<Transfer*>(user);
    std::string value(line, unit * count);
    long long size, first, last;
    if (sscanf(value.c_str(), "HTTP/%*s %ld", &transfer.status) == 1) {
        transfer.total = -1;
        transfer.offset = 0;
    } else if (sscanf(value.c_str(), "Content-Range: bytes %lld-%lld/%lld", &first, &last, &size) == 3) {
        transfer.offset = first;
        transfer.total = size;
    } else if (transfer.status == 200 && sscanf(value.c_str(), "Content-Length: %lld", &size) == 1)
        transfer.total = size;
    else if (value == "\r\n" && (transfer.status == 200 || transfer.status == 206)
        && !transfer.headers(transfer.status == 206, transfer.total))
        return 0;
    return value.size();
}

static size_t receive(char* bytes, size_t unit, size_t count, void* user)
{
    auto& transfer = *static_cast<Transfer*>(user);
    size_t size = unit * count;
    if (transfer.cancelled() || !transfer.data(transfer.offset, { reinterpret_cast<uint8_t*>(bytes), size }))
        return 0;
    transfer.offset += size;
    return size;
}

static StreamingMediaIO::Fetch fetchFrom(std::string url)
{
    return [url](off_t start, auto headers, auto data, auto cancelled) {
        Transfer transfer { std::move(headers), std::move(data), std::move(cancelled) };
        auto* curl = curl_easy_init();
        if (!curl)
            return;
        auto range = std::to_string(start) + "-";
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_RANGE, range.c_str());
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &transfer);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
        curl_easy_perform(curl);
        curl_easy_cleanup(curl);
    };
}
static bool check(StreamingMediaIO& io, off_t at, size_t length)
{
    std::vector<uint8_t> buffer(length);
    auto start = std::chrono::steady_clock::now();
    ssize_t got = io.ReadAt(at, buffer.data(), length);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    off_t size; io.GetSize(&size);
    size_t want = std::min<off_t>(length, std::max<off_t>(0, size - at));
    if (got != ssize_t(want)) { printf("FAIL read at %lld: got %zd want %zu\n", (long long)at, got, want); return false; }
    for (size_t i = 0; i < want; ++i) if (buffer[i] != expected(at + i)) { printf("FAIL byte %lld\n", (long long)(at + i)); return false; }
    printf("ok read %zu at %lld in %.1f ms\n", want, (long long)at, ms);
    return true;
}
// A slow or stalled network request must release a demuxer blocked in ReadAt
// when the player abandons its source.
static bool checkCancellation()
{
    std::atomic<bool> abort { false };
    auto io = StreamingMediaIO::open([](off_t, auto headers, auto, auto cancelled) {
        headers(true, StreamingMediaIO::chunkSize);
        while (!cancelled())
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }, abort);
    if (!io)
        return false;
    auto reader = std::async(std::launch::async, [&] {
        unsigned char byte;
        return io->ReadAt(0, &byte, 1);
    });
    bool blocked = reader.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout;
    abort = true;
    if (reader.wait_for(std::chrono::seconds(2)) != std::future_status::ready) {
        std::fputs("FAIL cancellation left a reader waiting\n", stderr);
        std::abort();
    }
    return blocked && reader.get() == B_INTERRUPTED;
}

int main(int argc, char** argv)
{
    std::atomic<bool> abort { false };
    auto t0 = std::chrono::steady_clock::now();
    auto io = StreamingMediaIO::open(fetchFrom(argv[1]), abort);
    if (!io) { printf("open failed\n"); return argc > 2 ? 0 : 1; }
    off_t size; io->GetSize(&size);
    printf("open in %.1f ms, size %lld\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), (long long)size);
    bool ok = check(*io, 0, 4096) && check(*io, size - 5000, 8192) && check(*io, size / 2, 300000)
        && check(*io, 1000, 700000) && check(*io, size - 1, 1) && check(*io, size, 10);
    // everything, in 1 MB reads
    for (off_t at = 0; ok && at < size; at += 1 << 20) {
        std::vector<uint8_t> b(1 << 20); ssize_t got = io->ReadAt(at, b.data(), b.size());
        size_t want = std::min<off_t>(b.size(), size - at);
        if (got != ssize_t(want)) { printf("FAIL sweep %lld\n", (long long)at); ok = false; }
        for (size_t i = 0; ok && i < want; ++i) if (b[i] != expected(at + i)) { printf("FAIL sweep byte\n"); ok = false; }
    }
    ok = checkCancellation() && ok;
    printf(ok ? "PASS\n" : "FAILED\n");
    return ok ? 0 : 1;
}
