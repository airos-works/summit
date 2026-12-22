#pragma once
#include <string_view>
#include <vector>

// The parsers of src/core that read what a website, a download, a server or
// another program wrote. A target returns for any input at all; it calls
// Broken() when a promise of the parser does not hold.
namespace summit::fuzz {
struct Target {
    const char* name;
    void (*run)(std::string_view input);
};
const std::vector<Target>& Targets();
[[noreturn]] void Broken(const char* promise);
}
