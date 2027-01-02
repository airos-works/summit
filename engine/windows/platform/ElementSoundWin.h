/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#if ENABLE(WEB_AUDIO)

#include "AudioBus.h"
#include "AudioChannel.h"
#include "AudioSourceProvider.h"
#include "AudioSourceProviderClient.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <span>
#include <vector>
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/ThreadSafeRefCounted.h>

namespace WebCore {

// The sound of an audio or video element on its way into Web Audio
// (createMediaElementSource(), summit#959). The player's audio worker writes
// what it would give to the device; the context's render thread reads it.
// One writer, one reader, no locks.
//
// Both follow a clock of their own: the worker the media clock, the reader
// the sound device. The reader keeps a short reserve and corrects a drift by
// reading up to 0.2 % faster or slower, so that sound and picture stay
// together however long the film is.
class ElementSoundWin final : public ThreadSafeRefCounted<ElementSoundWin>, public AudioSourceProvider {
public:
    static Ref<ElementSoundWin> create() { return adoptRef(*new ElementSoundWin); }
    void ref() const final { ThreadSafeRefCounted::ref(); }
    void deref() const final { ThreadSafeRefCounted::deref(); }

    static constexpr unsigned rate = 48000;

    // Main thread. The node asks its element about the origin in setFormat()
    // and stays silent when the page may not hear the sound.
    void setClient(WeakPtr<AudioSourceProviderClient>&& client) final
    {
        m_client = WTF::move(client);
        discard();
        m_connected = !!m_client;
        // Not at once: the element calls this with the node's lock held while it
        // makes a new player, and setFormat() takes that lock.
        if (m_client)
            callOnMainThread([protectedThis = Ref { *this }] { protectedThis->checkOrigin(); });
    }
    void checkOrigin()
    {
        ASSERT(isMainThread());
        if (RefPtr client = m_client.get())
            client->setFormat(2, rate);
    }

    // The element plays into the page's graph and no longer to the device.
    bool connected() const { return m_connected; }

    // The player's worker. Interleaved stereo; speed is what the samples
    // still have to be played at.
    void write(std::span<const float> samples, float volume, double speed)
    {
        if (samples.size() < 2)
            return;
        ensureStorage();
        auto position = m_written.load(std::memory_order_relaxed);
        const size_t room = capacity - guard - static_cast<size_t>(std::min<uint64_t>(position - m_read.load(std::memory_order_acquire), capacity - guard));
        const size_t frames = samples.size() / 2;
        const bool stretch = speed != 1 && speed > 0;
        if (!stretch)
            m_phase = 0;
        const double wanted = stretch ? std::ceil((frames - m_phase) / speed) : frames;
        // A suspended context reads nothing. What does not fit is left out.
        if (!(wanted > 0 && wanted <= room)) {
            m_phase = 0;
            m_gain = volume;
            return;
        }
        const auto output = static_cast<size_t>(wanted);
        const float step = (volume - m_gain) / output;
        for (size_t i = 0; i < output; ++i) {
            size_t index = i;
            float part = 0;
            if (stretch) {
                index = std::min(static_cast<size_t>(m_phase), frames - 1);
                part = static_cast<float>(m_phase - index);
                m_phase += speed;
            }
            const size_t next = std::min(index + 1, frames - 1);
            m_gain += step;
            auto* target = m_samples.data() + 2 * ((position + i) & mask);
            for (size_t channel = 0; channel < 2; ++channel) {
                const float from = samples[2 * index + channel];
                target[channel] = (part ? from + part * (samples[2 * next + channel] - from) : from) * m_gain;
            }
        }
        if (stretch)
            m_phase = std::max(0., m_phase - frames);
        m_gain = volume;
        m_written.store(position + output, std::memory_order_release);
    }

    // A jump: what was written before is not played any more.
    void discard() { m_discarded.store(m_written.load(std::memory_order_acquire), std::memory_order_release); }

    // The context's render thread.
    void provideInput(AudioBus& bus, size_t frames) final
    {
        const auto now = MonotonicTime::now();
        const bool slept = now - m_lastRead > 200_ms;
        m_lastRead = now;
        // A discard publishes a write position. Read it first so the write
        // snapshot cannot lag behind it and underflow the available count.
        const auto discarded = m_discarded.load(std::memory_order_acquire);
        const auto written = m_written.load(std::memory_order_acquire);
        auto read = m_read.load(std::memory_order_relaxed);
        if (discarded > read) {
            read = discarded;
            m_primed = false;
        }
        // The context was suspended: go on with what is played now.
        if (slept) {
            read = written;
            m_primed = false;
        }
        if (!m_primed) {
            if (written - read < reserve || bus.numberOfChannels() < 2)
                return silence(bus, read);
            m_primed = true;
            m_fraction = 0;
            m_step = 1;
            startWindow();
        }
        const double span = m_fraction + frames * m_step;
        const auto needed = static_cast<uint64_t>(span) + 3;
        if (written - read < needed || bus.numberOfChannels() < 2) {
            m_primed = false;
            return silence(bus, read);
        }
        m_least = std::min(m_least, written - read);
        auto left = bus.channel(0)->mutableSpan().first(frames);
        auto right = bus.channel(1)->mutableSpan().first(frames);
        if (m_step == 1 && !m_fraction) {
            for (size_t i = 0; i < frames; ++i) {
                const auto* from = m_samples.data() + 2 * ((read + i) & mask);
                left[i] = from[0];
                right[i] = from[1];
            }
        } else {
            for (size_t i = 0; i < frames; ++i) {
                const double at = m_fraction + i * m_step;
                const auto whole = static_cast<uint64_t>(at);
                const float part = static_cast<float>(at - whole);
                left[i] = between(read + whole, part, 0);
                right[i] = between(read + whole, part, 1);
            }
        }
        const auto whole = static_cast<uint64_t>(span);
        m_fraction = span - whole;
        read += whole;
        m_windowFrames += frames;
        if (m_windowFrames >= rate) {
            // The least that was left in the last second.
            const double excess = static_cast<double>(m_least) - reserve;
            if (excess > tooLate) {
                read += static_cast<uint64_t>(excess);
                m_step = 1;
            } else
                m_step = std::abs(excess) < tolerance ? 1 : 1 + std::clamp(excess / rate * .05, -.002, .002);
            startWindow();
        }
        m_read.store(read, std::memory_order_release);
    }

private:
    ElementSoundWin() = default;

    static constexpr size_t capacity = 65536; // 1.4 s
    static constexpr size_t mask = capacity - 1;
    static constexpr size_t guard = 8; // the reader looks one frame back
    static constexpr uint64_t reserve = rate * 30 / 1000;
    static constexpr double tolerance = rate * 4 / 1000;
    static constexpr double tooLate = rate * 150 / 1000;

    void silence(AudioBus& bus, uint64_t read)
    {
        bus.zero();
        m_read.store(read, std::memory_order_release);
    }
    void startWindow()
    {
        m_least = UINT64_MAX;
        m_windowFrames = 0;
    }
    void ensureStorage()
    {
        if (m_samples.empty())
            m_samples.resize(2 * capacity);
    }
    // Catmull-Rom between two frames.
    float between(uint64_t frame, float t, size_t channel) const
    {
        auto at = [&](uint64_t position) { return m_samples[2 * (position & mask) + channel]; };
        const float a = at(frame - 1), b = at(frame), c = at(frame + 1), d = at(frame + 2);
        return b + .5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
    }

    WeakPtr<AudioSourceProviderClient> m_client; // main thread
    std::atomic<bool> m_connected { false };
    // Allocated by the first write; the reader sees it through m_written.
    std::vector<float> m_samples;
    std::atomic<uint64_t> m_written { 1 };
    std::atomic<uint64_t> m_read { 1 };
    std::atomic<uint64_t> m_discarded { 1 };

    // The worker's.
    float m_gain { 1 };
    double m_phase { 0 };

    // The render thread's.
    MonotonicTime m_lastRead;
    bool m_primed { false };
    double m_fraction { 0 };
    double m_step { 1 };
    uint64_t m_least { UINT64_MAX };
    size_t m_windowFrames { 0 };
};

} // namespace WebCore

#endif // ENABLE(WEB_AUDIO)
