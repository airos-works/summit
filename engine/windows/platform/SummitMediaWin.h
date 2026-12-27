/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include "SummitDecoder.h"
#include "PlaybackQualityWin.h"
#include "SummitPlaybackTimer.h"
#include <array>
#include <atomic>
#include <xaudio2.h>

namespace SummitMedia {

// XAudio2 retains submitted sample memory until OnBufferEnd. A short fixed
// ring applies back-pressure to both the Web Audio render thread and MSE.
// The audio callback only signals an event. It never touches the DOM or PCM.
class Output final : private IXAudio2VoiceCallback {
public:
    Output() = default;
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;
    ~Output()
    {
        if (m_voice)
            m_voice->DestroyVoice();
        if (m_master)
            m_master->DestroyVoice();
        if (m_engine)
            m_engine->Release();
        if (m_event)
            CloseHandle(m_event);
        if (m_com)
            CoUninitialize();
    }

    static constexpr unsigned rate = 48000;
    bool open()
    {
        m_com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!m_event || FAILED(XAudio2Create(&m_engine)) || FAILED(m_engine->CreateMasteringVoice(&m_master)))
            return false;
        WAVEFORMATEX format { WAVE_FORMAT_IEEE_FLOAT, 2, rate, rate * 8, 8, 32, 0 };
        return SUCCEEDED(m_engine->CreateSourceVoice(&m_voice, &format, 0, 4.f, this));
    }

    void setPlaying(bool playing)
    {
        if (m_playing != playing) {
            if (playing)
                m_voice->Start();
            else
                m_voice->Stop();
            m_playing = playing;
        }
    }

    void setVolume(float volume)
    {
        if (m_volume != volume && SUCCEEDED(m_voice->SetVolume(volume)))
            m_volume = volume;
    }
    void setRate(float value)
    {
        if (m_rate != value && SUCCEEDED(m_voice->SetFrequencyRatio(value)))
            m_rate = value;
    }
    bool failed() const { return m_failed; }

    bool writable()
    {
        XAUDIO2_VOICE_STATE state { };
        m_voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued < m_buffers.size())
            return true;
        WaitForSingleObject(m_event, 30);
        return false;
    }

    bool write(std::span<const float> data)
    {
        if (data.empty())
            return true;
        if (data.size_bytes() > XAUDIO2_MAX_BUFFER_BYTES)
            return false;
        auto& samples = m_buffers[m_next];
        samples.assign(data.begin(), data.end());
        XAUDIO2_BUFFER buffer { };
        buffer.AudioBytes = static_cast<UINT32>(data.size_bytes());
        buffer.pAudioData = reinterpret_cast<const BYTE*>(samples.data());
        if (FAILED(m_voice->SubmitSourceBuffer(&buffer)))
            return false;
        m_next = (m_next + 1) % m_buffers.size();
        return true;
    }

private:
    void STDMETHODCALLTYPE OnBufferEnd(void*) final { SetEvent(m_event); }
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT) final { m_failed = true; SetEvent(m_event); }
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) final { }
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() final { }
    void STDMETHODCALLTYPE OnStreamEnd() final { }
    void STDMETHODCALLTYPE OnBufferStart(void*) final { }
    void STDMETHODCALLTYPE OnLoopEnd(void*) final { }

    IXAudio2* m_engine { nullptr };
    IXAudio2MasteringVoice* m_master { nullptr };
    IXAudio2SourceVoice* m_voice { nullptr };
    HANDLE m_event { nullptr };
    bool m_com { false };
    bool m_playing { false };
    float m_volume { 1 };
    float m_rate { 1 };
    std::atomic<bool> m_failed { false };
    size_t m_next { 0 };
    std::array<std::vector<float>, 3> m_buffers;
};

} // namespace SummitMedia
