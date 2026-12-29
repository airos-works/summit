/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"
#include "ProtectedPlaybackWin.h"

#if ENABLE(ENCRYPTED_MEDIA) && ENABLE(MEDIA_SOURCE)

#include "MediaPlayerPrivateHaikuMSE.h"
#include "ProtectedVideoWin.h"
#include <wtf/MainThread.h>
#include <windows.h>

namespace WebCore {

// Samples that wait for the engine, which itself holds up to 10 of a stream.
static constexpr std::array<size_t, 2> capacity { 60, 90 };
// What PlayReadyWin's source offers the engine.
static constexpr double maximumRate = 8;

static int64_t hundredNanoseconds(const MediaTime& time)
{
    return time.toTimeScale(10000000).timeValue();
}

Ref<ProtectedPlaybackWin> ProtectedPlaybackWin::create(PlayReadyModuleWin& module, const MediaTime& position, Client&& client)
{
    return adoptRef(*new ProtectedPlaybackWin(module, position, WTF::move(client)));
}

ProtectedPlaybackWin::ProtectedPlaybackWin(PlayReadyModuleWin& module, const MediaTime& position, Client&& client)
    : m_module(module)
    , m_client(WTF::move(client))
    , m_position(position.toDouble())
    , m_shownPosition(m_position)
{
    // The engine starts once there is a key: until then the samples wait.
    module.addObserver(this, [this] {
        tryStart();
        if (m_waitingForKey && m_module->hasUsableKey()) {
            m_waitingForKey = false;
            if (m_client.changed)
                m_client.changed();
        }
    });
}

ProtectedPlaybackWin::~ProtectedPlaybackWin()
{
    ASSERT(m_stopped);
}

void ProtectedPlaybackWin::stop()
{
    ASSERT(isMainThread());
    if (m_stopped.exchange(true))
        return;
    m_module->removeObserver(this);
    m_client = { };
    ProtectedVideosWin::remove(std::exchange(m_videoID, 0));
    // The engine's callbacks hold this object until it is gone.
    playReadyQueueWin().dispatch([protectedThis = Ref { *this }] {
        if (auto player = std::exchange(protectedThis->m_player, nullptr))
            player->stop();
    });
}

void ProtectedPlaybackWin::onMain(Function<void(ProtectedPlaybackWin&)>&& function)
{
    callOnMainThread([protectedThis = Ref { *this }, function = WTF::move(function)] {
        if (!protectedThis->m_stopped)
            function(protectedThis);
    });
}

void ProtectedPlaybackWin::onQueue(Function<void(ProtectedPlaybackWin&)>&& function)
{
    playReadyQueueWin().dispatch([protectedThis = Ref { *this }, function = WTF::move(function)] {
        if (!protectedThis->m_stopped)
            function(protectedThis);
    });
}

void ProtectedPlaybackWin::fail()
{
    onMain([](auto& self) {
        if (std::exchange(self.m_failed, true))
            return;
        if (self.m_client.failed)
            self.m_client.failed();
    });
}

// #pragma mark - The source buffers' side

std::optional<SummitPlayReady::Track> ProtectedPlaybackWin::describe(const HaikuTrackConfiguration& configuration)
{
    using Codec = SummitPlayReady::Track::Codec;
    auto& info = configuration.info;
    SummitPlayReady::Track track;
    if (info.codec == "avc1" || info.codec == "avc3")
        track.codec = Codec::H264;
    else if (info.codec == "hvc1" || info.codec == "hev1")
        track.codec = Codec::HEVC;
    else if (info.codec == "mp4a" && (info.objectTypeIndication == 0x40 || info.objectTypeIndication == 0x67)) {
        if (!info.channels || info.channels > 8 || !info.sampleRate || info.codecConfig.size() > 1024)
            return std::nullopt;
        track.codec = Codec::AAC;
        track.channels = info.channels;
        track.sampleRate = info.sampleRate;
        track.config = info.codecConfig;
    } else
        return std::nullopt;
    track.encrypted = info.encrypted;
    track.width = info.width;
    track.height = info.height;
    return track;
}

bool ProtectedPlaybackWin::prepare(Track& track, const MediaSampleHaiku& sample, Prepared& result)
{
    auto& info = sample.configuration().info;
    bool video = info.kind == SummitMP4::TrackInfo::Kind::Video;
    bool hevc = info.codec == "hvc1" || info.codec == "hev1";
    if (track.configuration != &sample.configuration()) {
        if (video) {
            auto format = SummitProtected::nalFormat(info.codecConfig, hevc);
            if (!format)
                return false;
            track.format = WTF::move(*format);
        }
        // The engine was told of one codec for the stream.
        if (track.codec) {
            auto description = describe(sample.configuration());
            if (!description || description->codec != *track.codec)
                return false;
        }
        track.configuration = &sample.configuration();
    }
    auto& output = result.sample;
    result.decodeTime = sample.decodeTime();
    output.time = hundredNanoseconds(sample.presentationTime());
    output.duration = hundredNanoseconds(sample.duration());
    output.key = sample.isSync();
    std::span bytes { sample.bytes(), sample.size() };
    std::vector<SummitMP4::CencSubsample> runs;
    if (auto& encryption = sample.encryption()) {
        if (!SummitMP4::validCencSample(*encryption, bytes.size()))
            return false;
        // The two schemes PlayReady knows.
        if (encryption->scheme != SummitMP4::CencScheme::CENC && encryption->scheme != SummitMP4::CencScheme::CBCS)
            return false;
        output.encrypted = true;
        output.cbcs = encryption->scheme == SummitMP4::CencScheme::CBCS;
        output.cryptBlocks = encryption->cryptByteBlock;
        output.skipBlocks = encryption->skipByteBlock;
        output.keyID = encryption->keyID;
        output.iv = encryption->iv;
        runs = encryption->subsamples;
    }
    if (video) {
        if (!SummitProtected::convertNALUnits(bytes, track.format, hevc, output.key, runs, output.encrypted, output.data))
            return false;
    } else
        output.data.assign(bytes.begin(), bytes.end());
    for (auto& run : runs)
        output.subsamples.push_back({ run.clearBytes, run.encryptedBytes });
    return true;
}

void ProtectedPlaybackWin::enqueue(Kind kind, Ref<MediaSampleHaiku>&& sample)
{
    if (m_stopped)
        return;
    bool started;
    {
        Locker locker { m_lock };
        auto& track = m_tracks[kind];
        if (track.unused)
            return;
        started = track.index.has_value();
        if (track.splicing) {
            // The stream was cut and comes again from an earlier key frame.
            // The engine can't take back what it has: go on with the queue
            // until the first new key frame after it.
            if (!sample->isSync() || sample->decodeTime() <= track.delivered) {
                // The same stream again, past the end of the queue.
                auto distance = track.nextDecode.isValid() ? sample->decodeTime() - track.nextDecode : MediaTime::invalidTime();
                bool follows = distance.isValid() && track.configuration == &sample->configuration()
                    && abs(distance) + abs(distance) < sample->duration();
                if (!follows)
                    return;
            } else {
                while (!track.samples.isEmpty() && track.samples.last().decodeTime >= sample->decodeTime())
                    track.samples.removeLast();
            }
            track.splicing = false;
        }
        Prepared prepared;
        if (!prepare(track, sample, prepared)) {
            fail();
            return;
        }
        track.endOfStream = false;
        track.nextDecode = sample->decodeTime() + sample->duration();
        track.samples.append(WTF::move(prepared));
    }
    if (started)
        onQueue([](auto& self) { self.pump(); });
    else
        onMain([](auto& self) { self.tryStart(); });
}

void ProtectedPlaybackWin::flush(Kind kind)
{
    Locker locker { m_lock };
    auto& track = m_tracks[kind];
    track.endOfStream = false;
    if (track.delivered.isInvalid())
        track.samples.clear();
    else
        track.splicing = true;
}

void ProtectedPlaybackWin::setEndOfStream(Kind kind)
{
    {
        Locker locker { m_lock };
        m_tracks[kind].splicing = false;
        m_tracks[kind].endOfStream = true;
    }
    onQueue([](auto& self) { self.pump(); });
    onMain([](auto& self) { self.tryStart(); });
}

bool ProtectedPlaybackWin::isReadyForMore(Kind kind)
{
    Locker locker { m_lock };
    auto& track = m_tracks[kind];
    return track.unused || track.splicing || track.samples.size() < capacity[kind];
}

void ProtectedPlaybackWin::requestReadyNotification(Kind kind, Function<void()>&& notify)
{
    {
        Locker locker { m_lock };
        m_tracks[kind].notify = WTF::move(notify);
    }
    onQueue([](auto& self) { self.pump(); });
}

// #pragma mark - The player's side

void ProtectedPlaybackWin::setTracks(bool video, bool audio)
{
    if (m_wanted || (!video && !audio))
        return;
    m_wanted = { video, audio };
    tryStart();
}

bool ProtectedPlaybackWin::setEncrypted(std::array<bool, 2> encrypted)
{
    ASSERT(isMainThread());
    if (m_started && ((encrypted[Video] && !m_encrypted[Video]) || (encrypted[Audio] && !m_encrypted[Audio])))
        return false;
    if (!m_started)
        m_encrypted = encrypted;
    return true;
}

void ProtectedPlaybackWin::tryStart()
{
    ASSERT(isMainThread());
    if (m_started || m_failed || m_stopped || !m_wanted)
        return;
    {
        Locker locker { m_lock };
        bool any = false;
        for (auto kind : { Video, Audio }) {
            if (!(*m_wanted)[kind])
                continue;
            // One that has ended before this position is not waited for.
            if (m_tracks[kind].samples.isEmpty() && !m_tracks[kind].endOfStream)
                return;
            any |= !m_tracks[kind].samples.isEmpty();
        }
        if (!any)
            return;
    }
    if (!m_module->hasUsableKey()) {
        if (!std::exchange(m_waitingForKey, true) && m_client.changed)
            m_client.changed();
        return;
    }
    m_started = true;
    onQueue([wanted = *m_wanted, encrypted = m_encrypted, position = m_position, rate = m_rate, volume = m_volume, playing = m_playing](auto& self) {
        self.start(wanted, encrypted, position, rate, volume, playing);
    });
}

void ProtectedPlaybackWin::update()
{
    if (m_started)
        onQueue([](auto& self) { self.refresh(); });
}

void ProtectedPlaybackWin::seek(const MediaTime& time)
{
    ASSERT(isMainThread());
    m_position = m_shownPosition = time.toDouble();
    m_positionAt = { };
    m_hasData = false;
    m_ended = false;
    ++m_seeks;
    ++m_pendingSeeks;
    {
        Locker locker { m_lock };
        for (auto& track : m_tracks) {
            track.samples.clear();
            track.delivered = MediaTime::invalidTime();
            track.nextDecode = MediaTime::invalidTime();
            track.splicing = false;
            track.endOfStream = false;
        }
    }
    onQueue([position = m_position](auto& self) {
        --self.m_pendingSeeks;
        {
            Locker locker { self.m_lock };
            for (auto& track : self.m_tracks)
                track.endSent = false;
        }
        if (!self.m_player)
            return;
        if (self.m_hasMetadata)
            self.m_player->seek(position);
        else
            self.m_startAt = position;
        self.pump();
    });
}

void ProtectedPlaybackWin::setPlaying(bool playing)
{
    if (m_playing == playing)
        return;
    m_shownPosition = m_position = currentTime();
    m_positionAt = { };
    m_playing = playing;
    onQueue([playing](auto& self) {
        if (!self.m_player)
            return;
        // At the end, play() would start again from the beginning.
        if (!playing)
            self.m_player->pause();
        else if (!self.m_player->ended())
            self.m_player->play();
        self.refresh();
    });
}

void ProtectedPlaybackWin::setRate(double rate)
{
    m_shownPosition = m_position = currentTime();
    m_positionAt = m_positionAt ? MonotonicTime::now() : MonotonicTime { };
    m_rate = rate = std::min(rate, maximumRate);
    // Zero is a pause, which setPlaying() makes.
    if (rate > 0) {
        onQueue([rate](auto& self) {
            if (self.m_player)
                self.m_player->setRate(rate);
        });
    }
}

void ProtectedPlaybackWin::setVolume(double volume)
{
    m_volume = volume;
    onQueue([volume](auto& self) {
        if (self.m_player)
            self.m_player->setVolume(volume);
    });
}

double ProtectedPlaybackWin::currentTime() const
{
    auto time = m_position;
    // Between two looks at the engine's clock, and no further.
    if (m_playing && m_hasData && !m_ended && m_positionAt)
        time += std::min(MonotonicTime::now() - m_positionAt, 250_ms).seconds() * m_rate;
    m_shownPosition = std::max(m_shownPosition, time);
    return m_shownPosition;
}

// #pragma mark - The engine's side, on the queue

void ProtectedPlaybackWin::start(std::array<bool, 2> wanted, std::array<bool, 2> encrypted, double position, double rate, double volume, bool playing)
{
    {
        Locker locker { m_lock };
        for (auto kind : { Video, Audio }) {
            if (wanted[kind] && m_tracks[kind].samples.isEmpty()) {
                wanted[kind] = false;
                m_leftOutTrack = true;
            }
        }
    }
    // Without a sound card a sound stream would stop the engine's clock.
    bool usesAudio = wanted[Audio] && (!wanted[Video] || SummitPlayReady::Player::hasSoundOutput());
    std::vector<SummitPlayReady::Track> tracks;
    {
        Locker locker { m_lock };
        for (auto kind : { Video, Audio }) {
            auto& track = m_tracks[kind];
            if (!(kind == Audio ? usesAudio : wanted[Video])) {
                track.unused = true;
                track.samples.clear();
                continue;
            }
            auto description = track.configuration ? describe(*track.configuration) : std::nullopt;
            if (!description) {
                fail();
                return;
            }
            description->encrypted |= encrypted[kind];
            track.codec = description->codec;
            track.index = tracks.size();
            tracks.push_back(WTF::move(*description));
        }
    }
    // The engine's threads call these, some of them while they hold a lock.
    auto look = [protectedThis = Ref { *this }] { protectedThis->onQueue([](auto& self) { self.refresh(); }); };
    SummitPlayReady::Player::Client client;
    client.needsSamples = [protectedThis = Ref { *this }](size_t) { protectedThis->onQueue([](auto& self) { self.pump(); }); };
    client.waitingForKey = [protectedThis = Ref { *this }] {
        protectedThis->onMain([](auto& self) {
            // The engine asks at its first protected sample, also when the
            // key is there: a pause then would never end.
            if (self.m_module->hasUsableKey() && !self.m_hasData)
                return;
            if (!std::exchange(self.m_waitingForKey, true) && self.m_client.changed)
                self.m_client.changed();
        });
    };
    client.metadata = [protectedThis = Ref { *this }] { protectedThis->onQueue([](auto& self) { self.sizeChanged(); }); };
    client.canPlay = look;
    client.waiting = look;
    client.seeked = [protectedThis = Ref { *this }] {
        protectedThis->onQueue([](auto& self) {
            if (self.m_player && !self.m_pendingSeeks)
                self.m_player->settle();
            self.refresh();
        });
    };
    client.ended = look;
    client.failed = [protectedThis = Ref { *this }](uint32_t, int32_t) { protectedThis->fail(); };
    m_player = SummitPlayReady::Player::create(m_module->module(), WTF::move(tracks), WTF::move(client));
    if (!m_player) {
        fail();
        return;
    }
    if (position > 0)
        m_startAt = position;
    m_player->setVolume(volume);
    if (rate > 0 && rate != 1)
        m_player->setRate(rate);
    if (playing)
        m_player->play();
    pump();
}

void ProtectedPlaybackWin::sizeChanged()
{
    if (!m_player)
        return;
    if (!std::exchange(m_hasMetadata, true) && m_startAt)
        m_player->seek(*std::exchange(m_startAt, std::nullopt));
    pump();
    unsigned width = 0;
    unsigned height = 0;
    if (m_player->videoSize(width, height)) {
        m_player->setOutputSize(width, height);
        if (HANDLE surface = m_player->surface()) {
            onMain([surface = Win32Handle::adopt(surface), size = IntSize(width, height)](auto& self) mutable {
                self.m_videoSize = size;
                ProtectedVideosWin::remove(self.m_videoID);
                self.m_videoID = ProtectedVideosWin::add(WTF::move(surface), size);
                if (self.m_client.changed)
                    self.m_client.changed();
            });
        }
    }
    refresh();
}

void ProtectedPlaybackWin::pump()
{
    // Samples of a new position wait until the engine was told of it.
    if (m_pendingSeeks)
        return;
    Vector<Function<void()>, 2> notifications;
    {
        Locker locker { m_lock };
        for (auto kind : { Video, Audio }) {
            auto& track = m_tracks[kind];
            if (m_player && track.index && !m_startAt) {
                while (!track.samples.isEmpty() && m_player->queued(*track.index) < 10) {
                    auto prepared = track.samples.takeFirst();
                    track.delivered = prepared.decodeTime;
                    track.endSent = false;
                    m_player->append(*track.index, WTF::move(prepared.sample));
                }
                if (track.samples.isEmpty() && track.endOfStream && !std::exchange(track.endSent, true))
                    m_player->endOfStream(*track.index);
            }
            if (track.notify && (track.unused || track.splicing || track.samples.size() <= capacity[kind] / 2))
                notifications.append(std::exchange(track.notify, nullptr));
        }
    }
    for (auto& notify : notifications)
        notify();
}

void ProtectedPlaybackWin::refresh()
{
    if (!m_player || m_pendingSeeks || !m_hasMetadata)
        return;
    State state { m_player->currentTime(), m_player->hasCurrentData(), m_player->ended(), m_player->framesShown(), m_player->framesDropped() };
    onMain([state, seeks = m_seeks.load()](auto& self) {
        if (seeks != self.m_seeks)
            return;
        // Media Foundation counts from zero again after a seek.
        auto add = [](unsigned& total, unsigned& last, unsigned now) {
            total += now < last ? now : now - last;
            last = now;
        };
        add(self.m_shown, self.m_engineShown, state.shown);
        add(self.m_dropped, self.m_engineDropped, state.dropped);
        bool changed = self.m_hasData != state.hasData || self.m_ended != state.ended;
        self.m_hasData = state.hasData;
        self.m_ended = state.ended;
        if (state.hasData) {
            self.m_position = state.time;
            self.m_positionAt = MonotonicTime::now();
            if (std::exchange(self.m_waitingForKey, false))
                changed = true;
        } else {
            self.m_position = self.currentTime();
            self.m_positionAt = { };
        }
        if (changed && self.m_client.changed)
            self.m_client.changed();
    });
}

} // namespace WebCore

#endif
