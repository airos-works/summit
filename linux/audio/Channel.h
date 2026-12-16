// The private channel between a sandboxed WPE web process and its audio
// helper. One request and one reply per SOCK_SEQPACKET message. Both ends
// ship in the same package and have the same ABI.
#pragma once

#include <cstddef>
#include <cstdint>

namespace summit::audio {

constexpr int kUI = 3;
constexpr int kWeb = 4;
constexpr size_t kMaxStreams = 32;
constexpr size_t kMaxDevices = 64;

// Only the UI owns the sending end of the permission channel.
enum class Microphone : uint8_t { Closed, Open, Muted };
enum class Operation : uint32_t { Enumerate, Play, Record, Watch };

struct Request {
    Operation operation;
    uint32_t device; // A helper-issued number. Zero means the default output.
};

// Device names, properties and file descriptors travel to the renderer
// only. It never gives the helper a name to open, or a descriptor to use.
struct Device {
    uint32_t number;
    uint8_t input;
    uint8_t isDefault;
    char label[192];
    char node[192];
};

// Each stream carries only complete PCM frames in packets up to 10 ms.
constexpr unsigned kRate = 48000;
constexpr unsigned kOutputFrame = sizeof(float) * 2;
constexpr unsigned kInputFrame = sizeof(int16_t);
constexpr unsigned kFrames = kRate / 100;
constexpr auto kOutputCaps = "audio/x-raw,format=F32LE,layout=interleaved,channels=2,rate=48000";
constexpr auto kInputCaps = "audio/x-raw,format=S16LE,layout=interleaved,channels=1,rate=48000";
}
