// SUMMIT_FUZZ_TARGET=feed build-fuzz/summit_fuzz tests/fuzz/corpus/feed
#include "FuzzTargets.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void (*sRun)(std::string_view);

extern "C" int LLVMFuzzerInitialize(int*, char***)
{
    const char* wanted = std::getenv("SUMMIT_FUZZ_TARGET");
    for (const auto& target : summit::fuzz::Targets()) {
        if (wanted && !std::strcmp(wanted, target.name))
            sRun = target.run;
    }
    if (!sRun) {
        std::fprintf(stderr, "SUMMIT_FUZZ_TARGET must be one of:\n");
        for (const auto& target : summit::fuzz::Targets())
            std::fprintf(stderr, "%s\n", target.name);
        std::exit(2);
    }
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    sRun({ reinterpret_cast<const char*>(data), size });
    return 0;
}
