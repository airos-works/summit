// Every fuzz target over its saved inputs (tests/fuzz/corpus/TARGET), whole,
// cut short and with bytes changed, the same way on every run and platform.
// The search for new inputs is libFuzzer's: LibFuzzer.cpp.
#include "FuzzTargets.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {
// The same numbers everywhere, unlike the standard library's distributions.
struct Random {
    uint64_t state;
    uint64_t Next(uint64_t below)
    {
        state = state * 6364136223846793005u + 1442695040888963407u;
        return (state >> 33) % below;
    }
};

std::string Changed(std::string text, Random& random)
{
    for (auto edits = 1 + random.Next(4); edits && !text.empty(); edits--) {
        auto at = random.Next(text.size());
        switch (random.Next(5)) {
        case 0: text[at] = static_cast<char>(random.Next(256)); break;
        case 1: text[at] = static_cast<char>(text[at] ^ (1 << random.Next(8))); break;
        case 2: text.resize(at); break;
        case 3: text.erase(at, 1 + random.Next(16)); break;
        case 4: text.insert(at, text.substr(random.Next(text.size()), 1 + random.Next(64))); break;
        }
    }
    return text;
}
}

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s CORPUS\n", argv[0]);
        return 2;
    }
    for (const auto& target : summit::fuzz::Targets()) {
        std::vector<std::filesystem::path> files;
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(argv[1]) / target.name, error))
            files.push_back(entry.path());
        std::sort(files.begin(), files.end());
        if (files.empty()) {
            std::fprintf(stderr, "%s has no saved inputs\n", target.name);
            return 1;
        }
        std::string input, file;
        try {
            target.run({ });
            for (const auto& path : files) {
                file = path.filename().string();
                std::ifstream stream(path, std::ios::binary);
                const std::string saved { std::istreambuf_iterator<char>(stream), { } };
                target.run(saved);
                Random random { 751 };
                for (int i = 0; i < 200; i++) {
                    input = Changed(saved, random);
                    target.run(input);
                }
            }
        } catch (const std::exception& exception) {
            std::fprintf(stderr, "%s let an exception out (%s, changed): %s\n", target.name, file.c_str(), exception.what());
            return 1;
        }
        std::printf("%s: %zu inputs\n", target.name, files.size());
        std::fflush(stdout);
    }
    return 0;
}
