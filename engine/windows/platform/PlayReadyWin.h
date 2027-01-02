/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Windows' own PlayReady, reached through Media Foundation. Nothing here
// decrypts: the system's content decryption module gets the licence, and the
// media engine decrypts, decodes and shows the pictures in the system's
// protected process. The page and Summit never see a key or a clear picture.
// Free of WebKit types, so that a small program can run it alone.
namespace SummitPlayReady {

using KeyID = std::array<uint8_t, 16>;

enum class KeyStatus { Usable, Expired, OutputDownscaled, OutputRestricted, Pending, InternalError, Released };
enum class MessageType { LicenseRequest, LicenseRenewal, LicenseRelease, IndividualizationRequest };

struct Subsample {
    uint32_t clear;
    uint32_t encrypted;
};

struct Sample {
    std::vector<uint8_t> data; // H.264 and HEVC as Annex B.
    int64_t time { 0 }; // In units of 100 ns, as is the duration.
    int64_t duration { 0 };
    bool key { false };
    bool encrypted { false };
    bool cbcs { false };
    uint32_t cryptBlocks { 0 };
    uint32_t skipBlocks { 0 };
    KeyID keyID { };
    std::vector<uint8_t> iv;
    std::vector<Subsample> subsamples;
};

struct Track {
    enum class Codec { H264, HEVC, AAC };
    Codec codec { Codec::H264 };
    bool encrypted { false };
    unsigned width { 0 };
    unsigned height { 0 };
    unsigned channels { 0 };
    unsigned sampleRate { 0 };
    std::vector<uint8_t> config; // AAC's AudioSpecificConfig.
    bool isVideo() const { return codec != Codec::AAC; }
};

// One content decryption module, as one MediaKeys object has. Its callbacks
// come on Media Foundation's threads.
class Module {
public:
    struct Session {
        std::function<void(MessageType, std::vector<uint8_t>&&)> message;
        std::function<void()> keysChanged;
    };

    // robustness: "2000" (software) or "3000" (hardware), or empty.
    static bool supports(const wchar_t* robustness, bool persistent);
    // origin: 32 hexadecimal digits. store: a folder for this origin only.
    static std::shared_ptr<Module> create(const std::wstring& origin, const std::wstring& store, bool hardware);
    virtual ~Module() = default;

    virtual uint64_t createSession(Session&&) = 0;
    virtual bool generateRequest(uint64_t session, const std::vector<uint8_t>& initData) = 0;
    virtual std::wstring sessionID(uint64_t) = 0;
    virtual bool update(uint64_t session, const std::vector<uint8_t>& licence) = 0;
    virtual std::vector<std::pair<KeyID, KeyStatus>> keys(uint64_t session) = 0;
    // Milliseconds since 1970, or NaN.
    virtual double expiration(uint64_t session) = 0;
    virtual void close(uint64_t session) = 0;
    virtual bool setServerCertificate(const std::vector<uint8_t>&) = 0;
};

// Plays the tracks given to it. The caller keeps the queues filled.
class Player {
public:
    struct Client {
        std::function<void(size_t track)> needsSamples;
        std::function<void()> waitingForKey;
        std::function<void()> metadata;
        std::function<void()> canPlay;
        std::function<void()> waiting;
        std::function<void()> seeked;
        std::function<void()> ended;
        std::function<void(uint32_t code, int32_t result)> failed;
        std::function<void(int event)> trace;
    };

    // Without a sound card an audio track would stop the clock: leave it out.
    static bool hasSoundOutput();
    static std::shared_ptr<Player> create(std::shared_ptr<Module>, std::vector<Track>&&, Client&&);
    virtual ~Player() = default;

    virtual void append(size_t track, Sample&&) = 0;
    virtual void endOfStream(size_t track) = 0;
    virtual size_t queued(size_t track) = 0;
    virtual void play() = 0;
    virtual void pause() = 0;
    // Drops the queues. Then append the samples from the new position on.
    virtual void seek(double seconds) = 0;
    // After the seeked event: samples flow whatever position the engine chose.
    virtual void settle() = 0;
    virtual void setRate(double) = 0;
    virtual void setVolume(double) = 0;
    virtual double currentTime() = 0;
    // Whether there is a picture (or sound) at the current position.
    virtual bool hasCurrentData() = 0;
    virtual bool ended() = 0;
    virtual bool videoSize(unsigned& width, unsigned& height) = 0;
    virtual void setOutputSize(unsigned width, unsigned height) = 0;
    // A DirectComposition surface handle the caller closes.
    virtual void* surface() = 0;
    virtual unsigned framesShown() = 0;
    virtual unsigned framesDropped() = 0;
    virtual void stop() = 0;
};

} // namespace SummitPlayReady
