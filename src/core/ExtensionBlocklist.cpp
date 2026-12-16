#include "core/ExtensionBlocklist.h"
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace summit {
std::string ExtensionBlocklistURL()
{
    const char* custom = std::getenv("SUMMIT_EXTENSION_BLOCKLIST_URL");
    if (custom && std::string_view(custom).starts_with("https://")) return custom;
    return kExtensionBlocklistURL;
}

std::map<std::string, std::string> ParseExtensionBlocklist(std::string_view text)
{
    std::map<std::string, std::string> result;
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        auto line = text.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() < 32 || line.find("[divergent]") != std::string_view::npos) continue;
        auto identifier = line.substr(0, 32);
        bool valid = true;
        for (char c : identifier) valid = valid && c >= 'a' && c <= 'p';
        if (!valid || (line.size() > 32 && line[32] != ' ' && line[32] != '\t')) continue;
        std::string label;
        if (auto hash = line.find('#', 32); hash != std::string_view::npos) {
            auto rest = line.substr(hash + 1);
            while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
            label = std::string(rest.substr(0, 200));
        }
        result.emplace(std::string(identifier), std::move(label));
    }
    return result;
}

std::filesystem::path ExtensionBlocklistPath(const std::filesystem::path& extensionsRoot)
{
    return extensionsRoot / "blocklist.txt";
}

std::map<std::string, std::string> LoadExtensionBlocklist(const std::filesystem::path& extensionsRoot)
{
    std::ifstream file(ExtensionBlocklistPath(extensionsRoot), std::ios::binary);
    if (!file) return {};
    std::stringstream text;
    text << file.rdbuf();
    return ParseExtensionBlocklist(text.str());
}

bool SaveExtensionBlocklist(const std::filesystem::path& extensionsRoot, const std::string& text, std::string& error)
{
    if (ParseExtensionBlocklist(text).empty()) {
        error = "the list names no extension";
        return false;
    }
    std::error_code code;
    std::filesystem::create_directories(extensionsRoot, code);
    const auto path = ExtensionBlocklistPath(extensionsRoot);
    auto temporary = path;
    temporary += ".new";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.flush()) {
            error = "could not save it";
            return false;
        }
    }
    std::filesystem::rename(temporary, path, code);
    if (code) {
        error = code.message();
        return false;
    }
    return true;
}

bool ExtensionBlocklistDue(const std::filesystem::path& extensionsRoot, int64_t now)
{
#ifdef _WIN32
    struct _stat64 info {};
    if (_wstat64(ExtensionBlocklistPath(extensionsRoot).c_str(), &info)) return true;
#else
    struct stat info {};
    if (stat(ExtensionBlocklistPath(extensionsRoot).c_str(), &info)) return true;
#endif
    return now - static_cast<int64_t>(info.st_mtime) >= 24 * 60 * 60 || now < static_cast<int64_t>(info.st_mtime);
}

std::string ExtensionBlocklistReason(const std::string& label)
{
    return "Summit turned it off: it is on " + std::string(kExtensionBlocklistCredit)
        + (label.empty() ? std::string() : " (\"" + label + "\")")
        + ". Such extensions steal data, inject ads or take over searches. Remove it, or turn it on again only if you are sure it is safe.";
}
}
