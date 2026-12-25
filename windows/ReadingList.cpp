#include "OwnPages.h"
#include "core/Tor.h"
#include <ctime>

namespace summit::win {

ReadingList::ReadingList(Application& app) : fApp(app), fToken(BookmarkPageToken(tor::NewSecret())) { }

std::string ReadingList::render(const std::string&)
{
    return RenderReadingListPage(fApp.profile.readingList, std::time(nullptr), [](const std::string&) { return std::string(); }, fToken);
}

void ReadingList::changed()
{
    fApp.schedule();
    fApp.bookmarkPages->reload(kReadingListPage);
}

void ReadingList::remove(const std::function<bool(const ReadingListItem&)>& gone)
{
    std::erase_if(fApp.profile.readingList, [&](const ReadingListItem& item) {
        if (!gone(item)) return false;
        RemoveReadingListArchive(fApp.path.parent_path() / L"ReadingList", item.id);
        return true;
    });
}

std::string ReadingList::keep(const std::string& url, const std::string& title)
{
    if (!fApp.writable) return {};
    std::vector<std::string> dropped;
    auto added = AddToReadingList(fApp.profile.readingList, url, title, std::time(nullptr), &dropped);
    for (const auto& id : dropped) RemoveReadingListArchive(fApp.path.parent_path() / L"ReadingList", id);
    if (!added.empty()) changed();
    return added;
}

void ReadingList::add(Window& window, const std::string& url, const std::string& title)
{
    if (window.privateMode) return;
    if (!IsReadingListURL(url)) return window.showToast(L"The Reading List keeps web pages (http and https addresses).");
    const auto item = keep(url, title);
    if (item.empty()) return;
    // The page itself has its copy at once, a link once it was opened from the list.
    if (auto* tab = window.tab(); tab && SameReadingListPage(url, tab->record.url)) {
        if (tab->loading) fWaiting[tab->id] = item;
        else copy(*tab, item);
    }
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
        const bool offline = action == "offline";
        if (offline && !item->archived) return tab.window.showToast(L"There is no offline copy of this page.");
        const auto url = offline ? OfflineCopies::link(item->id) : item->url;
        if (!offline && !item->archived && !tab.unrecorded()) fWaiting[tab.id] = item->id;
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
