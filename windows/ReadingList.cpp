#include "OwnPages.h"
#include "core/Tor.h"
#include <ctime>

namespace summit::win {

ReadingList::ReadingList(Application& app) : fApp(app), fToken(BookmarkPageToken(tor::NewSecret())) { }

std::string ReadingList::render(const std::string&)
{
    // No copies for reading offline here yet: the page is not to speak of them.
    auto list = fApp.profile.readingList;
    for (auto& item : list) item.archived = 0;
    auto page = RenderReadingListPage(list, std::time(nullptr), [](const std::string&) { return std::string(); }, fToken);
    constexpr std::string_view copies = ", with a copy saved for reading offline";
    if (const auto at = page.find(copies); at != page.npos) page.erase(at, copies.size());
    return page;
}

void ReadingList::changed()
{
    fApp.schedule();
    fApp.bookmarkPages->reload(kReadingListPage);
}

// Another device may have saved a copy here under the item's name (Sync gives
// none, but the folder is the same as on the other platforms).
void ReadingList::remove(const std::function<bool(const ReadingListItem&)>& gone)
{
    std::erase_if(fApp.profile.readingList, [&](const ReadingListItem& item) {
        if (!gone(item)) return false;
        RemoveReadingListArchive(fApp.path.parent_path() / L"ReadingList", item.id);
        return true;
    });
}

bool ReadingList::keep(const std::string& url, const std::string& title)
{
    if (!fApp.writable) return false;
    std::vector<std::string> dropped;
    const bool added = !AddToReadingList(fApp.profile.readingList, url, title, std::time(nullptr), &dropped).empty();
    for (const auto& id : dropped) RemoveReadingListArchive(fApp.path.parent_path() / L"ReadingList", id);
    if (added) changed();
    return added;
}

void ReadingList::add(Window& window, const std::string& url, const std::string& title)
{
    if (window.privateMode) return;
    if (!IsReadingListURL(url)) return window.showToast(L"The Reading List keeps web pages (http and https addresses).");
    if (!keep(url, title)) return;
    window.showToast(L"Added to the Reading List", L"Show", [&app = fApp, id = window.id] {
        for (auto& window : app.windows)
            if (window->id == id && !window->closing) return BookmarkPages::show(*window, kReadingListPage);
    });
}

void ReadingList::act(Tab& tab, const std::string& text)
{
    const auto link = ParseReadingListPageLink(text);
    if (!link || link->token != fToken) return;
    auto& list = fApp.profile.readingList;
    const auto& action = link->action;
    auto* item = FindReadingListItem(list, link->id);
    if (action == "clear-read") remove([](const ReadingListItem& item) { return item.read != 0; });
    else if (!item) return;
    else if (action == "open" || action == "offline") {
        const auto url = item->url;
        // Opening it is reading it.
        if (!item->read) item->read = std::time(nullptr);
        fApp.schedule();
        return tab.navigate(url);
    } else if (action == "read") item->read = std::time(nullptr);
    else if (action == "unread") item->read = 0;
    else if (action == "remove") remove([&](const ReadingListItem& item) { return item.id == link->id; });
    changed();
}
}
