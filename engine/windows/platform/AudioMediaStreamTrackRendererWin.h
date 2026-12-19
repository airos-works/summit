/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#if ENABLE(MEDIA_STREAM) && USE(SUMMIT)

#include "AudioMediaStreamTrackRenderer.h"
#include <wtf/Condition.h>
#include <wtf/Lock.h>
#include <wtf/Threading.h>
#include <wtf/Vector.h>

namespace WebCore {

// Plays a stream's audio track (a WebRTC peer, a microphone a page listens
// to) through an XAudio2 voice of its own, as air/OS plays it through a
// BSoundPlayer (AudioMediaStreamTrackRendererHaiku). Samples wait in a short
// FIFO: a stream is live, so what arrives late is dropped, not played late.
class AudioMediaStreamTrackRendererWin final : public AudioMediaStreamTrackRenderer {
public:
    static Ref<AudioMediaStreamTrackRendererWin> create(Init&& init) { return adoptRef(*new AudioMediaStreamTrackRendererWin(WTF::move(init))); }
    ~AudioMediaStreamTrackRendererWin();

private:
    explicit AudioMediaStreamTrackRendererWin(Init&&);

    void start(CompletionHandler<void()>&&) final;
    void stop() final;
    void clear() final;
    void pushSamples(const MediaTime&, const PlatformAudioData&, const AudioStreamDescription&, size_t) final;
    void setVolume(float) final;

    void startOutput();
    void stopOutput();
    void play();
    size_t fill(std::span<float>);

    Lock m_lock;
    Vector<float> m_fifo WTF_GUARDED_BY_LOCK(m_lock);
    size_t m_readIndex WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    size_t m_available WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    bool m_waitingForData WTF_GUARDED_BY_LOCK(m_lock) { true };
    double m_sampleRate WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    unsigned m_channelCount WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    // Set when the format changes: the output thread opens a new voice.
    bool m_formatChanged WTF_GUARDED_BY_LOCK(m_lock) { false };

    std::atomic<bool> m_started { false };
    std::atomic<float> m_gain { 1 };

    Lock m_threadLock;
    RefPtr<Thread> m_thread WTF_GUARDED_BY_LOCK(m_threadLock);
    std::atomic<bool> m_stopping { false };
};

} // namespace WebCore

#endif // ENABLE(MEDIA_STREAM) && USE(SUMMIT)
