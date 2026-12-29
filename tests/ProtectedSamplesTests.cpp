/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// Protected MP4 samples for Windows' decoders (docs/encrypted-media.md).
// Build with the include paths of engine/windows/platform and the engine's
// platform/graphics/haiku, or run engine_protected_samples in tests/engine.
#include "engine/ProtectedSamplesCheck.h"
#include <cstdio>
#include <cstdlib>

using namespace SummitProtected;
using Runs = std::vector<SummitMP4::CencSubsample>;

static int failures;
#define CHECK(condition) ((condition) ? void() : void((++failures, std::fprintf(stderr, "%d: %s\n", __LINE__, #condition))))

static bool same(const Runs& runs, std::initializer_list<std::pair<uint32_t, uint32_t>> expected)
{
    return std::ranges::equal(runs, expected, [](auto& a, auto& b) { return a.clearBytes == b.first && a.encryptedBytes == b.second; });
}

static void headers()
{
    Bytes box { 0, 0, 0, 34, 'p', 's', 's', 'h', 0, 0, 0, 0, 0x9a, 0x04, 0xf0, 0x79, 0x98, 0x40, 0x42, 0x86, 0xab, 0x92, 0xe6, 0x5b, 0xe0, 0x88, 0x5f, 0x95, 0, 0, 0, 2, 1, 2 };
    CHECK(std::ranges::equal(playReadyHeader(box), box));
    for (size_t length = 0; length < box.size(); ++length)
        CHECK(playReadyHeader(std::span(box).first(length)).empty());
    auto list = box;
    list[12] = 0;
    CHECK(playReadyHeader(list).empty());
    list.insert(list.end(), box.begin(), box.end());
    CHECK(std::ranges::equal(playReadyHeader(list), box));
    list.push_back(0);
    CHECK(playReadyHeader(list).empty());
}

static void formats()
{
    Bytes avc { 1, 66, 0, 30, 255, 225, 0, 2, 0x67, 42, 1, 0, 1, 0x68 };
    auto format = nalFormat(avc, false);
    CHECK(format && format->lengthSize == 4);
    CHECK(format && format->parameterSets == (Bytes { 0, 0, 0, 1, 0x67, 42, 0, 0, 0, 1, 0x68 }));
    for (size_t length = 0; length < avc.size(); ++length)
        CHECK(!nalFormat(std::span(avc).first(length), false));
    avc[4] = 253;
    CHECK(nalFormat(avc, false)->lengthSize == 2);
    avc[4] = 254;
    CHECK(!nalFormat(avc, false));

    Bytes hevc(23, 0);
    hevc[0] = 1;
    hevc[21] = 0xff;
    hevc[22] = 2;
    hevc.insert(hevc.end(), { 0xa0, 0, 1, 0, 2, 0x40, 1, 0xa1, 0, 2, 0, 1, 0x42, 0, 2, 0x44, 7 });
    format = nalFormat(hevc, true);
    CHECK(format && format->parameterSets == (Bytes { 0, 0, 0, 1, 0x40, 1, 0, 0, 0, 1, 0x42, 0, 0, 0, 1, 0x44, 7 }));
    for (size_t length = 0; length < hevc.size(); ++length)
        CHECK(!nalFormat(std::span(hevc).first(length), true));
}

static void samples()
{
    NALFormat four { 4, { 0, 0, 0, 1, 0x67, 42 } };
    Bytes output;
    // Two units, each with its own run.
    Bytes sample { 0, 0, 0, 3, 0x65, 0xab, 0xcd, 0, 0, 0, 2, 0x06, 0xef };
    Runs runs { { 5, 2 }, { 5, 1 } };
    CHECK(convertNALUnits(sample, four, false, false, runs, true, output));
    CHECK(output == (Bytes { 0, 0, 0, 1, 0x65, 0xab, 0xcd, 0, 0, 0, 1, 0x06, 0xef }));
    CHECK(same(runs, { { 5, 2 }, { 5, 1 } }));
    // A key frame gets the parameter sets in its first clear run.
    CHECK(convertNALUnits(sample, four, false, true, runs, true, output));
    CHECK(output.size() == sample.size() + 6 && output[4] == 0x67 && output[10] == 0x65);
    CHECK(same(runs, { { 11, 2 }, { 5, 1 } }));
    // After an access unit delimiter, not before it.
    Bytes delimited { 0, 0, 0, 2, 0x09, 0x10, 0, 0, 0, 3, 0x65, 0xab, 0xcd };
    runs = { { 11, 2 } };
    CHECK(convertNALUnits(delimited, four, false, true, runs, true, output));
    CHECK(output[4] == 0x09 && output[10] == 0x67 && output[16] == 0x65);
    CHECK(same(runs, { { 17, 2 } }));
    // Short lengths grow into start codes; the encrypted bytes stay put.
    NALFormat two { 2, { } };
    Bytes narrow { 0, 3, 0x65, 0xab, 0xcd, 0, 2, 0x06, 0xef };
    runs = { { 3, 2 }, { 3, 1 } };
    CHECK(convertNALUnits(narrow, two, false, true, runs, true, output));
    CHECK(output == (Bytes { 0, 0, 0, 1, 0x65, 0xab, 0xcd, 0, 0, 0, 1, 0x06, 0xef }));
    CHECK(same(runs, { { 5, 2 }, { 5, 1 } }));
    // Clear samples have no runs.
    runs.clear();
    CHECK(convertNALUnits(sample, four, false, false, runs, false, output) && output.size() == sample.size() && runs.empty());

    // What must fail: a length or a unit's type among encrypted bytes, runs
    // that end early or go on, units that end outside.
    runs = { };
    CHECK(!convertNALUnits(sample, four, false, false, runs, true, output));
    runs = { { 4, 3 }, { 5, 1 } };
    CHECK(!convertNALUnits(sample, four, false, false, runs, true, output));
    runs = { { 5, 8 } };
    CHECK(!convertNALUnits(sample, four, false, false, runs, true, output));
    runs = { { 5, 2 } };
    CHECK(!convertNALUnits(sample, four, false, false, runs, true, output));
    runs = { { 5, 2 }, { 5, 1 }, { 1, 0 } };
    CHECK(!convertNALUnits(sample, four, false, false, runs, true, output));
    runs = { { 5, 2 }, { 5, 1 }, { 0, 0 } };
    CHECK(convertNALUnits(sample, four, false, false, runs, true, output));
    for (uint8_t length : { 0, 2, 4, 255 }) {
        auto broken = sample;
        broken[3] = length;
        runs = { { 5, 2 }, { 5, 1 } };
        CHECK(!convertNALUnits(broken, four, false, false, runs, true, output));
    }
}

// Whatever the bytes are, the runs of a converted sample cover it exactly,
// and the encrypted bytes are the same ones in the same order.
int main()
{
    headers();
    formats();
    samples();
    std::srand(1);
    for (int i = 0; i < 300000; ++i) {
        Bytes input(4 + std::rand() % 60);
        for (auto& byte : input)
            byte = std::rand() % 3 ? std::rand() % 6 : std::rand();
        checkProtectedSamples(input);
    }
    if (!failures)
        std::puts("Protected samples: all checks pass.");
    return failures ? 1 : 0;
}
