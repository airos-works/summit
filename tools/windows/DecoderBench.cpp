/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// Run with a short local clip. A requested hardware backend must actually
// deliver GPU frames, even though the browser normally falls back quietly.
#include "SummitDecoder.h"
#include "SummitScale.h"
#include <windows.h>

#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string_view>

using namespace SummitMedia;

int listVideoAdapters();

// Exported by JavaScriptCore. Exercise the same periodic query as the
// web process without importing the engine's private configuration headers.
namespace WTF {
__declspec(dllimport) size_t memoryFootprint();
}

static double cpuTime()
{
    FILETIME start, exit, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &start, &exit, &kernel, &user);
    auto ticks = [](FILETIME t) { return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 1e7;
}

struct Paint {
    int width = 0, height = 0;
    bool eager = false;
};

static int measure(std::vector<uint8_t>& bytes, std::string_view required, VideoDevice& device, Paint paint, bool verify)
{
    MemoryInput reader;
    auto* format = reader.open(bytes);
    if (!format)
        return 3;
    int index = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (index < 0)
        return 4;
    auto* stream = format->streams[index];
    using Clock = std::chrono::steady_clock;
    const auto opening = Clock::now();
    Decoder decoder;
    if (decoder.open(*stream->codecpar, stream->time_base, required == "software" ? nullptr : &device) < 0)
        return 5;
    auto release = [](AVPacket* p) { av_packet_free(&p); };
    std::unique_ptr<AVPacket, decltype(release)> packet(av_packet_alloc(), release);
    VideoPicture pictures[2], reference;
    std::vector<uint8_t> output, scratch, full[2], expected;
    unsigned count = 0;
    uint64_t checksum = 0;
    const char* backend = "";
    const auto start = Clock::now();
    double firstMs = 0;
    VideoPicture::Timing timing;
    Clock::duration conversion { };
    double cpu = cpuTime();
    while (true) {
        av_packet_unref(packet.get());
        int result = av_read_frame(format, packet.get());
        bool drain = result == AVERROR_EOF;
        if (!drain && result < 0)
            return 6;
        if (!drain && packet->stream_index != index)
            continue;
        if (decoder.send(drain ? nullptr : packet.get()) < 0)
            return 7;
        while (!(result = decoder.receive())) {
            backend = decoder.backend();
            if (!required.empty() && required != backend) {
                std::fprintf(stderr, "Expected %s, decoded with %s\n", required.data(), backend);
                return 8;
            }
            auto& frame = decoder.frame();
            if (frame.width <= 0 || frame.height <= 0 || int64_t(frame.width) * frame.height > Decoder::maxPixels)
                return 9;
            auto fullBytes = 4ull * frame.width * frame.height;
            output.resize(paint.width ? 4ull * paint.width * paint.height : fullBytes);
            auto before = Clock::now();
            // Keep the displayed frame alive while preparing the next one.
            auto& picture = pictures[paint.width && !paint.eager ? count % 2 : 0];
            if (paint.width && !picture.read(frame))
                return 10;
            if (!paint.width) {
                if (!picture.readBGRA(frame, output, &timing))
                    return 10;
            } else if (paint.eager) {
                auto& bgra = full[count % 2];
                bgra.resize(fullBytes);
                if (!picture.copyBGRA(bgra) || !Scale::downsample(bgra, frame.width, frame.height, output, paint.width, paint.height))
                    return 13;
            } else if (!picture.downsample(output, paint.width, paint.height, scratch))
                return 13;
            conversion += Clock::now() - before;
            if (verify) {
                // Compare the same decoded surface, including padded 1080p
                // textures. A sampled checksum can miss a chroma offset.
                expected.resize(fullBytes);
                if (!reference.read(frame) || !reference.copyBGRA(expected) || expected != output) {
                    std::fprintf(stderr, "Readback mismatch on frame %u\n", count);
                    return 14;
                }
            }
            if (!count)
                firstMs = std::chrono::duration<double, std::milli>(Clock::now() - opening).count();
            for (size_t i = 0; i < output.size(); i += 4096)
                checksum += output[i] + output[i + 1] + output[i + 2];
            ++count;
        }
        if (result != AVERROR(EAGAIN) && result != AVERROR_EOF)
            return 11;
        if (drain)
            break;
    }
    double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    std::printf("%s %s %dx%d: %u frames, %.3fs, %.1f fps, %.3fs CPU, %.1fms to first frame, %.1fms readback+conversion/frame, sampled RGB sum %llu\n",
        decoder.codecName(), backend, stream->codecpar->width, stream->codecpar->height, count,
        elapsed, count / elapsed, cpuTime() - cpu, firstMs,
        std::chrono::duration<double, std::milli>(conversion).count() / (count ? count : 1),
        static_cast<unsigned long long>(checksum));
    if (timing.frames)
        std::printf("Direct NV12 (%u frames), ms/frame: %.3f copy submission, %.3f Map wait, %.3f conversion\n",
            timing.frames, timing.submit / timing.frames, timing.wait / timing.frames, timing.convert / timing.frames);
    if (verify) {
        std::printf("Verified %u frames against retained planes (timings include verification)\n", count);
        if (std::string_view(backend) == "D3D11VA" && stream->codecpar->codec_id == AV_CODEC_ID_H264 && !timing.frames)
            return 15;
    }
    // Keep the device and surfaces alive while sampling. The old page
    // walk stalled playback for up to a second with a CUDA context open.
    // Exclude this diagnostic from throughput and CPU time.
    auto query = Clock::now();
    auto bytesResident = WTF::memoryFootprint();
    auto latency = std::chrono::duration<double, std::milli>(Clock::now() - query);
    std::printf("Private working set %zu KiB in %.3f ms\n", bytesResident / 1024, latency.count());
    return count && checksum && bytesResident ? 0 : 12;
}

int main(int argc, char** argv)
{
    if (argc == 2 && !std::strcmp(argv[1], "--adapters"))
        return listVideoAdapters();
    bool repeat = argc > 2 && !std::strcmp(argv[argc - 1], "--repeat");
    if (repeat)
        --argc;
    bool verify = argc > 2 && !std::strcmp(argv[argc - 1], "--verify");
    if (verify)
        --argc;
    Paint paint;
    if (argc >= 5 && (!std::strcmp(argv[argc - 3], "--paint") || !std::strcmp(argv[argc - 3], "--eager"))) {
        auto size = [](std::string_view text) {
            int n;
            auto end = text.data() + text.size();
            auto result = std::from_chars(text.data(), end, n);
            return result.ec == std::errc() && result.ptr == end && n > 0 && n <= 4096 ? n : 0;
        };
        paint = { size(argv[argc - 2]), size(argv[argc - 1]), !std::strcmp(argv[argc - 3], "--eager") };
        if (verify || paint.width < 2 || !paint.height || paint.width * paint.height > 2097152)
            return 2;
        argc -= 3;
    }
    if (argc < 2 || argc > 3) {
        std::fprintf(stderr, "Usage: DecoderBench.exe --adapters\n"
            "       DecoderBench.exe clip [NVDEC|D3D11VA|software] [--paint W H|--eager W H|--verify] [--repeat]\n");
        return 2;
    }
    std::string_view required = argc == 3 ? argv[2] : "";
    if (required == "NVDEC")
        _putenv_s("SUMMIT_VIDEO_DECODER", "nvdec");
    else if (required == "D3D11VA")
        _putenv_s("SUMMIT_VIDEO_DECODER", "d3d11va");
    else if (!required.empty() && required != "software")
        return 2;
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    auto size = input.tellg();
    if (size <= 0 || size > 512 * 1024 * 1024)
        return 2;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size))
        return 2;
    VideoDevice device;
    int result = measure(bytes, required, device, paint, verify);
    if (repeat && !result)
        result = measure(bytes, required, device, paint, verify);
    return result;
}
