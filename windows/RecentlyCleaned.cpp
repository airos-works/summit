#include "Browser.h"
#include "Containers.h"
#include "Menu.h"

namespace summit::win {
namespace {
bool same(const PageRecord& a, const PageRecord& b) { return a.visited == b.visited && a.url == b.url && a.title == b.title; }
}

// Recently cleaned (#1041), a submenu of History: the tabs that "Close tabs
// not used for" closed, newest first. cleanedShown is what the items stand
// for; the list itself may change while the menu is open.
void Window::cleanedMenu(HMENU history)
{
    cleanedShown.clear();
    if (privateMode) return;
    const auto& cleaned = app.profile.recentlyCleaned;
    auto menu = CreatePopupMenu();
    for (size_t i = cleaned.size(); i-- > 0 && cleanedShown.size() < CleanedTabLimit;) {
        const auto id = CleanedTab + unsigned(cleanedShown.size());
        cleanedShown.push_back(cleaned[i]);
        AppendMenuW(menu, MF_STRING, id, PopupMenu::plain(label(cleaned[i])).c_str());
        MENUITEMINFOW item { sizeof(item) };
        item.fMask = MIIM_BITMAP;
        item.hbmpItem = pageIcon(cleaned[i].url, px(16), false);
        if (item.hbmpItem) SetMenuItemInfoW(menu, id, FALSE, &item);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CleanedAll, (L"&Reopen all (" + std::to_wstring(cleaned.size()) + L")").c_str());
    AppendMenuW(menu, MF_STRING, CleanedClear, L"&Clear this list");
    AppendMenuW(history, MF_POPUP | (cleaned.empty() ? MF_GRAYED : 0), reinterpret_cast<UINT_PTR>(menu), L"Recently cl&eaned");
}

bool Window::cleanedCommand(unsigned id)
{
    if (id != CleanedAll && id != CleanedClear && (id < CleanedTab || id >= CleanedTab + CleanedTabLimit)) return false;
    auto& cleaned = app.profile.recentlyCleaned;
    if (privateMode || cleaned.empty()) return true;
    if (id == CleanedClear) {
        const std::function<void(Profile&)> clear = [](Profile& copy) { copy.recentlyCleaned.clear(); };
        clear(app.profile);
        if (app.writable) {
            // Out of the profile's copies as well, as when history is cleared.
            app.save();
            if (!app.writer.Flush().empty()) app.scrubWhenSaved.push_back(clear);
            Profile::ScrubBackups(app.path, clear);
        }
        showToast(L"Cleared the list of cleaned tabs.");
        return true;
    }
    std::vector<PageRecord> pages;
    if (id == CleanedAll) pages = std::exchange(cleaned, {});
    else if (id - CleanedTab < cleanedShown.size()) {
        const auto& chosen = cleanedShown[id - CleanedTab];
        const auto found = std::ranges::find_if(cleaned, [&](const auto& page) { return same(page, chosen); });
        if (found == cleaned.end()) return true;
        pages.push_back(std::move(*found));
        cleaned.erase(found);
    }
    // Newest first; the first is shown, the others load when they are.
    bool shown = false, lost = false;
    for (auto page = pages.rbegin(); page != pages.rend(); ++page) {
        // In its container, or not at all.
        const auto container = ContainerOf(*page);
        if (container && !(app.containers && app.containers->find(container))) {
            lost = true;
            continue;
        }
        page->visited = 0;
        if (auto* opened = open(std::move(*page), !shown, nullptr, nullptr, container)) opened->placed = true;
        shown = true;
    }
    if (lost) showToast(L"Not opened: its container is no longer there.");
    app.schedule();
    return true;
}

// Undo brought a cleaned tab back: it is no longer in the list.
void Window::cleanedReturned(const std::string& url, uint32_t container)
{
    auto& cleaned = app.profile.recentlyCleaned;
    const auto found = std::ranges::find_if(cleaned.rbegin(), cleaned.rend(), [&](const auto& page) { return page.url == url && ContainerOf(page) == container; });
    if (found != cleaned.rend()) cleaned.erase(std::next(found).base());
}
}
