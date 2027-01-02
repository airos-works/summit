#pragma once
#include "../TestPosix.h"
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace scenario {
struct Case {
    const char* name;
    void (*run)();
    Case* next;
    inline static Case* first = nullptr;
    Case(const char* label, void (*body)()) : name(label), run(body), next(first) { first = this; }
};

inline std::filesystem::path fixtures;

struct Folder {
    std::filesystem::path path = summit::MakeTestFolder("summit-scenario");
    Folder() { if (path.empty()) throw std::runtime_error("Cannot make test folder"); }
    ~Folder() { std::error_code error; std::filesystem::remove_all(path, error); }
};
}

// CMake also reads these names to register one CTest invocation per scenario.
#define SCENARIO(name) static void name(); static scenario::Case name##_test(#name, name); static void name()
#define REQUIRE(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(\
    std::string(__FILE__) + ":" + std::to_string(__LINE__) + ": " #__VA_ARGS__); } while (false)
