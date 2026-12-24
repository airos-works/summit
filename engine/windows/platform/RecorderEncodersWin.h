/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

// Windows' own H.264 and AAC encoders (Media Foundation transforms) for
// MediaRecorder's MP4 files (#878). Nothing is shipped with Summit for them:
// an edition of Windows without its media features has neither, and
// isAvailable() then says so. No engine types, so that
// tools/windows/RecorderEncodersTest.cpp can use them alone.
namespace WebCore {

class H264RecorderEncoderWin {
public:
    // An H.264 picture in Annex B form; time as it was given to encode().
    using Output = std::function<void(std::span<const uint8_t>, int64_t milliseconds, bool isKey)>;

    static bool isAvailable();
    // The profile is H.264's number: 66 (baseline), 77 (main) or 100 (high).
    static std::unique_ptr<H264RecorderEncoderWin> create(int width, int height, unsigned bitRate, double frameRate, unsigned profile);
    ~H264RecorderEncoderWin();

    struct Plane {
        const uint8_t* data;
        size_t stride;
    };
    // An I420 picture of the size given to create().
    bool encode(const Plane (&)[3], int64_t milliseconds, const Output&);
    void finish(const Output&);

private:
    struct Transform;
    H264RecorderEncoderWin(std::unique_ptr<Transform>&&, int width, int height, double frameRate);
    std::unique_ptr<Transform> m_transform;
    int m_width;
    int m_height;
    double m_frameRate;
};

class AACRecorderEncoderWin {
public:
    // One AAC-LC frame without a header: samplesPerFrame samples a channel.
    using Output = std::function<void(std::span<const uint8_t>)>;
    static constexpr unsigned samplesPerFrame = 1024;

    static bool isAvailable();
    // 48 kHz stereo. Windows has 96, 128, 160 and 192 kbit/s; the nearest is used.
    static std::unique_ptr<AACRecorderEncoderWin> create(unsigned bitRate);
    ~AACRecorderEncoderWin();

    // Interleaved samples, any number.
    bool encode(std::span<const float>, const Output&);
    void finish(const Output&);
    // The AudioSpecificConfig of the file's esds box.
    const std::vector<uint8_t>& configuration() const { return m_configuration; }
    unsigned bitRate() const { return m_bitRate; }

private:
    struct Transform;
    AACRecorderEncoderWin(std::unique_ptr<Transform>&&, std::vector<uint8_t>&&, unsigned bitRate);
    std::unique_ptr<Transform> m_transform;
    std::vector<uint8_t> m_configuration;
    unsigned m_bitRate;
    uint64_t m_samples { 0 };
};

} // namespace WebCore
