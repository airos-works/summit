/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"

#if USE(SUMMIT) && ENABLE(WEB_AUDIO)
#include "SummitMediaWin.h"
#include "AudioBus.h"
#include "AudioDestinationResampler.h"
#include "AudioFileReader.h"
#include "AudioUtilities.h"
#include "SharedAudioDestination.h"
#include <chrono>
#include <thread>
#include <wtf/MainThread.h>
#include <wtf/Threading.h>
#include <wtf/ThreadSafeWeakPtr.h>

namespace WebCore {

class SummitAudioDestination final : public AudioDestinationResampler,
    public ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr<SummitAudioDestination, WTF::DestructionThread::Main> {
public:
    explicit SummitAudioDestination(const CreationOptions& options)
        : AudioDestinationResampler(options, hardwareSampleRate())
    {
    }

    ~SummitAudioDestination() { stopThread(); }
    void ref() const final { ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr::ref(); }
    void deref() const final { ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr::deref(); }

private:
    static constexpr size_t frames = 4 * AudioUtilities::renderQuantumSize;
    MediaTime outputLatency() const final { return MediaTime(2 * frames, SummitMedia::Output::rate); }

    void startRendering(CompletionHandler<void(bool)>&& completion) final
    {
        if (!m_thread) {
            m_stopping = false;
            m_thread = Thread::create("Summit Web Audio"_s, [this] { play(); }, ThreadType::Audio, Thread::QOS::UserInteractive);
        }
        setIsPlaying(true);
        callOnMainThread([completion = WTF::move(completion)]() mutable { completion(true); });
    }

    void stopRendering(CompletionHandler<void(bool)>&& completion) final
    {
        stopThread();
        setIsPlaying(false);
        callOnMainThread([completion = WTF::move(completion)]() mutable { completion(true); });
    }

    void stopThread()
    {
        m_stopping = true;
        if (m_thread)
            m_thread->waitForCompletion();
        m_thread = nullptr;
    }

    void play()
    {
        SummitMedia::Output output;
        bool available = output.open();
        if (available)
            output.setPlaying(true);
        unsigned channels = m_outputBus->numberOfChannels();
        Vector<float> planes(frames * channels);
        std::array<float, 2 * frames> stereo { };
        while (!m_stopping) {
            available &= !output.failed();
            if (available && !output.writable())
                continue;
            auto start = std::chrono::steady_clock::now();
            for (unsigned channel = 0; channel < channels; ++channel)
                m_outputBus->setChannelMemory(channel, planes.mutableSpan().subspan(channel * frames, frames));
            auto count = pullRendered(frames);
            render(m_framesPlayed / sampleRate(), MonotonicTime::now(), count);
            m_framesPlayed += frames;
            if (available) {
                for (size_t i = 0; i < frames; ++i) {
                    stereo[i * 2] = channels ? planes[i] : 0.f;
                    stereo[i * 2 + 1] = channels > 1 ? planes[frames + i] : stereo[i * 2];
                }
                available = output.write(stereo);
            }
            // A machine without an output device still has an AudioContext
            // clock. Avoid an unpaced render loop when the device disappears.
            if (!available)
                std::this_thread::sleep_until(start + std::chrono::microseconds(frames * 1000000 / SummitMedia::Output::rate));
        }
    }

    RefPtr<Thread> m_thread;
    std::atomic<bool> m_stopping { false };
    double m_framesPlayed { 0 };
};

Ref<AudioDestination> AudioDestination::create(const CreationOptions& options)
{
    return SharedAudioDestination::create(options, [](const CreationOptions& options) {
        return adoptRef(*new SummitAudioDestination(options));
    });
}

float AudioDestination::hardwareSampleRate() { return SummitMedia::Output::rate; }
unsigned long AudioDestination::maxChannelCount() { return 2; }

RefPtr<AudioBus> createBusFromInMemoryAudioFile(std::span<const uint8_t> data, bool mixToMono, float sampleRate)
{
    SummitMedia::MemoryInput input;
    auto* format = input.open(data);
    if (!format)
        return nullptr;
    int index = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (index < 0)
        return nullptr;
    auto* stream = format->streams[index];
    auto& metadata = *stream->codecpar;
    int rate = sampleRate > 0 && sampleRate <= 768000 ? static_cast<int>(sampleRate) : metadata.sample_rate;
    int channels = mixToMono ? 1 : metadata.ch_layout.nb_channels;
    SummitMedia::Decoder decoder;
    if (channels < 1 || channels > 32 || !rate || decoder.open(metadata, stream->time_base) < 0)
        return nullptr;
    SummitMedia::AudioConverter converter;
    std::vector<float> samples, block;
    auto append = [&](AVFrame* frame) {
        if (!converter.convert(frame, rate, channels, block) || samples.size() + block.size() > 64 * 1024 * 1024)
            return false;
        samples.insert(samples.end(), block.begin(), block.end());
        return true;
    };
    auto release = [](AVPacket* p) { av_packet_free(&p); };
    std::unique_ptr<AVPacket, decltype(release)> packet(av_packet_alloc(), release);
    if (!packet)
        return nullptr;
    for (;;) {
        av_packet_unref(packet.get());
        int result = av_read_frame(format, packet.get());
        bool drain = result == AVERROR_EOF;
        if (result < 0 && !drain)
            return nullptr;
        if (!drain && packet->stream_index != index)
            continue;
        if (decoder.send(drain ? nullptr : packet.get()) < 0)
            return nullptr;
        while (!(result = decoder.receive())) {
            if (!append(&decoder.frame()))
                return nullptr;
        }
        if (result != AVERROR(EAGAIN) && result != AVERROR_EOF)
            return nullptr;
        if (drain)
            break;
    }
    if (!append(nullptr) || samples.empty())
        return nullptr;
    size_t frames = samples.size() / channels;
    auto bus = AudioBus::create(channels, frames);
    for (int channel = 0; channel < channels; ++channel) {
        auto destination = bus->channel(channel)->mutableSpan();
        for (size_t i = 0; i < frames; ++i)
            destination[i] = samples[i * channels + channel];
    }
    bus->setSampleRate(rate);
    return bus;
}

} // namespace WebCore
#endif
