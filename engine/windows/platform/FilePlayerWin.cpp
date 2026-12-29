/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"
#include "FilePlayerWin.h"

#if USE(SUMMIT) && ENABLE(MEDIA_SOURCE)
#include "SummitDecoder.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/Scope.h>
#include <wtf/Threading.h>
#include <wtf/WeakPtr.h>

namespace WebCore {

// SUMMIT_MEDIA_TRACE=<file>: each reader's ranges, their completions and the
// waits between them, appended to <file> (#600: playback that stopped for
// want of data).
static FILE* readerTraceFile()
{
    static FILE* file = [] {
        const char* path = std::getenv("SUMMIT_MEDIA_TRACE");
        return path && *path ? std::fopen(path, "a") : nullptr;
    }();
    return file;
}

WTF_ATTRIBUTE_PRINTF(2, 3)
static void traceReader(const void* reader, const char* format, ...)
{
    auto* file = readerTraceFile();
    if (!file)
        return;
    char line[256];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    static std::mutex lock;
    std::lock_guard guard(lock);
    std::fprintf(file, "%.3f %p %s\n", MonotonicTime::now().secondsSinceEpoch().seconds(), reader, line);
    std::fflush(file);
}

// SUMMIT_READ_AHEAD=0: one range at a time, each asked for only when the
// demuxer needs its bytes (the behaviour before #600, for comparisons).
static bool readAhead()
{
    static const bool enabled = [] {
        const char* setting = std::getenv("SUMMIT_READ_AHEAD");
        return !setting || std::strcmp(setting, "0");
    }();
    return enabled;
}

// FFmpeg only sees a seekable AVIO buffer. WebKit's platform media loader
// handles every range, redirect, cookie and access-control decision. The
// worker blocks on a condition variable when it needs bytes or the decoders
// have enough input. Neither network waits nor probing run on the UI thread.
class SummitFileReader final : public RefCounted<SummitFileReader>, public CanMakeWeakPtr<SummitFileReader> {
public:
    static Ref<SummitFileReader> create(SummitDASH::Player::Hooks&& hooks)
    {
        return adoptRef(*new SummitFileReader(WTF::move(hooks)));
    }
    ~SummitFileReader() { stop(); }

    void start(const std::string& url)
    {
        m_url = url;
        m_hooks.reset(0);
        traceReader(this, "start");
        m_thread = Thread::create("Summit media reader"_s, [this] {
            if (!readPackets() && !m_stop) {
                m_error = true;
                schedule();
            }
        });
    }

    void stop()
    {
        {
            std::lock_guard lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        if (m_thread) {
            m_thread->waitForCompletion();
            m_thread = nullptr;
        }
        if (m_activeRequest)
            m_hooks.cancel(std::exchange(m_activeRequest, 0));
    }

    void seek(double time)
    {
        {
            std::lock_guard lock(m_mutex);
            if (m_stop || !m_metadata)
                return;
            m_seek = time;
            ++m_generation;
            m_bytes = 0;
            m_packets.clear();
            m_start = time;
            m_end = time;
            m_eof = false;
            m_ended = false;
            m_data = false;
        }
        m_hooks.reset(time);
        m_wake.notify_all();
    }

    void complete(uint64_t id, std::vector<uint8_t>&& bytes, int64_t length)
    {
        traceReader(this, "complete %llu (active %llu%s) %zu bytes of %lld", static_cast<unsigned long long>(id),
            static_cast<unsigned long long>(m_activeRequest), m_requestAhead ? ", ahead" : "", bytes.size(), static_cast<long long>(length));
        if (m_stop || !id || m_activeRequest != id)
            return;
        bool again = false;
        {
            std::lock_guard lock(m_mutex);
            m_activeRequest = 0;
            bool valid = !bytes.empty() && (m_length < 0 || m_length == length) && length >= 0
                && m_requestStart < length && static_cast<int64_t>(bytes.size()) <= length - m_requestStart;
            if (m_requestAhead) {
                // A failed read-ahead is not an error: the demuxer asks again.
                if (valid) {
                    m_ahead = WTF::move(bytes);
                    m_aheadStart = m_requestStart;
                }
                if (m_waiting && takeAhead(m_requestedPosition))
                    m_waiting = false;
                again = m_waiting || m_wantAhead;
            } else if (!valid)
                m_networkError = true;
            else {
                m_length = length;
                m_windowStart = m_requestStart;
                m_window = WTF::move(bytes);
                wantAhead();
                again = m_wantAhead;
            }
            if (!m_requestAhead)
                m_waiting = false;
        }
        m_wake.notify_all();
        // A paused player has no playback timer. If this range fills an
        // already nonempty packet queue, the reader can block without
        // scheduling another pump. Let the page observe the end of the
        // request even then. Coalesce with any pending packet delivery.
        if ((m_data || again) && !m_networkError)
            schedule();
    }

    void pump()
    {
        Ref protectedThis { *this };
        if (m_stop)
            return;
        if (m_error) {
            stop();
            m_hooks.error("Could not load media", m_networkError);
            return;
        }
        std::unique_lock lock(m_mutex);
        // A read-ahead that the demuxer will not use (it sought elsewhere)
        // gives way to the range it waits for.
        if (m_waiting && m_activeRequest && m_requestAhead
            && (m_requestedPosition < m_requestStart || m_requestedPosition >= m_requestStart + 1024 * 1024)) {
            auto cancelled = std::exchange(m_activeRequest, 0);
            traceReader(this, "cancel read-ahead %llu", static_cast<unsigned long long>(cancelled));
            lock.unlock();
            m_hooks.cancel(cancelled);
            lock.lock();
        }
        if (!m_waiting && !m_activeRequest && m_wantAhead) {
            m_wantAhead = false;
            int64_t start = m_windowStart + static_cast<int64_t>(m_window.size());
            if (m_length > 0 && start < m_length && !(m_aheadStart == start && !m_ahead.empty())) {
                m_activeRequest = ++m_nextRequest;
                m_requestStart = start;
                m_requestAhead = true;
                uint64_t last = std::min<uint64_t>(start + 1024 * 1024 - 1, m_length - 1);
                traceReader(this, "request %llu bytes %lld-%llu ahead", static_cast<unsigned long long>(m_activeRequest),
                    static_cast<long long>(start), static_cast<unsigned long long>(last));
                lock.unlock();
                m_hooks.request(m_activeRequest, { m_url, SummitDASH::ByteRange { static_cast<uint64_t>(start), last }, nullptr }, 32 * 1024 * 1024);
                lock.lock();
            }
        }
        if (m_waiting && !m_activeRequest) {
            m_activeRequest = ++m_nextRequest;
            m_requestStart = m_requestedPosition;
            m_requestAhead = false;
            auto start = static_cast<uint64_t>(m_requestedPosition);
            // A small first probe for fast start, larger sequential reads
            // thereafter. An HTTP 200 fallback has its own hard byte limit.
            uint64_t last = start + (m_length < 0 ? 256 * 1024 : 1024 * 1024) - 1;
            if (m_length > 0)
                last = std::min(last, static_cast<uint64_t>(m_length - 1));
            traceReader(this, "request %llu bytes %llu-%llu", static_cast<unsigned long long>(m_activeRequest),
                static_cast<unsigned long long>(start), static_cast<unsigned long long>(last));
            lock.unlock();
            m_hooks.request(m_activeRequest, { m_url, SummitDASH::ByteRange { start, last }, nullptr }, 32 * 1024 * 1024);
            lock.lock();
        }
        unsigned delivered = 0;
        while (!m_stop && !m_packets.empty()) {
            unsigned track = m_packets.front().track;
            if (!m_hooks.canEnqueue(track)) {
                if (readerTraceFile() && m_blockedTrack != static_cast<int>(track)) {
                    size_t ofTrack = std::count_if(m_packets.begin(), m_packets.end(), [track](auto& packet) { return packet.track == track; });
                    traceReader(this, "track %u is full: %zu packets (%zu its own), %zu bytes wait; the other track %s", track,
                        m_packets.size(), ofTrack, m_bytes, m_hooks.canEnqueue(!track) ? "takes more" : "is full too");
                }
                m_blockedTrack = track;
                break;
            }
            m_blockedTrack = -1;
            ++delivered;
            auto sample = WTF::move(m_packets.front().sample);
            m_packets.pop_front();
            m_bytes -= sample.data.size();
            m_data = true;
            lock.unlock();
            m_hooks.enqueue(track, m_tracks[track], WTF::move(sample), 0);
            lock.lock();
        }
        if (delivered && readerTraceFile())
            traceReader(this, "delivered %u, %zu packets and %zu bytes left%s", delivered, m_packets.size(), m_bytes,
                m_waiting ? ", reader waits for bytes" : "");
        if (readerTraceFile()) {
            auto now = MonotonicTime::now();
            if (now - m_lastStatus >= 1_s) {
                m_lastStatus = now;
                traceReader(this, "status: %zu packets, %zu bytes, request %llu, %s%s%s, front track %d", m_packets.size(), m_bytes,
                    static_cast<unsigned long long>(m_activeRequest), m_waiting ? "reader waits for bytes" : "reader reads",
                    m_eof ? ", end of file" : "", m_ended ? ", ended" : "", m_packets.empty() ? -1 : static_cast<int>(m_packets.front().track));
            }
        }
        bool signal = m_eof && m_packets.empty() && !m_ended;
        if (signal)
            m_ended = true;
        lock.unlock();
        m_wake.notify_all();
        if (signal) {
            if (m_hasVideo) m_hooks.endTrack(0);
            if (m_hasAudio) m_hooks.endTrack(1);
        }
    }

    bool stopped() const { return m_stop; }
    bool video() const { return m_hasVideo; }
    bool audio() const { return m_hasAudio; }
    bool metadata() const { return m_metadata; }
    bool ended() const { return m_ended; }
    bool data() const { return m_data; }
    double duration() const { return m_duration; }
    double first() const { return m_start; }
    double last() const { return m_end; }

private:
    explicit SummitFileReader(SummitDASH::Player::Hooks&& hooks)
        : m_hooks(WTF::move(hooks)), m_weak(*this)
    {
    }

    void schedule()
    {
        if (m_scheduled.exchange(true))
            return;
        if (readerTraceFile())
            traceReader(this, "schedule");
        callOnMainThread([weak = m_weak] {
            RefPtr reader = weak.get();
            if (!reader || reader->m_stop) return;
            reader->m_scheduled = false;
            reader->pump();
            if (!reader->m_stop)
                reader->m_hooks.changed();
        });
    }

    int read(uint8_t* out, int count)
    {
        std::unique_lock lock(m_mutex);
        if (m_stop || m_networkError)
            return AVERROR_EXIT;
        if (count <= 0 || (m_length >= 0 && m_position >= m_length))
            return AVERROR_EOF;
        if ((m_position < m_windowStart || m_position - m_windowStart >= static_cast<int64_t>(m_window.size()))
            && takeAhead(m_position))
            schedule();
        if (m_position < m_windowStart || m_position - m_windowStart >= static_cast<int64_t>(m_window.size())) {
            m_requestedPosition = m_position;
            m_waiting = true;
            traceReader(this, "needs bytes at %lld", static_cast<long long>(m_position));
            schedule();
            m_wake.wait(lock, [&] { return m_stop || !m_waiting; });
            if (m_stop || m_networkError)
                return AVERROR_EXIT;
        }
        size_t offset = static_cast<size_t>(m_position - m_windowStart);
        size_t available = std::min<size_t>(count, m_window.size() - offset);
        std::memcpy(out, m_window.data() + offset, available);
        m_position += available;
        return static_cast<int>(available);
    }

    int64_t reposition(int64_t offset, int whence)
    {
        std::lock_guard lock(m_mutex);
        if (m_stop || m_length < 0)
            return AVERROR(EIO);
        int64_t base = 0;
        switch (whence & ~AVSEEK_FORCE) {
        case AVSEEK_SIZE: return m_length;
        case SEEK_SET: break;
        case SEEK_CUR: base = m_position; break;
        case SEEK_END: base = m_length; break;
        default: return AVERROR(EINVAL);
        }
        if (offset < -base || offset > m_length - base)
            return AVERROR(EINVAL);
        m_position = base + offset;
        return m_position;
    }

    bool configure(unsigned track, const AVStream& stream)
    {
        const auto& params = *stream.codecpar;
        auto& info = m_tracks[track];
        switch (params.codec_id) {
        case AV_CODEC_ID_H264: info.codec = "avc1"; break;
        case AV_CODEC_ID_HEVC: info.codec = "hvc1"; break;
        case AV_CODEC_ID_VP8: info.codec = "vp08"; break;
        case AV_CODEC_ID_VP9: info.codec = "vp09"; break;
        case AV_CODEC_ID_AV1: info.codec = "av01"; break;
        case AV_CODEC_ID_AAC: info.codec = "mp4a"; info.objectTypeIndication = 0x40; break;
        case AV_CODEC_ID_OPUS: info.codec = "Opus"; break;
        case AV_CODEC_ID_VORBIS: info.codec = "vorb"; break;
        case AV_CODEC_ID_MP1: info.codec = "mp1"; break;
        case AV_CODEC_ID_MP2: info.codec = "mp2"; break;
        case AV_CODEC_ID_MP3: info.codec = "mp3"; break;
        case AV_CODEC_ID_AC3: info.codec = "ac-3"; break;
        case AV_CODEC_ID_EAC3: info.codec = "ec-3"; break;
        case AV_CODEC_ID_FLAC: info.codec = "flac"; break;
        case AV_CODEC_ID_ALAC: info.codec = "alac"; break;
        case AV_CODEC_ID_PCM_S16LE: info.codec = "s16l"; break;
        case AV_CODEC_ID_PCM_S24LE: info.codec = "s24l"; break;
        case AV_CODEC_ID_PCM_S32LE: info.codec = "s32l"; break;
        case AV_CODEC_ID_PCM_U8: info.codec = "u8"; break;
        case AV_CODEC_ID_PCM_F32LE: info.codec = "f32l"; break;
        case AV_CODEC_ID_PCM_F64LE: info.codec = "f64l"; break;
        default: return false;
        }
        if (params.extradata_size < 0 || params.extradata_size > 16 * 1024 * 1024)
            return false;
        if (params.extradata_size)
            info.codecConfig.assign(params.extradata, params.extradata + params.extradata_size);
        info.id = track + 1;
        info.timescale = 1000000;
        info.kind = track ? SummitMP4::TrackInfo::Kind::Audio : SummitMP4::TrackInfo::Kind::Video;
        info.width = params.width;
        info.height = params.height;
        info.channels = params.ch_layout.nb_channels;
        info.sampleRate = params.sample_rate;
        return true;
    }

    // With m_mutex held: make the read-ahead range the window if it holds
    // this position, and want the range after it.
    bool takeAhead(int64_t position)
    {
        if (m_ahead.empty() || position < m_aheadStart || position - m_aheadStart >= static_cast<int64_t>(m_ahead.size()))
            return false;
        traceReader(this, "window from read-ahead at %lld", static_cast<long long>(m_aheadStart));
        m_window = std::exchange(m_ahead, { });
        m_windowStart = std::exchange(m_aheadStart, -1);
        wantAhead();
        return true;
    }

    void wantAhead()
    {
        if (readAhead() && m_length > 0 && m_windowStart + static_cast<int64_t>(m_window.size()) < m_length)
            m_wantAhead = true;
    }

    bool readPackets();
    struct Packet {
        unsigned track;
        SummitMP4::Sample sample;
    };
    SummitDASH::Player::Hooks m_hooks;
    WeakPtr<SummitFileReader> m_weak;
    RefPtr<Thread> m_thread;
    std::string m_url;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::atomic<bool> m_scheduled { false }, m_stop { false }, m_error { false }, m_networkError { false };
    std::atomic<bool> m_metadata { false }, m_hasVideo { false }, m_hasAudio { false };
    std::atomic<double> m_duration { 0 }, m_end { 0 };
    double m_start { 0 };
    bool m_ended { false }, m_data { false };
    uint64_t m_activeRequest { 0 }, m_nextRequest { 0 };
    std::array<SummitMP4::TrackInfo, 2> m_tracks;
    // Protected by m_mutex. At most one outstanding byte range per file.
    std::optional<double> m_seek;
    std::deque<Packet> m_packets;
    std::vector<uint8_t> m_window;
    size_t m_bytes { 0 };
    unsigned m_generation { 0 };
    bool m_waiting { false }, m_eof { false };
    int m_blockedTrack { -1 };
    MonotonicTime m_lastStatus;
    int64_t m_length { -1 }, m_windowStart { 0 }, m_position { 0 }, m_requestedPosition { 0 };
    // Read-ahead (#600): the next range, asked for as soon as a window
    // arrives, so the demuxer need not wait a whole round trip per range.
    std::vector<uint8_t> m_ahead;
    int64_t m_aheadStart { -1 }, m_requestStart { 0 };
    bool m_requestAhead { false }, m_wantAhead { false };
};
bool SummitFileReader::readPackets()
{
    constexpr int ioBytes = 64 * 1024;
    auto* bytes = static_cast<uint8_t*>(av_malloc(ioBytes));
    if (!bytes)
        return false;
    AVIOContext* io = avio_alloc_context(bytes, ioBytes, 0, this,
        [](void* context, uint8_t* out, int count) { return static_cast<SummitFileReader*>(context)->read(out, count); },
        nullptr, [](void* context, int64_t pos, int origin) { return static_cast<SummitFileReader*>(context)->reposition(pos, origin); });
    if (!io) {
        av_free(bytes);
        return false;
    }
    AVFormatContext* format = avformat_alloc_context();
    AVPacket* packet = av_packet_alloc();
    auto cleanup = makeScopeExit([&] {
        av_packet_free(&packet);
        avformat_close_input(&format);
        av_freep(&io->buffer);
        avio_context_free(&io);
    });
    if (!format || !packet)
        return false;
    format->pb = io;
    format->flags |= AVFMT_FLAG_CUSTOM_IO;
    format->max_streams = 32;
    format->probesize = 1024 * 1024;
    format->max_analyze_duration = AV_TIME_BASE;
    format->interrupt_callback = { [](void* context) -> int { return static_cast<SummitFileReader*>(context)->m_stop; }, this };
    if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(format, nullptr) < 0)
        return false;
    int video = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (video >= 0 && (format->streams[video]->disposition & AV_DISPOSITION_ATTACHED_PIC))
        video = -1;
    int audio = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (video < 0 && audio < 0)
        return false;
    if ((video >= 0 && !configure(0, *format->streams[video])) || (audio >= 0 && !configure(1, *format->streams[audio])))
        return false;
    int64_t origin = format->start_time == AV_NOPTS_VALUE ? 0 : format->start_time;
    constexpr int64_t timeLimit = 365LL * 86400 * AV_TIME_BASE;
    if (origin < -timeLimit || origin > timeLimit)
        return false;
    m_hasVideo = video >= 0;
    m_hasAudio = audio >= 0;
    m_duration = format->duration > 0 ? format->duration / static_cast<double>(AV_TIME_BASE) : std::numeric_limits<double>::infinity();
    m_metadata = true;
    traceReader(this, "metadata: %s%s, %.3f s", video >= 0 ? "video" : "", audio >= 0 ? " audio" : "", m_duration.load());
    schedule();

    // A 4K60 file can use up a 1 MiB range in half a second. Under
    // disk load even a loopback range can take several seconds (#1147).
    // Keep a deeper queue of compressed packets for UHD, without raising
    // the limits on decoded surfaces, audio or ordinary video.
    const bool uhd = video >= 0 && static_cast<int64_t>(m_tracks[0].width) * m_tracks[0].height >= 3840 * 2160;
    const size_t byteLimit = (uhd ? 24 : 8) * 1024 * 1024;
    const size_t packetLimit = uhd ? 1152 : 384;
    auto full = [&] { return m_bytes >= byteLimit || m_packets.size() >= packetLimit; };
    while (!m_stop) {
        std::unique_lock lock(m_mutex);
        if (readerTraceFile() && !m_stop && !m_seek && !m_eof && full())
            traceReader(this, "reader full: %zu packets, %zu bytes", m_packets.size(), m_bytes);
        m_wake.wait(lock, [&] {
            return m_stop || m_seek || (!m_eof && !full());
        });
        if (m_stop) return true;
        auto generation = m_generation;
        auto target = std::exchange(m_seek, std::nullopt);
        lock.unlock();
        if (target) {
            if (!std::isfinite(*target) || *target < 0 || *target > timeLimit / AV_TIME_BASE)
                return false;
            int64_t position = static_cast<int64_t>(*target * AV_TIME_BASE) + origin;
            if (av_seek_frame(format, -1, position, AVSEEK_FLAG_BACKWARD) < 0)
                return false;
        }
        av_packet_unref(packet);
        int result = av_read_frame(format, packet);
        if (result == AVERROR_EOF) {
            lock.lock();
            if (generation != m_generation) continue;
            m_eof = true;
            if (!std::isfinite(m_duration.load()))
                m_duration = m_end.load();
            if (m_duration > 0)
                m_end = m_duration.load();
            lock.unlock();
            schedule();
            continue;
        }
        if (result < 0 || packet->size > 32 * 1024 * 1024)
            return false;
        if (packet->size <= 0 || (packet->stream_index != video && packet->stream_index != audio))
            continue;
        unsigned track = packet->stream_index == video ? 0 : 1;
        auto& stream = *format->streams[packet->stream_index];
        auto timestamp = [&](int64_t value) { return av_rescale_q(value, stream.time_base, AVRational { 1, AV_TIME_BASE }); };
        int64_t pts = packet->pts == AV_NOPTS_VALUE ? packet->dts : packet->pts;
        if (pts == AV_NOPTS_VALUE)
            continue;
        pts = timestamp(pts);
        auto dts = packet->dts == AV_NOPTS_VALUE ? pts : timestamp(packet->dts);
        if (pts < -timeLimit || pts > timeLimit || dts < -timeLimit || dts > timeLimit)
            return false;
        auto duration = packet->duration > 0 ? timestamp(packet->duration) : 0;
        SummitMP4::Sample sample;
        sample.trackID = track + 1;
        sample.isSync = packet->flags & AV_PKT_FLAG_KEY;
        sample.presentationTime = pts - origin;
        sample.decodeTime = dts - origin;
        sample.duration = static_cast<uint32_t>(std::clamp<int64_t>(duration, 1, UINT32_MAX));
        sample.data.assign(packet->data, packet->data + packet->size);
        lock.lock();
        if (generation != m_generation)
            continue;
        double end = (sample.presentationTime + sample.duration) / static_cast<double>(AV_TIME_BASE);
        m_end = std::max(m_end.load(), end);
        bool wasEmpty = m_packets.empty();
        m_bytes += sample.data.size();
        m_packets.push_back({ track, WTF::move(sample) });
        lock.unlock();
        if (wasEmpty)
            schedule();
    }
    return true;
}

PlaybackWin::PlaybackWin(SummitDASH::Player::Hooks&& hooks, bool progressive)
{
    if (progressive)
        m_file = SummitFileReader::create(WTF::move(hooks));
    else
        m_stream = std::make_unique<SummitDASH::Player>(WTF::move(hooks));
}

PlaybackWin::~PlaybackWin() { stop(); }

void PlaybackWin::start(const std::string& url, double utc, double monotonic)
{
    if (m_stream) m_stream->start(url, utc, monotonic);
    else m_file->start(url);
}

void PlaybackWin::stop()
{
    if (m_stream) m_stream->stop();
    else m_file->stop();
}

void PlaybackWin::seek(double value)
{
    if (m_stream) m_stream->seek(value);
    else m_file->seek(value);
}

void PlaybackWin::tick(double time, double monotonic)
{
    if (m_stream) m_stream->tick(time, monotonic);
    else m_file->pump();
}

void PlaybackWin::complete(uint64_t id, std::vector<uint8_t>&& bytes, const std::string& url, double elapsed, int64_t length)
{
    if (m_stream) m_stream->complete(id, WTF::move(bytes), url, elapsed);
    else m_file->complete(id, WTF::move(bytes), length);
}

void PlaybackWin::failed(uint64_t id)
{
    if (m_stream) m_stream->failed(id);
    else m_file->complete(id, { }, 0);
}

bool PlaybackWin::isStopped() const { return m_stream ? m_stream->isStopped() : m_file->stopped(); }
bool PlaybackWin::hasMetadata() const { return m_stream ? m_stream->hasMetadata() : m_file->metadata(); }
bool PlaybackWin::hasVideo() const { return m_stream ? m_stream->hasVideo() : m_file->video(); }
bool PlaybackWin::hasAudio() const { return m_stream ? m_stream->hasAudio() : m_file->audio(); }
bool PlaybackWin::hasEnded() const { return m_stream ? m_stream->hasEnded() : m_file->ended(); }
bool PlaybackWin::hasCurrentData() const { return m_stream ? m_stream->hasCurrentData() : m_file->data(); }
double PlaybackWin::duration() const { return m_stream ? m_stream->duration() : m_file->duration(); }
double PlaybackWin::bufferedStart() const { return m_stream ? m_stream->bufferedStart() : m_file->first(); }
double PlaybackWin::bufferedEnd() const { return m_stream ? m_stream->bufferedEnd() : m_file->last(); }

} // namespace WebCore
#endif
