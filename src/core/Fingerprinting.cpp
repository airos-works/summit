#include "core/Fingerprinting.h"

#include <algorithm>
#include <cctype>

namespace summit::fingerprinting {

static bool IsSite(const std::string& site)
{
    if (site.empty() || site.size() > 253 || site.find('.') == std::string::npos) return false;
    if (site.front() == '.' || site.back() == '.' || site.find("..") != std::string::npos) return false;
    return std::all_of(site.begin(), site.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '.'; });
}

std::vector<std::string> ParseScriptSites(std::string_view text)
{
    std::vector<std::string> sites;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(start, end - start);
        if (auto comment = line.find('#'); comment != std::string_view::npos) line = line.substr(0, comment);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.remove_prefix(1);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
        std::string site(line);
        std::transform(site.begin(), site.end(), site.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (IsSite(site) && std::find(sites.begin(), sites.end(), site) == sites.end()) sites.push_back(std::move(site));
        start = end + 1;
    }
    return sites;
}

} // namespace summit::fingerprinting
