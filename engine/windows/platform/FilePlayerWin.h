/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include "DashPlaybackHaiku.h"
#include <wtf/RefPtr.h>

namespace WebCore {

class SummitFileReader;

// A single playback clock, seek path and pair of decoders serve adaptive
// streams and progressive files. Only the packet source differs.
class PlaybackWin {
public:
    PlaybackWin(SummitDASH::Player::Hooks&&, bool progressive);
    ~PlaybackWin();
    bool isFile() const { return !m_stream; }
    void start(const std::string&, double utc, double monotonic);
    void stop();
    void seek(double);
    void tick(double mediaTime, double monotonicTime);
    void complete(uint64_t, std::vector<uint8_t>&&, const std::string&, double elapsedSeconds, int64_t size);
    void failed(uint64_t);
    bool isStopped() const;
    bool hasMetadata() const;
    bool hasVideo() const;
    bool hasAudio() const;
    bool hasEnded() const;
    bool hasCurrentData() const;
    double duration() const;
    double bufferedStart() const;
    double bufferedEnd() const;
    double seekableStart() const { return m_stream ? m_stream->seekableStart() : 0; }
    double seekableEnd() const { return m_stream ? m_stream->seekableEnd() : duration(); }
    bool isLive() const { return m_stream && m_stream->isLive(); }
    bool isHLS() const { return m_stream && m_stream->isHLS(); }
    bool hasEnqueueablePackets() const { return m_stream && m_stream->hasEnqueueablePackets(); }
    uint64_t selectedBandwidth() const { return m_stream ? m_stream->selectedBandwidth() : 0; }

private:
    std::unique_ptr<SummitDASH::Player> m_stream;
    RefPtr<SummitFileReader> m_file;
};

} // namespace WebCore
