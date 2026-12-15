/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitMP4Audio.h"
#include <array>
#include <cstdio>
#include <vector>

using SummitMP4::TrackInfo;
using SummitMedia::parseFLACBox;
using SummitMedia::parseOpusBox;

static bool opus()
{
    TrackInfo track;
    track.channels = 2;
    std::array<uint8_t, 11> stereo { 0, 2, 1, 56, 0, 0, 0xac, 0x44, 0xfe, 0xdc, 0 };
    for (size_t n = 0; n < stereo.size(); ++n) {
        if (parseOpusBox(track, std::span(stereo).first(n)))
            return false;
    }
    const std::vector<uint8_t> head { 'O','p','u','s','H','e','a','d', 1, 2,
        56, 1, 0x44, 0xac, 0, 0, 0xdc, 0xfe, 0 };
    if (!parseOpusBox(track, stereo) || track.codecConfig != head
        || track.sampleRate != 48000 || track.channels != 2 || track.seekPreRoll != 80000000)
        return false;
    stereo[0] = 1;
    if (parseOpusBox(track, stereo))
        return false;
    track.channels = 6;
    std::array<uint8_t, 19> surround { 0, 6, 1, 56, 0, 0, 0xbb, 0x80, 0, 0, 1, 4, 2, 0, 4, 1, 2, 3, 5 };
    if (parseOpusBox(track, std::span(surround).first(18)) || !parseOpusBox(track, surround)
        || track.channels != 6 || track.codecConfig.size() != 27 || track.codecConfig.back() != 5)
        return false;
    surround.back() = 6;
    return !parseOpusBox(track, surround);
}

static bool flac()
{
    TrackInfo track;
    // 96 kHz, stereo, 16 bits. Optional metadata follows STREAMINFO.
    std::array<uint8_t, 46> box { 0, 0, 0, 0, 0, 0, 0, 34, 32, 0, 32, 0 };
    box[18] = 0x17;
    box[19] = 0x70;
    box[20] = 0x02;
    box[21] = 0xf0;
    box[42] = 0x81;
    for (size_t n = 0; n < 42; ++n) {
        if (parseFLACBox(track, std::span(box).first(n)))
            return false;
    }
    if (!parseFLACBox(track, box) || track.channels != 2 || track.sampleRate != 96000
        || track.codecConfig != std::vector<uint8_t>(box.begin() + 8, box.begin() + 42))
        return false;
    box[7] = 33;
    if (parseFLACBox(track, box))
        return false;
    box[7] = 34;
    box[18] = box[19] = 0;
    return !parseFLACBox(track, box);
}

int main()
{
    if (!opus()) return 1;
    if (!flac()) return 2;
    std::puts("MP4 Opus and FLAC decoder configuration passed.");
}
