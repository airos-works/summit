/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#if ENABLE(ENCRYPTED_MEDIA) && ENABLE(MEDIA_SOURCE)

#include "CDMPlayReadyWin.h"
#include "IntSize.h"
#include "ProtectedSamplesWin.h"
#include <wtf/Deque.h>
#include <wtf/MediaTime.h>
#include <wtf/MonotonicTime.h>

namespace WebCore {

class HaikuTrackConfiguration;
class MediaSampleHaiku;

// A media element's protected streams, played by Windows' media engine in
// place of Summit's own two renderers (#1059). The media source code fills
// its queues as it fills theirs; the engine keeps the time.
class ProtectedPlaybackWin final : public ThreadSafeRefCounted<ProtectedPlaybackWin, WTF::DestructionThread::Main> {
public:
    enum Kind : uint8_t { Video, Audio };

    // Called on the main thread.
    struct Client {
        Function<void()> changed; // The state below.
        Function<void()> failed;
    };

    static Ref<ProtectedPlaybackWin> create(PlayReadyModuleWin&, const MediaTime& position, Client&&);
    ~ProtectedPlaybackWin();

    // Called by the source buffers, on any thread.
    void enqueue(Kind, Ref<MediaSampleHaiku>&&);
    void flush(Kind);
    void setEndOfStream(Kind);
    bool isReadyForMore(Kind);
    void requestReadyNotification(Kind, Function<void()>&&);

    // On the main thread. What the media has: the engine wants to know all
    // its streams before it starts.
    void setTracks(bool video, bool audio);
    // Which of them have protected parts, now or later: a clear advertisement
    // may come first. False: it is too late, this needs another object.
    bool setEncrypted(std::array<bool, 2>);
    // A stream without samples was left out. A seek may need it.
    bool leftOutTrack() const { return m_leftOutTrack; }
    void update();
    // Before the last reference goes: the engine holds one.
    void stop();
    void seek(const MediaTime&);
    void setPlaying(bool);
    void setRate(double);
    void setVolume(double);

    double currentTime() const;
    bool hasPicture() const { return m_hasData; }
    bool ended() const { return m_ended; }
    bool waitingForKey() const { return m_waitingForKey; }
    IntSize videoSize() const { return m_videoSize; }
    // Of this process's protected pictures (ProtectedVideoWin.h), or 0.
    uint64_t videoID() const { return m_videoID; }
    unsigned framesShown() const { return m_shown; }
    unsigned framesDropped() const { return m_dropped; }

private:
    ProtectedPlaybackWin(PlayReadyModuleWin&, const MediaTime&, Client&&);

    struct Prepared {
        SummitPlayReady::Sample sample;
        MediaTime decodeTime;
    };
    struct Track {
        Deque<Prepared> samples;
        RefPtr<const HaikuTrackConfiguration> configuration;
        SummitProtected::NALFormat format;
        // Of the last sample the engine took.
        MediaTime delivered { MediaTime::invalidTime() };
        // Where the last sample taken here ends, in decoding order.
        MediaTime nextDecode { MediaTime::invalidTime() };
        // Its samples come again, from a key frame before the position.
        bool splicing { false };
        bool endOfStream { false };
        bool endSent { false };
        // No sound output, or no such stream: samples are dropped.
        bool unused { false };
        std::optional<size_t> index;
        std::optional<SummitPlayReady::Track::Codec> codec;
        Function<void()> notify;
    };
    struct State {
        double time { 0 };
        bool hasData { false };
        bool ended { false };
        unsigned shown { 0 };
        unsigned dropped { 0 };
    };

    static bool prepare(Track&, const MediaSampleHaiku&, Prepared&);
    static std::optional<SummitPlayReady::Track> describe(const HaikuTrackConfiguration&);
    void fail();
    void tryStart();
    void onMain(Function<void(ProtectedPlaybackWin&)>&&);
    void onQueue(Function<void(ProtectedPlaybackWin&)>&&);

    // On the queue.
    void start(std::array<bool, 2> wanted, std::array<bool, 2> encrypted, double position, double rate, double volume, bool playing);
    void pump();
    void refresh();
    void sizeChanged();

    const Ref<PlayReadyModuleWin> m_module;
    Client m_client;

    Lock m_lock;
    std::array<Track, 2> m_tracks WTF_GUARDED_BY_LOCK(m_lock);

    // The queue's.
    std::shared_ptr<SummitPlayReady::Player> m_player;
    std::optional<double> m_startAt;
    bool m_hasMetadata { false };

    std::atomic<bool> m_stopped { false };
    std::atomic<bool> m_leftOutTrack { false };
    // Seeks the queue has not made yet, and all so far.
    std::atomic<unsigned> m_pendingSeeks { 0 };
    std::atomic<unsigned> m_seeks { 0 };

    // The main thread's.
    std::optional<std::array<bool, 2>> m_wanted;
    std::array<bool, 2> m_encrypted { };
    bool m_started { false };
    bool m_playing { false };
    bool m_hasData { false };
    bool m_ended { false };
    bool m_failed { false };
    bool m_waitingForKey { false };
    double m_rate { 1 };
    double m_volume { 1 };
    double m_position { 0 };
    MonotonicTime m_positionAt;
    mutable double m_shownPosition { 0 };
    IntSize m_videoSize;
    uint64_t m_videoID { 0 };
    unsigned m_shown { 0 };
    unsigned m_dropped { 0 };
    unsigned m_engineShown { 0 };
    unsigned m_engineDropped { 0 };
};

} // namespace WebCore

#endif
