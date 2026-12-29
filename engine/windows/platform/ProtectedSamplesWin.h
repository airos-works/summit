/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include "CencCryptoHaiku.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Turns the samples of an MP4 stream into what Windows' protected decoders
// take, without decrypting anything: H.264 and HEVC as Annex B, with the
// parameter sets in front of each key frame. Everything here comes from the
// page. Free of WebKit and Windows types (tests/ProtectedSamplesTests.cpp).
namespace SummitProtected {

using Bytes = std::vector<uint8_t>;

inline uint32_t read32(std::span<const uint8_t> data)
{
    return uint32_t(data[0]) << 24 | uint32_t(data[1]) << 16 | uint32_t(data[2]) << 8 | data[3];
}

// PlayReady's own box out of a list that may name several key systems.
inline std::span<const uint8_t> playReadyHeader(std::span<const uint8_t> data)
{
    static constexpr std::array<uint8_t, 16> system { 0x9a, 0x04, 0xf0, 0x79, 0x98, 0x40, 0x42, 0x86, 0xab, 0x92, 0xe6, 0x5b, 0xe0, 0x88, 0x5f, 0x95 };
    std::span<const uint8_t> result;
    if (data.size() > 1024 * 1024)
        return { };
    while (!data.empty()) {
        if (data.size() < 32)
            return { };
        size_t length = read32(data);
        if (length < 32 || length > data.size() || read32(data.subspan(4)) != 0x70737368 || data[8] > 1)
            return { };
        auto box = data.first(length);
        size_t offset = 28;
        if (box[8]) {
            if (length < 36)
                return { };
            size_t count = read32(box.subspan(offset));
            if (count > (length - 36) / 16)
                return { };
            offset += 4 + count * 16;
        }
        if (read32(box.subspan(offset)) != length - offset - 4)
            return { };
        if (std::ranges::equal(box.subspan(12, 16), system) && result.empty())
            result = box;
        data = data.subspan(length);
    }
    return result;
}

// What avcC and hvcC say: the size of the length before each NAL unit, and
// the parameter sets with start codes.
struct NALFormat {
    unsigned lengthSize { 0 };
    Bytes parameterSets;
};

inline std::optional<NALFormat> nalFormat(std::span<const uint8_t> record, bool hevc)
{
    NALFormat result;
    size_t offset = hevc ? 21 : 4;
    if (record.size() < offset + 2 || record.size() > 1024 * 1024 || record[0] != 1)
        return std::nullopt;
    result.lengthSize = (record[offset++] & 3) + 1;
    if (result.lengthSize == 3)
        return std::nullopt;
    auto readUnits = [&](size_t count) {
        while (count--) {
            if (record.size() - offset < 2)
                return false;
            size_t length = size_t(record[offset]) << 8 | record[offset + 1];
            offset += 2;
            if (!length || length > record.size() - offset)
                return false;
            result.parameterSets.insert(result.parameterSets.end(), { 0, 0, 0, 1 });
            result.parameterSets.insert(result.parameterSets.end(), record.begin() + offset, record.begin() + offset + length);
            offset += length;
        }
        return true;
    };
    if (hevc) {
        for (unsigned arrays = record[offset++]; arrays; --arrays) {
            if (record.size() - offset < 3)
                return std::nullopt;
            size_t count = size_t(record[offset + 1]) << 8 | record[offset + 2];
            offset += 3;
            if (!readUnits(count))
                return std::nullopt;
        }
        return result;
    }
    if (!readUnits(record[offset++] & 31) || offset == record.size())
        return std::nullopt;
    if (!readUnits(record[offset++]))
        return std::nullopt;
    return result;
}

// Replaces each length by a start code. Lengths lie in clear bytes, and the
// clear run they are in grows by what is added, so that no encrypted byte
// moves out of its run. False for a sample that breaks that rule.
inline bool convertNALUnits(std::span<const uint8_t> sample, const NALFormat& format, bool hevc, bool key,
    std::vector<SummitMP4::CencSubsample>& runs, bool encrypted, Bytes& output)
{
    static constexpr std::array<uint8_t, 4> startCode { 0, 0, 0, 1 };
    if (sample.empty() || sample.size() > 64 * 1024 * 1024)
        return false;
    // Without runs, an encrypted sample is encrypted from its first byte.
    size_t covered = 0;
    for (auto& run : runs)
        covered += size_t(run.clearBytes) + run.encryptedBytes;
    if (encrypted ? runs.empty() || covered != sample.size() : !runs.empty())
        return false;
    output.clear();
    output.reserve(sample.size() + format.parameterSets.size() + 64);
    bool needsParameterSets = key && !format.parameterSets.empty();
    size_t run = 0;
    size_t runStart = 0;
    size_t clearEnd = encrypted ? runs[0].clearBytes : sample.size();
    size_t runEnd = encrypted ? clearEnd + runs[0].encryptedBytes : sample.size();
    size_t added = 0; // To the current run.
    auto finishRun = [&] {
        if (!encrypted || added > UINT32_MAX - runs[run].clearBytes)
            return !encrypted;
        runs[run].clearBytes += static_cast<uint32_t>(added);
        added = 0;
        return true;
    };
    for (size_t offset = 0; offset < sample.size();) {
        while (offset >= runEnd) {
            if (!finishRun() || ++run >= runs.size())
                return false;
            runStart = runEnd;
            clearEnd = runStart + runs[run].clearBytes;
            runEnd = clearEnd + runs[run].encryptedBytes;
        }
        // The length and the unit's first byte, which has its type.
        if (offset + format.lengthSize >= clearEnd)
            return false;
        size_t length = 0;
        for (unsigned i = 0; i < format.lengthSize; ++i)
            length = length << 8 | sample[offset + i];
        offset += format.lengthSize;
        if (!length || length > sample.size() - offset)
            return false;
        unsigned type = hevc ? sample[offset] >> 1 & 63 : sample[offset] & 31;
        // An access unit delimiter stays first.
        if (needsParameterSets && type != (hevc ? 35 : 9)) {
            output.insert(output.end(), format.parameterSets.begin(), format.parameterSets.end());
            added += format.parameterSets.size();
            needsParameterSets = false;
        }
        output.insert(output.end(), startCode.begin(), startCode.end());
        added += startCode.size() - format.lengthSize;
        output.insert(output.end(), sample.begin() + offset, sample.begin() + offset + length);
        offset += length;
    }
    return finishRun();
}

} // namespace SummitProtected
