// What must hold of any protected sample that a page sends (Windows,
// engine/windows/platform/ProtectedSamplesWin.h): the conversion keeps every
// encrypted byte in its place, or refuses the sample.
#pragma once
#include "ProtectedSamplesWin.h"
#include <algorithm>
#include <cstdlib>
#include <span>
#include <vector>

inline void checkProtectedSamples(std::span<const uint8_t> input)
{
    using namespace SummitProtected;
    using Bytes = std::vector<uint8_t>;
    const auto* data = input.data();
    const auto size = input.size();
    playReadyHeader(input);
    nalFormat(input, false);
    nalFormat(input, true);
    if (size < 4)
        return;
    NALFormat format { (data[0] & 3) == 2 ? 4u : (data[0] & 3) + 1u, Bytes(data[0] >> 4, 7) };
    size_t count = std::min<size_t>(data[1] & 15, (size - 4) / 2);
    std::vector<SummitMP4::CencSubsample> runs;
    for (size_t i = 0; i < count; ++i)
        runs.push_back({ data[4 + i * 2], data[5 + i * 2] });
    auto sample = input.subspan(4 + count * 2);
    auto before = runs;
    Bytes output;
    if (!convertNALUnits(sample, format, data[2] & 1, data[2] & 2, runs, true, output))
        return;
    size_t from = 0, to = 0;
    for (size_t i = 0; i < runs.size(); ++i) {
        from += before[i].clearBytes;
        to += runs[i].clearBytes;
        if (runs[i].encryptedBytes != before[i].encryptedBytes || !std::ranges::equal(sample.subspan(from, before[i].encryptedBytes), std::span(output).subspan(to, runs[i].encryptedBytes)))
            std::abort();
        from += before[i].encryptedBytes;
        to += runs[i].encryptedBytes;
    }
    if (from != sample.size() || to != output.size())
        std::abort();
}
