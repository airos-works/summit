// Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace SummitMDNS {

// A single question for an exact, active <UUID>.local WebRTC candidate.
// Never follow compression pointers, enumerate records or answer probes
// for arbitrary local host names. IPv4 only, as on Android.
struct Answer {
    std::array<uint8_t, 76> bytes { };
    bool unicast { false };
    size_t size { 0 };
};

inline Answer answer(std::span<const uint8_t> packet, std::string_view name, std::array<uint8_t, 4> address, bool legacy)
{
    // Header, UUID label, "local" label, root, type and class.
    constexpr size_t questionEnd = 12 + 37 + 6 + 1 + 4;
    if (packet.size() < questionEnd || name.size() != 42 || !name.ends_with(".local")
        || packet[2] & 0xf8 || packet[4] || packet[5] != 1 || packet[12] != 36
        || packet[49] != 5 || packet[55] || packet[56] || (packet[57] != 1 && packet[57] != 255)
        || (packet[58] & 0x7f) || packet[59] != 1)
        return {};
    for (size_t i = 0; i < name.size(); ++i) {
        if (i == 36)
            continue;
        auto c = packet[i + 13];
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if (c != name[i])
            return {};
    }

    Answer result;
    auto& out = result.bytes;
    result.unicast = legacy || (packet[58] & 0x80);
    out[2] = 0x84; // response, authoritative
    out[7] = 1;
    size_t offset = 12;
    // RFC 6762 section 6.7. A legacy resolver needs its ID and question
    // back. The multicast response has no question and a cache-flush bit.
    if (legacy) {
        out[0] = packet[0];
        out[1] = packet[1];
        out[5] = 1;
        std::copy_n(packet.begin() + 12, questionEnd - 12, out.begin() + 12);
        offset = questionEnd;
        out[offset++] = 0xc0;
        out[offset++] = 12;
    } else {
        std::copy_n(packet.begin() + 12, 44, out.begin() + 12);
        offset = 56;
    }
    out[offset + 1] = 1; // A
    out[offset + 2] = legacy ? 0 : 0x80;
    out[offset + 3] = 1; // IN
    out[offset + 7] = 10;
    out[offset + 9] = 4;
    std::copy(address.begin(), address.end(), out.begin() + offset + 10);
    result.size = offset + 14;
    return result;
}

} // namespace SummitMDNS
