#pragma once

#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <sstream>
#include <string>

// For the small JSON files Summit keeps beside the profile (#896): one odd
// entry costs only itself, and what cannot be read is not written over
// without a copy. The profile has its own (Profile::LoadOrRestore).
namespace summit::damaged {

// object[name], or the fallback also for a value of another kind, where
// nlohmann's value() throws.
template<typename Type> Type Value(const nlohmann::json& object, const char* name, Type fallback)
{
    if (const auto found = object.find(name); found != object.end()) {
        try { return found->template get<Type>(); } catch (const std::exception&) { }
    }
    return fallback;
}
inline std::string Value(const nlohmann::json& object, const char* name, const char* fallback) { return Value(object, name, std::string(fallback)); }

// "feeds.damaged.json" for "feeds.json".
inline std::filesystem::path Copy(const std::filesystem::path& file)
{
    auto copy = file.parent_path() / file.stem();
    copy += ".damaged";
    copy += file.extension();
    return copy;
}

struct Object {
    // Null when there is no such file, or nothing in it to read.
    nlohmann::json value;
    // The file is there and could not be opened: it may be all right, so
    // nothing may be saved over it.
    bool unreadable = false;
};
// Reads a file that must hold an object. One that does not is copied to
// Copy(file), which stays for a week.
inline Object Read(const std::filesystem::path& file)
{
    Object result;
    std::error_code error;
    const auto copy = Copy(file);
    if (const auto time = std::filesystem::last_write_time(copy, error); !error && std::filesystem::file_time_type::clock::now() - time > std::chrono::hours(7 * 24))
        std::filesystem::remove(copy, error);
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.unreadable = std::filesystem::exists(file, error) || error;
        return result;
    }
    std::ostringstream text;
    text << in.rdbuf();
    if (in.bad()) {
        result.unreadable = true;
        return result;
    }
    in.close();
    result.value = nlohmann::json::parse(std::move(text).str(), nullptr, false);
    if (result.value.is_object()) return result;
    result.value = nullptr;
    std::filesystem::copy_file(file, copy, std::filesystem::copy_options::overwrite_existing, error);
    // The copy is as old as the damage was found, not as the file.
    if (!error) std::filesystem::last_write_time(copy, std::filesystem::file_time_type::clock::now(), error);
    return result;
}

} // namespace summit::damaged
