#pragma once

#include "BookmarkQueries.h"
#include "Favicon.h"

#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace summit {

// A bookmarks bar may outgrow its icon cache. Walk the current bar as
// lookups finish, so a large import never queues a request per bookmark.
class BookmarkIcons {
public:
    static constexpr size_t kEntries = 512;
    static constexpr size_t kKeyBytes = 256 * 1024;
    static constexpr size_t kInFlight = 8;
    // 16 logical pixels at 2x. At most 2 MiB of cached pixels.
    static constexpr int kSize = 32;
    using Icon = std::shared_ptr<const BGRAIcon>;

    struct Request {
        std::string url;
        uint64_t serial;
    };

    BookmarkIcons() = default;
    BookmarkIcons(const BookmarkIcons&) = delete;
    BookmarkIcons& operator=(const BookmarkIcons&) = delete;

    void Restart() { fNext = 0; }

    Icon Find(const std::string& url)
    {
        auto it = fEntries.find(url);
        if (it == fEntries.end())
            return {};
        fRecent.splice(fRecent.begin(), fRecent, it->second.position);
        return it->second.icon;
    }

    std::optional<Request> Next(const BookmarkNode& bar)
    {
        while (fInFlight < kInFlight && fNext < bar.children.size()) {
            const auto& url = bar.children[fNext++].url;
            if (url.size() > kKeyBytes || !IsBookmarkableURL(url) || IsBookmarkletURL(url) || IsBookmarkQueryURL(url))
                continue;
            if (auto it = fEntries.find(url); it != fEntries.end()) {
                // A hit, a miss and an outstanding request all count.
                fRecent.splice(fRecent.begin(), fRecent, it->second.position);
                continue;
            }
            while (fEntries.size() >= kEntries || fBytes + url.size() > kKeyBytes) {
                fBytes -= fRecent.back().size();
                fEntries.erase(fRecent.back());
                fRecent.pop_back();
            }
            fRecent.push_front(url);
            fBytes += url.size();
            ++fInFlight;
            fEntries.emplace(fRecent.front(), Entry { fRecent.begin(), ++fSerial, {} });
            return Request { url, fSerial };
        }
        return std::nullopt;
    }

    // A live page may have filled this entry, or it may have been evicted
    // and the same URL requested again while the database was reading it.
    Icon Finish(const Request& request, BGRAIcon image)
    {
        --fInFlight;
        auto it = fEntries.find(request.url);
        if (it == fEntries.end() || it->second.serial != request.serial)
            return {};
        it->second.serial = 0;
        if (image.empty())
            return {};
        return it->second.icon = std::make_shared<BGRAIcon>(std::move(image));
    }

    Icon Fill(const std::string& url, const BGRAIcon& page)
    {
        auto it = fEntries.find(url);
        if (it == fEntries.end() || it->second.icon || page.empty())
            return {};
        auto image = FitIcon(page.pixels.data(), page.pixels.size(), page.width, page.height, page.stride, kSize);
        if (image.empty())
            return {};
        it->second.serial = 0;
        return it->second.icon = std::make_shared<BGRAIcon>(std::move(image));
    }

private:
    struct Entry {
        std::list<std::string>::iterator position;
        uint64_t serial;
        Icon icon;
    };
    std::list<std::string> fRecent;
    // List nodes keep their address when moved to the front.
    std::map<std::string_view, Entry> fEntries;
    size_t fNext = 0, fBytes = 0, fInFlight = 0;
    uint64_t fSerial = 0;
};

}
