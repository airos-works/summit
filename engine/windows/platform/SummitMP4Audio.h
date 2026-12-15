/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include "FragmentedMP4ParserHaiku.h"
#include <span>

namespace SummitMedia {

// The MP4 dOps box uses network byte order. The Opus decoder expects an
// OpusHead identification header with little-endian multibyte fields.
// https://opus-codec.org/docs/opus_in_isobmff.html#4.3.2
inline bool parseOpusBox(SummitMP4::TrackInfo& track, std::span<const uint8_t> data)
{
    if (data.size() < 11 || data[0] || !data[1] || data[1] > 8)
        return false;

    unsigned channels = data[1];
    if (data[10] == 0) {
        if (channels > 2 || data.size() != 11 || track.channels != channels)
            return false;
    } else {
        // Family 1 uses the Vorbis speaker order for up to eight channels.
        if (data[10] != 1 || data.size() != 13 + channels)
            return false;
        unsigned streams = data[11], coupled = data[12];
        if (!streams || coupled > streams || streams + coupled != track.channels || streams + coupled > 8)
            return false;
        for (auto mapping : data.subspan(13)) {
            if (mapping != 255 && mapping >= streams + coupled)
                return false;
        }
    }
    auto& config = track.codecConfig;
    config = { 'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, data[1],
        data[3], data[2], data[7], data[6], data[5], data[4], data[9], data[8] };
    config.insert(config.end(), data.begin() + 10, data.end());
    track.channels = channels;
    track.sampleRate = 48000;
    track.seekPreRoll = 80000000;
    return true;
}

// dfLa starts with a version and flags, followed by native FLAC metadata.
// Give the decoder just the mandatory STREAMINFO block. A high sample
// rate does not fit in the 16.16 AudioSampleEntry field.
// https://github.com/xiph/flac/blob/master/doc/isoflac.txt
inline bool parseFLACBox(SummitMP4::TrackInfo& track, std::span<const uint8_t> data)
{
    constexpr size_t streamInfoSize = 34;
    if (data.size() < 8 + streamInfoSize || data[0] || data[1] || data[2] || data[3]
        || (data[4] & 0x7f) || data[5] || data[6] || data[7] != streamInfoSize)
        return false;

    auto stream = data.subspan(8, streamInfoSize);
    uint32_t rate = (stream[10] << 12) | (stream[11] << 4) | (stream[12] >> 4);
    unsigned bits = ((stream[12] & 1) << 4 | (stream[13] >> 4)) + 1;
    if (!rate || rate > 655350 || bits < 4)
        return false;
    track.sampleRate = rate;
    track.channels = ((stream[12] >> 1) & 7) + 1;
    track.codecConfig.assign(stream.begin(), stream.end());
    return true;
}

} // namespace SummitMedia
