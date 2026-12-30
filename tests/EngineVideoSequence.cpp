// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "VideoSequenceHaiku.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace WebCore;

namespace {
using Bytes = std::vector<uint8_t>;

Bytes read(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), { } };
}

// The colour-grid clips use full-range BT.601 at 720p and limited-range
// BT.709 at 480p. Both contradict the normal fallback based on height.
bool checkConversion(VideoSignalHaiku signal, unsigned height, bool bt709, bool full)
{
    if (signal.bt709 != bt709 || signal.fullRange != full || signal.usesBT709(height) != bt709)
        return false;
    auto matrix = signal.conversion(height);
    // YCbCr conversion for a CPU surface and drawImage, including the
    // ends of both ranges. Allow one level for fixed-point rounding.
    double red = bt709 ? 0.2126 : 0.299;
    double blue = bt709 ? 0.0722 : 0.114;
    for (int level : { 0, 15, 16, 17, 64, 128, 192, 234, 235, 236, 255 }) {
        for (int cb : { -128, -112, -48, 0, 48, 112, 127 }) {
            for (int cr : { -128, -112, -48, 0, 48, 112, 127 }) {
                double y = full ? level : (level - 16) * 255.0 / 219;
                double scale = full ? 1 : 255.0 / 224;
                double r = y + (2 - 2 * red) * cr * scale;
                double b = y + (2 - 2 * blue) * cb * scale;
                double g = (y - red * r - blue * b) / (1 - red - blue);
                auto close = [](int fixed, double expected) {
                    return std::abs(std::clamp((fixed + 32) >> 6, 0, 255) - std::clamp(static_cast<int>(std::round(expected)), 0, 255)) <= 1;
                };
                int luma = matrix.luma(level);
                if (!close(luma + cr * matrix.crToR, r) || !close(luma + cb * matrix.cbToB, b)
                    || !close(luma - cr * matrix.crToG - cb * matrix.cbToG, g))
                    return false;
            }
        }
    }
    return true;
}

bool checkAVC(const std::filesystem::path& directory)
{
    auto avcFull = read(directory / "avcFull");
    auto avcLimited = read(directory / "avcLimited");
    if (avcFull.size() < 36 || avcLimited.empty())
        return false;
    // A synthetic high-profile SPS with scaling lists, picture order
    // count type 1, cropping, Extended_SAR and overscan.
    auto fields = h264SequenceInfo(read(directory / "avcInterlaced"));
    if (!fields || fields->frameMbsOnly || fields->maxReferenceFrames != 15
        || fields->bitDepthChroma != 10 || fields->bitDepthLuma != 10
        || !checkConversion(fields->signal, 480, true, true))
        return false;
    auto full = h264SequenceInfo(avcFull);
    auto limited = h264SequenceInfo(avcLimited);
    if (!full || !limited || full->profile != 100 || full->maxReferenceFrames != 1
        || full->chromaFormat != 1 || !full->frameMbsOnly || full->bitDepthLuma != 8 || full->bitDepthChroma != 8)
        return false;
    if (!checkConversion(full->signal, 720, false, true) || !checkConversion(limited->signal, 480, true, false))
        return false;
    auto avc = avcFull;
    avc[18] = 0x50; // limited range
    avc[21] = 0x54; // BT.470 BG
    auto info = h264SequenceInfo(avc);
    if (!info || !checkConversion(info->signal, 720, false, false))
        return false;
    avc[21] = 0x24; // unspecified matrix
    info = h264SequenceInfo(avc);
    if (!info || info->signal.bt709 || info->signal.usesBT709(576) || !info->signal.usesBT709(720))
        return false;
    for (size_t length = 0; length < 36; ++length) {
        if (h264SequenceInfo(std::span(avc).first(length)))
            return false;
    }
    avc = avcFull;
    avc[7] = 13; // through the range flag but missing matrix_coefficients
    info = h264SequenceInfo(avc);
    if (!info || info->maxReferenceFrames != 1 || info->signal.fullRange || info->signal.bt709)
        return false;
    avc[5] = 0xe0; // no parameter sets
    return !h264SequenceInfo(avc);
}

bool checkHEVC(const std::filesystem::path& directory)
{
    // The hvcC records from the clips stop after the SPS. The synthetic
    // third one exercises sub-layers, scaling lists, PCM, short-term
    // prediction (including a zero difference) and long-term references.
    auto hevcFull = read(directory / "hevcFull");
    auto hevcLimited = read(directory / "hevcLimited");
    auto predicted = hevcVideoSignalHaiku(read(directory / "hevcPredicted"));
    if (hevcLimited.size() < 87 || !checkConversion(predicted, 720, false, true))
        return false;
    if (!checkConversion(hevcVideoSignalHaiku(hevcFull), 720, false, true)
        || !checkConversion(hevcVideoSignalHaiku(hevcLimited), 480, true, false))
        return false;
    auto hevc = hevcLimited;
    for (size_t length = 0; length < hevc.size(); ++length) {
        auto signal = hevcVideoSignalHaiku(std::span(hevc).first(length));
        if (signal.bt709 || signal.fullRange)
            return false;
    }
    hevc[86] |= 0x10; // full range
    if (!checkConversion(hevcVideoSignalHaiku(hevc), 480, true, true))
        return false;
    hevc[55] = 0xff; // SPS runs past the end of the record
    auto signal = hevcVideoSignalHaiku(hevc);
    return !signal.bt709 && !signal.fullRange;
}
}

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "Expected the path to the video-sequence corpus\n");
        return 1;
    }
    if (!checkAVC(argv[1])) {
        std::fprintf(stderr, "Wrong AVC stream information or colour conversion\n");
        return 1;
    }
    if (!checkHEVC(argv[1])) {
        std::fprintf(stderr, "Wrong HEVC stream information or colour conversion\n");
        return 1;
    }
    return 0;
}
