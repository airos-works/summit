// Files and links dropped on a window (#734): what GNOME and KDE share. They
// open in new tabs where they were dropped; an extension's package starts
// its install question. docs/linux.md.
#include "common/Browser.h"
#include "common/Extensions.h"

#include "core/Address.h"

namespace summit::desktop {

namespace {

// Dropping a folder of hundreds of files is a mistake.
constexpr size_t kMaxDropped = 50;

std::string LocalPath(const std::string& url)
{
    g_autofree char* path = url.starts_with("file:") ? g_filename_from_uri(url.c_str(), nullptr, nullptr) : nullptr;
    return path ? path : "";
}

bool IsPackage(const std::string& path)
{
    std::string end = std::filesystem::path(path).extension().string();
    std::transform(end.begin(), end.end(), end.begin(), [](unsigned char c) { return std::tolower(c); });
    return end == ".crx" || end == ".xpi";
}

} // namespace

std::vector<std::string> Browser::droppedAddresses(const std::string& text)
{
    // Lines, as text/uri-list has them ("#" starts a comment); text that is
    // no address is not opened, nor searched for.
    std::vector<std::string> addresses;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find_first_of("\r\n", at), text.size());
        const std::string line = summit::Trim(text.substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == '#')
            continue;
        std::string url = line.starts_with("file:") ? line : summit::WebActionURL(line);
        if (url.empty())
            return { };
        addresses.push_back(std::move(url));
    }
    return addresses;
}

size_t Browser::openDropped(Window& window, const std::vector<std::string>& urls, size_t index, bool fromSummit)
{
    size_t opened = 0;
    Tab* first = nullptr;
    // Opening is not a change to undo, nor is putting them in their place.
    StripChange quiet(window, {});
    for (const auto& url : urls) {
        if (opened == kMaxDropped)
            break;
        const std::string path = LocalPath(url);
        // What was dragged out of Summit may be a page's own choice: a page
        // does not get to name the files here.
        if (!path.empty() && fromSummit)
            continue;
        if (path.empty() && summit::WebActionURL(url).empty())
            continue;
        if (!path.empty() && IsPackage(path)) {
            // One question at a time, and not in private windows. The window
            // may not be the active one yet, which is all setStatus tells.
            std::string problem;
            if (window.isPrivate())
                problem = "Extensions are added in an ordinary window";
            else {
                const bool busy = extensions().installing();
                extensions().install(path, &window);
                if (busy || !extensions().installing())
                    problem = extensions().status();
            }
            if (!problem.empty() && window.delegate())
                window.delegate()->notice(problem);
            ++opened;
            continue;
        }
        Tab& tab = window.newTab(url, false);
        window.move(tab, std::min(index, window.tabs().size() - 1));
        if (auto at = window.indexOf(tab))
            index = *at + 1;
        if (!first)
            first = &tab;
        ++opened;
    }
    // The first one shows.
    if (first)
        window.select(*first);
    return opened;
}

} // namespace summit::desktop
