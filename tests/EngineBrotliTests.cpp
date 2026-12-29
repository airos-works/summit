// Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "SummitBrotliStream.h"

#include <algorithm>
#include <cstdio>
#include <vector>

using Brotli = WebCore::SummitBrotliStream;
using Result = Brotli::Result;
using Bytes = std::vector<uint8_t>;

static auto Collect(Bytes& result)
{
    return [&](std::span<const uint8_t> bytes) {
        result.insert(result.end(), bytes.begin(), bytes.end());
        return true;
    };
}

static bool Check(std::span<const uint8_t> plain)
{
    Bytes compressed;
    Brotli encoder;
    for (auto remaining = plain; !remaining.empty();) {
        auto chunk = remaining.first(std::min<size_t>(remaining.size(), 131));
        if (encoder.encode(chunk, false, Collect(compressed)) != Result::Success)
            return false;
        remaining = remaining.subspan(chunk.size());
    }
    if (encoder.encode({ }, true, Collect(compressed)) != Result::Success || compressed.empty())
        return false;

    // Also check interoperability with the library's one-shot API.
    Bytes decoded(plain.size() + 1);
    size_t length = decoded.size();
    if (BrotliDecoderDecompress(compressed.size(), compressed.data(), &length, decoded.data()) != BROTLI_DECODER_RESULT_SUCCESS
        || length != plain.size() || !std::equal(plain.begin(), plain.end(), decoded.begin()))
        return false;

    for (size_t width : { 1u, 127u, 8192u, 65536u }) {
        decoded.clear();
        Brotli decoder;
        for (std::span<const uint8_t> input = compressed; !input.empty();) {
            auto chunk = input.first(std::min(input.size(), width));
            if (decoder.decode(chunk, false, Collect(decoded)) != Result::Success)
                return false;
            input = input.subspan(chunk.size());
        }
        if (decoder.decode({ }, false, Collect(decoded)) != Result::Success
            || decoder.decode({ }, true, Collect(decoded)) != Result::Success
            || !std::ranges::equal(plain, decoded))
            return false;
    }

    auto discard = [](auto) { return true; };
    Brotli truncated;
    if (truncated.decode(std::span(compressed).first(compressed.size() - 1), false, discard) != Result::Success
        || truncated.decode({ }, true, discard) != Result::InvalidData)
        return false;

    Brotli separate;
    if (separate.decode(compressed, false, discard) != Result::Success
        || separate.decode(compressed, false, discard) != Result::ExtraData)
        return false;

    compressed.push_back(0);
    decoded.clear();
    Brotli extra;
    if (extra.decode(compressed, false, Collect(decoded)) != Result::ExtraData || !std::ranges::equal(plain, decoded))
        return false;
    if (!plain.empty()) {
        Brotli limited;
        if (limited.decode(compressed, false, [](auto) { return false; }) != Result::OutOfMemory)
            return false;
    }
    return true;
}

int main()
{
    Bytes data(256 * 1024 + 13);
    uint32_t state = 517;
    for (auto& byte : data) {
        state = state * 1664525u + 1013904223u;
        byte = static_cast<uint8_t>(state >> 24);
    }
    for (auto size : { 0u, 1u, 8191u, 8192u, 8193u, 65536u, 262157u }) {
        if (!Check(std::span(data).first(size))) {
            std::fprintf(stderr, "Brotli round trip failed for %u bytes\n", size);
            return 1;
        }
    }
    std::ranges::fill(data, 42);
    if (!Check(data)) {
        std::fputs("Brotli decoder did not drain buffered output\n", stderr);
        return 1;
    }
    return 0;
}
