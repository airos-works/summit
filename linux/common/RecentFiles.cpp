// The desktop's list of recent files, and what private windows leave out of
// it (RecentFiles.h). The part that needs no main loop; see RecentFilesWatch.cpp.
#include "common/RecentFiles.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string_view>

namespace summit::desktop {

namespace {

// An attribute's text: &amp; and the like, then %20 and the like of a file: address.
std::string PathOf(std::string_view href)
{
    std::string address;
    for (size_t i = 0; i < href.size(); ++i) {
        static constexpr std::pair<std::string_view, char> kNames[] = { { "&amp;", '&' }, { "&apos;", '\'' }, { "&quot;", '"' }, { "&lt;", '<' },
            { "&gt;", '>' }, { "&#39;", '\'' }, { "&#x27;", '\'' }, { "&#34;", '"' }, { "&#38;", '&' } };
        char c = href[i];
        for (const auto& [name, value] : kNames)
            if (href.substr(i, name.size()) == name) {
                c = value;
                i += name.size() - 1;
                break;
            }
        address += c;
    }
    if (address.rfind("file://", 0) != 0)
        return { };
    const auto slash = address.find('/', 7);
    if (slash == std::string::npos)
        return { };
    std::string path;
    for (size_t i = slash; i < address.size(); ++i) {
        if (address[i] == '%' && i + 2 < address.size() && isxdigit(static_cast<unsigned char>(address[i + 1])) && isxdigit(static_cast<unsigned char>(address[i + 2]))) {
            path += static_cast<char>(std::strtol(address.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else
            path += address[i];
    }
    return path;
}

// Calls each(path, from, to) for every <bookmark> of the list, to being the end of its line.
template<typename Each> void ForEach(const std::string& list, Each each)
{
    static constexpr std::string_view kOpen = "<bookmark ", kEnd = "</bookmark>";
    for (size_t at = 0; (at = list.find(kOpen, at)) != std::string::npos;) {
        const auto tag = list.find('>', at);
        if (tag == std::string::npos)
            return;
        size_t to = tag + 1;
        if (list[tag - 1] != '/') {
            to = list.find(kEnd, tag);
            if (to == std::string::npos)
                return;
            to += kEnd.size();
        }
        const std::string_view head(list.data() + at, tag - at);
        for (const char quote : { '"', '\'' }) {
            const std::string name = std::string(" href=") + quote;
            if (const auto start = head.find(name); start != std::string_view::npos) {
                const auto text = head.substr(start + name.size());
                each(PathOf(text.substr(0, text.find(quote))), at, to);
                break;
            }
        }
        at = to;
    }
}

} // namespace

std::set<std::string> RecentFiles::Paths(const std::string& list)
{
    std::set<std::string> paths;
    ForEach(list, [&](const std::string& path, size_t, size_t) {
        if (!path.empty())
            paths.insert(path);
    });
    return paths;
}

std::string RecentFiles::Without(const std::string& list, const std::set<std::string>& paths)
{
    std::string rest;
    size_t kept = 0;
    ForEach(list, [&](const std::string& path, size_t from, size_t to) {
        if (path.empty() || !paths.count(path))
            return;
        // With the spaces before it and the end of its line.
        while (from > kept && (list[from - 1] == ' ' || list[from - 1] == '\t'))
            --from;
        if (to < list.size() && list[to] == '\n' && (!from || list[from - 1] == '\n'))
            ++to;
        rest.append(list, kept, from - kept);
        kept = to;
    });
    return rest.append(list, kept, std::string::npos);
}

bool RecentFiles::Remove(const std::filesystem::path& file, const std::set<std::string>& paths)
{
    // (Some people make it a link to another place.)
    std::error_code error;
    const auto real = std::filesystem::canonical(file, error);
    for (int tries = 0; !error && tries < 5; ++tries) {
        struct stat before, now;
        if (stat(real.c_str(), &before) || !S_ISREG(before.st_mode))
            return true;
        std::ifstream in(real, std::ios::binary);
        const std::string list((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto rest = Without(list, paths);
        if (rest == list)
            return true;
        std::string fresh = real.string() + ".XXXXXX";
        const int fd = mkstemp(fresh.data());
        if (fd < 0)
            return false;
        bool written = !fchmod(fd, before.st_mode & 0777);
        for (size_t done = 0; written && done < rest.size();) {
            const auto count = write(fd, rest.data() + done, rest.size() - done);
            written = count > 0;
            done += written ? static_cast<size_t>(count) : 0;
        }
        written = !close(fd) && written;
        // Another program wrote the list meanwhile: again, with its entries.
        const bool same = !stat(real.c_str(), &now) && now.st_ino == before.st_ino && now.st_size == before.st_size
            && now.st_mtim.tv_sec == before.st_mtim.tv_sec && now.st_mtim.tv_nsec == before.st_mtim.tv_nsec;
        if (written && same && !rename(fresh.c_str(), real.c_str()))
            return true;
        unlink(fresh.c_str());
        if (!written)
            return false;
    }
    return error == std::errc::no_such_file_or_directory;
}

} // namespace summit::desktop
