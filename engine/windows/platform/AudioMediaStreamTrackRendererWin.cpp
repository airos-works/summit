/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"
#include "AudioMediaStreamTrackRendererWin.h"

#if ENABLE(MEDIA_STREAM) && USE(SUMMIT)

#include "HaikuAudioData.h"
#if USE(LIBWEBRTC)
#include "HaikuVoiceProcessing.h"
#endif
#include <wtf/CompletionHandler.h>
#include <array>
#include <windows.h>
#include <xaudio2.h>

namespace WebCore {

// How much may wait: a stream that runs ahead of the sound device loses the
// oldest samples beyond this.
static constexpr double maximumLatency = 0.25;
// After running dry, output waits for this much before playing again, so a
// late packet does not turn into a crackle of tiny gaps.
static constexpr double restartThreshold = 0.04;
// Buffers of 10 ms, as the streams come; three queued at most.
static constexpr size_t queuedBuffers = 3;

AudioMediaStreamTrackRendererWin::AudioMediaStreamTrackRendererWin(Init&& init)
    : AudioMediaStreamTrackRenderer(WTF::move(init))
{
}

AudioMediaStreamTrackRendererWin::~AudioMediaStreamTrackRendererWin()
{
    stopOutput();
}

void AudioMediaStreamTrackRendererWin::start(CompletionHandler<void()>&& callback)
{
    m_started = true;
    callback();
}

void AudioMediaStreamTrackRendererWin::stop()
{
    m_started = false;
    stopOutput();
    clear();
}

void AudioMediaStreamTrackRendererWin::clear()
{
    Locker locker { m_lock };
    m_readIndex = 0;
    m_available = 0;
    m_waitingForData = true;
}

void AudioMediaStreamTrackRendererWin::setVolume(float volume)
{
    AudioMediaStreamTrackRenderer::setVolume(volume);
    m_gain = volume;
}

void AudioMediaStreamTrackRendererWin::pushSamples(const MediaTime&, const PlatformAudioData& data, const AudioStreamDescription& description, size_t frameCount)
{
    if (!m_started || !is<HaikuAudioData>(data))
        return;
    auto& audio = downcast<HaikuAudioData>(data);
    unsigned channels = audio.channelCount();
    double rate = description.sampleRate();
    if (!channels || channels > 8 || rate < 8000 || rate > 384000)
        return;
    frameCount = std::min(frameCount, audio.frameCount());
    auto samples = audio.samples().first(frameCount * channels);
    {
        Locker locker { m_lock };
        if (rate != m_sampleRate || channels != m_channelCount) {
            m_sampleRate = rate;
            m_channelCount = channels;
            m_fifo.fill(0, static_cast<size_t>(rate * maximumLatency) * channels);
            m_readIndex = 0;
            m_available = 0;
            m_waitingForData = true;
            m_formatChanged = true;
        }
        size_t capacity = m_fifo.size();
        if (!capacity)
            return;
        if (samples.size() > capacity)
            samples = samples.last(capacity - capacity % channels);
        // Forget the oldest samples that do not fit.
        if (m_available + samples.size() > capacity) {
            size_t drop = m_available + samples.size() - capacity;
            m_readIndex = (m_readIndex + drop) % capacity;
            m_available -= drop;
        }
        size_t writeIndex = (m_readIndex + m_available) % capacity;
        size_t first = std::min(samples.size(), capacity - writeIndex);
        memcpy(m_fifo.mutableSpan().subspan(writeIndex).data(), samples.data(), first * sizeof(float));
        if (first < samples.size())
            memcpy(m_fifo.mutableSpan().data(), samples.subspan(first).data(), (samples.size() - first) * sizeof(float));
        m_available += samples.size();
    }
    startOutput();
}

void AudioMediaStreamTrackRendererWin::startOutput()
{
    Locker locker { m_threadLock };
    if (m_thread)
        return;
    m_stopping = false;
    m_thread = Thread::create("Summit stream audio"_s, [this] { play(); }, ThreadType::Audio, Thread::QOS::UserInteractive);
}

void AudioMediaStreamTrackRendererWin::stopOutput()
{
    RefPtr<Thread> thread;
    {
        Locker locker { m_threadLock };
        thread = std::exchange(m_thread, nullptr);
    }
    m_stopping = true;
    if (thread && &Thread::currentSingleton() != thread.get())
        thread->waitForCompletion();
#if USE(LIBWEBRTC)
    if (HaikuVoiceProcessing::isListening())
        HaikuVoiceProcessing::singleton().renderEnded(this);
#endif
}

// Up to `output.size()` samples from the FIFO; silence for the rest.
size_t AudioMediaStreamTrackRendererWin::fill(std::span<float> output)
{
    size_t copied = 0;
    {
        Locker locker { m_lock };
        size_t capacity = m_fifo.size();
        if (capacity && m_channelCount) {
            if (m_waitingForData && m_available >= static_cast<size_t>(m_sampleRate * restartThreshold) * m_channelCount)
                m_waitingForData = false;
            if (!m_waitingForData) {
                copied = std::min(output.size(), m_available);
                size_t first = std::min(copied, capacity - m_readIndex);
                memcpy(output.data(), m_fifo.span().subspan(m_readIndex).data(), first * sizeof(float));
                if (first < copied)
                    memcpy(output.data() + first, m_fifo.span().data(), (copied - first) * sizeof(float));
                m_readIndex = (m_readIndex + copied) % capacity;
                m_available -= copied;
                if (copied < output.size())
                    m_waitingForData = true;
            }
        }
    }
    float gain = m_gain;
    if (gain != 1) {
        for (size_t i = 0; i < copied; ++i)
            output[i] *= gain;
    }
    if (copied < output.size())
        memset(output.data() + copied, 0, (output.size() - copied) * sizeof(float));
    return copied;
}

namespace {

class VoiceEvents final : public IXAudio2VoiceCallback {
public:
    explicit VoiceEvents(HANDLE event)
        : m_event(event)
    {
    }
    std::atomic<bool> failed { false };

private:
    void STDMETHODCALLTYPE OnBufferEnd(void*) final { SetEvent(m_event); }
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT) final { failed = true; SetEvent(m_event); }
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) final { }
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() final { }
    void STDMETHODCALLTYPE OnStreamEnd() final { }
    void STDMETHODCALLTYPE OnBufferStart(void*) final { }
    void STDMETHODCALLTYPE OnLoopEnd(void*) final { }

    HANDLE m_event;
};

} // namespace

// The output thread: one XAudio2 voice in the stream's own format (XAudio2
// converts it for the device), fed 10 ms at a time. A stream that stops
// sending plays silence; the voice closes with the renderer.
void AudioMediaStreamTrackRendererWin::play()
{
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    VoiceEvents events(event);
    IXAudio2* engine = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* voice = nullptr;
    std::array<Vector<float>, queuedBuffers + 1> buffers;
    size_t next = 0;
    double rate = 0;
    unsigned channels = 0;
    bool deviceFailed = !event || FAILED(XAudio2Create(&engine)) || FAILED(engine->CreateMasteringVoice(&master));
    if (deviceFailed)
        WTFLogAlways("Summit: no sound device for stream audio");

    auto closeVoice = [&] {
        if (voice) {
            voice->Stop();
            voice->FlushSourceBuffers();
            voice->DestroyVoice();
            voice = nullptr;
        }
    };

    while (!m_stopping) {
        {
            Locker locker { m_lock };
            if (std::exchange(m_formatChanged, false) || !voice) {
                rate = m_sampleRate;
                channels = m_channelCount;
            }
        }
        if (!rate || !channels) {
            WaitForSingleObject(event, 10);
            continue;
        }
        size_t chunk = static_cast<size_t>(rate / 100) * channels;
        if (!deviceFailed && (!voice || buffers[0].size() != chunk || events.failed)) {
            closeVoice();
            events.failed = false;
            WAVEFORMATEX format { WAVE_FORMAT_IEEE_FLOAT, static_cast<WORD>(channels), static_cast<DWORD>(rate),
                static_cast<DWORD>(rate * channels * sizeof(float)), static_cast<WORD>(channels * sizeof(float)), 32, 0 };
            if (FAILED(engine->CreateSourceVoice(&voice, &format, 0, 2.f, &events))) {
                voice = nullptr;
                deviceFailed = true;
            } else {
                for (auto& buffer : buffers)
                    buffer.fill(0, chunk);
                voice->Start();
            }
        }
        if (deviceFailed) {
            // No device: keep the FIFO moving at the stream's pace.
            Vector<float> discard(chunk);
            fill(discard.mutableSpan());
            Sleep(10);
            continue;
        }
        XAUDIO2_VOICE_STATE state { };
        voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued >= queuedBuffers) {
            WaitForSingleObject(event, 30);
            continue;
        }
        auto& samples = buffers[next];
        size_t copied = fill(samples.mutableSpan());
#if USE(LIBWEBRTC)
        // What the speakers play is the echo the microphone's processing removes.
        if (copied && HaikuVoiceProcessing::isListening())
            HaikuVoiceProcessing::singleton().analyzeRender(this, samples.span(), channels, static_cast<unsigned>(rate));
#else
        UNUSED_PARAM(copied);
#endif
        XAUDIO2_BUFFER buffer { };
        buffer.AudioBytes = static_cast<UINT32>(samples.size() * sizeof(float));
        buffer.pAudioData = reinterpret_cast<const BYTE*>(samples.span().data());
        if (FAILED(voice->SubmitSourceBuffer(&buffer)))
            events.failed = true;
        next = (next + 1) % buffers.size();
    }
    closeVoice();
    if (master)
        master->DestroyVoice();
    if (engine)
        engine->Release();
    if (event)
        CloseHandle(event);
    if (com)
        CoUninitialize();
}

} // namespace WebCore

#endif // ENABLE(MEDIA_STREAM) && USE(SUMMIT)
